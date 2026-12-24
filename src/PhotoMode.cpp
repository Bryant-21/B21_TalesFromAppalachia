#include "pch.h"
#include "MenuRefs.h"
#include "TalesUiClient.h"
#include "fusionui/fo4/Style.h"
#include "FormLookup.h"
#include "PhotoMode.h"
#include "GameplayInput.h"
#include "HudProvider/Provider.h"
#include "PhotoModeState.h"
#include "PhotoModeFeatures.h"
#include "PhotoModeSky.h"
#include "PhotoGallery.h"
#include "TalesSettings.h"
#include "HotkeyCatalog.h"
#include "HotkeyRules.h"
#include "ScaleformTranslations.h"
#include "GameIDs.h"
#include "MenuPresentation.h"
#include "fusionui/FusionUI.h"
#include "fusionui/Icons.h"
#include "fusionui/Keybindings.h"
#include "fusionui/Texture.h"
#include "fusionui/screens/PhotoMode.h"
#include "client/ClientRuntime.h"
#include "client/D3D11State.h"
#include "fusionframework/InputHandlers.h"

#include <RE/A/AttackBlockHandler.h>
#include <RE/B/BSTimer.h>
#include <RE/B/BSResourceNiBinaryStream.h>
#include <RE/F/FreeCameraState.h>
#include <RE/H/HUDMenuUtils.h>
#include <RE/H/HUDModeType.h>
#include <RE/I/ImageSpaceManager.h>
#include <RE/I/ImageSpaceModifierInstanceDOF.h>
#include <RE/I/ImageSpaceModifierInstanceForm.h>
#include <RE/J/JumpHandler.h>
#include <RE/M/MeleeThrowHandler.h>
#include <RE/M/MiddleHighProcessData.h>
#include <RE/R/ReadyWeaponHandler.h>
#include <RE/S/SendHUDMessage.h>
#include <RE/S/SneakHandler.h>
#include <RE/T/TaskQueueInterface.h>
#include <d3d11.h>
#include <atomic>
#include <chrono>
#include <map>
#include <memory>
#include <mutex>

