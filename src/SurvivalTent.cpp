#include "pch.h"
#include "HotkeyCatalog.h"
#include "MenuRefs.h"
#include "FormLookup.h"
#include "SurvivalTent.h"
#include "GameplayInput.h"

#include "CampMapMarker.h"
#include "CampPlacementHints.h"
#include "GameIDs.h"
#include "SurvivalTentCatalog.h"
#include "fusionframework/Task.h"
#include "fusionframework/InputHandlers.h"
#include "UiText.h"

#include <RE/E/ExtraMaterialSwap.h>
#include <RE/E/ExtraMapMarker.h>
#include <RE/M/MapMarkerData.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <iterator>
#include <limits>
#include <numbers>
#include <mutex>

namespace b21tfa::survivaltent {
namespace {

constexpr const char* kSourcePlugin{ "SeventySix.esm" };
constexpr const char* kModPlugin{ "B21_TalesFromAppalachia.esm" };
constexpr const char* kPreviewShaderPlugin{ "SeventySix.esm" };
constexpr std::uint32_t kPreviewShaderID{ 0x863000 };
constexpr std::uint32_t kMapMarkerTemplateID{ 0xFFF028 };
constexpr std::uint32_t kSaveVersion{ 1 };

constexpr float kDefaultDistance{ 900.0F };
constexpr float kMinDistance{ 600.0F };
constexpr float kMaxDistance{ 2400.0F };
constexpr float kDistanceStep{ 100.0F };
constexpr float kFallbackGroundClearance{ 16.0F };
constexpr float kRotateDegreesPerSecond{ 90.0F };
constexpr float kHeightUnitsPerSecond{ 64.0F };
constexpr float kMaxHeightOffset{ 256.0F };
constexpr float kRadiansToDegrees{ 180.0F / std::numbers::pi_v<float> };
constexpr float kDegreesToRadians{ std::numbers::pi_v<float> / 180.0F };
constexpr std::uint8_t kTintRetryTicks{ 8 };
constexpr auto kTickInterval{ std::chrono::milliseconds{ 33 } };

std::string InvalidSiteMessage() { return i18n::Text("You cannot place your Survival Tent here."); }
std::string CreateFailedMessage() { return i18n::Text("The Survival Tent could not be placed."); }

struct TemplatePart
{
    RE::TESBoundObject* base{ nullptr };
    RE::NiPoint3 offset{};
    RE::NiPoint3 direction{};
    float scale{ 1.0F };
    RE::BGSMaterialSwap* materialSwap{ nullptr };
};

struct ResolvedVariant
{
    std::vector<TemplatePart> parts;
    float groundClearance{ kFallbackGroundClearance };
    float primaryFootprint{};
    std::uint32_t primaryBaseObjectID{};
};

struct PlacedPart
{
    RE::ObjectRefHandle reference;
    RE::NiPoint3 offset{};
    RE::NiPoint3 direction{};
    RE::NiAVObject* collisionless3D{ nullptr };
    RE::NiAVObject* shader3D{ nullptr };
    std::vector<RE::NiAVObject*> tintedGeometries;
    bool tintFailureReported{};
    bool tintComplete{};
    std::uint8_t tintRetryTicks{};
};

using Group = std::vector<PlacedPart>;

std::array<ResolvedVariant, catalog::kVariants.size()> g_variants;
std::vector<std::uint32_t> g_activeFormIDs;
std::uint32_t g_selectedVariant{};
bool g_installed{};
std::atomic_bool g_available{};
std::atomic_bool g_open{};

Group g_preview;
RE::TESObjectCELL* g_previewCell{};
std::uint32_t g_previewVariant{ std::numeric_limits<std::uint32_t>::max() };
std::uint32_t g_worldspaceAtOpen{};

float g_rotationDegrees{};
float g_rotateLeft{};
float g_rotateRight{};
float g_lower{};
float g_raise{};
float g_heightOffset{};
float g_holdDistance{ kDefaultDistance };
float g_lastYawDegrees{};
auto g_lastTick = std::chrono::steady_clock::now();
bool g_lastValid{};
bool g_validityReported{};
RE::NiPoint3 g_lastHit{};

bool g_hintGamepad{};

RE::BSTSmartPointer<RE::BSInputEnableLayer> g_inputLock;

bool IsBlocked()
{
    auto* ui = RE::UI::GetSingleton();
    if (ui && (ui->menuMode > 0 || ui->itemMenuMode.load_unchecked() > 0 || menurefs::IsOpen("WorkshopMenu"))) {
        return true;
    }
    auto* main = RE::Main::GetSingleton();
    return main && main->freezeTime;
}

float NormalizeDegrees(float a_degrees)
{
    const float wrapped = std::fmod(a_degrees, 360.0F);
    return wrapped < 0.0F ? wrapped + 360.0F : wrapped;
}

float NormalizeRadians(float a_radians)
{
    const float turn = 2.0F * std::numbers::pi_v<float>;
    const float wrapped = std::fmod(a_radians, turn);
    return wrapped < 0.0F ? wrapped + turn : wrapped;
}

float CurrentYawDegrees()
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    const float facing = player ? player->data.angle.z * kRadiansToDegrees : 0.0F;
    return NormalizeDegrees(facing + g_rotationDegrees);
}

RE::NiMatrix3 GroupRotation(float a_yawRadians)
{
    RE::NiMatrix3 rotation;
    rotation.FromEulerAnglesXYZ(0.0F, 0.0F, a_yawRadians);
    return rotation;
}

RE::NiPoint3 Transform(const RE::NiPoint3& a_offset, const RE::NiPoint3& a_origin,
                       const RE::NiMatrix3& a_groupRotation)
{
    const auto rotated = a_groupRotation * a_offset;
    return { a_origin.x + rotated.x, a_origin.y + rotated.y, a_origin.z + rotated.z };
}

struct PartOrientation
{
    RE::NiMatrix3 rotation;
    RE::NiPoint3 angles;
};

PartOrientation TransformOrientation(const RE::NiPoint3& a_direction,
                                     const RE::NiMatrix3& a_groupRotation)
{
    RE::NiMatrix3 partRotation;
    partRotation.FromEulerAnglesXYZ(a_direction);

    PartOrientation result{ a_groupRotation * partRotation };
    result.rotation.ToEulerAnglesXYZ(result.angles);
    result.angles.z = NormalizeRadians(result.angles.z);
    return result;
}

struct PlacementBounds
{
    float footprint{};
    float minZ{};
};

PlacementBounds TransformBounds(const RE::TESBoundObject* a_base,
                                const RE::NiPoint3& a_offset,
                                const RE::NiPoint3& a_direction, float a_scale)
{
    RE::NiMatrix3 rotation;
    rotation.FromEulerAnglesXYZ(a_direction);

    const auto& bounds = a_base->boundData;
    const std::array xs{ static_cast<float>(bounds.boundMin.x),
                         static_cast<float>(bounds.boundMax.x) };
    const std::array ys{ static_cast<float>(bounds.boundMin.y),
                         static_cast<float>(bounds.boundMax.y) };
    const std::array zs{ static_cast<float>(bounds.boundMin.z),
                         static_cast<float>(bounds.boundMax.z) };

    float minX{ std::numeric_limits<float>::max() };
    float minY{ std::numeric_limits<float>::max() };
    float minZ{ std::numeric_limits<float>::max() };
    float maxX{ std::numeric_limits<float>::lowest() };
    float maxY{ std::numeric_limits<float>::lowest() };
    for (const float x : xs) {
        for (const float y : ys) {
            for (const float z : zs) {
                const auto point = rotation * RE::NiPoint3{ x * a_scale, y * a_scale,
                                                            z * a_scale };
                minX = std::min(minX, point.x);
                minY = std::min(minY, point.y);
                minZ = std::min(minZ, a_offset.z + point.z);
                maxX = std::max(maxX, point.x);
                maxY = std::max(maxY, point.y);
            }
        }
    }
    return { (maxX - minX) * (maxY - minY), minZ };
}

void AddExtraCopy(RE::ExtraDataList* a_destination, RE::BSExtraData* a_source)
{
    using Function = void (*)(RE::ExtraDataList*, RE::BSExtraData*);
    static REL::Relocation<Function> function{ ids::ExtraDataList::AddExtraCopy };
    function(a_destination, a_source);
}

RE::TESEffectShader* PreviewShader()
{
    static RE::TESEffectShader* const shader = [] {
        auto* data = RE::TESDataHandler::GetSingleton();
        auto* result = data ? b21tfa::forms::LookupForm<RE::TESEffectShader>(kPreviewShaderID, kPreviewShaderPlugin) :
                              nullptr;
        if (!result) {
            spdlog::warn("survival tent: preview shader {:06X} not found in {}; preview is untinted",
                         kPreviewShaderID, kPreviewShaderPlugin);
        }
        return result;
    }();
    return shader;
}

void StopTint(Group& a_group)
{
    for (auto& part : a_group) {
        part.shader3D = nullptr;
        part.tintedGeometries.clear();
        part.tintFailureReported = false;
        part.tintComplete = false;
        part.tintRetryTicks = 0;
    }
    auto* shader = PreviewShader();
    auto* lists = RE::ProcessLists::GetSingleton();
    if (!shader || !lists || a_group.empty()) {
        return;
    }
    lists->ForEachShaderEffect([shader, &a_group](RE::ShaderReferenceEffect* a_effect) {
        if (!a_effect->finished && a_effect->effectData == shader) {
            for (const auto& part : a_group) {
                if (a_effect->target == part.reference) {
                    a_effect->finished = true;
                    break;
                }
            }
        }
        return RE::BSContainer::ForEachResult::kContinue;
    });
}

void TintPart(PlacedPart& a_part, RE::TESObjectREFR* a_reference, RE::NiAVObject* a_root,
              RE::TESEffectShader* a_shader)
{
    if (a_part.shader3D != a_root) {
        a_part.shader3D = a_root;
        a_part.tintedGeometries.clear();
        a_part.tintFailureReported = false;
        a_part.tintComplete = false;
        a_part.tintRetryTicks = 0;
    }
    if (a_part.tintComplete) {
        return;
    }
    if (a_part.tintRetryTicks > 0) {
        --a_part.tintRetryTicks;
        return;
    }

    bool failed{};
    std::size_t geometryCount{};
    RE::BSVisit::TraverseScenegraphGeometries(
        a_root, [&](RE::BSGeometry* a_geometry) {
            ++geometryCount;
            if (std::ranges::find(a_part.tintedGeometries, a_geometry) !=
                a_part.tintedGeometries.end()) {
                return RE::BSVisitControl::kContinue;
            }
            if (a_reference->ApplyEffectShader(
                    a_shader, -1.0F, nullptr, false, false, a_geometry)) {
                a_part.tintedGeometries.push_back(a_geometry);
            } else {
                failed = true;
            }
            return RE::BSVisitControl::kContinue;
        });

    a_part.tintComplete = !failed && a_part.tintedGeometries.size() == geometryCount;
    if (failed) {
        if (!a_part.tintFailureReported) {
            spdlog::warn("survival tent: preview shader missed geometry on {:08X}; retrying",
                         a_reference->GetFormID());
            a_part.tintFailureReported = true;
        }
        a_part.tintRetryTicks = kTintRetryTicks;
    }
}

void FreezeReference(RE::TESObjectREFR* a_reference)
{
    if (!a_reference || a_reference->IsDeleted()) {
        return;
    }
    auto* root = a_reference->Get3D();
    if (!root) {
        return;
    }
    RE::BSVisit::TraverseScenegraphCollision(
        root, [](RE::bhkNPCollisionObject* a_collision) {
            a_collision->SetMotionType(RE::hknpMotionPropertiesId::Preset::kKeyframed);
            return RE::BSVisitControl::kContinue;
        });
}

void DeleteGroup(Group& a_group)
{
    StopTint(a_group);
    for (auto& part : a_group) {
        if (const auto reference = part.reference.get(); reference && !reference->IsDeleted()) {
            reference->Disable();
            reference->MarkAsDeleted();
        }
    }
    a_group.clear();
}

void DeleteActiveTent()
{
    for (const auto formID : g_activeFormIDs) {
        auto* reference = RE::TESForm::GetFormByID<RE::TESObjectREFR>(formID);
        if (reference && !reference->IsDeleted()) {
            reference->Disable();
            reference->MarkAsDeleted();
        }
    }
    g_activeFormIDs.clear();
}

Group CreateGroup(std::uint32_t a_variant, RE::TESWorldSpace* a_world,
                  const RE::NiPoint3& a_location, float a_yawDegrees, bool a_persistent,
                  bool a_initializeScripts)
{
    Group result;
    if (a_variant >= g_variants.size() || !a_world) {
        return result;
    }
    auto* dataHandler = RE::TESDataHandler::GetSingleton();
    if (!dataHandler) {
        return result;
    }

    const auto groupRotation = GroupRotation(a_yawDegrees * kDegreesToRadians);
    const auto inverseGroupRotation = GroupRotation(-a_yawDegrees * kDegreesToRadians);
    const auto& variant = g_variants[a_variant];
    result.reserve(variant.parts.size());
    for (const auto& part : variant.parts) {
        if (!part.base) {
            DeleteGroup(result);
            return {};
        }

        RE::NEW_REFR_DATA data;
        data.object = part.base;
        data.world = a_world;
        data.location = Transform(part.offset, a_location, groupRotation);
        data.direction = TransformOrientation(part.direction, inverseGroupRotation).angles;
        if (part.materialSwap) {
            data.extra.reset(new RE::ExtraDataList());
            auto* extra = new RE::ExtraMaterialSwap();
            extra->swap = part.materialSwap;
            data.extra->AddExtra(extra);
        }
        data.forcePersist = a_persistent;
        data.initializeScripts = a_initializeScripts;
        const auto handle = dataHandler->CreateReferenceAtLocation(data);
        const auto created = handle.get();
        if (!created) {
            DeleteGroup(result);
            return {};
        }
        created->SetScale(part.scale);
        if (a_persistent) {
            FreezeReference(created.get());
        }
        result.push_back({ handle, part.offset, part.direction });
    }
    return result;
}

Group CreateTravelPoint(RE::TESWorldSpace* a_world, const RE::NiPoint3& a_markerLocation,
                        const RE::NiPoint3& a_arrivalLocation, float a_arrivalYawRadians)
{
    Group result;
    auto* dataHandler = RE::TESDataHandler::GetSingleton();
    auto* markerTemplate = dataHandler ?
        b21tfa::forms::LookupForm<RE::TESObjectREFR>(kMapMarkerTemplateID, kModPlugin) : nullptr;
    auto* markerBase = markerTemplate ? markerTemplate->GetObjectReference() : nullptr;
    auto* markerExtra = markerTemplate && markerTemplate->extraList ?
        markerTemplate->extraList->GetByType<RE::ExtraMapMarker>() : nullptr;
    auto* arrivalBase = dataHandler ?
        b21tfa::forms::LookupForm<RE::TESObjectSTAT>(0x000034, "Fallout4.esm") : nullptr;
    if (!dataHandler || !a_world || !markerBase || !markerExtra || !arrivalBase) {
        spdlog::error("survival tent: fast-travel marker templates unavailable");
        return result;
    }

    RE::NEW_REFR_DATA arrivalData;
    arrivalData.object = arrivalBase;
    arrivalData.world = a_world;
    arrivalData.location = a_arrivalLocation;
    arrivalData.direction = { 0.0F, 0.0F, a_arrivalYawRadians };
    arrivalData.forcePersist = true;
    arrivalData.initializeScripts = false;
    const auto arrivalHandle = dataHandler->CreateReferenceAtLocation(arrivalData);
    const auto arrival = arrivalHandle.get();
    if (!arrival) {
        return result;
    }
    result.push_back({ arrivalHandle });

    RE::NEW_REFR_DATA markerData;
    markerData.object = markerBase;
    markerData.world = a_world;
    markerData.location = a_markerLocation;
    markerData.forcePersist = true;
    markerData.initializeScripts = false;
    markerData.extra.reset(new RE::ExtraDataList());
    AddExtraCopy(markerData.extra.get(), markerExtra);
    const auto markerHandle = dataHandler->CreateReferenceAtLocation(markerData);
    const auto marker = markerHandle.get();
    auto* mapData = marker ? marker->GetMapMarkerData() : nullptr;
    if (!marker || !mapData) {
        DeleteGroup(result);
        return {};
    }

    mapData->fullName = i18n::Text("Survival Tent");
    mapData->flags = RE::MapMarkerData::Flag::kNone;
    mapData->flags.set(RE::MapMarkerData::Flag::kVisible,
                       RE::MapMarkerData::Flag::kCanTravelTo);
    mapData->originalFlags = mapData->flags;
    mapData->type = RE::MARKER_TYPE::kCamper;
    marker->SetLinkedRef(arrival.get(), nullptr);
    result.push_back({ markerHandle });
    return result;
}

void PositionGroup(Group& a_group, const RE::NiPoint3& a_location, float a_yawDegrees,
                   bool a_valid)
{
    const auto groupRotation = GroupRotation(a_yawDegrees * kDegreesToRadians);
    const auto inverseGroupRotation = GroupRotation(-a_yawDegrees * kDegreesToRadians);
    auto* shader = a_valid ? PreviewShader() : nullptr;
    if (!a_valid) {
        StopTint(a_group);
    }

    for (auto& part : a_group) {
        const auto reference = part.reference.get();
        if (!reference || reference->IsDeleted()) {
            continue;
        }
        const auto position = Transform(part.offset, a_location, groupRotation);
        const auto orientation = TransformOrientation(part.direction, inverseGroupRotation);
        reference->SetLocationOnReference(position);
        reference->SetAngleOnReference(orientation.angles);
        if (auto* root = reference->Get3D()) {
            if (root != part.collisionless3D) {
                RE::BSVisit::TraverseScenegraphCollision(
                    root, [](RE::bhkNPCollisionObject* a_collision) {
                        a_collision->RemoveFromWorld();
                        return RE::BSVisitControl::kContinue;
                    });
                part.collisionless3D = root;
                part.shader3D = nullptr;
                part.tintedGeometries.clear();
                part.tintFailureReported = false;
                part.tintComplete = false;
                part.tintRetryTicks = 0;
            }
            root->local.translate = position;
            root->local.rotate = orientation.rotation;
            RE::NiUpdateData update;
            root->Update(update);
            if (shader) {
                TintPart(part, reference.get(), root, shader);
            }
        } else {
            part.collisionless3D = nullptr;
            part.shader3D = nullptr;
            part.tintedGeometries.clear();
            part.tintFailureReported = false;
            part.tintComplete = false;
            part.tintRetryTicks = 0;
        }
    }
}

bool VariantReady(std::uint32_t a_index)
{
    return a_index < g_variants.size() && !g_variants[a_index].parts.empty();
}

bool SelectAvailable(int a_direction)
{
    if (!g_available.load()) {
        return false;
    }
    const auto count = static_cast<std::uint32_t>(g_variants.size());
    for (std::uint32_t step = 0; step < count; ++step) {
        g_selectedVariant = static_cast<std::uint32_t>(
            (static_cast<std::int64_t>(g_selectedVariant) + a_direction + count) % count);
        if (VariantReady(g_selectedVariant)) {
            return true;
        }
    }
    return false;
}

void EnsureAvailableSelection()
{
    if (g_selectedVariant >= g_variants.size()) {
        g_selectedVariant = 0;
    }
    if (!VariantReady(g_selectedVariant)) {
        SelectAvailable(1);
    }
}

void ShowHint()
{
    EnsureAvailableSelection();
    g_hintGamepad = placementhints::GamepadPrompts();
    auto prompts = placementhints::BasePrompts();
    // Default keys keep the placement HUD's own button art; a rebound pair shows its key names.
    const auto keys = [](const char* first, const char* second, const char* defaultPrompt, int firstDefault, int secondDefault) {
        const auto pad = std::string(g_hintGamepad ? "Pad" : "");
        const auto a = std::string(first) + pad, b = std::string(second) + pad;
        if (hotkeys::Key(a) == firstDefault && hotkeys::Key(b) == secondDefault) return std::string(defaultPrompt);
        return std::format("{} / {}", hotkeys::Name(a), hotkeys::Name(b));
    };
    prompts.insert(prompts.begin() + 1, { g_hintGamepad ? keys("TentPrevious", "TentNext", "_DPad_LR", 268, 269) :
                                                          keys("TentPrevious", "TentNext", "Left / Right", VK_LEFT, VK_RIGHT),
                                          i18n::Text("TYPE") });
    prompts.insert(prompts.begin() + 2, { g_hintGamepad ? keys("TentLower", "TentRaise", "_DPad_UD", 267, 266) :
                                                          keys("TentLower", "TentRaise", "Ctrl / Alt", VK_CONTROL, VK_MENU),
                                          i18n::Text("HEIGHT") });
    for (auto& prompt : prompts) {
        if (prompt.label == i18n::Text("DISTANCE")) {
            // ZoomIn/ZoomOut have no gamepad binding, so BasePrompts shows their fallback names.
            prompt.key = g_hintGamepad ? keys("TentCloser", "TentFarther", "Xenon_L1 / Xenon_R1", 274, 275) :
                                         keys("TentCloser", "TentFarther", prompt.key.c_str(), 264, 265);
        }
    }
    placementhud::Show(
        i18n::Format("Survival Tent - {}", i18n::Text(catalog::kVariants[g_selectedVariant].name)),
        placementhints::PositionSubtitle(), std::move(prompts));
}

// Wheel, Ctrl and Alt are unbound in the workshop context and fall through to gameplay
// ZoomIn/ZoomOut, Sneak and Melee. Marking the event disabled in SessionInput did not stop the
// wheel zooming the camera (CampSession), so their gameplay groups are switched off instead;
// SessionInput still reads the raw buttons.
void SuppressFallthroughInput()
{
    auto* manager = RE::BSInputEnableManager::GetSingleton();
    if (manager && !g_inputLock) {
        manager->AllocateNewLayer(g_inputLock, "B21_TFA_SurvivalTentPlacement");
    }
    if (g_inputLock) {
        for (const auto flag : { RE::UserEvents::USER_EVENT_FLAG::kWheelZoom,
                                 RE::UserEvents::USER_EVENT_FLAG::kSneaking,
                                 RE::UserEvents::USER_EVENT_FLAG::kFighting }) {
            manager->EnableUserEvent(g_inputLock->layerID, flag, false,
                                     RE::UserEvents::SENDER_ID::kMenu);
        }
    }
}

void AdjustDistance(float a_delta)
{
    g_holdDistance = std::clamp(g_holdDistance + a_delta, kMinDistance, kMaxDistance);
}

struct SiteVerdict
{
    RE::NiPoint3 point{};
    bool valid{};
    const char* reason{ "no player" };
};

SiteVerdict EvaluateSite()
{
    SiteVerdict verdict{};
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player) {
        return verdict;
    }

