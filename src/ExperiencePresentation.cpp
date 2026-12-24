#include "pch.h"
#include "MenuRefs.h"
#include "Pets.h"
#include "CompanionProgression.h"
#include "FormLookup.h"
#include "ExperiencePresentation.h"
#include "ExperienceMeterLease.h"
#include "ExperiencePresentationQueue.h"
#include "GameIDs.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <mutex>
#include <new>
#include <optional>

namespace b21tfa::experience {
namespace {
using Value = Scaleform::GFx::Value;
constexpr float kActivationDelay = 7.0F;

PresentationQueue presentations;
std::recursive_mutex mutex;
std::atomic_bool loaded{}, replacementReady{};
float readyWait{};
std::chrono::steady_clock::time_point hudLostSince;
std::uint32_t lastSequence{};
RE::BSSoundHandle sound;
Value suppressedMeter, previousAlpha;
MeterLease meterLease;
std::mutex meterMutex;
RE::BGSSoundDescriptorForm* levelUpSound{};
bool installed{};
bool soundPaused{};

using ExperienceEventFn = RE::BSEventNotifyControl (*)(void*, const RE::HUDExperienceUpdateEvent&,
    RE::BSTEventSource<RE::HUDExperienceUpdateEvent>*);
using UpdateMeterFn = void (*)(RE::BSGFxDisplayObject*);
using PlayMenuSoundFn = void (*)(const char*);
ExperienceEventFn originalExperienceEvent{};
UpdateMeterFn originalUpdateMeter{};
PlayMenuSoundFn originalPlayMenuSound{};
REL::Trampoline trampoline{"B21_ExperiencePresentation"};

float RequiredXP(std::uint32_t level)
{
    using Fn = float (*)(std::uint32_t);
    static REL::Relocation<Fn> function{ids::ExperiencePresentation::GetRequiredExperiencePoints};
    return function(level);
}

bool IsGameplayVisible()
{
    const auto* ui = RE::UI::GetSingleton();
    const auto* main = RE::Main::GetSingleton();
    return loaded && main && main->gameActive && !main->freezeTime && ui && ui->menuMode == 0 &&
        menurefs::IsOpen("HUDMenu") &&
        !menurefs::IsOpen("MainMenu") && !menurefs::IsOpen("LoadingMenu");
}

const void* LiveHUDMovie()
{
    const auto* ui = RE::UI::GetSingleton();
    const auto menu = ui ? menurefs::Get("HUDMenu") : nullptr;
    return menu ? menu->uiMovie.get() : nullptr;
}

void DropMeter(Disposal disposal)
{
    switch (disposal) {
    case Disposal::kNone:
        return;
    case Disposal::kRestore:
        if (suppressedMeter.IsDisplayObject()) suppressedMeter.SetMember("alpha", previousAlpha);
        suppressedMeter = Value{};
        return;
    case Disposal::kRelease:
        suppressedMeter = Value{};
        return;
    case Disposal::kForget:
        // Assigning would release the value through its movie's object interface, which a closed
        // HUDMenu has freed (Fusion Shaders hides and shows HUDMenu).
        new (&suppressedMeter) Value{};
        return;
    }
}

void RestoreMeter()
{
    std::lock_guard lock(meterMutex);
    DropMeter(meterLease.Restore(LiveHUDMovie()));
}

class HUDWatch : public RE::BSTEventSink<RE::MenuOpenCloseEvent> {
public:
    RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent& event,
        RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
    {
        if (event.menuName == "HUDMenu") {
            std::lock_guard lock(meterMutex);
            DropMeter(event.opening ? meterLease.HUDOpened() : meterLease.HUDClosed(LiveHUDMovie()));
        }
        return RE::BSEventNotifyControl::kContinue;
    }
};

HUDWatch hudWatch;

class LevelWatch : public RE::BSTEventSink<RE::LevelIncrease::Event> {
public:
    RE::BSEventNotifyControl ProcessEvent(const RE::LevelIncrease::Event& event,
        RE::BSTEventSource<RE::LevelIncrease::Event>*) override
    {
        if (loaded) {
            std::lock_guard lock(mutex);
            presentations.ObserveLevel(event.newLevel);
        }
        return RE::BSEventNotifyControl::kContinue;
    }
};

LevelWatch levelWatch;

RE::BSEventNotifyControl OnExperienceEvent(void* self, const RE::HUDExperienceUpdateEvent& event,
    RE::BSTEventSource<RE::HUDExperienceUpdateEvent>* source)
{
    const auto result = originalExperienceEvent(self, event, source);
    if (event.optionalValue.has_value()) pets::AwardExperience(event.optionalValue.value().experiencePointsAdded);
    if (event.optionalValue.has_value()) companionprogression::AwardExperience(event.optionalValue.value().experiencePointsAdded);
    if (!loaded || !replacementReady || !event.optionalValue.has_value()) return result;
    const auto& xp = event.optionalValue.value();
    {
        std::lock_guard lock(mutex);
        presentations.Push(xp.playerLevel, xp.initialExperiencePoints,
            xp.experiencePointsAdded, xp.syncedXP, RequiredXP);
    }
    return result;
}

void UpdateExperienceMeter(RE::BSGFxDisplayObject* meter)
{
    RestoreMeter();
    originalUpdateMeter(meter);
    const auto* hud = LiveHUDMovie();
    std::lock_guard lock(meterMutex);
    if (replacementReady && hud && meter && meter->IsDisplayObject() && meter->GetMember("alpha", &previousAlpha)) {
        static bool reportedOwner{};
        if (!reportedOwner && meter->GetMovie() != hud) {
            reportedOwner = true;
            spdlog::warn("experience presentation: FO4's experience meter is not in HUDMenu's live movie");
        }
        suppressedMeter = *meter;
        meterLease.Hold(hud);
        meter->SetMember("alpha", Value{0.0});
    }
}

void PlayMenuSound(const char* name)
{
    if (replacementReady && levelUpSound && name && std::strcmp(name, "UILevelUpText") == 0) return;
    originalPlayMenuSound(name);
}

bool Calls(std::uintptr_t site, std::uintptr_t target)
{
    std::int32_t displacement{};
    std::memcpy(&displacement, reinterpret_cast<const void*>(site + 1), sizeof(displacement));
    return *reinterpret_cast<const std::uint8_t*>(site) == 0xE8 && site + 5 + displacement == target;
}

bool InstallHooks()
{
    REL::Relocation<std::uintptr_t> experienceTable{RE::VTABLE::HUDNotificationsModel[0]};
    REL::Relocation<std::uintptr_t> meterTable{RE::VTABLE::HUDExperienceMeter[0]};
    REL::Relocation<std::uintptr_t> update{RE::ID::HUDExperienceMeter::UpdateDisplayObject};
    REL::Relocation<std::uintptr_t> playSound{RE::ID::UIUtils::PlayMenuSound};
    const auto og = REX::FModule::IsRuntimeOG();
    const auto soundCall = update.address() + (og ? 0x230 : 0x266);
    if (*reinterpret_cast<std::uintptr_t*>(meterTable.address() + 4 * sizeof(void*)) != update.address() ||
        !Calls(soundCall, playSound.address())) {
        spdlog::error("experience presentation: verified HUD experience hooks differ from this runtime");
        return false;
    }
    trampoline.create(64);
    originalPlayMenuSound = reinterpret_cast<PlayMenuSoundFn>(
        trampoline.write_call<5>(soundCall, &PlayMenuSound));
    originalExperienceEvent = reinterpret_cast<ExperienceEventFn>(experienceTable.write_vfunc(1, &OnExperienceEvent));
    originalUpdateMeter = reinterpret_cast<UpdateMeterFn>(meterTable.write_vfunc(4, &UpdateExperienceMeter));
    return true;
}
}

bool Install()
{
    if (installed) return originalExperienceEvent != nullptr;
    installed = true;
    auto* data = RE::TESDataHandler::GetSingleton();
    auto* ui = RE::UI::GetSingleton();
    auto* levels = RE::LevelIncrease::GetEventSource();
    if (!data || !ui || !levels || !F4SE::GetTaskInterface()) return false;
    levelUpSound = b21tfa::forms::LookupForm<RE::BGSSoundDescriptorForm>(0x057B44, "SeventySix.esm");
    // The converted plugin can lack the cue's SNDR; FO4's plays instead.
    if (!levelUpSound)
        spdlog::warn("experience presentation: converted UILevelUpText sound descriptor missing; Fallout 4's level-up sound stays");
    if (!InstallHooks()) return false;
    levels->RegisterSink(&levelWatch);
    ui->RegisterSink<RE::MenuOpenCloseEvent>(&hudWatch);
    return true;
}

void BeforeLoad()
{
    loaded = false;
    replacementReady = false;
    readyWait = 0;
    hudLostSince = {};
    lastSequence = 0;
    // Load messages arrive on the main thread while the UI job may be advancing HUDMenu; touching the
    // meter here raced Scaleform's AS3 collector and crashed.
    if (const auto* tasks = F4SE::GetTaskInterface()) tasks->AddUITask([] { RestoreMeter(); });
    if (sound.IsValid()) sound.Stop();
    soundPaused = false;
    {
        std::lock_guard lock(mutex);
        presentations.Clear();
    }
}

void OnGameLoaded()
{
    if (!installed || !originalExperienceEvent) return;
    BeforeLoad();
    loaded = true;
    spdlog::info("experience presentation: silent load baseline established");
}

void SetHUDReady(bool ready)
{
    // Menus that hide the HUD (lockpicking, terminals, workbenches, containers) only pause Tales'
    // meter, and XP earned there waits in the queue. Re-arming the delay after each one handed the
    // next award to Fallout 4's meter. Only a HUD that stays gone in gameplay (the status HUD fell
    // back) returns XP to Fallout 4 and restarts the delay; a menu closing takes a frame to redraw.
    const auto now = std::chrono::steady_clock::now();
    if (ready || !IsGameplayVisible()) hudLostSince = {};
    else if (hudLostSince == std::chrono::steady_clock::time_point{}) hudLostSince = now;
    if (hudLostSince != std::chrono::steady_clock::time_point{} && now - hudLostSince > std::chrono::seconds(1)) {
        readyWait = 0;
        RestoreMeter();
        if (sound.IsValid()) sound.Stop();
        soundPaused = false;
        std::lock_guard lock(mutex);
        presentations.Clear();
    }
    replacementReady = loaded && readyWait >= kActivationDelay;
}

std::optional<Change> AdvanceHUD(std::uint32_t completed, float delta)
{
    const bool gameplay = IsGameplayVisible();
    if (loaded && gameplay) readyWait += std::max(0.0F, delta);
    if (!replacementReady || !gameplay) {
        if (sound.IsValid() && sound.IsPlaying()) { sound.Pause(); soundPaused = true; }
        return std::nullopt;
    }
    std::optional<Change> current;
    {
        std::lock_guard lock(mutex);
        presentations.Complete(completed);
        current = presentations.Current(true);
    }
    if (!current) {
        if (sound.IsValid()) sound.Stop();
        soundPaused = false;
        return std::nullopt;
    }
    if (lastSequence != current->sequence) {
        if (sound.IsValid()) sound.Stop();
        soundPaused = false;
        auto* audio = RE::BSAudioManager::GetSingleton();
        if (current->endLevel > current->startLevel && audio && levelUpSound &&
            audio->GetSoundHandle(sound, levelUpSound, 0.0F, 0x10)) sound.Play();
        lastSequence = current->sequence;
    } else if (sound.IsValid() && soundPaused) { sound.Play(); soundPaused = false; }
    return current;
}

}