namespace b21tfa::photomode {
namespace {
using fusionui::core::photo::Change;
using fusionui::core::photo::Changes;
using Clock = std::chrono::steady_clock;
constexpr auto kMenu = "B21_TFAPhotoMode";
constexpr std::pair<std::uint32_t, const char*> kFilters[]{
    {0x3B73F0, "$B21_PM_Saturated"}, {0x3B73F1, "$B21_PM_BlackAndWhite"},
    {0x3B73F2, "$B21_PM_Sepia"}, {0x3B73F3, "$B21_PM_PhotoFlash"},
    {0x3C4389, "$B21_PM_Cool"}, {0x3C438A, "$B21_PM_Dandy"},
    {0x3C438B, "$B21_PM_Daytripper"}, {0x3C438C, "$B21_PM_Enhance"},
    {0x3C4396, "$B21_PM_Gamma"}, {0x3C4397, "$B21_PM_Nuke"},
    {0x3C4398, "$B21_PM_Tintype"}, {0x3C4399, "$B21_PM_Vintage"},
    {0x3C439A, "$B21_PM_Warm"}, {0x4F567B, "$B21_PM_Acid"},
    {0x4F567C, "$B21_PM_Electric"}, {0x4F567E, "$B21_PM_Jet"},
    {0x4F568F, "$B21_PM_3dViz"}, {0x4F5694, "$B21_PM_OnlyRed"},
    {0x4F5695, "$B21_PM_Feral"}, {0x4F5D18, "$B21_PM_SugarBomb"},
    {0x4F5D19, "$B21_PM_VaultBlue"}
};
Restoration restoration;
std::atomic_bool active{};
bool exitAfterCapture{};
std::atomic_uint64_t generation{};
std::atomic<float> roll{};
bool freezeRequested{};
RE::TESObjectCELL* cell{};
RE::NiPointer<RE::NiAVObject> playerRoot;
RE::ImageSpaceBaseData imageData;
RE::NiPointer<RE::ImageSpaceModifierInstanceDOF> dof;
RE::NiPointer<RE::ImageSpaceModifierInstanceForm> filter;
photo_gallery::CaptureId captureId{};
enum class Capture { Idle, Hide, Queued };
Capture capture{};
Clock::time_point captureStarted{}, opened{};
bool uiWasVisible{}, panelVisible{true}, ready{};
std::map<std::string, float> values;
std::string pendingLauncher;
struct Binding {
    const char* action;
    std::uint32_t keyboard;  // virtual-key code
    std::uint32_t gamepad;   // BS_BUTTON_CODE
};
// The photo mode keys. FO4's free camera owns WASD, the mouse, the wheel and both sticks, so none
// of these keys moves it; LB/RB (the tab keys) also raise and lower the free camera on a gamepad.
constexpr Binding kBindings[]{{"exit", 0x09, 0x12000}, {"exit", 0x1B, 0}, {"previous", 0x5A, 0x10100}, {"next", 0x43, 0x10200},
    {"up", 0x26, 0x10001}, {"down", 0x28, 0x10002}, {"left", 0x25, 0x10004}, {"right", 0x27, 0x10008}};
// The action keys are Tales hotkeys (Space / A, T / X, R / Y by default); kBindings is navigation, which stays fixed.
constexpr std::pair<const char*, const char*> kHotkeys[]{{"capture", "PhotoCapture"}, {"toggle", "PhotoToggle"}, {"reset", "PhotoReset"}};
std::mutex actionsMutex;
std::vector<std::string> pendingActions;  // input thread -> menu update
MenuRepeat navigation;
RE::BSTSmartPointer<RE::BSInputEnableLayer> inputLayer;
RE::Setting* cameraSpeed{};
RE::Setting* cameraRotationSpeed{};
std::atomic<float> cameraMultiplier{1.0F};
Clock::time_point lastCameraUpdate{};

using Rotation = void (*)(const RE::FreeCameraState*, RE::NiQuaternion&);
Rotation originalRotation{};
using CameraUpdate = void (*)(RE::FreeCameraState*, RE::BSTSmartPointer<RE::TESCameraState>&);
CameraUpdate originalCameraUpdate{};
using MenuInput = void (*)(RE::MenuControls*, const RE::InputEvent*);
MenuInput originalMenuInput{};

void GetRotation(const RE::FreeCameraState* state, RE::NiQuaternion& result)
{
    originalRotation(state, result);
    if (active) ApplyRoll(result, roll.load());
}

void UpdateCamera(RE::FreeCameraState* state, RE::BSTSmartPointer<RE::TESCameraState>& next)
{
    if (active) {
        const auto now = Clock::now();
        const auto seconds = std::chrono::duration<float>(now - lastCameraUpdate).count();
        lastCameraUpdate = now;
        const auto speed = cameraMultiplier.load();
        // Native translation is per update; rotation already includes the engine's elapsed time.
        if (cameraSpeed) cameraSpeed->SetFloat(CameraTranslationStep(seconds, speed));
        if (cameraRotationSpeed) cameraRotationSpeed->SetFloat(CameraRotationSpeed(speed));
    }
    originalCameraUpdate(state, next);
}

void BeginCameraControls()
{
    cameraSpeed = RE::GetINISetting("fFreeCameraTranslationSpeed:Camera");
    cameraRotationSpeed = RE::GetINISetting("fFreeCameraRotationSpeed:Camera");
    for (auto* setting : {cameraSpeed, cameraRotationSpeed})
        if (setting) restoration.Add([setting, was = setting->GetFloat()] { setting->SetFloat(was); });
    cameraMultiplier = 1.0F;
    lastCameraUpdate = Clock::now();
    if (cameraSpeed) cameraSpeed->SetFloat(0);
    if (cameraRotationSpeed) cameraRotationSpeed->SetFloat(CameraRotationSpeed(1.0F));
}

void Hide()
{
    if (auto* queue = RE::UIMessageQueue::GetSingleton()) queue->AddMessage(kMenu, RE::UI_MESSAGE_TYPE::kHide);
}

void RequestReset()
{
    F4SE::GetTaskInterface()->AddTask([epoch = generation.load()] { if (epoch == generation) Reset(); });
}

void ApplyFreeze()
{
    // Frozen, the game skips the player's update; Freeze Time waits until the body and pose have settled.
    RE::Main::GetSingleton()->freezeTime = freezeRequested && !features::WorldMustRun();
}

// Main::OnIdle updates appTimer only in menu mode or while time runs. Frozen outside menu mode, its deltas keep the
// last running frame's value (often a pose-load hitch), and input hold times, menus and shader timers advance by it
// every frame. Call once per frame: BSTimer::Update clamps a second call to an 8 ms delta.
void TickFrozenTimer()
{
    auto* ui = RE::UI::GetSingleton();
    if (!RE::Main::GetSingleton()->freezeTime || !ui || ui->menuMode) return;
    using Update = void (*)(RE::BSTimer*, std::uint32_t);
    static REL::Relocation<Update> update{ids::PhotoMode::TimerUpdate};
    auto* timer = RE::BSTimer::GetSingleton();
    LARGE_INTEGER now, frequency;
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&frequency);
    // The clock BSTimer::Update() reads: milliseconds since highPrecisionInitTime.
    update(timer, static_cast<std::uint32_t>(1000 * (now.QuadPart - timer->highPrecisionInitTime) / frequency.QuadPart));
}

void StopEffect(RE::ImageSpaceModifierInstance* effect)
{
    using Stop = void (*)(RE::ImageSpaceModifierInstance*);
    static REL::Relocation<Stop> stop{ids::PhotoMode::StopEffect};
    stop(effect);
}

bool ValidPlayer()
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* main = RE::Main::GetSingleton();
    return player && main && main->gameActive && player->lifeState == 0 && player->parentCell &&
        player->Get3D() && player->DoGetSitSleepState() == RE::SIT_SLEEP_STATE::kNormal && !player->IsSwimming();
}