    const float yaw = player->data.angle.z;
    const auto origin = player->data.location;
    verdict.point = { origin.x + std::sin(yaw) * g_holdDistance,
                      origin.y + std::cos(yaw) * g_holdDistance, origin.z };

    auto* cell = player->parentCell;
    if (!cell || cell->IsInterior()) {
        verdict.reason = "interior cell";
        return verdict;
    }
    if (!cell->IsAttached() || !cell->GetbhkWorld()) {
        verdict.reason = "no loaded ground";
        return verdict;
    }
    auto* tes = RE::TES::GetSingleton();
    if (!tes || !tes->worldSpace || tes->worldSpace->GetFormID() != g_worldspaceAtOpen) {
        verdict.reason = "left worldspace";
        return verdict;
    }

    RE::bhkPickData pick;
    const RE::NiPoint3 start{ verdict.point.x, verdict.point.y, origin.z + 256.0F };
    const RE::NiPoint3 end{ verdict.point.x, verdict.point.y, origin.z - 1024.0F };
    pick.SetStartEnd(start, end);
    pick.allowFailedPicks = false;
    pick.customCollideLayers =
        (1ULL << std::to_underlying(RE::COL_LAYER::kStatic)) |
        (1ULL << std::to_underlying(RE::COL_LAYER::kAnimStatic)) |
        (1ULL << std::to_underlying(RE::COL_LAYER::kTerrain)) |
        (1ULL << std::to_underlying(RE::COL_LAYER::kGround));
    (void)cell->Pick(pick);
    const float rayLength = pick.castQuery.m_ray.m_direction.w;
    if (pick.pickFailed || !pick.result.hitResult.val() || !std::isfinite(rayLength) ||
        rayLength <= 0.0F) {
        verdict.reason = "no loaded ground";
        return verdict;
    }
    const float fraction = pick.result.fraction.val() / rayLength;
    if (!std::isfinite(fraction) || fraction < 0.0F || fraction > 1.0F) {
        verdict.reason = "no loaded ground";
        return verdict;
    }
    const float groundClearance = g_selectedVariant < g_variants.size() ?
        g_variants[g_selectedVariant].groundClearance : kFallbackGroundClearance;
    verdict.point.z = start.z + (end.z - start.z) * fraction + groundClearance + g_heightOffset;
    verdict.valid = true;
    verdict.reason = "ok";
    return verdict;
}

