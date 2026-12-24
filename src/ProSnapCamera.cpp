#include "pch.h"
#include "MenuRefs.h"
#include "FormLookup.h"
#include "ProSnapCamera.h"
#include "GameplayInput.h"
#include "PhotoGallery.h"

#include <RE/A/AttackBlockHandler.h>
#include <RE/E/EquippedWeaponData.h>
#include <RE/M/MiddleHighProcessData.h>
#include <RE/S/ScreenshotHandler.h>

#include <chrono>
#include <string_view>

namespace b21tfa::prosnap {
namespace {

using Clock = std::chrono::steady_clock;
using ShouldHandle = bool (*)(RE::AttackBlockHandler*, const RE::InputEvent*);
using Update = void (*)(RE::AttackBlockHandler*);
ShouldHandle originalShouldHandle{};
Update originalUpdate{};
RE::TESObjectWEAP* camera{};
RE::TESAmmo* film{};
RE::BGSSoundDescriptorForm* shutter{};
RE::UI* hiddenUI{};
bool previousVisibility{};
enum class Capture { Idle, Hide, Queued };
Capture capture{ Capture::Idle };
Clock::time_point startedAt{};
Clock::time_point nextShot{};

bool IsCamera(RE::PlayerCharacter* player)
{
    if (!player || !camera) {
        return false;
    }
    RE::BGSObjectInstance equipped{ nullptr, nullptr };
    player->GetEquippedItem(&equipped, RE::BGSEquipIndex{ 0 });
    return equipped.object == camera;
}

bool CanTakePhoto(RE::PlayerCharacter* player)
{
    const auto* ui = RE::UI::GetSingleton();
    const auto* main = RE::Main::GetSingleton();
    const auto* controls = RE::PlayerControls::GetSingleton();
    return IsCamera(player) && gameplayinput::Available() && ui && main && controls && !controls->blockPlayerInput &&
        ui->menuMode == 0 && ui->itemMenuMode.load_unchecked() == 0 && !menurefs::IsOpen("WorkshopMenu") &&
        !main->freezeTime && main->gameActive && player->lifeState == 0 &&
        player->GetWeaponMagicDrawn() && !player->IsSwimming() && !player->DoGetSprinting() &&
        player->DoGetSitSleepState() == RE::SIT_SLEEP_STATE::kNormal &&
        player->gunState == RE::GUN_STATE::kSighted;
}

std::uint32_t LoadedFilm(RE::PlayerCharacter* player)
{
    auto* process = player->currentProcess;
    auto* middle = process ? process->middleHigh : nullptr;
    if (!middle) {
        return 0;
    }
    const RE::BSAutoLock lock{ middle->equippedItemsLock };
    for (const auto& item : middle->equippedItems) {
        if (item.item.object == camera && item.equipIndex.index == 0 && item.data) {
            const auto* weapon = static_cast<const RE::EquippedWeaponData*>(item.data.get());
            return weapon->ammo == film ? weapon->ammoCount : 0;
        }
    }
    return 0;
}

void PlaySound(RE::BGSSoundDescriptorForm* sound)
{
    auto* audio = RE::BSAudioManager::GetSingleton();
    if (!sound || !audio) {
        return;
    }
    RE::BSSoundHandle handle;
    if (audio->GetSoundHandle(handle, sound, 0.0f, 0x10)) {
        handle.SetPosition(RE::PlayerCharacter::GetSingleton()->GetPosition());
        handle.Play();
    }
}

void RestoreVisibility()
{
    if (hiddenUI && hiddenUI == RE::UI::GetSingleton()) {
        hiddenUI->GetRuntimeData().menuSystemVisible = previousVisibility;
    }
    hiddenUI = nullptr;
    capture = Capture::Idle;
}

void BeginPhoto(RE::PlayerCharacter* player)
{
    const auto now = Clock::now();
    if (capture != Capture::Idle || photo_gallery::CapturePending() || now < nextShot || !CanTakePhoto(player)) {
        return;
    }
    if (!LoadedFilm(player) || !player->GetInventoryObjectCount(film)) {
        if (player->GetInventoryObjectCount(film)) {
            RE::PlayerControls::GetSingleton()->DoAction(
                RE::DEFAULT_OBJECT::kActionReload, RE::ActionInput::ACTIONPRIORITY::kTry);
        } else {
            PlaySound(camera->weaponData.attackFailSound);
        }
        return;
    }
    const auto* menus = RE::MenuControls::GetSingleton();
    if (!menus || !menus->screenshotHandler || menus->screenshotHandler->screenshotQueued ||
        menus->screenshotHandler->multiScreenshotQueued) {
        return;
    }
    hiddenUI = RE::UI::GetSingleton();
    previousVisibility = hiddenUI->GetRuntimeData().menuSystemVisible;
    hiddenUI->GetRuntimeData().menuSystemVisible = false;
    capture = Capture::Hide;
    startedAt = now;
    nextShot = now + std::chrono::milliseconds(600);
}

bool ShouldHandleEvent(RE::AttackBlockHandler* handler, const RE::InputEvent* event)
{
    const bool allowed = originalShouldHandle(handler, event);
    const auto* button = event ? event->As<RE::ButtonEvent>() : nullptr;
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!button || std::string_view(button->QUserEvent().c_str()) != "PrimaryAttack" || !IsCamera(player)) {
        return allowed;
    }
    if (allowed && !button->handled.any(RE::InputEvent::HANDLED_RESULT::kStop) && gameplayinput::Available()) {
        if (button->QJustPressed()) {
            if (!player->GetWeaponMagicDrawn()) {
                player->DrawWeaponMagicHands(true);
            } else {
                BeginPhoto(player);
            }
        }
        const_cast<RE::ButtonEvent*>(button)->handled = RE::InputEvent::HANDLED_RESULT::kStop;
    }
    // PlayerControls calls this predicate twice; rejecting it also prevents its held-fire update.
    return false;
}

void PerFrameUpdate(RE::AttackBlockHandler* handler)
{
    originalUpdate(handler);
    photo_gallery::Update();
    if (capture == Capture::Idle) {
        return;
    }
    const auto* menus = RE::MenuControls::GetSingleton();
    if (!menus || !menus->screenshotHandler || Clock::now() - startedAt > std::chrono::seconds(2)) {
        Reset();
        return;
    }
    if (capture == Capture::Queued) {
        // Main::Swap clears this flag, renders, and writes the image before the next input update.
        if (!menus->screenshotHandler->screenshotQueued) {
            RestoreVisibility();
            photo_gallery::CaptureProcessed();
            spdlog::info("PROSNAP capture processed by Fallout 4");
        }
        return;
    }
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!CanTakePhoto(player) || !LoadedFilm(player) || !player->GetInventoryObjectCount(film) ||
        menus->screenshotHandler->multiScreenshotQueued || !menus->QueueScreenshot()) {
        photo_gallery::CancelCapture();
        RestoreVisibility();
        return;
    }
    capture = Capture::Queued;
    photo_gallery::BeginCapture();
    RE::BGSObjectInstanceT<RE::TESObjectWEAP> equipped{ nullptr, nullptr };
    player->GetEquippedItem(&equipped, RE::BGSEquipIndex{ 0 });
    const auto before = LoadedFilm(player);
    // UseAmmo returns remaining ammo, so zero is a successful last shot.
    const auto remaining = player->UseAmmo(equipped, RE::BGSEquipIndex{ 0 }, 1);
    PlaySound(shutter);
    spdlog::info("PROSNAP shutter loadedBefore={} remaining={} screenshot queued", before, remaining);
}

