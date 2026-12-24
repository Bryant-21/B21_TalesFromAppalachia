#include "pch.h"
#include "HotkeyCatalog.h"
#include "MenuRefs.h"
#include "CatalogReaderSupport.h"
#include "RealtimeVATS.h"
#include "GameplayInput.h"
#include "RealtimeVATSRules.h"

#include "GameIDs.h"
#include "TalesSettings.h"
#include "PerkCardDefense.h"
#include "PerkCardExtras.h"
#include "PerkCards.h"

#include "fusionframework/PlayerUpdate.h"
#include "fusionframework/Projectiles.h"

#include <atomic>
#include <chrono>
#include <fstream>
#include <mutex>
#include <random>

namespace b21tfa::realtimevats {
namespace {
using Weapon = RE::BGSObjectInstanceT<RE::TESObjectWEAP>;
using EntryPoint = RE::BGSEntryPoint::ENTRY_POINT;

// A session owns gameplay input under this name (gameplayinput::Available), as its HUD menu once did.
constexpr auto kMenu = "B21TFARealtimeVATS";
constexpr float kRefreshSeconds = 0.1F;
constexpr std::size_t kLineOfSightChecks = 4;
constexpr std::uint64_t kCriticalProjectile = 0x1000000, kAlwaysHitProjectile = 0x1000;
constexpr std::uint32_t kGravityProjectile = 0x20000;

// WeaponUtils::WeaponFiredEvent, as B21_CND registers it too.
struct WeaponFiredEvent {
    const Weapon* weapon;
    RE::NiPointer<RE::TESObjectREFR> shooter;
    const RE::BSTArray<RE::NiPointer<RE::Projectile>, RE::BSScrapArrayAllocator>* projectiles;
};
static_assert(sizeof(WeaponFiredEvent) == 0x18);

using ChanceFn = float (*)(RE::TESObjectREFR*, Weapon, const RE::BGSBodyPart*, float);
using RoundsFn = std::uint32_t (*)(Weapon);
using AdjustFn = float (*)(std::int32_t, float, bool, bool);
using AnglesFn = void (*)(const RE::NiPoint3&, float&, float&);
using ArcFn = float (*)(RE::NiPoint3, float, float, bool);
using SpendFn = void (*)();
using IncreaseFn = void (*)(float, bool);
using RegisterFn = void (*)(RE::BSTEventSink<WeaponFiredEvent>*);
using MenuInput = void (*)(RE::MenuControls*, const RE::InputEvent*);

ChanceFn chanceToHit{};
RoundsFn roundsToFire{};
AdjustFn adjustActionPoints{};
AnglesFn aimAngles{};
ArcFn projectileArc{};
SpendFn spendCritical{};
IncreaseFn increaseCritical{};
MenuInput originalMenuInput{};

struct Part {
    const RE::BGSBodyPart* source{};
    std::uint32_t limb{};
    std::string name;
    RE::NiPoint3 world;
    float chance{};
    float health{1};
};

struct Session {
    RE::ObjectRefHandle target;
    std::vector<Part> parts;
    std::size_t selected{};
    std::optional<std::uint32_t> limb;
    bool limbsUnlocked{};
    bool criticalArmed{};
    bool criticalReady{};
    float noTargetSeconds{};
    float refresh{};
    RE::NiPoint3 targetPosition;
    RE::NiPoint3 targetVelocity;
    bool trackingTarget{};
    std::uint32_t focusTarget{}, focusLimb{};
    unsigned consecutive{};
};

// Real-time hits carry no VATSCommand, so the last assisted limb stands in for the command's damage multiplier.
struct AssistedHit {
    std::uint32_t target{}, limb{};
    float damageMult{1};
    std::chrono::steady_clock::time_point fired{std::chrono::steady_clock::now()};
};
constexpr auto kAssistedHitWindow = std::chrono::seconds(2);
// Automatic weapons fire every frame; one warning per burst is enough.
constexpr auto kInsufficientSoundGap = std::chrono::milliseconds(750);
std::chrono::steady_clock::time_point insufficientSound{};

enum class Command { Toggle, Critical, NextPart, PreviousPart };

std::recursive_mutex mutex;
Session session;
std::optional<AssistedHit> assisted;
std::vector<Command> commands;
std::atomic_bool active{}, ready{}, pendingCritical{};
constexpr float kDrawWaitSeconds = 1.5F;
float drawWait{};
float missLimitDegrees{5};
// Legendary perks that pay VATS costs from another pool apply only to the shot's own AP check and debit.
thread_local bool spending{};
float labelAge{};
Catalog catalog;

float Setting(const char* name, float fallback)
{
    auto* settings = RE::GameSettingCollection::GetSingleton();
    const auto* setting = settings ? settings->GetSetting(name) : nullptr;
    return setting && setting->GetType() == RE::Setting::SETTING_TYPE::kFloat ? setting->GetFloat() : fallback;
}

// Some VATS tuning (e.g. fVATSProjectileMissLimitDeg:VATS) lives in Fallout4.ini, not in game settings.
float IniSetting(std::string_view key, float fallback)
{
    auto* collection = RE::INISettingCollection::GetSingleton();
    if (!collection) return fallback;
    for (auto* setting : collection->settings)
        if (setting && setting->GetKey() == key && setting->GetType() == RE::Setting::SETTING_TYPE::kFloat) return setting->GetFloat();
    return fallback;
}

float Random()
{
    thread_local std::mt19937 engine{std::random_device{}()};
    return std::generate_canonical<float, 24>(engine);
}

void Sound(const char* name) { RE::UIUtils::PlayMenuSound(name); }

std::optional<Weapon> EquippedWeapon(RE::PlayerCharacter& player)
{
    RE::BGSObjectInstance equipped{nullptr, nullptr};
    player.GetEquippedItem(&equipped, RE::BGSEquipIndex{0});
    auto* weapon = equipped.object ? equipped.object->As<RE::TESObjectWEAP>() : nullptr;
    if (!weapon) return std::nullopt;
    return Weapon{weapon, equipped.instanceData.get()};
}

const RE::TESObjectWEAP::InstanceData& Data(const Weapon& weapon)
{
    return weapon.instanceData ? static_cast<const RE::TESObjectWEAP::InstanceData&>(*weapon.instanceData) : static_cast<const RE::TESObjectWEAP*>(weapon.object)->weaponData;
}

bool Ranged(const Weapon& weapon)
{
    const auto& data = Data(weapon);
    return SupportedWeaponType(*data.type) && data.rangedData;
}

// Melee VATS needs the engine's lunge and is not steered here, so only guns and bows start a session.
std::optional<Weapon> RangedWeapon(RE::PlayerCharacter& player)
{
    auto weapon = EquippedWeapon(player);
    return weapon && Ranged(*weapon) ? weapon : std::nullopt;
}

bool CriticalAvailable(const RE::PlayerCharacter& player)
{
    return player.vatsCriticalCount > 0 || player.vatsCriticalCharge >= Setting("fVATSCriticalChargeLimit", 100);
}

// MenuOpenHandler opens VATS only with these user and other input events enabled.
bool VATSEnabled()
{
    const auto* manager = RE::BSInputEnableManager::GetSingleton();
    if (!manager) return true;
    const auto user = std::to_underlying(RE::UserEvents::USER_EVENT_FLAG::kFighting) |
        std::to_underlying(RE::UserEvents::USER_EVENT_FLAG::kVATS);
    const auto other = std::to_underlying(RE::OtherInputEvents::OTHER_EVENT_FLAG::kVATS);
    return InputEnabled(static_cast<std::uint32_t>(user), manager->cachedInputUserEventsFlags.underlying(),
               manager->forceEnableInputUserEventsFlags.underlying()) &&
        InputEnabled(static_cast<std::uint32_t>(other), manager->cachedOtherInputEventsFlags.underlying(),
            manager->forceOtherInputEventsFlags.underlying());
}

bool MenuBlocks()
{
    const auto* ui = RE::UI::GetSingleton();
    const auto* main = RE::Main::GetSingleton();
    auto* vats = RE::VATS::GetSingleton();
    return !gameplayinput::Available(active ? kMenu : nullptr) || !ui || !main || ui->menuMode > 0 || main->freezeTime || !main->gameActive || menurefs::IsOpen("VATSMenu") ||
        menurefs::IsOpen("LoadingMenu") || menurefs::IsOpen("WorkshopMenu") ||
        (vats && vats->mode != RE::VATS::VATS_MODE_ENUM::kNone);
}

std::optional<RE::NiPoint3> Project(const RE::NiPoint3& world)
{
    auto* camera = RE::Main::WorldRootCamera();
    float x{}, y{}, z{};
    if (!camera || !camera->WorldPtToScreenPt3(world, x, y, z, 0.00001F) || !std::isfinite(x) || !std::isfinite(y) || z < 0 ||
        x < 0 || x > 1 || y < 0 || y > 1) return std::nullopt;
    return RE::NiPoint3{x, 1 - y, z};
}

bool ClearLine(RE::PlayerCharacter& player, const RE::NiPoint3& from, const RE::NiPoint3& to)
{
    auto* cell = player.parentCell;
    if (!cell || !cell->GetbhkWorld()) return true;
    RE::bhkPickData pick;
    pick.SetStartEnd(from, to);
    pick.allowFailedPicks = false;
    pick.customCollideLayers =
        (1ULL << std::to_underlying(RE::COL_LAYER::kStatic)) | (1ULL << std::to_underlying(RE::COL_LAYER::kAnimStatic)) |
        (1ULL << std::to_underlying(RE::COL_LAYER::kTerrain)) | (1ULL << std::to_underlying(RE::COL_LAYER::kGround)) |
        (1ULL << std::to_underlying(RE::COL_LAYER::kTrees));
    (void)cell->Pick(pick);
    return pick.pickFailed || !pick.result.hitResult.val();
}

RE::NiPoint3 Eye()
{
    auto* camera = RE::Main::WorldRootCamera();
    return camera ? camera->world.translate : RE::NiPoint3{};
}

RE::NiAVObject* PartNode(RE::NiAVObject& root, const RE::BGSBodyPart& part)
{
    if (!part.targetName.empty()) if (auto* node = root.GetObjectByName(part.targetName)) return node;
    return part.nodeName.empty() ? nullptr : root.GetObjectByName(part.nodeName);
}

// ExtraRefractionProperty::fRefractionPower follows the BSExtraData header.
bool Refracted(const RE::Actor& actor)
{
    const auto* extra = actor.extraList ? actor.extraList->GetByType(RE::EXTRA_DATA_TYPE::kRefractionProperty) : nullptr;
    return extra && *reinterpret_cast<const float*>(reinterpret_cast<const std::byte*>(extra) + sizeof(RE::BSExtraData)) > 0;
}

// VATSMenuPrivate::IsValidVATSTarget has no next-gen id; these are its checks, minus the AI fade state.
bool Targetable(RE::PlayerCharacter& player, RE::Actor& actor)
{
    const auto distance = Setting("fVATSMaxEngageDistance", 5000);
    return &actor != &player && !actor.IsDead(false) && !actor.IsChild() && !actor.GetGhost() && !Refracted(actor) &&
        actor.Get3D() && actor.parentCell && actor.parentCell->IsAttached() && (actor.niFlags.flags & (1U << 26)) == 0 &&
        actor.GetPosition().GetDistance(player.GetPosition()) <= distance;
}

RE::Actor* TargetActor()
{
    auto reference = session.target.get();
    auto* actor = reference ? reference->As<RE::Actor>() : nullptr;
    return actor;
}

RE::Actor* FindTarget(RE::PlayerCharacter& player, std::uint32_t current)
{
    auto* processes = RE::ProcessLists::GetSingleton();
    if (!processes) return nullptr;
    std::vector<std::pair<TargetCandidate, RE::Actor*>> found;
    for (const auto& handle : processes->highActorHandles) {
        auto reference = handle.get();
        auto* actor = reference.get();
        if (!actor || !Targetable(player, *actor)) continue;
        const auto screen = Project(actor->Get3D()->worldBound.center);
        if (screen) found.push_back({{actor->GetHandle().get_handle(), screen->x, screen->y}, actor});
    }
    std::sort(found.begin(), found.end(), [](const auto& a, const auto& b) {
        return std::hypot(a.first.screenX - 0.5F, a.first.screenY - 0.5F) < std::hypot(b.first.screenX - 0.5F, b.first.screenY - 0.5F);
    });
    std::vector<TargetCandidate> visible;
    std::vector<RE::Actor*> actors;
    for (const auto& [candidate, actor] : found) {
        if (visible.size() == kLineOfSightChecks && candidate.handle != current) continue;
        bool picked{};
        if (!player.HasLOSToTarget(actor, &picked)) continue;
        visible.push_back(candidate);
        actors.push_back(actor);
    }
    const auto index = PickTarget(visible, current);
    return index ? actors[*index] : nullptr;
}

float ConcentratedBonus(RE::PlayerCharacter& player, const Weapon& weapon)
{
    RE::BGSObjectInstance instance{weapon.object, weapon.instanceData.get()};
    RE::TESObjectREFR* self = &player;
    float bonus{};
    RE::BGSEntryPoint::HandleEntryPoint(EntryPoint::kModVATSConcentratedFireBonus, &player, &instance, &self, &bonus);
    return std::isfinite(bonus) ? bonus : 0;
}

void Refresh(RE::PlayerCharacter& player, RE::Actor& target, const Weapon& weapon)
{
    auto* root = target.Get3D();
    auto* parts = target.GetBodyPartData();
    const auto concentrated = ConcentratedBonus(player, weapon);
    session.limbsUnlocked = LimbsUnlocked(perkcards::Active(), concentrated);
    const auto eye = Eye();
    const auto handle = target.GetHandle().get_handle();
    const auto minimum = Setting("fVATSChanceRaycastVisibilityMininmum", 0.5F);
    const auto maxChance = Setting("fVATSMaxChance", 95);
    std::vector<Part> next;
    std::vector<PartCandidate> candidates;
    for (std::uint32_t limb = 0; root && parts && limb < std::size(parts->partArray); ++limb) {
        const auto* part = parts->partArray[limb];
        auto* node = part && part->data.toHitChance ? PartNode(*root, *part) : nullptr;
        if (!node || node->GetAppCulled()) continue;
        const auto world = node->world.translate;
        const auto visibility = PartVisibility(ClearLine(player, eye, world), true, minimum);
        const auto engine = chanceToHit(&target, weapon, part, visibility);
        const unsigned consecutive = session.focusTarget == handle && session.focusLimb == limb ? session.consecutive : 0;
        Part entry{part, limb, part->partName.QString(), world, FinalChance(engine, concentrated, consecutive, maxChance)};
        if (const auto* value = part->data.actorValue) {
            const auto maximum = target.GetPermanentActorValue(*value);
            if (maximum > 0) entry.health = std::clamp(target.GetActorValue(*value) / maximum, 0.0F, 1.0F);
        }
        candidates.push_back({limb, entry.chance});
        next.push_back(std::move(entry));
    }
    const auto chosen = PickPart(candidates, session.limb, session.limbsUnlocked);
    if (!chosen) { session.parts.clear(); return; }
    if (!session.limbsUnlocked) next = {next[*chosen]};
    session.parts = std::move(next);
    session.selected = session.limbsUnlocked ? *chosen : 0;
    session.limb = session.parts[session.selected].limb;
}

void Track(RE::Actor& target, float delta)
{
    const auto position = target.GetPosition();
    if (session.trackingTarget && delta > 0) {
        const auto velocity = (position - session.targetPosition) / delta;
        if (std::isfinite(velocity.x) && std::isfinite(velocity.y) && std::isfinite(velocity.z)) session.targetVelocity = velocity;
    }
    session.targetPosition = position;
    session.trackingTarget = true;
    if (auto* root = target.Get3D()) for (auto& part : session.parts) if (auto* node = PartNode(*root, *part.source)) part.world = node->world.translate;
}

void End(const char* reason)
{
    if (!active.exchange(false)) return;
    session = {};
    pendingCritical = false;
    Sound("UIVATSExitSD");
    spdlog::info("real-time VATS: session ended ({})", reason);
}

// Why a VATS tap cannot start a session; such taps stay with stock VATS.
const char* StartBlocker(RE::PlayerCharacter& player)
{
    // Read per tap so the settings page switches modes without a restart; a running session ends normally.
    if (!settings::Load().GetBool("World", "bRealtimeVATS", false)) return "Realtime VATS is off in settings";
    if (MenuBlocks()) return "a menu or stock VATS is open";
    if (!VATSEnabled()) return "VATS input is disabled";
    if (!RangedWeapon(player)) return "no gun or bow equipped";
    return nullptr;
}

void Begin(RE::PlayerCharacter& player)
{
    if (const auto* reason = StartBlocker(player)) {
        spdlog::info("real-time VATS: not started ({})", reason);
        return;
    }
    // Like FO76, a tap with the weapon holstered draws it and then locks on.
    if (!player.GetWeaponMagicDrawn()) {
        player.DrawWeaponMagicHands(true);
        drawWait = kDrawWaitSeconds;
        return;
    }
    const auto weapon = RangedWeapon(player);
    auto* target = FindTarget(player, 0);
    if (!target) {
        Sound("UIVATSTargetLost");
        spdlog::info("real-time VATS: not started (no valid target on screen within {:.0f} units)",
            Setting("fVATSMaxEngageDistance", 5000));
        return;
    }
    session = {};
    session.target = target->GetHandle();
    Refresh(player, *target, *weapon);
    if (session.parts.empty()) {
        session = {};
        Sound("UIVATSTargetLost");
        spdlog::info("real-time VATS: not started ({:08X} has no targetable body part)", target->GetFormID());
        return;
    }
    session.criticalReady = CriticalAvailable(player);
    active = true;
    labelAge = 0;
    Sound("UIVATSEnterSD");
    spdlog::info("real-time VATS: session started on {:08X}", target->GetFormID());
}

void Advance(RE::PlayerCharacter& player, float delta)
{
    const auto weapon = RangedWeapon(player);
    Frame frame{.alive = !player.IsDead(false), .weaponDrawn = player.GetWeaponMagicDrawn(), .menuOpen = MenuBlocks(),
        .aiming = player.gunState == RE::GUN_STATE::kSighted || player.gunState == RE::GUN_STATE::kFireSighted,
        .supportedWeapon = weapon.has_value()};
    auto* target = TargetActor();
    session.refresh -= delta;
    if (frame.alive && !frame.menuOpen && weapon && session.refresh <= 0) {
        session.refresh = kRefreshSeconds;
        auto* best = FindTarget(player, target ? target->GetHandle().get_handle() : 0);
        if (best != target) {
            if (best) Sound("UIVATSSelectTargetSD");
            target = best;
            session.target = target ? target->GetHandle() : RE::ObjectRefHandle{};
            session.parts.clear();
            session.limb.reset();
            session.trackingTarget = false;
        }
        if (target) Refresh(player, *target, *weapon);
        const auto criticalReady = CriticalAvailable(player);
        if (criticalReady && !session.criticalReady) Sound("UIVATSCriticalAvailable");
        session.criticalReady = criticalReady;
    }
    frame.hasTarget = target && !session.parts.empty();
    session.noTargetSeconds = frame.hasTarget ? 0 : session.noTargetSeconds + delta;
    frame.secondsWithoutTarget = session.noTargetSeconds;
    if (target) Track(*target, delta);
    switch (ShouldExit(frame)) {
    case Exit::None: return;
    case Exit::Dead: End("player died"); return;
    case Exit::Holstered: End("weapon holstered"); return;
    case Exit::Menu: End("menu opened"); return;
    case Exit::Aiming: End("aiming down sights"); return;
    case Exit::UnsupportedWeapon: End("unsupported weapon"); return;
    case Exit::TargetLost: Sound("UIVATSTargetLost"); End("no target"); return;
    }
}

void Execute(RE::PlayerCharacter& player, Command command)
{
    if (command == Command::Toggle) {
        if (active) End("toggled off");
        else if (drawWait > 0) drawWait = 0;
        else Begin(player);
        return;
    }
    if (!active) return;
    if (command == Command::Critical) {
        if (session.criticalArmed || !CriticalAvailable(player)) return;
        session.criticalArmed = true;
        Sound("UIVATSCriticalExecuted");
        return;
    }
    if (!session.limbsUnlocked || session.parts.size() < 2) return;
    session.selected = CyclePart(session.parts.size(), session.selected, command == Command::NextPart ? 1 : -1);
    session.limb = session.parts[session.selected].limb;
    Sound("UIVATSSelectPartSD");
}

void Tick(RE::PlayerCharacter* player, float delta)
{
    if (!ready || !player || player != RE::PlayerCharacter::GetSingleton()) return;
    std::lock_guard lock(mutex);
    for (const auto command : std::exchange(commands, {})) Execute(*player, command);
    const auto seconds = std::isfinite(delta) ? std::clamp(delta, 0.0F, 0.25F) : 0.0F;
    if (drawWait > 0 && !active) {
        drawWait -= seconds;
        if (player->GetWeaponMagicDrawn()) {
            drawWait = 0;
            Begin(*player);
        } else if (drawWait <= 0) {
            spdlog::info("real-time VATS: not started (weapon was not drawn)");
        }
    }
    if (active) Advance(*player, seconds);
}

// PlayerControls' JumpHandler ignores the handled flag MenuControls sets, so a Jump press that arms a critical
// keeps the handler disabled until the input batch after its release.
bool jumpCaptured{}, jumpReleased{};
// One flick of the wheel sends several notches, which ran past the part aimed for.
constexpr auto kWheelStepGap = std::chrono::milliseconds(150);
std::chrono::steady_clock::time_point lastWheelStep;
std::optional<bool> jumpHandlerWasEnabled;

void HoldJump(bool hold)
{
    auto* controls = RE::PlayerControls::GetSingleton();
    auto* handler = controls ? controls->jumpHandler : nullptr;
    if (!handler) return;
    if (hold && !jumpHandlerWasEnabled) {
        jumpHandlerWasEnabled = handler->inputEventHandlingEnabled;
        handler->inputEventHandlingEnabled = false;
    } else if (!hold && jumpHandlerWasEnabled) {
        handler->inputEventHandlingEnabled = *std::exchange(jumpHandlerWasEnabled, std::nullopt);
    }
}

void HandleMenuInput(RE::MenuControls* receiver, const RE::InputEvent* head)
{
    if (ready) {
        std::lock_guard lock(mutex);
        if (std::exchange(jumpReleased, false)) HoldJump(false);
        const auto threshold = Setting("fVANSButtonHeldThreshold", 0.5F);
        for (auto* event = head; event; event = event->next) {
            const auto* button = event->As<RE::ButtonEvent>();
            if (!button || button->disabled) continue;
            const auto& name = button->QUserEvent();
            const auto consume = [&](std::optional<Command> command) {
                const_cast<RE::InputEvent*>(event)->handled = RE::InputEvent::HANDLED_RESULT::kStop;
                if (command) commands.push_back(*command);
            };
            // A short tap toggles the session; holding past the VANS threshold keeps the stock VANS menu,
            // and melee weapons keep stock VATS.
            if (name == "VATS") {
                if (!button->QReleased() || button->QHeldDownSecs() >= threshold) continue;
                if (active || drawWait > 0) consume(Command::Toggle);
                else if (const auto* reason = StartBlocker(*RE::PlayerCharacter::GetSingleton()))
                    spdlog::info("real-time VATS: tap left to stock VATS ({})", reason);
                else consume(Command::Toggle);
                continue;
            }
            if (name == "Jump") {
                const bool press = button->QJustPressed();
                if (press ? active && (session.criticalArmed || CriticalAvailable(*RE::PlayerCharacter::GetSingleton()))
                          : jumpCaptured) {
                    jumpCaptured = !button->QReleased();
                    jumpReleased = button->QReleased();
                    HoldJump(true);
                    consume(press ? std::optional(Command::Critical) : std::nullopt);
                }
                continue;
            }
            if (!active) continue;
            if (!session.limbsUnlocked) continue;
            const bool previous = hotkeys::Matches(*button, "VatsPreviousPart");
            if (!previous && !hotkeys::Matches(*button, "VatsNextPart")) continue;
            if (button->device == RE::INPUT_DEVICE::kMouse && button->QJustPressed()) {
                const auto now = std::chrono::steady_clock::now();
                if (now - lastWheelStep < kWheelStepGap) {
                    consume(std::nullopt);
                    continue;
                }
                lastWheelStep = now;
            }
            consume(button->QJustPressed() ? std::optional(previous ? Command::PreviousPart : Command::NextPart) : std::nullopt);
        }
    }
    originalMenuInput(receiver, head);
}

float ActionCost(RE::PlayerCharacter& player, RE::Actor& target, const Weapon& weapon)
{
    auto cost = adjustActionPoints(kRangedAttackAction, Data(weapon).attackActionPointCost, true, false);
    RE::BGSObjectInstance instance{weapon.object, weapon.instanceData.get()};
    RE::BGSObjectInstance targetInstance{&target, nullptr};
    RE::BGSEntryPoint::HandleEntryPoint(EntryPoint::kModVATSAttackAP, &player, &instance, &targetInstance, &cost);
    return ShotCost(cost, static_cast<int>(roundsToFire(weapon)));
}

float CriticalChargeReward(RE::PlayerCharacter& player, const Weapon& weapon)
{
    const auto* values = RE::ActorValue::GetSingleton();
    auto reward = CriticalReward(Setting("fVATSCriticalChargeBase", 5), player.GetActorValue(*values->luck),
        Setting("fVATSCriticalChargeMult", 1.5F), catalog.luckCriticalCurve, Data(weapon).criticalChargeBonus,
        Setting("fVATSCriticalChargeBonusMult", 1));
    RE::BGSEntryPoint::HandleEntryPoint(EntryPoint::kModVATSCriticalCharge, &player, &reward);
    return std::isfinite(reward) ? reward : 0;
}

void GrantCriticalCharge(RE::PlayerCharacter& player, const Weapon& weapon)
{
    const auto reward = CriticalChargeReward(player, weapon);
    RE::BGSObjectInstance instance{weapon.object, weapon.instanceData.get()};
    RE::TESObjectREFR* self = &player;
    float fill{};
    RE::BGSEntryPoint::HandleEntryPoint(EntryPoint::kSetVATSFillCritOnHit, &player, &instance, &self, &fill);
    increaseCritical(reward, fill > 0);
}

float ConcentratedDamageMult(RE::PlayerCharacter& player, unsigned previousActions)
{
    float mult = 1;
    RE::BGSEntryPoint::HandleEntryPoint(EntryPoint::kModVATSConcentratedFireDamageMult, &player, &mult);
    return ConcentratedDamage(mult, previousActions);
}

// Called once per shot from TESObjectWEAP::Fire, before the engine spreads and launches its projectiles.
void Steer(RE::ProjectileLaunchData& data)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!active || !player) return;
    if (data.shooter != player || !data.fromWeapon.object) {
        if (data.shooter == player) spdlog::info("real-time VATS: shot not steered (launch data has no weapon)");
        return;
    }
    const Weapon weapon = data.fromWeapon;
    if (!Ranged(weapon)) { spdlog::info("real-time VATS: shot not steered (weapon is not ranged)"); return; }
    std::unique_lock lock(mutex);
    auto* target = TargetActor();
    if (!target || target->IsDead(false) || session.parts.empty()) {
        spdlog::info("real-time VATS: shot not steered (no live target or part)");
        return;
    }
    const auto part = session.parts[session.selected];
    const auto cost = ActionCost(*player, *target, weapon);
    const auto* values = RE::ActorValue::GetSingleton();
    spending = true;
    const bool affordable = CanPay(player->GetActorValue(*values->actionPoints), cost);
    spending = false;
    if (!affordable) {
        spdlog::info("real-time VATS: shot not steered (AP {:.1f} < cost {:.1f})", player->GetActorValue(*values->actionPoints), cost);
        const auto now = std::chrono::steady_clock::now();
        if (now - insufficientSound > kInsufficientSoundGap) {
            insufficientSound = now;
            Sound("UIVATSInsufficientAP");
        }
        return;
    }
    const bool critical = session.criticalArmed && CriticalAvailable(*player);
    session.criticalArmed = false;
    const bool hit = critical || RollHits(part.chance, Random());
    const auto handle = target->GetHandle().get_handle();
    if (session.focusTarget == handle && session.focusLimb == part.limb) ++session.consecutive;
    else { session.focusTarget = handle; session.focusLimb = part.limb; session.consecutive = 1; }
    const auto previousActions = session.consecutive - 1;
    const auto velocity = session.targetVelocity;
    lock.unlock();