void DestroyPreview()
{
    DeleteGroup(g_preview);
    g_previewCell = nullptr;
    g_previewVariant = std::numeric_limits<std::uint32_t>::max();
}

bool RebuildPreview()
{
    DestroyPreview();
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* tes = RE::TES::GetSingleton();
    if (!player || !player->parentCell || !tes || !tes->worldSpace ||
        tes->worldSpace->GetFormID() != g_worldspaceAtOpen) {
        return false;
    }
    g_preview = CreateGroup(g_selectedVariant, tes->worldSpace, g_lastHit,
                            g_lastYawDegrees, false, false);
    if (g_preview.empty()) {
        return false;
    }
    g_previewCell = player->parentCell;
    g_previewVariant = g_selectedVariant;
    return true;
}

void Cycle(int a_direction)
{
    if (!SelectAvailable(a_direction)) {
        return;
    }
    if (g_open.load()) {
        RebuildPreview();
        ShowHint();
    }
    spdlog::info("survival tent: selected {}", catalog::kVariants[g_selectedVariant].name);
}

void Confirm()
{
    if (!g_lastValid) {
        placementhud::Status(InvalidSiteMessage());
        return;
    }
    auto* tes = RE::TES::GetSingleton();
    if (!tes || !tes->worldSpace || tes->worldSpace->GetFormID() != g_worldspaceAtOpen) {
        placementhud::Status(CreateFailedMessage());
        return;
    }

    auto placed = CreateGroup(g_selectedVariant, tes->worldSpace, g_lastHit,
                              g_lastYawDegrees, true, true);
    if (placed.empty()) {
        placementhud::Status(CreateFailedMessage());
        spdlog::error("survival tent: final reference creation failed for {}",
                      catalog::kVariants[g_selectedVariant].name);
        return;
    }

    auto* player = RE::PlayerCharacter::GetSingleton();
    auto travelPoint = player ?
        CreateTravelPoint(tes->worldSpace, g_lastHit, player->data.location,
                          player->data.angle.z) : Group{};
    if (travelPoint.empty()) {
        DeleteGroup(placed);
        placementhud::Status(CreateFailedMessage());
        return;
    }
    placed.insert(placed.end(), std::make_move_iterator(travelPoint.begin()),
                  std::make_move_iterator(travelPoint.end()));

    std::vector<std::uint32_t> newFormIDs;
    newFormIDs.reserve(placed.size());
    for (const auto& part : placed) {
        if (const auto reference = part.reference.get()) {
            newFormIDs.push_back(reference->GetFormID());
        }
    }
    if (newFormIDs.size() != placed.size()) {
        DeleteGroup(placed);
        placementhud::Status(CreateFailedMessage());
        return;
    }

    Close();
    DeleteActiveTent();
    g_activeFormIDs = std::move(newFormIDs);
    mapmarker::PushSurvivalTent(g_worldspaceAtOpen, g_lastHit.x, g_lastHit.y, g_lastHit.z);
    spdlog::info("survival tent: placed {} with {} references in world {:08X}",
                 catalog::kVariants[g_selectedVariant].name, g_activeFormIDs.size(),
                 g_worldspaceAtOpen);
}