bool Enter()
{
    auto* camera = RE::PlayerCamera::GetSingleton();
    auto* ui = RE::UI::GetSingleton();
    auto* controls = RE::PlayerControls::GetSingleton();
    auto* images = RE::ImageSpaceManager::GetSingleton();
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!gameplayinput::Available() || active || fusionhudprovider::WorkshopCamera() || !ValidPlayer() || !ui || ui->menuMode || ui->itemMenuMode.load_unchecked() ||
        menurefs::IsOpen("WorkshopMenu") || !camera || !camera->currentState || !controls || controls->blockPlayerInput || !images ||
        (!images->baseData && !images->overRideBaseData) || photo_gallery::CapturePending()) return false;
    const auto stateId = camera->currentState->id.get();
    if (stateId != RE::CameraStates::kFirstPerson && stateId != RE::CameraStates::k3rdPerson &&
        stateId != RE::CameraStates::kFree) return false;
    auto free = camera->GetState<RE::FreeCameraState>();
    if (!free || !player->Get3D(false)) return false;
    const auto oldState = camera->currentState;
    const auto oldPosition = free->translation;
    const auto oldRotation = free->rotation;
    const auto oldInput = free->inputEventHandlingEnabled;
    const auto oldFOV = camera->worldFOV;
    auto* main = RE::Main::GetSingleton();
    const bool frozen = main->freezeTime;
    const auto* oldImages = images->overRideBaseData;
    imageData = *(oldImages ? oldImages : images->baseData);
    playerRoot = player->Get3D(false);
    const bool culled = playerRoot->GetAppCulled();
    cell = player->parentCell;
    uiWasVisible = ui->GetRuntimeData().menuSystemVisible;
    restoration.Add([ui, visible = uiWasVisible] {
        if (RE::UI::GetSingleton() == ui) ui->GetRuntimeData().menuSystemVisible = visible;
    });
    restoration.Add([main, frozen] { if (RE::Main::GetSingleton() == main) main->freezeTime = frozen; });
    restoration.Add([images, oldImages] {
        if (RE::ImageSpaceManager::GetSingleton() == images && images->overRideBaseData == &imageData)
            images->overRideBaseData = oldImages;
    });
    restoration.Add([root = playerRoot, culled] { root->SetAppCulled(culled); });
    restoration.Add([camera, free, oldState, oldPosition, oldRotation, oldInput, oldFOV, stateId] {
        if (RE::PlayerCamera::GetSingleton() != camera) return;
        free->inputEventHandlingEnabled = oldInput;
        if (camera->currentState.get() == free.get() && stateId != RE::CameraStates::kFree) {
            camera->ToggleFreeCameraMode(false);
            camera->SetState(oldState.get());
        }
        free->translation = oldPosition;
        free->rotation = oldRotation;
        camera->worldFOV = oldFOV;
        if (auto* currentMain = RE::Main::GetSingleton()) currentMain->SetCameraFOV(oldFOV);
    });
    restoration.Add([] { if (dof) { StopEffect(dof.get()); dof.reset(); }
        if (filter) { StopEffect(filter.get()); filter.reset(); } });
    try {
        const auto config = settings::Load();
        // FO76 Photo Mode always shows the character; the camera restoration returns to first person.
        if (stateId == RE::CameraStates::kFirstPerson) {
            using Force = void (*)(RE::PlayerCamera*);
            static REL::Relocation<Force> forceThirdPerson{ids::PlayerCamera::ForceThirdPerson};
            forceThirdPerson(camera);
            // ThirdPersonState::Update queues the third-person model and graph swap on its first frame. The
            // free camera replaces that state before it updates, so queue the same switch here.
            if (auto* tasks = RE::TaskQueueInterface::GetSingleton()) tasks->QueueShow1stPerson(false);
        }
        if (stateId != RE::CameraStates::kFree) camera->ToggleFreeCameraMode(false);
        if (camera->currentState.get() != free.get()) { restoration.Restore(); return false; }
        // As PhotoModeF4: the game's free camera keeps its own mouse, WASD and stick input; only actions that
        // would act on the world or open menus are switched off. Photo Mode observes the input queue separately.
        free->inputEventHandlingEnabled = true;
        for (RE::BSInputEventUser* handler : {static_cast<RE::BSInputEventUser*>(controls->jumpHandler),
                 static_cast<RE::BSInputEventUser*>(controls->sneakHandler),
                 static_cast<RE::BSInputEventUser*>(controls->attackHandler),
                 static_cast<RE::BSInputEventUser*>(controls->readyWeaponHandler),
                 static_cast<RE::BSInputEventUser*>(controls->meleeThrowHandler)}) {
            if (!handler) continue;
            restoration.Add([handler, was = handler->inputEventHandlingEnabled] { handler->inputEventHandlingEnabled = was; });
            handler->inputEventHandlingEnabled = false;
        }
        if (auto* manager = RE::BSInputEnableManager::GetSingleton();
            manager && manager->AllocateNewLayer(inputLayer, "B21_TFAPhotoMode") && inputLayer) {
            for (const auto flag : {RE::UserEvents::USER_EVENT_FLAG::kActivate, RE::UserEvents::USER_EVENT_FLAG::kMenu,
                     RE::UserEvents::USER_EVENT_FLAG::kVATS})
                manager->EnableUserEvent(inputLayer->layerID, flag, false, RE::UserEvents::SENDER_ID::kScript);
            restoration.Add([] { inputLayer.reset(); });
        }
        BeginCameraControls();
        freezeRequested = config.GetBool("PhotoMode", "bFreezeTime", true);
        restoration.Add([] { RE::SendHUDMessage::PopHUDMode(RE::HUDModeType("DialogueCameraMode")); });
        RE::SendHUDMessage::PushHUDMode(RE::HUDModeType("DialogueCameraMode"));
        images->overRideBaseData = &imageData;
        ui->GetRuntimeData().menuSystemVisible = true;
        values = {{"Field of View", oldFOV}, {"View Roll", 0.0F}, {"Camera Speed", 1.0F},
            {"Strength", 0.5F}, {"Distance", 500.0F}, {"Range", 500.0F}, {"Depth of Field", 0.0F},
            {"Brightness", imageData.cinematicData.brightness}, {"Saturation", imageData.cinematicData.saturation},
            {"Contrast", imageData.cinematicData.contrast},
            {"Show Player", culled && stateId != RE::CameraStates::kFirstPerson ? 0.0F : 1.0F},
            {"Vanity Light Strength", 1.0F}};
        restoration.Add([] { features::End(); });
        restoration.Add([] { sky::End(); });
        features::Begin(stateId == RE::CameraStates::kFirstPerson);
        ApplyFreeze();
        {
            std::lock_guard lock(actionsMutex);
            pendingActions.clear();
        }
        navigation = {};
        opened = Clock::now();
        capture = Capture::Idle;
        ready = false;
        panelVisible = true;
        active = true;
        ++generation;
        return true;
    } catch (...) {
        restoration.Restore();
        throw;
    }
}