    spending = true;
    player->ModActorValue(RE::ACTOR_VALUE_MODIFIER::kDamage, *values->actionPoints, -cost);
    spending = false;
    if (critical) {
        spendCritical();
        pendingCritical = true;
    }
    auto* projectile = data.projectileBase;
    const RE::NiPoint3 aim = [&] {
        const auto led = LeadAim({data.origin.x, data.origin.y, data.origin.z}, {part.world.x, part.world.y, part.world.z},
            {velocity.x, velocity.y, velocity.z}, projectile ? projectile->data.speed : 0);
        return RE::NiPoint3{led.x, led.y, led.z};
    }();
    auto direction = aim - data.origin;
    // TESObjectWEAP::Fire marks every VATS shot always-hit, which skips the aim model's spread unless forced.
    data.alwaysHit = true;
    data.homingTarget = target;
    data.autoAim = false;
    if (hit) {
        const auto& instance = Data(weapon);
        const bool spread = instance.rangedData && instance.rangedData->numProjectiles > 1;
        data.targetLimb = static_cast<RE::BGSBodyPartDefs::LIMB_ENUM>(part.limb);
        data.forceConeOfFire = spread || instance.flags.any(RE::WEAPON_FLAGS::kAutomatic);
        data.coneOfFireRadiusMult = spread ? Setting("fVATSConeOfFireMultShotgun", 0.8F) : Setting("fVATSConeOfFireMult", 0.2F);
        if (!critical) GrantCriticalCharge(*player, weapon);
        const auto damage = ConcentratedDamageMult(*player, previousActions);
        std::lock_guard relock(mutex);
        assisted = AssistedHit{handle, part.limb, damage};
    } else {
        data.intentionalMiss = true;
        // FO4 grazes the Havok pose bound; the actor's object bounds are the closest box the plugin can read.
        const auto position = target->GetPosition();
        const auto low = position + target->GetBoundMin(), high = position + target->GetBoundMax();
        const auto missed = MissDirection({direction.x, direction.y, direction.z}, {aim.x, aim.y, aim.z},
            {std::min(low.x, high.x), std::min(low.y, high.y), std::min(low.z, high.z)},
            {std::max(low.x, high.x), std::max(low.y, high.y), std::max(low.z, high.z)}, missLimitDegrees);
        direction = {missed.x, missed.y, missed.z};
        perkdefense::OnRealtimeVATSMiss(CriticalChargeReward(*player, weapon));
    }
    aimAngles(direction, data.zAngle, data.xAngle);
    if (projectile && ((projectile->data.flags & kGravityProjectile) || projectile->data.gravity > 0))
        data.xAngle = -projectileArc(direction, projectile->data.speed,
            projectile->data.flags & kGravityProjectile ? 1.0F : projectile->data.gravity, false);
    perkextras::OnRealtimeVATSShot(handle, part.limb);
    spdlog::info("real-time VATS: shot steered at {:08X} {} ({:.0f}%, {}, cost {:.1f}, angles z {:.3f} x {:.3f})",
        target->GetFormID(), part.name, part.chance * 100, hit ? (critical ? "critical" : "hit") : "miss", cost, data.zAngle, data.xAngle);
}