void Tick()
{
    if (!g_open.load()) {
        return;
    }
    if (IsBlocked()) {
        Close();
        return;
    }
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* tes = RE::TES::GetSingleton();
    if (!player || !player->parentCell || !tes || !tes->worldSpace ||
        tes->worldSpace->GetFormID() != g_worldspaceAtOpen) {
        Close();
        return;
    }

    const auto now = std::chrono::steady_clock::now();
    const float elapsed = std::min(std::chrono::duration<float>(now - g_lastTick).count(), 0.1F);
    g_lastTick = now;
    g_rotationDegrees = NormalizeDegrees(
        g_rotationDegrees + (g_rotateRight - g_rotateLeft) * kRotateDegreesPerSecond * elapsed);
    g_heightOffset = std::clamp(
        g_heightOffset + (g_raise - g_lower) * kHeightUnitsPerSecond * elapsed,
        -kMaxHeightOffset, kMaxHeightOffset);

    const auto verdict = EvaluateSite();
    if (!g_validityReported || verdict.valid != g_lastValid) {
        g_validityReported = true;
        spdlog::info("survival tent: site {} ({}) at ({:.0f}, {:.0f}, {:.0f})",
                     verdict.valid ? "valid" : "invalid", verdict.reason, verdict.point.x,
                     verdict.point.y, verdict.point.z);
    }
    g_lastValid = verdict.valid;
    g_lastHit = verdict.point;
    g_lastYawDegrees = CurrentYawDegrees();
    if (placementhints::GamepadPrompts() != g_hintGamepad) {
        ShowHint();
    }

    if (g_preview.empty() || g_previewCell != player->parentCell ||
        g_previewVariant != g_selectedVariant) {
        if (!RebuildPreview()) {
            return;
        }
    }
    PositionGroup(g_preview, g_lastHit, g_lastYawDegrees, g_lastValid);
}

