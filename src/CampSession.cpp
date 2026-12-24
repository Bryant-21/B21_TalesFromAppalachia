#include "pch.h"
#include "MenuRefs.h"
#include "FormLookup.h"
#include "CampSession.h"
#include "GameplayInput.h"
#include "CampPlacementHints.h"
#include "fusionframework/Task.h"
#include "fusionframework/InputHandlers.h"
#include "UiText.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <numbers>
#include <mutex>
#include <utility>

// In-world C.A.M.P. placement mode.
//
// Per-frame drive: a background thread that posts a task to F4SE's main-thread task queue on
// an interval. Everything below Tick() therefore runs on the game's main thread,
// as do the MenuControls input handler and the TESLoadGameEvent sink, so the session state is
// single-threaded apart from the open flag the ticker reads.
//
// A missing form is logged once and then degraded around - no preview, or no tint - rather
// than treated as an error, so the session still runs with an older plugin that lacks it.

namespace b21tfa::session {
namespace {

// Two preview STATs rather than one preview plus an effect shader. The mesh's material is a flat
// emissive green, and the invalid STAT bakes a material swap to red. The mesh's shader property
// carries Own_Emit with no Glow_Map on Shader Type Default, which FO4 renders full-bright at the
// material's EmittanceColor. A runtime ApplyMaterialSwap would mutate shared shader state. The mesh
// has no collision and no animation.
constexpr const char*   kModPlugin{ "B21_TalesFromAppalachia.esm" };
constexpr std::uint32_t kPreviewValidStatObjectID{ 0xFFF023 };
constexpr std::uint32_t kPreviewInvalidStatObjectID{ 0xFFF02B };

constexpr float kRotateDegreesPerSecond{ 90.0F };
constexpr auto kTickInterval{ std::chrono::milliseconds{ 16 } };

constexpr float kRadiansToDegrees{ 180.0F / std::numbers::pi_v<float> };
constexpr float kDegreesToRadians{ std::numbers::pi_v<float> / 180.0F };

std::function<void(Placement)> g_onConfirm;
std::atomic<bool>              g_open{ false };

RE::ObjectRefHandle g_preview;
bool                g_previewValid{ false };
bool                g_previewShown{ false };
RE::TESObjectCELL*   g_previewPlayerCell{ nullptr };

float         g_rotationDegrees{ 0.0F };
float         g_rotateLeft{ 0.0F };
float         g_rotateRight{ 0.0F };
float         g_holdDistance{ kPlaceDistance };
float         g_lastYawDegrees{ 0.0F };
auto          g_lastTick = std::chrono::steady_clock::now();
bool          g_lastValid{ false };
bool          g_validityReported{ false };
RE::NiPoint3  g_lastHit;
std::uint32_t g_worldspaceAtOpen{ 0 };

// The wheel falls through the workshop context to gameplay ZoomIn/ZoomOut, and disabling those
// events in SessionInput does not stop the camera zooming. With kWheelZoom off, the engine marks
// them disabled as it queues them; SessionInput reads the raw event, so distance still adjusts.
RE::BSTSmartPointer<RE::BSInputEnableLayer> g_wheelZoomLock;

void LogOnce(bool& a_flag, const char* a_message)
{
    if (!a_flag) {
        a_flag = true;
        spdlog::warn("{}", a_message);
    }
}

struct SessionForms
{
    RE::TESObjectSTAT* previewValid{ nullptr };
    RE::TESObjectSTAT* previewInvalid{ nullptr };
};

// Resolve preview forms by plugin-local ID, independently of load order.
const SessionForms& Forms()
{
    static const SessionForms forms = [] {
        SessionForms resolved{};

        auto* dataHandler = RE::TESDataHandler::GetSingleton();
        if (!dataHandler) {
            spdlog::error("camp session: no TESDataHandler; no forms resolved");
            return resolved;
        }

        resolved.previewValid =
            b21tfa::forms::LookupForm<RE::TESObjectSTAT>(kPreviewValidStatObjectID, kModPlugin);
        resolved.previewInvalid =
            b21tfa::forms::LookupForm<RE::TESObjectSTAT>(kPreviewInvalidStatObjectID, kModPlugin);

        if (!resolved.previewValid || !resolved.previewInvalid) {
            spdlog::warn("camp session: preview STAT {:06X}/{:06X} not found in {}; running "
                         "without a preview",
                         kPreviewValidStatObjectID, kPreviewInvalidStatObjectID, kModPlugin);
        }
        return resolved;
    }();
    return forms;
}

// True while a blocking menu is on the stack or the game is paused. Matches CampHotkey's
// suppression test: RE::UI has no GameIsPaused(), so menuMode/itemMenuMode are the counters
// for "a menu is up" and RE::Main::freezeTime is the engine's pause flag.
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

float CurrentYawDegrees()
{
    auto*       player = RE::PlayerCharacter::GetSingleton();
    const float facing = player ? player->data.angle.z * kRadiansToDegrees : 0.0F;
    return NormalizeDegrees(facing + g_rotationDegrees);
}

enum class Reject
{
    kNone,
    kNoPlayer,
    kInterior,
    kNoWorldspace,
    kNoGround
};

constexpr const char* RejectName(Reject a_reason)
{
    switch (a_reason) {
        case Reject::kNone: return "ok";
        case Reject::kNoPlayer: return "no player";
        case Reject::kInterior: return "interior cell";
        case Reject::kNoWorldspace: return "no exterior worldspace";
        case Reject::kNoGround: return "no loaded ground";
    }
    return "unknown";
}

struct SiteVerdict
{
    RE::NiPoint3 point{};
    bool         valid{ false };
    Reject       reason{ Reject::kNoPlayer };
};

SiteVerdict EvaluateSite()
{
    SiteVerdict verdict{};

    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player) {
        verdict.reason = Reject::kNoPlayer;
        return verdict;
    }