// After FusionFramework's hand-casting aim (0), so a spell leaves the hand before it is steered.
bool SteerAim(RE::ProjectileLaunchData& data, bool aimed)
{
    if (aimed) Steer(data);
    return aimed;
}

class FiredSink final : public RE::BSTEventSink<WeaponFiredEvent> {
public:
    RE::BSEventNotifyControl ProcessEvent(const WeaponFiredEvent& fired, RE::BSTEventSource<WeaponFiredEvent>*) override
    {
        if (fired.shooter.get() != RE::PlayerCharacter::GetSingleton() || !pendingCritical.exchange(false) ||
            !fired.projectiles || fired.projectiles->empty()) return RE::BSEventNotifyControl::kContinue;
        for (const auto& projectile : *fired.projectiles) if (projectile) projectile->flags |= kCriticalProjectile;
        if (auto& first = (*fired.projectiles)[0]) first->flags |= kAlwaysHitProjectile;
        return RE::BSEventNotifyControl::kContinue;
    }
};
FiredSink firedSink;

template <class T>
T Function(REL::VariantID id) { return reinterpret_cast<T>(REL::Relocation<std::uintptr_t>{id}.address()); }

bool InstallHooks()
{
    if (!fusionframework::projectiles::AfterAim(100, &SteerAim)) return false;
    fusionframework::player::OnUpdate(420, &Tick);
    REL::Relocation<std::uintptr_t> menuTable{*reinterpret_cast<std::uintptr_t*>(RE::MenuControls::GetSingleton())};
    originalMenuInput = reinterpret_cast<MenuInput>(menuTable.write_vfunc(0, &HandleMenuInput));
    Function<RegisterFn>(ids::WeaponEvents::RegisterWeaponFiredEvent)(&firedSink);
    return true;
}

