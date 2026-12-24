#include "pch.h"
#include "fusionframework/PlayerUpdate.h"
#include "MenuRefs.h"
#include "FormLookup.h"
#include "Fishing.h"
#include "GameplayInput.h"
#include "PluginCatalog.h"
#include "Pets.h"
#include "FishingControls.h"
#include "FishingInspection.h"
#include "FishingMenu.h"
#include "FishingPlayer.h"
#include "FishingScene.h"
#include "HotkeyCatalog.h"
#include "fusionhud/Abi.h"
#include "HudProvider/Provider.h"
#include "UiText.h"

#include <RE/B/BSAnimationGraphEvent.h>
#include <RE/B/BSAnimationGraphManager.h>
#include <RE/M/MouseMoveEvent.h>
#include <RE/P/PowerArmor.h>
#include <RE/C/ControlMap.h>
#include <RE/T/ThumbstickEvent.h>
#include <atomic>
#include <chrono>
#include <mutex>

namespace b21tfa::fishing {
namespace {

enum class Action { start, collect, select, left, right, mouse, stick, camera, inspect, stop };
constexpr float kHoldSeconds = 0.4f;
struct Command { std::uint64_t generation; Action action; float x{}, y{}; };
struct Animation { std::uint64_t generation; std::string name; };
using MenuInput = void (*)(RE::MenuControls*, const RE::InputEvent*);
using PlayerInput = void (*)(RE::PlayerControls*, const RE::InputEvent*);
using GraphProcess = RE::BSEventNotifyControl (*)(RE::BSAnimationGraphManager*, const RE::BSAnimationGraphEvent&,
                                                RE::BSTEventSource<RE::BSAnimationGraphEvent>*);
bool updateRegistered{};
MenuInput originalMenuInput{};
PlayerInput originalPlayerInput{};
GraphProcess originalGraph{};
std::unique_ptr<GameData> data;
// data, once fishing has installed: leveled-list rolls read it from loader threads.
std::atomic<const GameData*> published{};
Player rig;
Scene scene;
Session session;
Controls controls;
Random random{static_cast<std::uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count())};
std::vector<Bait> bait;
std::uint32_t selectedBait{};
Selection catchSelection;
RE::TESBoundObject* reward{};
RE::TESBoundObject* castBait{};
bool baitPaid{};
bool leftHeld{}, rightHeld{};
bool loaded{};
bool entryComplete{};
float transitionElapsed{};
std::atomic_bool active{};
std::atomic_uint64_t generation{};
std::mutex inputMutex;
std::vector<Command> commands;
std::vector<Animation> animations;
std::unordered_set<RE::BS_BUTTON_CODE> pausedButtons;
std::atomic_bool available{};
std::atomic_bool fishAvailable{};
// The water key press that started on water stays ours until release, even if the prompt drops meanwhile.
std::atomic_bool waterKeyHeld{};
bool holdFired{};
// steady_clock ticks of the water key press that may still turn into a fishing hold, 0 for none (the HUD's FISH fill).
std::atomic<std::int64_t> holdStart{};
std::atomic<std::int64_t> hudAskedAt{};

// Fusion HUD asked for the rollover hints within the last frames: its rollover shows them.
bool RecentlyAsked()
{
    const std::chrono::steady_clock::duration since{std::chrono::steady_clock::now().time_since_epoch().count() - hudAskedAt.load()};
    return since < std::chrono::milliseconds(250);
}
// The water key acts only where its prompt shows: with Fusion HUD, on its rollover (FO4's own WATER prompt in range).
bool Offered() { return available && (!fusionhudprovider::Present() || RecentlyAsked()); }
float availabilityElapsed{0.25f};
RE::BSSoundHandle catchSound;
RE::BSSoundHandle fanfareSound;
std::unordered_set<std::string> fishingLoops;
bool stopFishingLoops{};

void StopLoopSounds(RE::PlayerCharacter& player, bool force)
{
    std::unordered_set<std::string> loops;
    {
        std::lock_guard lock(inputMutex);
        if (!force && !stopFishingLoops) return;
        loops.swap(fishingLoops);
        stopFishingLoops = false;
    }
    auto& sink = static_cast<RE::BSTEventSink<RE::BSAnimationGraphEvent>&>(player);
    for (const auto& tag : loops) {
        const RE::BSAnimationGraphEvent event{reinterpret_cast<std::uintptr_t>(&player),
                                             RE::BSFixedString{"SoundStop"}, RE::BSFixedString{tag}};
        sink.ProcessEvent(event, nullptr);
    }
}

void ResetControls()
{
    controls = {};
    if (data) controls.mouseRadius = data->Rules().MouseRadius();
    leftHeld = rightHeld = false;
}

void PlayCatchSound(RE::BSSoundHandle& handle, const Record& fish, const char* field,
                    const char* fallback, const RE::NiPoint3& position)
{
    if (handle.IsValid()) handle.Stop();
    handle = {};
    const auto* override = fish.Find(field);
    const auto sourceID = override && override->Unsigned() ? override->Unsigned() : data->Rules().DefaultObject(fallback);
    auto* sound = data->Form<RE::BGSSoundDescriptorForm>(sourceID);
    auto* audio = RE::BSAudioManager::GetSingleton();
    if (sound && audio && audio->GetSoundHandle(handle, sound, 0.0f, 0x10)) {
        handle.SetPosition(position);
        handle.Play();
    }
}

bool Paused()
{
    const auto* ui = RE::UI::GetSingleton();
    const auto* main = RE::Main::GetSingleton();
    return !ui || !main || !main->gameActive || main->freezeTime || ui->menuMode > 0 ||
        ui->itemMenuMode.load_unchecked() > 0 || menurefs::IsOpen("WorkshopMenu");
}

bool CanFishContext(RE::PlayerCharacter& player)
{
    auto* camera = RE::PlayerCamera::GetSingleton();
    const auto* map = RE::ControlMap::GetSingleton();
    return data && loaded && originalGraph && !active && gameplayinput::Available() && !Paused() && camera && map &&
        !map->byTextEntryCount && !map->ignoreKeyboardMouse && player.lifeState == 0 &&
        !player.IsInCombat() && !player.IsSwimming() && !player.DoGetSprinting() &&
        !RE::PowerArmor::ActorInPowerArmor(player) &&
        player.DoGetSitSleepState() == RE::SIT_SLEEP_STATE::kNormal &&
        (hotkeys::Key("Water") || hotkeys::Key("WaterPad")) && (camera->QCameraEquals(RE::CameraStates::kFirstPerson) ||
         camera->QCameraEquals(RE::CameraStates::k3rdPerson));
}

void SetAvailable(bool value)
{
    available = value;
    if (!value) fishAvailable = false;
    menu::ShowAvailability(value, fishAvailable);
}

void UpdateAvailability(RE::PlayerCharacter& player, float seconds)
{
    if (!CanFishContext(player)) {
        SetAvailable(false);
        availabilityElapsed = 0.25f;
        return;
    }
    availabilityElapsed += seconds;
    if (availabilityElapsed < 0.25f) return;
    availabilityElapsed = 0;
    const auto water = data->WaterTargetFor(player).rejection;
    const auto rod = data->InventoryRod(player);
    fishAvailable = rod && rod->bobber && water == WaterReject::none;
    SetAvailable(water == WaterReject::none || water == WaterReject::shallow);
}

bool HasKeyword(const Record& record, std::uint32_t keyword)
{
    for (const auto& field : record.fields) {
        if (field.signature != "KWDA") continue;
        for (std::size_t offset = 0; offset < field.bytes.size(); offset += 4)
            if (field.Unsigned(offset) == keyword) return true;
    }
    return false;
}

void RefreshBait(RE::PlayerCharacter& player)
{
    const auto previous = selectedBait < bait.size() ? bait[selectedBait].sourceID : 0;
    bait = data->InventoryBait(player);
    selectedBait = 0;
    for (std::size_t index = 0; index < bait.size(); ++index)
        if (bait[index].sourceID == previous) selectedBait = static_cast<std::uint32_t>(index);
}

menu::Frame Frame()
{
    menu::Frame frame;
    frame.generation = generation;
    frame.state = static_cast<std::uint32_t>(session.state);
    frame.selectedBait = selectedBait;
    frame.slicePercent = session.game.SlicePercent();
    frame.sliceAngle = session.game.SliceStartDegrees();
    frame.fishRadians = session.game.FishRadians();
    frame.fishProgress = session.game.progress;
    frame.fishInSlice = session.game.FishInReel();
    frame.canHook = session.state == State::bobbering && session.bobber.CanHook();
    frame.joystickAngle = controls.DotRadians();
    frame.joystickProgress = controls.DotProgress();
    for (const auto& item : bait)
        frame.bait.push_back({std::string(RE::TESFullName::GetFullName(*item.item)), item.count, item.item->GetFormID(), false});
    return frame;
}

bool PayBait(RE::PlayerCharacter& player)
{
    if (baitPaid) return true;
    if (!castBait) return false;
    const auto before = player.GetInventoryObjectCount(castBait);
    if (before < 1) return false;
    RE::TESObjectREFR::RemoveItemData removal{castBait, 1};
    player.RemoveItem(removal);
    baitPaid = player.GetInventoryObjectCount(castBait) == before - 1;
    return baitPaid;
}

void Finish(RE::PlayerCharacter& player)
{
    active = false;
    SetAvailable(false);
    ++generation;
    menu::Hide();
    StopLoopSounds(player, true);
    if (catchSound.IsValid()) catchSound.Stop();
    if (fanfareSound.IsValid()) fanfareSound.Stop();
    catchSound = fanfareSound = {};
    scene.Destroy();
    rig.Restore(player);
    session = {};
    ResetControls();
    bait.clear();
    reward = nullptr;
    castBait = nullptr;
    catchSelection = {};
    baitPaid = false;
    entryComplete = false;
    std::lock_guard lock(inputMutex);
    commands.clear();
    animations.clear();
    pausedButtons.clear();
}

void Stop(RE::PlayerCharacter& player, bool immediate, const char* reason)
{
    if (session.state == State::none) return;
    spdlog::info("fishing: stopping session {} in state {}: {}", generation.load(),
                 static_cast<unsigned>(session.state), reason);
    session.Stop();
    scene.StopWaterEffects();
    StopLoopSounds(player, true);
    transitionElapsed = 0;
    rig.Exit(player);
    if (immediate) Finish(player);
}

void Open(RE::PlayerCharacter& player)
{
    if (!CanFishContext(player)) return;
    const auto rod = data->InventoryRod(player);
    if (!rod || !rod->bobber) return;
    const auto water = data->WaterTargetFor(player);
    if (water.rejection != WaterReject::none) {
        RE::SendHUDMessage::ShowHUDMessage(i18n::Text("Face a clear area of deep water to fish.").c_str(), nullptr, true, false);
        return;
    }
    if (!scene.Open(*data, player, *rod, water.point)) throw std::runtime_error("Cannot create converted fishing models");
    if (!rig.Prepare(*data, player, *rod)) { scene.Destroy(); return; }
    ++generation;
    session = {};
    session.game.settings = data->Rules().GameSettings();
    session.game.modifiers = rod->modifiers;
    session.Enter();
    ResetControls();
    transitionElapsed = 0;
    entryComplete = false;
    RefreshBait(player);
    active = true;
    SetAvailable(false);
    menu::Show(Frame());
    if (bait.empty())
        RE::SendHUDMessage::ShowHUDMessage(i18n::Text("You need fishing bait in your inventory to cast.").c_str(), nullptr, true, false);
    spdlog::info("fishing: entered session {} at water ({}, {}, {})", generation.load(),
                 water.point.x, water.point.y, water.point.z);
}

void NotifyQuestCatch(RE::PlayerCharacter& player)
{
    if (!HasKeyword(*catchSelection.fish, data->Rules().DefaultObject("FishingFishObjectKeyword_DO"))) return;
    auto* forms = RE::TESDataHandler::GetSingleton();
    auto* game = RE::GameVM::GetSingleton();
    const auto vm = game ? game->GetVM() : nullptr;
    if (!forms || !vm) return;
    constexpr std::uint32_t regions[]{0x01CA8C, 0x1789F7, 0x01CA8B, 0x01564F, 0x0012A1, 0x088AAB, 0x6923E7};
    std::int32_t regionMask{};
    for (std::size_t i = 0; i < std::size(regions); ++i) {
        auto* keyword = b21tfa::forms::LookupForm<RE::BGSKeyword>(regions[i], "SeventySix.esm");
        if (!keyword) continue;
        for (auto* location = player.GetCurrentLocation(); location; location = location->parentLoc)
            if (location->HasKeyword(keyword)) { regionMask |= 1 << i; break; }
    }
    for (const auto& [id, script] : {
            std::pair{0x7ACB4Cu, "Fragments:Quests:QF_Fishing_MQ01_Casting_007ACB4C"},
            std::pair{0x7B95E1u, "Fragments:Quests:QF_Fishing_BigFish_007B95E1"}}) {
        auto* quest = b21tfa::forms::LookupForm<RE::TESQuest>(id, "SeventySix.esm");
        if (!quest) continue;
        auto& policy = vm->GetObjectHandlePolicy();
        const auto handle = policy.GetHandleForObject(RE::BSScript::GetVMTypeID<RE::TESQuest>(), quest);
        const RE::BSTThreadScrapFunction<bool(RE::BSScrapArray<RE::BSScript::Variable>&)> args{
            [count = static_cast<std::int32_t>(catchSelection.quantity), regionMask](auto& out) {
                out.resize(2);
                out[0] = count;
                out[1] = regionMask;
                return true;
            }};
        if (handle != policy.EmptyHandle())
            (void)vm->DispatchMethodCall(handle, script, "Fishing_RecordCatch", args,
                RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor>{});
    }
}

// Paid with the native catch, so bought or looted fish pay nothing.
void AwardCatchExperience()
{
    const auto* global = data->Rules().CatchExperienceGlobal(*catchSelection.fish);
    const auto value = global ? data->GlobalValue(global->sourceID) : std::nullopt;
    const auto xp = value ? static_cast<std::int32_t>(*value) : 0;
    auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
    if (xp <= 0 || !vm) {
        spdlog::warn("fishing: no catch XP for {}", catchSelection.fish->editorID);
        return;
    }
    // Native dispatch fills no Papyrus defaults: RewardPlayerXP fails without abDirect.
    static_cast<RE::BSScript::IVirtualMachine*>(vm)->DispatchStaticCall("Game", "RewardPlayerXP",
        RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor>{}, xp, false);
    spdlog::info("fishing: catch XP {} from {}", xp, global->editorID);
}

void Apply(RE::PlayerCharacter& player, const SessionEvent& event)
{
    if (event.bob == BobEvent::realBite) {
        scene.Splash(player, "FishingBobberBiteSplash");
        spdlog::info("fishing: real bite; hook window {} seconds",
                     session.bobber.settings.diveDuration + session.bobber.settings.submergedDuration);
    } else if (event.bob == BobEvent::fakeBite) {
        spdlog::info("fishing: bobber nibble; {} fake bobs remain", session.bobber.fakeBobs);
    }
    if (event.result) {
        if (*event.result == CastOutcome::caught) {
            if (!reward || !PayBait(player)) throw std::runtime_error("Catch has no valid reward or bait transaction");
            player.AddObjectToContainer(reward, nullptr, catchSelection.quantity, nullptr, RE::ITEM_REMOVE_REASON::kNone);
            NotifyQuestCatch(player);
            AwardCatchExperience();
            pets::OnFishCaught();
            const auto surface = scene.Surface();
            scene.SetCatchSplash(HasKeyword(*catchSelection.fish, data->Rules().DefaultObject("FishingGlowingFishKWD_DO")) ?
                "FishingReelInSplashLargeGlowing" :
                HasKeyword(*catchSelection.fish, data->Rules().DefaultObject("FishingLargeFishKWD_DO")) ?
                "FishingReelInSplashLarge" :
                HasKeyword(*catchSelection.fish, data->Rules().DefaultObject("FishingMediumFishKWD_DO")) ?
                "FishingReelInSplashMedium" : "FishingReelInSplash");
            PlayCatchSound(catchSound, *catchSelection.fish, "FISD", "FishingDefaultReelInSound",
                {surface.x, surface.y, surface.z});
            PlayCatchSound(fanfareSound, *catchSelection.fish, "FISU", "FishingDefaultFanfareUISound", player.GetPosition());
            if (auto* fish = reward->As<RE::AlchemyItem>(); fish && session.state == State::success)
                if (!scene.ShowCatch(*fish, player)) spdlog::warn("fishing: catch model has no FishGrabPoint");
            spdlog::info("fishing: caught {} reward={:08X} quantity={}", catchSelection.fish->editorID,
                         reward->GetFormID(), catchSelection.quantity);
        } else if (*event.result == CastOutcome::missedBite || *event.result == CastOutcome::escaped) {
            if (!PayBait(player)) throw std::runtime_error("Fishing bait disappeared during a cast");
        }
        spdlog::info("fishing: cast outcome {}", static_cast<int>(*event.result));
    }
    if (!event.animation.empty() && !player.NotifyAnimationGraphImpl(RE::BSFixedString{event.animation}))
        throw std::runtime_error("Fishing animation rejected: " + std::string(event.animation));
}

void Select(RE::PlayerCharacter& player)
{
    if (session.state != State::waiting) {
        const auto before = session.state;
        const auto event = session.Select(random);
        if (before == State::bobbering && session.state == State::minigame) {
            if (!PayBait(player)) throw std::runtime_error("No bait remains for the hooked fish");
            spdlog::info("fishing: fish hooked; starting reeling minigame");
        }
        Apply(player, event);
        return;
    }
    RefreshBait(player);
    if (bait.empty()) { RE::SendHUDMessage::ShowHUDMessage(i18n::Text("You need fishing bait in your inventory to cast.").c_str(), nullptr, true, false); return; }
    const auto rod = data->InventoryRod(player);
    if (!rod || !rig.HasRod(player)) throw std::runtime_error("Fishing rod changed during the session");
    auto* sky = RE::Sky::GetSingleton();
    const Environment environment{&player, sky ? sky->currentWeather : nullptr, nullptr, data->CastRegion(player, random)};
    if (environment.region)
        if (const auto* region = data->Rules().Find(environment.region))
            spdlog::info("fishing: outside FO76's regions; casting as {}", region->editorID);
    Conditions conditions{data->Rules(), random, bait[selectedBait].sourceID,
        [&](const Condition& condition) { return data->EngineValue(condition, environment); },
        [&](std::uint32_t id) { return data->GlobalValue(id); }};
    CatchSelector selector{data->Rules(), conditions, random};
    catchSelection = selector.Select(data->Rules().DefaultObject("FishingMasterLL_DO"));
    if (!catchSelection.fish)
        catchSelection = selector.Select(data->Rules().DefaultObject("FishingFallbackFish_DO"));
    if (!catchSelection.fish || !catchSelection.quantity) throw std::runtime_error("Fishing catch list selected no fish");
    const auto& fish = *catchSelection.fish;
    reward = data->Form<RE::TESBoundObject>(fish.Require("FIRI").Unsigned());
    if (!reward) throw std::runtime_error("Unmapped fishing reward: " + fish.editorID);
    castBait = bait[selectedBait].item;
    baitPaid = false;
    ResetControls();
    const auto modifiers = data->PlayerModifiers(player);
    spdlog::info("fishing: cast modifiers reel={} rotation={} catch={} escape={} bobTime={} fewerBobs={}",
        modifiers.reelSize, modifiers.rotationSpeed, modifiers.drawInSpeed, modifiers.escapeSpeed,
        modifiers.bobTime, modifiers.fewerFakeBobs);
    Apply(player, session.Cast(data->Rules().Parameters(fish), data->Rules().GameSettings(), modifiers,
        HasKeyword(fish, data->Rules().DefaultObject("FishingLargeFishKWD_DO")),
        HasKeyword(fish, data->Rules().DefaultObject("FishingFishObjectKeyword_DO"))));
}

// Placed water by its contact spell; cell water is
// dirty. The perk's script does the collecting, so filters, rads and sounds stay in one place.
void Collect(RE::PlayerCharacter& player)
{
    RE::TESObjectREFR* surface{};
    const auto water = CanFishContext(player) ? data->WaterTargetFor(player, &surface).rejection : WaterReject::unavailable;
    if (water != WaterReject::none && water != WaterReject::shallow) return;
    constexpr auto plugin = "B21_TalesFromAppalachia.esm";
    const auto* base = surface ? surface->GetObjectReference() : nullptr;
    const auto listed = [&](std::uint32_t id) {
        const auto* list = base ? b21tfa::forms::LookupForm<RE::BGSListForm>(id, plugin) : nullptr;
        return list && list->ContainsItem(base);
    };
    const std::int32_t entry = listed(0xFFF1C3) ? 3 : listed(0xFFF1C2) ? 1 : 2;
    auto* perk = b21tfa::forms::LookupForm<RE::BGSPerk>(0xFFF1C0, plugin);
    auto* game = RE::GameVM::GetSingleton();
    const auto vm = game ? game->GetVM() : nullptr;
    if (!perk || !vm) { spdlog::warn("water: collect perk FFF1C0 or VM unavailable"); return; }
    auto& policy = vm->GetObjectHandlePolicy();
    const auto handle = policy.GetHandleForObject(RE::BSScript::GetVMTypeID<RE::BGSPerk>(), perk);
    const RE::BSTThreadScrapFunction<bool(RE::BSScrapArray<RE::BSScript::Variable>&)> args{
        [surface, entry](auto& out) {
            out.resize(2);
            if (surface) RE::BSScript::PackVariable(out[0], surface);
            out[1] = entry;
            return true;
        }};
    const bool dispatched = handle != policy.EmptyHandle() &&
        vm->DispatchMethodCall(handle, "B21:B21_TFA_CollectWaterPerk", "CollectFromWater", args,
            RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor>{});
    spdlog::info("water: collect entry {} from {:08X} dispatched={}", entry, surface ? surface->GetFormID() : 0, dispatched);
}

void Dispatch(RE::PlayerCharacter& player, const Command& command)
{
    if (command.generation != generation) return;
    if (command.action == Action::start) { Open(player); return; }
    if (command.action == Action::collect) { Collect(player); return; }
    if (!active) return;
    switch (command.action) {
    case Action::select: Select(player); break;
    case Action::inspect:
        if (session.state == State::reward && reward && !InspectCatch(player, *reward))
            spdlog::warn("fishing: caught item is no longer available for inspection");
        break;
    case Action::stop: Stop(player, false, "exit input"); break;
    case Action::left:
    case Action::right:
        if (session.state == State::minigame) {
            (command.action == Action::left ? leftHeld : rightHeld) = command.x != 0;
            controls.Keyboard(leftHeld, rightHeld);
        } else if (session.state == State::waiting && command.x == 0 && !bait.empty()) {
            selectedBait = static_cast<std::uint32_t>((selectedBait + bait.size() +
                (command.action == Action::left ? -1 : 1)) % bait.size());
        }
        break;
    case Action::mouse:
        if (session.state == State::minigame) controls.Mouse(command.x, command.y);
        break;
    case Action::stick:
        if (session.state == State::minigame) controls.Stick(command.x, command.y);
        break;
    case Action::camera:
        if (!player.NotifyAnimationGraphImpl(RE::BSFixedString{"CycleCamera"}))
            spdlog::warn("fishing: camera cycle event rejected");
        break;
    default: break;
    }
}

void Tick(RE::PlayerCharacter* player, float seconds)
{
    if (!loaded || !data || !player || player != RE::PlayerCharacter::GetSingleton()) return;
    if (!originalGraph) OnGameLoaded();
    try {
        std::vector<Command> pending;
        std::vector<Animation> graph;
        {
            std::lock_guard lock(inputMutex);
            pending.swap(commands);
        }
        if (active) {
            const auto* reason = player->lifeState != 0 ? "player died" :
                player->IsInCombat() ? "player entered combat" : player->IsSwimming() ? "player started swimming" :
                player->parentCell != rig.Cell() ? "player changed cell" :
                !player->Get3D() && session.state != State::entering ? "player 3D unloaded" : nullptr;
            if (reason) { Stop(*player, true, reason); return; }
        }
        StopLoopSounds(*player, false);
        if (Paused()) {
            ResetControls();
            SetAvailable(false);
            return;
        }
        {
            std::lock_guard lock(inputMutex);
            graph.swap(animations);
        }
        for (const auto& command : pending) Dispatch(*player, command);
        UpdateAvailability(*player, seconds);
        if (!active) return;
        if (menu::TakeCloseRequest(generation)) { Stop(*player, true, "menu closed"); return; }
        if (session.state == State::entering) {
            transitionElapsed += seconds;
            entryComplete = rig.Enter(*player);
            if (transitionElapsed > 5.0f) throw std::runtime_error("Fishing furniture entry timed out");
        } else if (session.state == State::stopping) {
            transitionElapsed += seconds;
            if (!rig.OccupiesFurniture(*player) || transitionElapsed > 5.0f) { Finish(*player); return; }
        } else if (!rig.HasRod(*player) || (entryComplete && !rig.OccupiesFurniture(*player))) {
            Stop(*player, true, !rig.HasRod(*player) ? "rod no longer equipped" : "player left fishing furniture");
            return;
        }
        for (const auto& event : graph) {
            if (event.generation != generation) continue;
            if (session.state == State::entering && !entryComplete) continue;
            const auto before = session.state;
            session.Animation(event.name, random);
            if (!scene.Animation(event.name, *player)) throw std::runtime_error("Fishing rod attachment is missing");
            if (before != session.state) {
                spdlog::info("fishing: animation {} state {} -> {}", event.name,
                             static_cast<unsigned>(before), static_cast<unsigned>(session.state));
                if (session.state == State::waiting) RefreshBait(*player);
            }
        }
        Apply(*player, session.Advance(seconds, controls.input, random));
        scene.Advance(seconds, *player, session, controls.input);
        menu::Publish(Frame());
    } catch (const std::exception& error) {
        spdlog::error("fishing: {}", error.what());
        Finish(*player);
    }
}

void HandleMenuInput(RE::MenuControls* receiver, const RE::InputEvent* head)
{
    const bool fishing = active;
    const bool paused = Paused();
    {
        std::lock_guard lock(inputMutex);
        const auto queue = [&](Action action, float x = 0, float y = 0) {
            commands.push_back({generation.load(), action, x, y});
        };
        for (auto* event = head; event; event = event->next) {
            if (const auto* button = event->As<RE::ButtonEvent>()) {
                const auto key = button->GetBSButtonCode();
                if (hotkeys::Matches(*button, "Water") &&
                    (waterKeyHeld || (!fishing && !paused && Offered() && !button->disabled &&
                        gameplayinput::Available() && event->handled != RE::InputEvent::HANDLED_RESULT::kStop &&
                        button->QJustPressed()))) {
                    if (button->QJustPressed()) {
                        waterKeyHeld = true;
                        holdFired = false;
                        holdStart = std::chrono::steady_clock::now().time_since_epoch().count();
                    } else if (button->QReleased()) {
                        if (!holdFired && !fishing && !paused) queue(Action::collect);
                        waterKeyHeld = false;
                        holdStart = 0;
                    } else if (!holdFired && fishAvailable && button->QHeldDownSecs() >= kHoldSeconds) {
                        holdFired = true;
                        holdStart = 0;
                        queue(Action::start);
                    }
                    const_cast<RE::InputEvent*>(event)->handled = RE::InputEvent::HANDLED_RESULT::kStop;
                    continue;
                }
                if (fishing && paused) {
                    if (button->QReleased()) pausedButtons.erase(key);
                    else pausedButtons.insert(key);
                    continue;
                }
                if (fishing && pausedButtons.contains(key)) {
                    if (button->QReleased() || button->QJustPressed()) pausedButtons.erase(key);
                    if (!button->QJustPressed()) continue;
                }
                if (!fishing || paused) continue;
                if (hotkeys::Matches(*button, "FishLeft"))
                    queue(Action::left, button->QReleased() ? 0.0f : 1.0f);
                else if (hotkeys::Matches(*button, "FishRight"))
                    queue(Action::right, button->QReleased() ? 0.0f : 1.0f);
                else if (button->QReleased()) {
                    if (hotkeys::Matches(*button, "FishSelect")) queue(Action::select);
                    else if (hotkeys::Matches(*button, "FishCamera")) queue(Action::camera);
                    else if (hotkeys::Matches(*button, "FishInspect")) queue(Action::inspect);
                    else if (key == RE::BS_BUTTON_CODE::kTab || key == RE::BS_BUTTON_CODE::kBButton ||
                             key == RE::BS_BUTTON_CODE::kEscape) queue(Action::stop);
                    else if (key == RE::BS_BUTTON_CODE::kPrintScreen) receiver->QueueScreenshot();
                }
            } else if (fishing && !paused) {
                if (const auto* mouse = event->As<RE::MouseMoveEvent>())
                    queue(Action::mouse, static_cast<float>(mouse->mouseInputX), static_cast<float>(mouse->mouseInputY));
                else if (const auto* stick = event->As<RE::ThumbstickEvent>(); stick &&
                         stick->QIDCode() == RE::ThumbstickEvent::kLeft) queue(Action::stick, stick->xValue, stick->yValue);
            }
            if (fishing && !paused) const_cast<RE::InputEvent*>(event)->handled = RE::InputEvent::HANDLED_RESULT::kStop;
        }
    }
    originalMenuInput(receiver, fishing && !paused ? nullptr : head);
}

void HandlePlayerInput(RE::PlayerControls* receiver, const RE::InputEvent* head)
{
    if (!active) {
        // The water key is Reload/holster by default: unlink its events while the water prompt owns it.
        std::vector<std::pair<RE::InputEvent*, RE::InputEvent*>> unlinked;
        auto* first = const_cast<RE::InputEvent*>(head);
        if (Offered() || waterKeyHeld) {
            RE::InputEvent* previous{};
            for (auto* event = first; event; event = event->next) {
                const auto* button = event->As<RE::ButtonEvent>();
                if (!button || !hotkeys::Matches(*button, "Water")) { previous = event; continue; }
                unlinked.emplace_back(previous, event);
                if (previous) previous->next = event->next;
                else first = event->next;
            }
        }
        originalPlayerInput(receiver, first);
        for (auto it = unlinked.rbegin(); it != unlinked.rend(); ++it)
            if (it->first) it->first->next = it->second;
        return;
    }
    const auto previous = receiver->blockPlayerInput;
    receiver->blockPlayerInput = true;
    receiver->data.moveInputVec = {};
    receiver->data.lookInputVec = {};
    receiver->data.lookInputVecNormalized = {};
    originalPlayerInput(receiver, nullptr);
    receiver->blockPlayerInput = previous;
}

RE::BSEventNotifyControl Graph(RE::BSAnimationGraphManager* manager, const RE::BSAnimationGraphEvent& event,
                              RE::BSTEventSource<RE::BSAnimationGraphEvent>* source)
{
    if (active && event.holderID == reinterpret_cast<std::uintptr_t>(RE::PlayerCharacter::GetSingleton())) {
        const std::string_view name{event.tag.c_str()};
        const std::string_view payload{event.payload.c_str()};
        if (payload.starts_with("Fishing_Loop_")) {
            std::lock_guard lock(inputMutex);
            if (_stricmp(event.tag.c_str(), "SoundPlay") == 0 || _stricmp(event.tag.c_str(), "SoundPlayAt") == 0)
                fishingLoops.emplace(payload);
            // FO4 SoundStop looks up an exact tag; the clips' wildcard otherwise leaves loops playing.
            else if (_stricmp(event.tag.c_str(), "SoundStop") == 0 && payload == "Fishing_Loop_*") stopFishingLoops = true;
        }
        if (name == "idlechairsitting" || name == "furnitureIdleSlave" || name == "CastingIdle" ||
            name == "CatchIdle" || name == "CullBobber" || name == "UncullBobber" || name == "RetractBobber") {
            std::lock_guard lock(inputMutex);
            animations.push_back({generation.load(), std::string(name)});
        }
    }
    return originalGraph(manager, event, source);
}

}