    const float        yaw = player->data.angle.z;
    const RE::NiPoint3 origin = player->data.location;
    verdict.point = RE::NiPoint3{ origin.x + std::sin(yaw) * g_holdDistance,
                                  origin.y + std::cos(yaw) * g_holdDistance, origin.z };

    auto* cell = player->parentCell;
    if (!cell || cell->IsInterior()) {
        verdict.reason = Reject::kInterior;
        return verdict;
    }

    auto* tes = RE::TES::GetSingleton();
    if (!tes || !tes->worldSpace) {
        verdict.reason = Reject::kNoWorldspace;
        return verdict;
    }

    if (!cell->IsAttached() || !cell->GetbhkWorld()) {
        verdict.reason = Reject::kNoGround;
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
    // Pick copies its closest hit into result. Normalize its Havok distance as GetHitFraction does,
    // since calling that overload crashes.
    const float rayLength = pick.castQuery.m_ray.m_direction.w;
    if (pick.pickFailed || !pick.result.hitResult.val() || !std::isfinite(rayLength) ||
        rayLength <= 0.0F) {
        verdict.reason = Reject::kNoGround;
        return verdict;
    }
    const float fraction = pick.result.fraction.val() / rayLength;
    if (!std::isfinite(fraction) || fraction < 0.0F || fraction > 1.0F) {
        verdict.reason = Reject::kNoGround;
        return verdict;
    }
    verdict.point.z = start.z + (end.z - start.z) * fraction;

    verdict.valid = true;
    verdict.reason = Reject::kNone;
    return verdict;
}

void SuppressWheelZoom()
{
    auto* manager = RE::BSInputEnableManager::GetSingleton();
    if (manager && !g_wheelZoomLock) {
        manager->AllocateNewLayer(g_wheelZoomLock, "B21_TFA_CampPlacement");
    }
    if (!g_wheelZoomLock) {
        static bool logged{ false };
        LogOnce(logged, "camp session: no input enable layer; the wheel also zooms the camera");
        return;
    }
    manager->EnableUserEvent(g_wheelZoomLock->layerID, RE::UserEvents::USER_EVENT_FLAG::kWheelZoom,
                             false, RE::UserEvents::SENDER_ID::kMenu);
}

void DestroyPreview()
{
    if (const auto preview = g_preview.get(); preview) {
        preview->Disable();
        preview->MarkAsDeleted();
    }
    g_preview.reset();
    g_previewShown = false;
    g_previewPlayerCell = nullptr;
}

// The green/red state is the base object, not an effect layered on top, so switching colour
// means rebuilding the reference on the other STAT. That only happens when validity actually
// flips, not per frame.
RE::TESObjectREFR* EnsurePreview(const RE::NiPoint3& a_location, bool a_valid)
{
    if (const auto existing = g_preview.get(); existing) {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (g_previewValid == a_valid && player && player->parentCell == g_previewPlayerCell) {
            return existing.get();
        }
        DestroyPreview();
    }

    auto* base = a_valid ? Forms().previewValid : Forms().previewInvalid;
    auto* dataHandler = RE::TESDataHandler::GetSingleton();
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!base || !dataHandler || !player) {
        return nullptr;
    }

    RE::NEW_REFR_DATA data;
    data.object = base;
    data.location = a_location;
    data.direction = RE::NiPoint3{ 0.0F, 0.0F, CurrentYawDegrees() * kDegreesToRadians };
    if (auto* cell = player->parentCell) {
        if (cell->IsInterior()) {
            data.interior = cell;
        } else {
            data.world = cell->worldSpace;
        }
    }

    g_preview = dataHandler->CreateReferenceAtLocation(data);

    const auto created = g_preview.get();
    if (!created) {
        static bool logged{ false };
        LogOnce(logged, "camp session: CreateReferenceAtLocation failed for the preview");
        g_preview.reset();
        return nullptr;
    }