void StartTicker()
{
    static std::once_flag ticking;
    std::call_once(ticking, [] { fusionframework::task::Every(kTickInterval, [] { return g_open.load(); }, Tick); });
}

class SessionInput : public RE::BSInputEventUser
{
public:
    static SessionInput* GetSingleton()
    {
        static SessionInput singleton;
        return std::addressof(singleton);
    }

    bool ShouldHandleEvent(const RE::InputEvent* a_event) override
    {
        return g_open.load() && a_event && a_event->eventType == RE::INPUT_EVENT_TYPE::kButton;
    }

    void OnButtonEvent(const RE::ButtonEvent* a_event) override
    {
        if (!a_event || !g_open.load()) {
            return;
        }

        const bool previous = hotkeys::Matches(*a_event, "TentPrevious");
        const bool next = hotkeys::Matches(*a_event, "TentNext");
        if ((previous || next) && a_event->QJustPressed()) {
            Cycle(previous ? -1 : 1);
            const_cast<RE::ButtonEvent*>(a_event)->disabled = true;
            return;
        }
        const bool closer = hotkeys::Matches(*a_event, "TentCloser");
        if (closer || hotkeys::Matches(*a_event, "TentFarther")) {
            // A wheel step arrives as one press that is never "just pressed".
            if (a_event->device == RE::INPUT_DEVICE::kMouse ? a_event->QPressed() : a_event->QJustPressed()) {
                AdjustDistance(closer ? -kDistanceStep : kDistanceStep);
            }
            const_cast<RE::ButtonEvent*>(a_event)->disabled = true;
            return;
        }
        const bool lower = hotkeys::Matches(*a_event, "TentLower");
        const bool raise = hotkeys::Matches(*a_event, "TentRaise");
        if (lower || raise) {
            (lower ? g_lower : g_raise) = a_event->QAnalogValue();
            const_cast<RE::ButtonEvent*>(a_event)->disabled = true;
            return;
        }

        const auto& event = a_event->QRawUserEvent();
        if (event == "LTrigger" || event == "RTrigger") {
            (event == "LTrigger" ? g_rotateLeft : g_rotateRight) = a_event->QAnalogValue();
        } else if (event == "Accept" || event == "Activate") {
            if (a_event->QJustPressed()) {
                Confirm();
            }
        } else if (event == "Cancel" || event == "UIMenuCancel" || event == "CloseMenu") {
            if (a_event->QJustPressed()) {
                Close();
            }
        } else if (event == "ZoomIn" || event == "ZoomOut") {
            if (a_event->QPressed()) {
                AdjustDistance(event == "ZoomIn" ? -kDistanceStep : kDistanceStep);
            }
        } else {
            return;
        }
        const_cast<RE::ButtonEvent*>(a_event)->disabled = true;
    }
};