float Minimum(std::string_view name)
{
    if (name == "Field of View") return 5;
    if (name == "View Roll") return -180;
    if (name == "Camera Speed") return kCameraSpeedMin;
    return 0;
}
float Maximum(std::string_view name)
{
    if (name == "Field of View") return 150;
    if (name == "View Roll") return 180;
    if (name == "Camera Speed") return kCameraSpeedMax;
    if (name == "Distance" || name == "Range") return 5000;
    if (name == "Strength") return 1;
    return 3;
}

void UpdateDOF()
{
    if (dof) { StopEffect(dof.get()); dof.reset(); }
    if (values["Depth of Field"] == 0) return;
    dof.reset(RE::ImageSpaceModifierInstanceDOF::Trigger(values["Distance"], values["Range"], 0, 0,
        RE::ImageSpaceModifierInstanceDOF::DepthOfFieldMode::kFrontBack, values["Strength"], 0));
    if (dof) dof->flags.set(RE::ImageSpaceModifierInstance::FLAGS::kPermanent);
}

void Slider(const std::string& name, float value)
{
    if (!active || !std::isfinite(value) || !values.contains(name)) return;
    value = std::clamp(value, Minimum(name), Maximum(name));
    values[name] = value;
    if (name == "Field of View") {
        RE::PlayerCamera::GetSingleton()->worldFOV = value;
        RE::Main::GetSingleton()->SetCameraFOV(value);
    } else if (name == "View Roll") roll = value * 0.01745329252F;
    else if (name == "Camera Speed") cameraMultiplier = value;
    else if (name == "Brightness") imageData.cinematicData.brightness = value;
    else if (name == "Saturation") imageData.cinematicData.saturation = value;
    else if (name == "Contrast") imageData.cinematicData.contrast = value;
    else if (name == "Vanity Light Strength") features::Strength(value);
    else if (name == "Strength" || name == "Distance" || name == "Range") UpdateDOF();
}

bool Mapped(const RE::ButtonEvent& event, std::string_view name)
{
    if (name.empty()) return false;
    auto* map = RE::ControlMap::GetSingleton();
    return map && event.device < RE::INPUT_DEVICE::kSupported &&
        map->GetMappedKey(name, event.device.get()) != RE::ControlMap::kInvalid &&
        event.QIDCode() == map->GetMappedKey(name, event.device.get());
}

// A frame or texture file, read on the main thread for the renderer to decode.
struct Picture {
    std::string path;
    std::shared_ptr<const std::vector<std::byte>> bytes;
    bool topmost{};
};
// What the overlay draws, published by the menu every frame.
struct Snapshot {
    fusionui::screens::PhotoModeView view;
    Picture frame, texture;
    std::uint32_t hudColor{};  // 0xAARRGGBB
};
std::mutex snapshotMutex;
std::shared_ptr<const Snapshot> snapshot;
std::mutex drawnMutex;
std::string drawnFrame, drawnTexture;  // overlays the renderer has taken up; a capture waits for them

void Publish(std::shared_ptr<const Snapshot> next)
{
    std::scoped_lock lock(snapshotMutex);
    snapshot = std::move(next);
}

std::shared_ptr<const Snapshot> Current()
{
    std::scoped_lock lock(snapshotMutex);
    return snapshot;
}

bool Drawn(const Picture& frame, const Picture& texture)
{
    std::scoped_lock lock(drawnMutex);
    return drawnFrame == frame.path && drawnTexture == texture.path;
}

std::shared_ptr<const std::vector<std::byte>> ReadFile(const std::string& path)
{
    RE::BSResourceNiBinaryStream stream(path.c_str());
    if (!stream) {
        auto dds = menupresentation::SeventySixTextures().ReadDds(path);
        return dds ? std::make_shared<const std::vector<std::byte>>(std::move(*dds)) : nullptr;
    }
    auto bytes = std::make_shared<std::vector<std::byte>>();
    std::array<std::byte, 64 * 1024> chunk;
    for (std::size_t read; (read = stream.DoRead(chunk.data(), chunk.size())) > 0;)
        bytes->insert(bytes->end(), chunk.begin(), chunk.begin() + static_cast<std::ptrdiff_t>(read));
    return bytes->empty() ? nullptr : bytes;
}

// The FO76 photo mode UI (fusionui::screens::PhotoMode). It renders inside the game's UI pass, from
// Menu::PassesRenderConditionText, rather than at Present like other FusionUI views: the engine takes its
// screenshot between the UI pass and Present (Main::Swap), and frames and textures belong in the photo.
fusionui::screens::PhotoModeKeys HintKeys()
{
    const auto key = [](const char* id) {
        const auto [code, mods] = fusionui::keys::CurrentHotkey(hotkeys::kProvider, id);
        fusionui::keys::Binding binding;
        binding.key = code ? fusionui::keys::FromKeyCode(code) : 0;
        binding.modifiers = mods;
        const auto pad = hotkeys::FusionPad(hotkeys::Key(std::string(id) + "Pad"));
        return fusionui::screens::PhotoModeKeys::Key{code ? fusionui::keys::ChordName(binding) : std::string{},
            pad < 0 ? fusionui::common::kNoPad : static_cast<std::uint32_t>(pad)};
    };
    return {key("PhotoCapture"), key("PhotoToggle"), key("PhotoReset")};
}

class Overlay final : public b21tfa::talesui::Client {
    struct Cached {
        std::string path;
        fusionui::Texture texture;
    };
    Cached frame_, texture_;