    g_previewValid = a_valid;
    g_previewPlayerCell = player->parentCell;
    return created.get();
}

void Confirm()
{
    if (!g_lastValid || !g_previewShown) {
        placementhud::Status(i18n::Text("You cannot build your C.A.M.P. here."));
        return;
    }

    const Placement placement{ g_lastHit.x, g_lastHit.y, g_lastHit.z, g_lastYawDegrees, g_worldspaceAtOpen };
    Close();
    if (g_onConfirm) {
        g_onConfirm(placement);
    }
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

    auto*               tes = RE::TES::GetSingleton();
    const std::uint32_t worldspace =
        (tes && tes->worldSpace) ? tes->worldSpace->GetFormID() : std::uint32_t{ 0 };
    if (worldspace != g_worldspaceAtOpen) {
        Close();
        return;
    }

    const auto  now = std::chrono::steady_clock::now();
    const float elapsed = std::min(std::chrono::duration<float>(now - g_lastTick).count(), 0.1F);
    g_lastTick = now;
    g_rotationDegrees = NormalizeDegrees(
        g_rotationDegrees + (g_rotateRight - g_rotateLeft) * kRotateDegreesPerSecond * elapsed);

    const auto verdict = EvaluateSite();
    if (!g_validityReported || verdict.valid != g_lastValid) {
        g_validityReported = true;
        // Logged on the edge rather than every tick: enough to name the failing rule without
        // writing 60 lines a second.
        spdlog::info("camp session: site {} ({}) at ({:.0f}, {:.0f}, {:.0f})",
                     verdict.valid ? "valid" : "invalid", RejectName(verdict.reason),
                     verdict.point.x, verdict.point.y, verdict.point.z);
    }
    g_lastValid = verdict.valid;
    g_lastHit = verdict.point;
    g_lastYawDegrees = CurrentYawDegrees();

    auto* preview = EnsurePreview(g_lastHit, g_lastValid);
    if (!preview) {
        return;
    }

    preview->SetLocationOnReference(g_lastHit);
    const RE::NiPoint3 angles{ 0.0F, 0.0F, g_lastYawDegrees * kDegreesToRadians };
    preview->SetAngleOnReference(angles);
    if (auto* root = preview->Get3D()) {
        g_previewShown = true;
        // The reference setters record save-state changes; they do not move the loaded 3D.
        root->local.translate = g_lastHit;
        root->local.rotate.FromEulerAnglesXYZ(angles);
        RE::NiUpdateData update;
        root->Update(update);
    } else {
        g_previewShown = false;
    }
}

// Started on the first Open and left running: the tick is one atomic load while the session is
// closed, and stopping the thread from inside a task it posted would deadlock on the join.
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
                g_holdDistance = std::clamp(
                    g_holdDistance + (event == "ZoomIn" ? -20.0F : 20.0F), 100.0F, 600.0F);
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
        const RE::TESLoadGameEvent&,
        RE::BSTEventSource<RE::TESLoadGameEvent>*) override
    {
        Close();
        return RE::BSEventNotifyControl::kContinue;
    }
};

} // namespace

bool Install(std::function<void(Placement)> a_onConfirm)
{
    static bool installed{ false };

    g_onConfirm = std::move(a_onConfirm);
    if (installed) {
        return true;
    }

    auto* menuControls = RE::MenuControls::GetSingleton();
    auto* loadGameSource = RE::TESLoadGameEvent::GetEventSource();
    if (!menuControls || !loadGameSource) {
        spdlog::error("camp session: MenuControls or load-game events unavailable; NOT installed");
        return false;
    }

    fusionframework::input::Register(SessionInput::GetSingleton());
    loadGameSource->RegisterSink(LoadWatch::GetSingleton());

    installed = true;
    spdlog::info("camp session: installed");
    return true;
}

void Open()
{
    if (g_open.load()) {
        return;
    }

    auto* tes = RE::TES::GetSingleton();
    g_worldspaceAtOpen =
        (tes && tes->worldSpace) ? tes->worldSpace->GetFormID() : std::uint32_t{ 0 };
    g_rotationDegrees = 0.0F;
    g_rotateLeft = 0.0F;
    g_rotateRight = 0.0F;
    g_holdDistance = kPlaceDistance;
    g_lastTick = std::chrono::steady_clock::now();
    g_lastValid = false;
    g_validityReported = false;
    g_lastHit = RE::NiPoint3{};

    auto* controls = RE::ControlMap::GetSingleton();
    if (!controls || IsBlocked() || !gameplayinput::Available()) {
        return;
    }
    controls->PushInputContext(RE::UserEvents::INPUT_CONTEXT_ID::kWorkshop);
    SuppressWheelZoom();
    g_open.store(true);
    placementhints::Show();
    StartTicker();
    spdlog::info("camp session: opened in worldspace {:08X}", g_worldspaceAtOpen);
}

void Close()
{
    if (!g_open.exchange(false)) {
        return;
    }

    DestroyPreview();
    g_wheelZoomLock.reset();
    if (auto* controls = RE::ControlMap::GetSingleton()) {
        controls->PopInputContext(RE::UserEvents::INPUT_CONTEXT_ID::kWorkshop);
    }
    placementhud::Hide();
    spdlog::info("camp session: closed");
}

bool IsOpen()
{
    return g_open.load();
}

} // namespace b21tfa::session