class LoadWatch : public RE::BSTEventSink<RE::TESLoadGameEvent>
{
public:
    static LoadWatch* GetSingleton()
    {
        static LoadWatch singleton;
        return std::addressof(singleton);
    }

    RE::BSEventNotifyControl ProcessEvent(
        const RE::TESLoadGameEvent&, RE::BSTEventSource<RE::TESLoadGameEvent>*) override
    {
        Close();
        return RE::BSEventNotifyControl::kContinue;
    }
};

class ActivePartLoadWatch : public RE::BSTEventSink<RE::TESObjectLoadedEvent>
{
public:
    static ActivePartLoadWatch* GetSingleton()
    {
        static ActivePartLoadWatch singleton;
        return std::addressof(singleton);
    }

    RE::BSEventNotifyControl ProcessEvent(
        const RE::TESObjectLoadedEvent& a_event,
        RE::BSTEventSource<RE::TESObjectLoadedEvent>*) override
    {
        if (!a_event.loaded ||
            std::ranges::find(g_activeFormIDs, a_event.formID) == g_activeFormIDs.end()) {
            return RE::BSEventNotifyControl::kContinue;
        }
        if (auto* tasks = F4SE::GetTaskInterface()) {
            const auto formID = a_event.formID;
            tasks->AddTask([formID] {
                if (std::ranges::find(g_activeFormIDs, formID) != g_activeFormIDs.end()) {
                    FreezeReference(RE::TESForm::GetFormByID<RE::TESObjectREFR>(formID));
                }
            });
        }
        return RE::BSEventNotifyControl::kContinue;
    }
};

