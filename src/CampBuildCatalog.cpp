#include "pch.h"
#include "CampBuildCatalog.h"
#include "GameIDs.h"
#include "CampVariantCatalog.h"
#include "FormLookup.h"

#include <RE/W/Workshop.h>
#include "fusionframework/Hooks.h"
#include <atomic>
#include <unordered_map>

namespace b21tfa::campbuild {
FormKey Identity(const RE::TESForm* form)
{
    if (!form || form->GetFormID() >> 24 == 0xFF) return {};
    const auto* file = form->GetFile(0);
    if (!file) return {};
    std::string plugin(file->filename);
    std::ranges::transform(plugin, plugin.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return {std::move(plugin), form->GetFormID() & (file->IsLight() ? 0xFFF : 0xFFFFFF)};
}

namespace {
const std::unordered_map<RE::TESFormID, FormKey>& VariantGroups()
{
    static const auto groups = [] {
        std::unordered_map<RE::TESFormID, FormKey> result;
        for (const auto& [recipe, group] : ReadVariantGroups(catalog::LoadDocuments("CampVariants"))) {
            const auto* form = forms::LookupForm<RE::BGSConstructibleObject>(recipe.id, recipe.plugin);
            if (form && forms::LookupForm<RE::BGSConstructibleObject>(group.id, group.plugin))
                result.emplace(form->GetFormID(), FormKey{group.plugin, group.id});
        }
        spdlog::info("CAMP build menu: loaded {} recipe variant memberships", result.size());
        return result;
    }();
    return groups;
}

}

std::optional<FormKey> VariantGroup(const RE::BGSConstructibleObject& recipe)
{
    const auto found = VariantGroups().find(recipe.GetFormID());
    return found != VariantGroups().end() ? std::optional(found->second) : std::nullopt;
}

namespace {
// FO76 shows what can't be built as a red ghost; FO4 shows none. Fusion HUD makes the ghost when a provider claims
// unbuildableGhost; the mark below keeps it red.
std::atomic<const RE::TESForm*> unbuildableObject;
bool (*originalIsLocationValid)(RE::TESObjectREFR*){};

// The mark names the object rather than the ghost, which the workshop makes a few frames after the pick.
bool IsUnbuildableGhost(const RE::TESObjectREFR* ref)
{
    const auto* object = unbuildableObject.load();
    return ref && object && ref->GetObjectReference() == object && !ModifyMode() && RE::Workshop::GetPlacementItem()->get().get() == ref;
}

// The workshop has no placement status for a recipe that can't be built, so its ghost fails the location check:
// Update colours a failing ghost VS_BAD_PLACEMENT, and PlaceCurrentReference refuses it.
bool IsLocationValid(RE::TESObjectREFR* ref)
{
    if (!originalIsLocationValid(ref)) return false;
    if (!IsUnbuildableGhost(ref)) return true;
    static REL::Relocation<std::uint8_t*> status{ids::CampBuild::InternalPlacementStatus};
    *status = static_cast<std::uint8_t>(RE::Workshop::PlacementStatusValue::kUnsupported);
    return false;
}

RE::UI_MESSAGE_RESULTS (*originalWorkshopMessage)(RE::WorkshopMenu*, RE::UIMessage&){};

// The stock menu sends itself "Update Buttons" whenever the crosshair's pick changes (WorkshopMenu::ProcessEvent for
// PickRefUpdateEvent), and the handler puts an unaffordable or perk-locked pick into edit mode. That
// took the red ghost down at once; a bed's own ghost changed the pick as it appeared, so beds never showed.
// The rest of the handler refreshes the hidden stock card, which the CAMP menu refreshes itself.
RE::UI_MESSAGE_RESULTS WorkshopMessage(RE::WorkshopMenu* menu, RE::UIMessage& message)
{
    static const RE::BSFixedString updateButtons{"Update Buttons"};
    const auto* data = *message.type == RE::UI_MESSAGE_TYPE::kUserEvent ? static_cast<const RE::BSUIMessageData*>(message.QData()) : nullptr;
    if (data && data->fixedString == updateButtons && IsUnbuildableGhost(RE::Workshop::GetPlacementItem()->get().get())) {
        menu->UpdateButtonText();
        return RE::UI_MESSAGE_RESULTS::kHandled;
    }
    return originalWorkshopMessage(menu, message);
}
}

void MarkUnbuildable(const RE::TESForm* object)
{
    unbuildableObject = object;
}

bool InstallUnbuildableGhost()
{
    if (!fusionframework::hooks::Install(
            {ids::CampBuild::IsLocationValid, reinterpret_cast<void*>(&IsLocationValid), reinterpret_cast<void**>(&originalIsLocationValid)},
            "CAMP build menu")) return false;
    REL::Relocation<std::uintptr_t> table{RE::VTABLE::WorkshopMenu[0]};
    originalWorkshopMessage = reinterpret_cast<decltype(originalWorkshopMessage)>(table.write_vfunc(0x3, &WorkshopMessage));
    return true;
}

namespace {
bool NewItemMode()
{
    static REL::Relocation<bool (*)()> query{ids::CampBuild::NewItemMode};
    return query();
}

bool HoldingEditItem()
{
    static REL::Relocation<bool (*)()> query{ids::CampBuild::HasActiveEditItem};
    return query();
}

bool Wiring()
{
    static REL::Relocation<bool (*)()> query{ids::CampBuild::IsPlacementItemWire};
    return query();
}

}

bool ModifyMode() { return !NewItemMode() || Wiring(); }

bool EditingObject() { return Wiring() || (HoldingEditItem() && !NewItemMode()); }

namespace {
RE::ObjectRefHandle workshop;

class WorkshopWatch final : public RE::BSTEventSink<RE::Workshop::WorkshopModeEvent> {
public:
    RE::BSEventNotifyControl ProcessEvent(const RE::Workshop::WorkshopModeEvent& event,
        RE::BSTEventSource<RE::Workshop::WorkshopModeEvent>*) override
    {
        workshop = event.start && event.workshop ? event.workshop->GetHandle() : RE::ObjectRefHandle{};
        return RE::BSEventNotifyControl::kContinue;
    }
};
}

void TrackWorkshop()
{
    static WorkshopWatch watch;
    RE::Workshop::RegisterForWorkshopModeEvent(&watch);
}

RE::TESObjectREFR* Workshop() { return workshop.get().get(); }

}