    static fusionui::screens::PhotoOverlay Take(Cached& cached, const Picture& picture, ID3D11Device* device, std::string& drawn)
    {
        if (cached.path != picture.path) {
            cached.texture.Release();
            cached.path = picture.path;
            if (picture.bytes && device)
                if (auto texture = fusionui::LoadDds(device, *picture.bytes)) cached.texture = *texture;
            if (!picture.path.empty() && !cached.texture) spdlog::warn("PhotoMode: could not decode overlay {}", picture.path);
            std::scoped_lock lock(drawnMutex);
            drawn = picture.path;
        }
        if (!cached.texture) return {};
        return {cached.texture.Id(), float(cached.texture.width), float(cached.texture.height), picture.topmost};
    }

public:
    void OnContextCreated(const fusionui::FrameContext& context) override
    {
        fusionui::fo4::InitContext();
        fusionui::icons::Load(context.d3d);
    }
    void OnDeviceLost() override
    {
        for (auto* cached : {&frame_, &texture_}) {
            cached->texture.Release();
            cached->path.clear();
        }
    }
    void Draw(const fusionui::FrameContext& context) override
    {
        const auto current = Current();
        if (!current) return;
        fusionui::icons::Load(context.d3d);
        auto view = current->view;
        view.frame = Take(frame_, current->frame, context.d3d, drawnFrame);
        view.texture = Take(texture_, current->texture, context.d3d, drawnTexture);
        fusionui::fo4::BeginMenu("##tales-photomode", 0.0F, fusionui::fo4::kFo76Stage);
        fusionui::screens::PhotoMode(view, HintKeys());
        fusionui::fo4::EndMenu();
    }
};
Overlay photoOverlay;
std::unique_ptr<fusionui::client::ClientRuntime> runtime;
Clock::time_point lastRender{};

// The UI pass has the screen-space target bound; draw over it at its size.
void RenderOverlay()
{
    const auto current = Current();
    auto* graphics = RE::BSGraphics::GetRendererData();
    if (!current || !graphics || !graphics->device || !graphics->context) return;
    auto* context = reinterpret_cast<ID3D11DeviceContext*>(graphics->context);
    ID3D11RenderTargetView* target{};
    context->OMGetRenderTargets(1, &target, nullptr);
    if (!target) return;
    ID3D11Resource* resource{};
    target->GetResource(&resource);
    target->Release();
    ID3D11Texture2D* texture{};
    if (resource) {
        resource->QueryInterface(__uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&texture));
        resource->Release();
    }
    if (!texture) return;
    D3D11_TEXTURE2D_DESC description{};
    texture->GetDesc(&description);
    texture->Release();
    if (!runtime) runtime = std::make_unique<fusionui::client::ClientRuntime>(photoOverlay, kMenu, false);
    const auto now = Clock::now();
    const float delta = lastRender == Clock::time_point{} ? 0.0F : std::chrono::duration<float>(now - lastRender).count();
    lastRender = now;
    FUSIONUI_Frame frame{};
    frame.size = sizeof(frame);
    frame.displayWidth = float(description.Width);
    frame.displayHeight = float(description.Height);
    frame.deltaSeconds = std::min(delta, 0.1F);
    frame.activeDevice = fusionui::ActiveDevice() == fusionui::Device::Gamepad ? FUSIONUI_DEVICE_GAMEPAD : FUSIONUI_DEVICE_KEYBOARD_MOUSE;
    frame.device = reinterpret_cast<ID3D11Device*>(graphics->device);
    frame.context = context;
    frame.hudColor = current->hudColor;
    fusionui::client::D3D11State saved(context);
    runtime->Render(frame);
}

// "$Field of View" through the game's translations; a key no table has shows without its "$".
std::string Label(std::string_view key)
{
    auto text = translations::Translate(key);
    if (text == key && text.starts_with('$')) text.erase(0, 1);
    return text;
}

std::uint32_t HudColor()
{
    const auto color = RE::HUDMenuUtils::GetGameplayHUDColor();
    const auto channel = [](float value) { return std::uint32_t(std::clamp(value, 0.0F, 1.0F) * 255.0F + 0.5F); };
    return 0xFF000000U | channel(color.r) << 16 | channel(color.g) << 8 | channel(color.b);
}

class Menu final : public RE::IMenu {
    Clock::time_point previousUpdate{Clock::now()};
    std::uint64_t epoch{generation.load()};
    bool initialized{};
    std::map<std::string, float> defaults{values};
    std::vector<std::pair<menurefs::Ref<RE::IMenu>, bool>> visibility;
    fusionui::screens::PhotoModeView view;
    Picture frame, texture;