bool ResolveVariant(std::size_t a_index, RE::TESDataHandler* a_dataHandler)
{
    const auto& entry = catalog::kVariants[a_index];
    auto& resolved = g_variants[a_index];
    resolved.parts.reserve(entry.parts.size());
    for (const auto& part : entry.parts) {
        const char* plugin = part.plugin == catalog::SourcePlugin::kFallout4 ?
            "Fallout4.esm" : kSourcePlugin;
        auto* form = b21tfa::forms::LookupForm(part.baseObjectID, plugin);
        auto* base = form ? form->As<RE::TESBoundObject>() : nullptr;
        if (!base) {
            spdlog::warn("survival tent: {} missing base {}:{:06X}; variant disabled",
                         entry.name, plugin, part.baseObjectID);
            return false;
        }
        RE::BGSMaterialSwap* materialSwap{};
        if (part.materialSwapObjectID != 0) {
            materialSwap = b21tfa::forms::LookupForm<RE::BGSMaterialSwap>(part.materialSwapObjectID, kSourcePlugin);
            if (!materialSwap) {
                spdlog::warn("survival tent: {} missing material swap {:06X}; variant disabled",
                             entry.name, part.materialSwapObjectID);
                return false;
            }
        }
        const RE::NiPoint3 offset{ part.offset.x, part.offset.y, part.offset.z };
        const RE::NiPoint3 direction{ part.direction.x, part.direction.y, part.direction.z };
        const auto placementBounds = TransformBounds(base, offset, direction, part.scale);
        if (placementBounds.footprint > resolved.primaryFootprint) {
            resolved.primaryFootprint = placementBounds.footprint;
            resolved.primaryBaseObjectID = part.baseObjectID;
            resolved.groundClearance = std::ceil(std::max(0.0F, -placementBounds.minZ));
        }
        resolved.parts.push_back({ base, offset, direction, part.scale, materialSwap });
    }
    spdlog::info("survival tent: {} ground clearance {:.0f} from {:06X}", entry.name,
                 resolved.groundClearance, resolved.primaryBaseObjectID);
    return !resolved.parts.empty();
}

} // namespace

bool Install()
{
    if (g_installed) {
        return g_available.load();
    }
    auto* dataHandler = RE::TESDataHandler::GetSingleton();
    auto* menuControls = RE::MenuControls::GetSingleton();
    auto* loadGameSource = RE::TESLoadGameEvent::GetEventSource();
    auto* objectLoadSource = RE::TESObjectLoadedEvent::GetEventSource();
    if (!dataHandler || !menuControls || !loadGameSource || !objectLoadSource) {
        spdlog::error("survival tent: data, input, or load-game services unavailable");
        return false;
    }

    std::size_t resolved{};
    for (std::size_t index = 0; index < catalog::kVariants.size(); ++index) {
        if (ResolveVariant(index, dataHandler)) {
            ++resolved;
        }
    }
    fusionframework::input::Register(SessionInput::GetSingleton());
    loadGameSource->RegisterSink(LoadWatch::GetSingleton());
    objectLoadSource->RegisterSink(ActivePartLoadWatch::GetSingleton());
    g_installed = true;
    g_available.store(resolved != 0);
    EnsureAvailableSelection();
    spdlog::info("survival tent: {}/{} code-only variants available", resolved,
                 catalog::kVariants.size());
    return g_available.load();
}