void RolloverHints(FUSIONHUD_RolloverHintSink* sink)
{
    if (!available || active) return;
    const auto now = std::chrono::steady_clock::now().time_since_epoch();
    hudAskedAt = now.count();
    static std::string key, collect, fish;  // UI thread only; stays valid for the sink's copy
    key = hotkeys::HintName("Water");
    collect = i18n::Text("Collect");
    fish = i18n::Text("Fish");
    FUSIONHUD_RolloverHint hint{sizeof(hint), key.c_str(), collect.c_str(), -1.0f};
    sink->add(sink->host, &hint);
    if (!fishAvailable) return;
    const auto start = holdStart.load();
    const std::chrono::duration<float> held{std::chrono::steady_clock::duration{start ? now.count() - start : 0}};
    hint.label = fish.c_str();
    hint.progress = std::clamp(held.count() / kHoldSeconds, 0.0f, 1.0f);
    sink->add(sink->host, &hint);
}

bool BlocksHealing(int key)
{
    return active || ((Offered() || waterKeyHeld) && key != 0 && key == hotkeys::Key("Water"));
}

void Install()
{
    if (updateRegistered) return;
    try {
        std::vector<nlohmann::json> documents;
        for (auto& document : b21tfa::catalog::LoadDocuments("Fishing")) documents.push_back(std::move(document.json));
        if (documents.empty()) throw std::runtime_error("No fishing catalog documents for the active plugins");
        std::vector<nlohmann::json> regionLedger;
        for (auto& document : b21tfa::catalog::LoadDocuments("FishingRegions")) regionLedger.push_back(std::move(document.json));
        auto decoded = Catalog::Decode(documents);
        for (const auto& skipped : decoded.skipped) spdlog::warn("fishing: skipped {}", skipped);
        data = std::make_unique<GameData>(std::move(decoded), regionLedger);
        auto* menus = RE::MenuControls::GetSingleton();
        auto* playerControls = RE::PlayerControls::GetSingleton();
        if (!menus || !playerControls)
            throw std::runtime_error("Fishing input receivers are unavailable");
        menu::Register();
        fusionframework::player::OnUpdate(400, &Tick);
        updateRegistered = true;
        REL::Relocation<std::uintptr_t> menuTable{*reinterpret_cast<std::uintptr_t*>(menus)};
        originalMenuInput = reinterpret_cast<MenuInput>(menuTable.write_vfunc(0, &HandleMenuInput));
        REL::Relocation<std::uintptr_t> inputTable{*reinterpret_cast<std::uintptr_t*>(playerControls)};
        originalPlayerInput = reinterpret_cast<PlayerInput>(inputTable.write_vfunc(0, &HandlePlayerInput));
        published = data.get();
        spdlog::info("fishing: mapped catalog and input controller installed");
    } catch (const std::exception& error) {
        published = nullptr;
        data.reset();
        spdlog::warn("fishing unavailable: {}", error.what());
    }
}