    void Apply(const Change& change)
    {
        if (change.slider) Slider(change.name, change.value);
        else Stepper(change.name, static_cast<unsigned>(change.value));
    }
    void Apply(const Changes& changes) { for (const auto& change : changes) Apply(change); }
    void Apply(const std::optional<Change>& change) { if (change) Apply(*change); }
    // FillStepper: a stepper's options and its starting option.
    void Fill(const std::string& name)
    {
        std::vector<std::string> options{"$NONE"};
        if (name == "Show Player" || name == "Depth of Field" || name == "Freeze Time") options = {"$OFF", "$ON"};
        else if (name == "Filter") for (const auto& [id, label] : kFilters) options.push_back(label);
        else if (name == sky::kTimeOfDay || name == sky::kWeather) options = sky::Options(name);
        else options = features::Options(name);
        for (auto& option : options) option = translations::Translate(option);
        const int index = name == "Show Player" ? int(values[name]) : name == "Freeze Time" ? int(freezeRequested) : 0;
        Apply(view.model.Fill(name, options, index, translations::Translate("$NONE")));
    }
    // SelfieMenu.Initialize, with Tales' Freeze Time, Time of Day and Weather rows on the Cinematic panel.
    void Build()
    {
        auto& m = view.model;
        const auto slider = [&](int panel, const char* name, bool sub = false) {
            Apply(m.AddSlider(panel, name, Label(std::string("$") + name), Minimum(name), Maximum(name),
                defaults.contains(name) ? defaults.at(name) : 0.0F, sub));
        };
        const auto stepper = [&](int panel, const char* name, std::string_view key, bool sub = false) {
            m.AddStepper(panel, name, Label(key), sub);
            Fill(name);
        };
        slider(0, "Field of View");
        slider(0, "View Roll");
        slider(0, "Camera Speed");
        stepper(0, "Depth of Field", "$Depth of Field");
        slider(0, "Strength", true);
        slider(0, "Distance", true);
        slider(0, "Range", true);
        stepper(1, "Show Player", "$Show Player");
        stepper(1, "Expression", "$Expression");
        stepper(1, "Pose Category", "$Pose Category");
        stepper(1, "Pose", "$Pose", true);
        stepper(1, "Vanity Light Style", "$Vanity Light Style");
        slider(1, "Vanity Light Strength");
        slider(2, "Brightness");
        slider(2, "Saturation");
        slider(2, "Contrast");
        stepper(2, "Freeze Time", "$B21_PM_FreezeTime");
        stepper(2, std::string(sky::kTimeOfDay).c_str(), "$B21_PM_TimeOfDay");
        stepper(2, std::string(sky::kWeather).c_str(), "$B21_PM_Weather");
        stepper(3, "Filter", "$Filter");
        stepper(3, "Texture Category", "$Texture Category");
        stepper(3, "Texture", "$Texture", true);
        stepper(4, "Frame Category", "$Frame Category");
        stepper(4, "Frame", "$Frame", true);
        m.SetPanel(0);
        view.hints = {Label("$TAKE SNAPSHOT"), Label("$TOGGLE MENU"), Label("$RESET"), Label("$EXIT")};
    }
    void PublishView()
    {
        auto next = std::make_shared<Snapshot>();
        next->view = view;
        next->frame = frame;
        next->texture = texture;
        next->hudColor = HudColor();
        Publish(std::move(next));
    }
    void RestoreMenus()
    {
        for (const auto& [menu, visible] : visibility) if (menu->uiMovie) menu->uiMovie->SetVisible(visible);
        visibility.clear();
        view.model.visible = panelVisible;
    }
    void Navigate(std::string_view action)
    {
        auto& m = view.model;
        if (action == "up") m.Up();
        else if (action == "down") m.Down();
        else Apply(action == "left" ? m.Left() : m.Right());
    }
    void Action(std::string_view action)
    {
        if (action == "exit") { RequestReset(); return; }
        if (capture != Capture::Idle) return;
        if (action == "toggle") {
            panelVisible = !panelVisible;
            view.model.visible = panelVisible;
            navigation = {};
        } else if (action == "capture" && ready && Drawn(frame, texture) && !photo_gallery::CapturePending()) {
            auto* menus = RE::MenuControls::GetSingleton();
            if (!menus || !menus->screenshotHandler || menus->screenshotHandler->screenshotQueued ||
                menus->screenshotHandler->multiScreenshotQueued) return;
            for (auto& menu : RE::UI::GetSingleton()->menuStack) {
                if (menu.get() != this && menu->uiMovie) {
                    visibility.emplace_back(menurefs::Ref<RE::IMenu>(menu.get()), menu->uiMovie->GetVisible());
                    menu->uiMovie->SetVisible(false);
                }
            }
            view.model.visible = false;
            capture = Capture::Hide;
            captureStarted = Clock::now();
        } else if (action == "reset") Apply(view.model.Reset());
        else if ((action == "previous" && view.model.Previous()) || (action == "next" && view.model.Next()))
            RE::UIUtils::PlayMenuSound("UICameraModeDataNavigate");
    }
    void Stepper(const std::string& name, unsigned index)
    {
        if (name == "Show Player" && index < 2) { playerRoot->SetAppCulled(index == 0); values[name] = float(index); }
        else if (name == "Depth of Field" && index < 2) { values[name] = float(index); UpdateDOF(); }
        else if (name == "Freeze Time" && index < 2) {
            F4SE::GetTaskInterface()->AddTask([epoch = epoch, index] {
                if (!active || epoch != generation) return;
                freezeRequested = index != 0;
                ApplyFreeze();
            });
        }
        else if (name == "Filter" && index <= std::size(kFilters)) {
            if (filter) { StopEffect(filter.get()); filter.reset(); }
            if (index) {
                auto* form = b21tfa::forms::LookupForm<RE::TESImageSpaceModifier>(kFilters[index - 1].first, "SeventySix.esm");
                if (form) filter.reset(RE::ImageSpaceModifierInstanceForm::Trigger(form, 1, nullptr));
            }
        } else if (name == sky::kTimeOfDay || name == sky::kWeather) {
            F4SE::GetTaskInterface()->AddTask([epoch = epoch, name, index] {
                if (active && epoch == generation) sky::Select(name, index);
            });
        } else if (features::Select(name, index)) {
            if (name == "Pose Category" || name == "Frame Category" || name == "Texture Category") {
                if (name == "Frame Category") frame = {};
                if (name == "Texture Category") texture = {};
                Fill(name == "Pose Category" ? "Pose" : name == "Frame Category" ? "Frame" : "Texture");
            } else if (name == "Frame" || name == "Texture") {
                auto& picture = name == "Frame" ? frame : texture;
                picture = {};
                if (!index) return;
                if (const auto overlay = features::GetOverlay(name, index)) {
                    auto bytes = ReadFile(overlay->path);
                    if (!bytes) { spdlog::warn("PhotoMode: could not open overlay {}", overlay->path); return; }
                    picture = {overlay->path, std::move(bytes), overlay->topmost};
                }
            }
        }
    }
public:
    Menu()
    {
        menuName = kMenu;
        // No movie, cursor or menu input context: FO4 stays in the free camera's input context, and the UI draws
        // natively from PassesRenderConditionText.
        menuFlags.set(RE::UI_MENU_FLAGS::kRequiresUpdate);
        inputContext = RE::UserEvents::INPUT_CONTEXT_ID::kNone;
        depthPriority = RE::UI_DEPTH_PRIORITY::kGameMessage;
    }
    ~Menu() override { RestoreMenus(); Publish(nullptr); if (epoch == generation) RequestReset(); }
    static RE::IMenu* Create(const RE::UIMessage&) { return new Menu(); }
    bool ShouldHandleEvent(const RE::InputEvent*) override { return false; }
    bool PassesRenderConditionText(RE::MENU_RENDER_CONTEXT reason, const RE::BSFixedString&) const override
    {
        if (reason == RE::MENU_RENDER_CONTEXT::kRenderScreenspace && initialized && active && epoch == generation) {
            try { RenderOverlay(); } catch (const std::exception& error) { spdlog::error("PhotoMode: draw failed: {}", error.what()); }
        }
        return false;  // nothing for the engine to display
    }
    void OnRemovedFromMenuStack() override
    {
        RestoreMenus();
        Publish(nullptr);
        if (epoch == generation) RequestReset();
        RE::IMenu::OnRemovedFromMenuStack();
    }
    void AdvanceMovie(float delta, std::uint64_t time) override
    {
        try {
            RE::IMenu::AdvanceMovie(delta, time);
            const auto now = Clock::now();
            const auto featureDelta = std::chrono::duration<float>(now - previousUpdate).count();
            previousUpdate = now;
            photo_gallery::Update();
            if (!active || epoch != generation || !ValidPlayer() || RE::PlayerCharacter::GetSingleton()->parentCell != cell ||
                RE::PlayerCamera::GetSingleton()->currentState.get() != RE::PlayerCamera::GetSingleton()->GetState<RE::FreeCameraState>().get()) {
                RestoreMenus(); RequestReset(); return;
            }
            if (!initialized) {
                Build();
                initialized = ready = true;
                PublishView();
                return;
            }
            if (capture == Capture::Idle) {
                F4SE::GetTaskInterface()->AddTask([epoch = epoch, featureDelta] {
                    if (!active || epoch != generation) return;
                    features::Update(featureDelta);
                    ApplyFreeze();
                    TickFrozenTimer();
                });
                std::vector<std::string> actions;
                {
                    std::lock_guard lock(actionsMutex);
                    actions.swap(pendingActions);
                }
                for (const auto& action : actions) {
                    if (action == "up" || action == "down" || action == "left" || action == "right") {
                        if (panelVisible) Navigate(action);
                    } else Action(action);
                    if (!active) return;
                }
            } else {
                auto* menus = RE::MenuControls::GetSingleton();
                if (!menus || !menus->screenshotHandler || Clock::now() - captureStarted > std::chrono::seconds(2)) {
                    RestoreMenus(); RequestReset(); return;
                }
                if (capture == Capture::Hide) {
                    captureId = photo_gallery::BeginCapture(photo_gallery::Source::PhotoMode);
                    if (!captureId || menus->screenshotHandler->multiScreenshotQueued || !menus->QueueScreenshot()) {
                        if (captureId) photo_gallery::CancelCapture(captureId);
                        captureId = 0; capture = Capture::Idle; RestoreMenus();
                    } else capture = Capture::Queued;
                } else if (!menus->screenshotHandler->screenshotQueued) {
                    photo_gallery::CaptureProcessed(captureId);
                    captureId = 0; capture = Capture::Idle; RestoreMenus();
                    if (exitAfterCapture) { RequestReset(); return; }
                }
            }
            PublishView();
        } catch (const std::exception& error) { spdlog::error("PhotoMode: {}", error.what()); RestoreMenus(); RequestReset(); }
    }
};