class MenuWatch final : public RE::BSTEventSink<RE::MenuOpenCloseEvent>
{
public:
    RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent& event,
        RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
    {
        if (event.opening && capture != Capture::Idle) {
            const auto menu = menurefs::Get(event.menuName);
            if (menu && menu->menuFlags.any(RE::UI_MENU_FLAGS::kPausesGame,
                    RE::UI_MENU_FLAGS::kUsesMenuContext, RE::UI_MENU_FLAGS::kUsesCursor)) {
                Reset();
            }
        }
        return RE::BSEventNotifyControl::kContinue;
    }
};
MenuWatch menuWatch;

} // namespace

void Reset()
{
    if (capture == Capture::Queued) {
        auto* menus = RE::MenuControls::GetSingleton();
        if (menus && menus->screenshotHandler) {
            menus->screenshotHandler->screenshotQueued = false;
        }
    }
    photo_gallery::CancelCapture();
    RestoreVisibility();
    nextShot = {};
}

bool Install()
{
    photo_gallery::Install();
    if (originalShouldHandle) {
        return true;
    }
    auto* data = RE::TESDataHandler::GetSingleton();
    auto* controls = RE::PlayerControls::GetSingleton();
    auto* ui = RE::UI::GetSingleton();
    if (!data || !controls || !controls->attackHandler || !ui) {
        return false;
    }
    camera = b21tfa::forms::LookupForm<RE::TESObjectWEAP>(0x46F481, "SeventySix.esm");
    film = b21tfa::forms::LookupForm<RE::TESAmmo>(0x3F1211, "SeventySix.esm");
    shutter = b21tfa::forms::LookupForm<RE::BGSSoundDescriptorForm>(0x3F3697, "SeventySix.esm");
    if (!camera || !film) {
        return false;
    }
    auto* table = *reinterpret_cast<std::uintptr_t**>(controls->attackHandler);
    originalShouldHandle = reinterpret_cast<ShouldHandle>(table[1]);
    originalUpdate = reinterpret_cast<Update>(table[9]);
    REL::WriteSafeData(reinterpret_cast<std::uintptr_t>(&table[1]), reinterpret_cast<std::uintptr_t>(ShouldHandleEvent));
    REL::WriteSafeData(reinterpret_cast<std::uintptr_t>(&table[9]), reinterpret_cast<std::uintptr_t>(PerFrameUpdate));
    ui->RegisterSink<RE::MenuOpenCloseEvent>(&menuWatch);
    spdlog::info("PROSNAP installed camera={:08X} film={:08X} shutter={}",
        camera->GetFormID(), film->GetFormID(), shutter != nullptr);
    return true;
}

} // namespace b21tfa::prosnap