void OnGameLoaded()
{
    Install();
    if (!data) return;
    auto* forms = RE::TESDataHandler::GetSingleton();
    auto* game = RE::GameVM::GetSingleton();
    const auto vm = game ? game->GetVM() : nullptr;
    auto* quest = forms ? b21tfa::forms::LookupForm<RE::TESQuest>(0x7B7338, "SeventySix.esm") : nullptr;
    if (!loaded && vm && quest) {
        auto& policy = vm->GetObjectHandlePolicy();
        const auto handle = policy.GetHandleForObject(RE::BSScript::GetVMTypeID<RE::TESQuest>(), quest);
        const RE::BSTThreadScrapFunction<bool(RE::BSScrapArray<RE::BSScript::Variable>&)> args{
            [](auto& out) { out.clear(); return true; }};
        if (handle != policy.EmptyHandle()) {
            const auto dispatched = vm->DispatchMethodCall(handle, "B21:B21_TFA_FishingQuestRuntime", "Resume", args,
                RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor>{});
            spdlog::info("fishing quests: Resume dispatch accepted={} quest={:08X}", dispatched, quest->GetFormID());
        } else {
            spdlog::warn("fishing quests: dialogue quest has no VM handle");
        }
    } else if (!loaded) {
        spdlog::warn("fishing quests: Resume unavailable; VM={} dialogue quest={}", bool(vm), quest != nullptr);
    }
    loaded = true;
    if (originalGraph) return;
    auto* player = RE::PlayerCharacter::GetSingleton();
    RE::BSTSmartPointer<RE::BSAnimationGraphManager> manager;
    if (!player || !player->GetAnimationGraphManagerImpl(manager) || !manager) return;
    REL::Relocation<std::uintptr_t> table{*reinterpret_cast<std::uintptr_t*>(manager.get())};
    originalGraph = reinterpret_cast<GraphProcess>(table.write_vfunc(1, &Graph));
}

std::optional<bool> WeatherHasKeyword(RE::TESWeather* weather, std::uint32_t keyword)
{
    const auto* rules = published.load();
    return rules ? std::optional<bool>{rules->WeatherHasKeyword(weather, keyword)} : std::nullopt;
}

void BeforeLoad()
{
    BeforeSave();
    loaded = false;
}

void BeforeSave()
{
    SetAvailable(false);
    if (auto* player = RE::PlayerCharacter::GetSingleton(); player && active) Stop(*player, true, "save or load requested");
    std::lock_guard lock(inputMutex);
    commands.clear();
    waterKeyHeld = false;
}

}