void PhotoInput(const RE::ButtonEvent& event)
{
    if (!ready) return;
    for (const auto& [action, id] : kHotkeys) {
        if (!hotkeys::Matches(event, id)) continue;
        if (event.QJustPressed()) {
            std::lock_guard lock(actionsMutex);
            pendingActions.emplace_back(action);
        }
        return;
    }
    const auto device = event.device.get();
    if (device != RE::INPUT_DEVICE::kKeyboard && device != RE::INPUT_DEVICE::kGamepad) return;
    const auto code = static_cast<std::uint32_t>(std::to_underlying(event.GetBSButtonCode()));
    for (const auto& binding : kBindings) {
        const auto bound = device == RE::INPUT_DEVICE::kKeyboard ? binding.keyboard : binding.gamepad;
        if (!bound || code != bound) continue;
        const std::string_view action = binding.action;
        constexpr std::string_view directions[]{"up", "down", "left", "right"};
        const auto direction = std::ranges::find(directions, action);
        const bool fire = direction != std::end(directions) ?
            navigation.Trigger(int(direction - std::begin(directions)), event.QPressed(), event.QHeldDownSecs()) :
            event.QJustPressed();
        if (fire) {
            std::lock_guard lock(actionsMutex);
            pendingActions.emplace_back(action);
        }
        return;
    }
}

void HandleMenuInput(RE::MenuControls* receiver, const RE::InputEvent* head)
{
    // MenuControls skips kStop events before calling registered handlers. The free camera
    // consumes buttons, and our input layer disables exit keys; observe without changing either flag.
    if (active) {
        for (auto* event = head; event; event = event->next)
            if (const auto* button = event->As<RE::ButtonEvent>()) PhotoInput(*button);
    }
    originalMenuInput(receiver, head);
}