void LoadCatalog()
{
    try {
        const auto documents = b21tfa::catalog::KnownDocuments("RealtimeVATS", 1);
        if (documents.empty()) {
            spdlog::warn("real-time VATS: no RealtimeVATS catalog for the active plugins; critical charge uses FO4's Luck formula");
            return;
        }
        catalog = ParseCatalog(documents);
        spdlog::info("real-time VATS: FO76 Luck critical curve loaded ({} points)", catalog.luckCriticalCurve.size());
    } catch (const std::exception& error) {
        catalog = {};
        spdlog::warn("real-time VATS: catalog rejected ({}); critical charge uses FO4's Luck formula", error.what());
    }
}
}

void Install()
{
    if (ready) return;
    if (!RE::MenuControls::GetSingleton()) {
        spdlog::warn("real-time VATS: menu controls unavailable; vanilla VATS retained");
        return;
    }
    chanceToHit = Function<ChanceFn>(ids::RealtimeVATS::GetVATSChanceToHit);
    roundsToFire = Function<RoundsFn>(ids::RealtimeVATS::GetNumVATSRoundsToFire);
    adjustActionPoints = Function<AdjustFn>(ids::RealtimeVATS::AdjustActionPoints);
    aimAngles = Function<AnglesFn>(ids::RealtimeVATS::GetAimAnglesFromVector);
    projectileArc = Function<ArcFn>(ids::RealtimeVATS::FindAngleOfProjectile);
    spendCritical = Function<SpendFn>(ids::RealtimeVATS::SpendCriticalCharge);
    increaseCritical = Function<IncreaseFn>(ids::PerkDefense::IncreaseCriticalCharge);
    LoadCatalog();
    missLimitDegrees = IniSetting("fVATSProjectileMissLimitDeg:VATS", 5);
    if (!InstallHooks()) {
        spdlog::error("real-time VATS: projectile hook failed; vanilla VATS retained");
        return;
    }
    ready = true;
    spdlog::info("real-time VATS: installed; tap VATS to toggle, hold for VANS");
}