bool Available()
{
    return g_available.load();
}

void Open()
{
    if (!g_installed || !g_available.load() || g_open.load() || IsBlocked() || !gameplayinput::Available()) {
        return;
    }
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* tes = RE::TES::GetSingleton();
    auto* controls = RE::ControlMap::GetSingleton();
    if (!player || !player->parentCell || player->parentCell->IsInterior() || !tes ||
        !tes->worldSpace || !controls) {
        placementhud::Status(InvalidSiteMessage());
        return;
    }

    EnsureAvailableSelection();
    g_worldspaceAtOpen = tes->worldSpace->GetFormID();
    g_rotationDegrees = 0.0F;
    g_rotateLeft = 0.0F;
    g_rotateRight = 0.0F;
    g_lower = 0.0F;
    g_raise = 0.0F;
    g_heightOffset = 0.0F;
    g_holdDistance = kDefaultDistance;
    g_lastTick = std::chrono::steady_clock::now();
    g_lastValid = false;
    g_validityReported = false;
    g_lastHit = {};
    DestroyPreview();

    controls->PushInputContext(RE::UserEvents::INPUT_CONTEXT_ID::kWorkshop);
    SuppressFallthroughInput();
    g_open.store(true);
    ShowHint();
    StartTicker();
    spdlog::info("survival tent: placement opened with {}",
                 catalog::kVariants[g_selectedVariant].name);
}

void Close()
{
    if (!g_open.exchange(false)) {
        return;
    }
    DestroyPreview();
    g_inputLock.reset();
    if (auto* controls = RE::ControlMap::GetSingleton()) {
        controls->PopInputContext(RE::UserEvents::INPUT_CONTEXT_ID::kWorkshop);
    }
    placementhud::Hide();
    spdlog::info("survival tent: placement closed");
}

void BeforeLoad()
{
    Close();
}

void BeforeSave()
{
    Close();
}

void OnGameLoaded()
{
    std::erase_if(g_activeFormIDs, [](std::uint32_t a_formID) {
        auto* reference = RE::TESForm::GetFormByID<RE::TESObjectREFR>(a_formID);
        return !reference || reference->IsDeleted();
    });
    EnsureAvailableSelection();
    for (const auto formID : g_activeFormIDs) {
        auto* reference = RE::TESForm::GetFormByID<RE::TESObjectREFR>(formID);
        FreezeReference(reference);
        auto* cell = reference ? reference->GetParentCell() : nullptr;
        if (!reference || !reference->GetMapMarkerData() || !cell || !cell->worldSpace) {
            continue;
        }
        const auto position = reference->GetPosition();
        mapmarker::PushSurvivalTent(cell->worldSpace->GetFormID(), position.x, position.y,
                                    position.z);
        break;
    }
}

void Save(const F4SE::SerializationInterface* a_serial)
{
    if (!a_serial) {
        return;
    }
    std::vector<std::uint32_t> words;
    words.reserve(2 + g_activeFormIDs.size());
    words.push_back(g_selectedVariant);
    words.push_back(static_cast<std::uint32_t>(g_activeFormIDs.size()));
    words.insert(words.end(), g_activeFormIDs.begin(), g_activeFormIDs.end());
    if (!a_serial->OpenRecord(kSaveTag, kSaveVersion) ||
        !a_serial->WriteRecordData(words.data(),
                                   static_cast<std::uint32_t>(words.size() * sizeof(words[0])))) {
        spdlog::error("survival tent: failed to save placement state");
    }
}

bool LoadRecord(const F4SE::SerializationInterface* a_serial, std::uint32_t a_type,
                std::uint32_t a_version, std::uint32_t a_length)
{
    if (a_type != kSaveTag) {
        return false;
    }
    if (a_version != kSaveVersion || a_length < 2 * sizeof(std::uint32_t) ||
        a_length > 130 * sizeof(std::uint32_t) ||
        a_length % sizeof(std::uint32_t) != 0) {
        spdlog::error("survival tent: invalid placement save record");
        return true;
    }

    const std::size_t wordCount = a_length / sizeof(std::uint32_t);
    std::vector<std::uint32_t> words(wordCount);
    const auto read = a_serial ? a_serial->ReadRecordData(words.data(), a_length) : 0;
    if (read != a_length) {
        spdlog::error("survival tent: failed to read placement save record");
        return true;
    }

    const std::uint32_t referenceCount = words[1];
    if (referenceCount > 128 || wordCount != 2 + referenceCount) {
        spdlog::error("survival tent: invalid saved reference count {}", referenceCount);
        return true;
    }

    g_selectedVariant = words[0];
    g_activeFormIDs.clear();
    g_activeFormIDs.reserve(referenceCount);
    for (std::size_t index = 0; index < referenceCount; ++index) {
        if (const auto resolved = a_serial->ResolveFormID(words[index + 2]); resolved && *resolved) {
            g_activeFormIDs.push_back(*resolved);
        }
    }
    return true;
}

void Revert()
{
    Close();
    g_activeFormIDs.clear();
    g_selectedVariant = 0;
}

} // namespace b21tfa::survivaltent