class Watch final : public RE::BSInputEventUser, public RE::BSTEventSink<RE::MenuOpenCloseEvent> {
public:
    bool ShouldHandleEvent(const RE::InputEvent* event) override { return event != nullptr; }
    void OnButtonEvent(const RE::ButtonEvent* event) override
    {
        if (!event || active) return;
        if (!event->QJustPressed() || event->disabled || event->handled == RE::InputEvent::HANDLED_RESULT::kStop ||
            !gameplayinput::Available()) return;
        if (hotkeys::Matches(*event, "PhotoMode") || Mapped(*event, settings::Load().GetString("Controls", "sPhotoModeEvent", "")))
            F4SE::GetTaskInterface()->AddTask([] { Open(); });
    }
    RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent& event, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
    {
        if (!event.opening && !pendingLauncher.empty() && event.menuName == pendingLauncher.c_str()) {
            pendingLauncher.clear();
            F4SE::GetTaskInterface()->AddTask([epoch = generation.load()] { if (epoch == generation) Open(); });
        }
        if (active && event.opening && event.menuName != kMenu) {
            auto menu = menurefs::Get(event.menuName);
            if (menu && menu->menuFlags.any(RE::UI_MENU_FLAGS::kPausesGame, RE::UI_MENU_FLAGS::kUsesMenuContext,
                    RE::UI_MENU_FLAGS::kUsesCursor)) RequestReset();
        }
        return RE::BSEventNotifyControl::kContinue;
    }
};
Watch watch;

void Watchdog()
{
    photo_gallery::Update();
    if (active && (!ValidPlayer() || (!ready && Clock::now() - opened > std::chrono::seconds(2)))) RequestReset();
}
}

bool IsActive()
{
    return active.load();
}

void Reset()
{
    pendingLauncher.clear();
    exitAfterCapture = false;
    const bool wasActive = active.exchange(false);
    ++generation;
    if (captureId) {
        if (capture == Capture::Queued) {
            auto* menus = RE::MenuControls::GetSingleton();
            if (menus && menus->screenshotHandler) menus->screenshotHandler->screenshotQueued = false;
        }
        photo_gallery::CancelCapture(captureId);
        captureId = 0;
    }
    capture = Capture::Idle;
    roll = 0;
    const auto failures = restoration.Restore();
    if (failures) spdlog::error("PhotoMode: {} restoration operations failed", failures);
    playerRoot.reset();
    ready = false;
    if (wasActive) Hide();
}

void Open(bool exitAfterPhoto)
{
    if (active) { Reset(); return; }
    if (!settings::Load().GetBool("PhotoMode", "bEnabled", true)) return;
    try {
        if (Enter()) {
            exitAfterCapture = exitAfterPhoto;
            RE::UIMessageQueue::GetSingleton()->AddMessage(kMenu, RE::UI_MESSAGE_TYPE::kShow);
        }
    } catch (const std::exception& error) { spdlog::error("PhotoMode entry failed: {}", error.what()); Reset(); }
}

bool CanOpenFromPauseMenu(std::string_view menuName)
{
    auto* ui = RE::UI::GetSingleton();
    const auto launcher = ui ? menurefs::Get(menuName) : nullptr;
    const bool enabled = settings::Load().GetBool("PhotoMode", "bEnabled", true);
    const bool player = ValidPlayer();
    const bool capturing = photo_gallery::CapturePending();
    const bool onStack = launcher && launcher->OnStack();
    const bool available = enabled && !active && pendingLauncher.empty() && player && !capturing && onStack;
    // Menus poll this every refresh; one line per launcher every few seconds is enough to see why it is off.
    static std::string lastRefused;
    static Clock::time_point lastLogged{};
    if (!available && (lastRefused != menuName || Clock::now() - lastLogged > std::chrono::seconds(5))) {
        lastRefused = menuName;
        lastLogged = Clock::now();
        spdlog::info("PhotoMode: unavailable from '{}': enabled {} active {} pending '{}' player {} capture {} onStack {}",
            menuName, enabled, active.load(), pendingLauncher, player, capturing, onStack);
    }
    return available;
}

void OpenFromPauseMenu(std::string_view menuName)
{
    if (!CanOpenFromPauseMenu(menuName)) return;
    auto* queue = RE::UIMessageQueue::GetSingleton();
    if (!queue) return;
    pendingLauncher = menuName;
    queue->AddMessage(pendingLauncher.c_str(), RE::UI_MESSAGE_TYPE::kHide);
}

bool OpenFromFusionUI()
{
    // FusionUI's stub menus (fusionui src/game/GameState.cpp) stand for an open FusionUI view. The view closes
    // itself through FusionUI; hiding the stub from here would leave FusionUI believing it still holds the game.
    for (const auto* menuName : {"FUSIONUI_PauseCursorMenu", "FUSIONUI_CursorMenu"}) {
        if (!CanOpenFromPauseMenu(menuName)) continue;
        pendingLauncher = menuName;
        return true;
    }
    return false;
}

bool Install()
{
    static bool installed{};
    if (installed) return true;
    auto* ui = RE::UI::GetSingleton();
    auto* controls = RE::MenuControls::GetSingleton();
    if (!ui || !controls || !photo_gallery::Install()) return false;
    REL::Relocation<std::uintptr_t> table{RE::VTABLE::FreeCameraState[0]};
    originalCameraUpdate = reinterpret_cast<CameraUpdate>(table.write_vfunc(0xB, &UpdateCamera));
    originalRotation = reinterpret_cast<Rotation>(table.write_vfunc(0xC, &GetRotation));
    REL::Relocation<std::uintptr_t> inputTable{*reinterpret_cast<std::uintptr_t*>(controls)};
    originalMenuInput = reinterpret_cast<MenuInput>(inputTable.write_vfunc(0x0, &HandleMenuInput));
    sky::Install();
    ui->RegisterMenu(kMenu, Menu::Create, Watchdog);
    ui->RegisterSink<RE::MenuOpenCloseEvent>(&watch);
    fusionframework::input::Register(&watch);
    installed = true;
    return true;
}
}