void BeforeLoad()
{
    std::lock_guard lock(mutex);
    commands.clear();
    drawWait = 0;
    assisted.reset();
    jumpCaptured = jumpReleased = false;
    HoldJump(false);
    End("game load");
}

bool SessionActive() { return active; }

std::optional<HudParts> AdvanceHUD(float delta, bool shown)
{
    if (!active) return std::nullopt;
    std::lock_guard lock(mutex);
    if (!active) return std::nullopt;
    labelAge += std::clamp(delta, 0.0F, 0.1F);
    if (!shown) return std::nullopt;
    HudParts hud;
    hud.look.age = labelAge;
    for (const auto& part : session.parts) {
        hud.look.parts.push_back({.name = part.name, .chance = static_cast<int>(std::lround(part.chance * 100)), .health = part.health});
        hud.points.push_back({part.world.x, part.world.y, part.world.z});
    }
    hud.look.selected = session.parts.empty() ? -1 : static_cast<int>(session.selected);
    hud.look.critical = session.criticalReady && !session.criticalArmed;
    return hud;
}

bool SpendingActionPoints() { return spending; }

void OnHit(RE::Actor* target, RE::HitData* hit)
{
    if (!ready || !target || !hit || hit->VATSCommand || hit->aggressor.get().get() != RE::PlayerCharacter::GetSingleton()) return;
    std::lock_guard lock(mutex);
    if (!assisted || std::chrono::steady_clock::now() - assisted->fired > kAssistedHitWindow ||
        assisted->target != target->GetHandle().get_handle() || assisted->limb != hit->damageLimb.underlying()) return;
    hit->healthDamage *= assisted->damageMult;
    hit->targetedLimbDamage *= assisted->damageMult;
}
}
