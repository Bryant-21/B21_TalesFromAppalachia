#include "pch.h"
#include "QuestAreas.h"
#include "GameIDs.h"

#include <RE/M/MapMarker.h>
#include <RE/P/PipboyObject.h>
#include "fusionframework/Hooks.h"

namespace b21tfa::areas {
RE::TESWorldSpace* ProjectToRoot(RE::TESWorldSpace* world, Point& point, double& radius)
{
    for (unsigned depth = 0; world && depth < 16; ++depth) {
        auto* parent = world->GetParentWorld(RE::TESWorldSpace::PARENT_USE_FLAG::kMap);
        if (!parent) return world;
        const auto& offset = world->worldMapOffsetData;
        point.x = point.x * offset.mapScale + offset.mapOffsetX;
        point.y = point.y * offset.mapScale + offset.mapOffsetY;
        radius *= std::abs(offset.mapScale);
        world = parent;
    }
    return nullptr;
}

namespace {
using QuestMarkers = RE::BSTHashMap<RE::ObjectRefHandle, RE::PipboyObject*>;
using UpdateMap = void (*)(RE::PipboyMapData*, RE::PipboyArray&, QuestMarkers&, RE::MapMarker::MARKER_SCOPE, float);
UpdateMap originalMapData{};

std::uint32_t Handle(const RE::ObjectRefHandle& handle)
{
    std::uint32_t value;
    std::memcpy(&value, &handle, sizeof(value));
    return value;
}

bool OnDoor(RE::PipboyObject& object)
{
    auto* value = object.GetMember<RE::PipboyValue*>(RE::BSFixedString{"OnDoor"});
    return value && value->GetType() == RE::PipboyValue::kBool &&
        *reinterpret_cast<const bool*>(reinterpret_cast<const std::byte*>(value) + 0x18);
}

void SetCoordinate(RE::PipboyObject& object, const char* name, double coordinate)
{
    auto* value = object.GetMember<RE::PipboyValue*>(RE::BSFixedString{name});
    if (!value || value->GetType() != RE::PipboyValue::kFloat) return;
    const auto next = static_cast<float>(coordinate);
    auto* payload = reinterpret_cast<float*>(reinterpret_cast<std::byte*>(value) + 0x18);
    if (*payload == next) return;
    *payload = next;
    for (; value; value = value->m_parent) value->m_isDirtyGame = value->m_isDirtyToCompanion = true;
}

void MapData(RE::PipboyMapData* data, RE::PipboyArray& array, QuestMarkers& markers, RE::MapMarker::MARKER_SCOPE scope, float height)
{
    originalMapData(data, array, markers, scope, height);
    const auto state = Snapshot();
    Point player = state.player;
    double unit = 1;
    auto* mapRoot = ProjectToRoot(RE::TESForm::GetFormByID<RE::TESWorldSpace>(state.mapWorld), player, unit);
    for (const auto& [handle, marker] : markers) {
        if (!marker || OnDoor(*marker)) continue;
        const auto ref = handle.get();
        if (ref && ref->GetObjectReference() && ref->GetObjectReference()->Is(RE::ENUM_FORM_ID::kDOOR)) continue;
        for (const auto& area : state.areas) {
            if (!area.suppressPoint || area.handle != Handle(handle)) continue;
            auto center = area.center;
            auto radius = area.radius;
            if (scope == RE::MapMarker::MARKER_SCOPE::kLocal) {
                if (area.world ? area.world != state.world : area.cell != state.cell) continue;
            } else if (!area.world || ProjectToRoot(RE::TESForm::GetFormByID<RE::TESWorldSpace>(area.world), center, radius) != mapRoot) continue;
            SetCoordinate(*marker, "X", center.x);
            SetCoordinate(*marker, "Y", center.y);
            break;
        }
    }
}
}

// Fusion HUD owns the compass and floating markers; the Pip-Boy map points quest markers at their area's centre.
void InstallMarkerHooks()
{
    if (originalMapData) return;
    fusionframework::hooks::Install(
        fusionframework::hooks::Hook{RE::ID::PipboyMapData::UpdateQuestMarkers, reinterpret_cast<void*>(&MapData),
            reinterpret_cast<void**>(&originalMapData)},
        "objective areas");
}
}
