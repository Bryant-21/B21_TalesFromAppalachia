#include "pch.h"
#include "FormLookup.h"
#include "Raid.h"
#include "RaidRules.h"
#include "TalesSettings.h"
#include "LeveledLists.h"
#include "NpcStats.h"
#include "PapyrusCompat.h"

#include "RaidRewards.h"
#include "Teams.h"
#include "fusionframework/Task.h"

#include <RE/B/BGSQuestObjective.h>
#include <RE/D/DoorTeleportData.h>
#include <RE/E/ExtraTeleport.h>
#include <RE/T/TESQuestTarget.h>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <mutex>
#include <unordered_map>

namespace b21tfa::raid {
namespace {
using Clock = std::chrono::steady_clock;
using Args = RE::BSScrapArray<RE::BSScript::Variable>;
constexpr auto kPlugin = "SeventySix.esm";
constexpr auto kFallout4 = "Fallout4.esm";
constexpr auto kTales = "B21_TalesFromAppalachia.esm";
constexpr auto kScript = "B21:B21_TFA_RaidNative";
constexpr auto kController = "B21:B21_TFA_RaidController";
constexpr std::uint32_t kControllerQuest = 0xFFF170;
constexpr std::uint32_t kStandInBase = 0xFFF1A0;

// The damage gate writes these fields in place before the engine reads them.
static_assert(offsetof(RE::HitData, healthDamage) == 0x90);
static_assert(offsetof(RE::HitData, totalDamage) == 0x94);
static_assert(offsetof(RE::HitData, physicalDamage) == 0x98);
static_assert(offsetof(RE::HitData, targetedLimbDamage) == 0x9C);
static_assert(offsetof(RE::HitData, flags) == 0xC4);
static_assert(offsetof(RE::HitData, damageLimb) == 0xD0);

struct Point {
    RE::TESObjectCELL* cell{};
    RE::NiPoint3 position{};
    float yaw{};
    bool valid{};
};

struct StandInSlot {
    const StandIn* spec{};
    RE::ObjectRefHandle host;
    RE::ObjectRefHandle dummy;
    bool deathHandled{};
};

struct Active {
    const ModuleSpec* spec{};
    RE::TESQuest* quest{};
    std::vector<StandInSlot> standIns;
    std::array<bool, 8> thresholdsDone{};
};

struct GateRuntime {
    RE::TESFormID boss{};
    RE::BGSKeyword* vulnerableKeyword{};
    RE::BGSKeyword* dormantKeyword{};
    RE::ActorValueInfo* vulnerableAV{};
    RE::ActorValueInfo* weakAV{};
    std::uint32_t weakLimb{0xFFFFFFFF};
    float weakPercent{};
    RE::BSFixedString weakNode;
    std::string weakName;
    float radius{};
    float shieldMult{1};
};

std::recursive_mutex mutex;  // raid state; main thread + VM natives
std::mutex gateMutex;        // hit path snapshot
std::mutex overrideMutex;
std::mutex barMutex;
std::atomic_bool installed{}, raidActive{}, gateArmed{}, stalkerArmed{};
std::atomic_uint64_t generation{};
// The generation a queued tick was armed in: a load in between drops that tick.
std::atomic_uint64_t tickGeneration{};
Settings settings;
RE::TESQuest* master{};
RE::BGSLocation* instance{};
RE::ObjectRefHandle exitMarker, checkpoint;
Point arrival;
Active active;
GateRuntime gate;
float stalkerCap{0.6F};
RE::TESNPC* stalkerBase{};
RE::TESNPC* standInBase{};
std::unordered_map<RE::TESFormID, float> overrides;
std::vector<EncounterBar> bars;
std::vector<std::int32_t> lastGrantCounts;
Clock::time_point recoveringUntil{};
Clock::time_point lastRepair{};
RE::TESNPC* eyebotBase{};
std::array<std::optional<float>, kSoloGlobals.size()> recordGlobals{};
std::array<std::optional<float>, kGuardianScaledGlobals.size()> recordGuardianGlobals{};

template <class T>
T* Lookup(std::uint32_t id, const char* plugin = kPlugin)
{
    auto* data = RE::TESDataHandler::GetSingleton();
    auto* form = data && id ? b21tfa::forms::LookupForm(id, plugin) : nullptr;
    return form ? form->As<T>() : nullptr;
}

Settings LoadSettings()
{
    const auto ini = settings::Load();
    Settings s;
    s.enabled = ini.GetBool("Raids", "bEnabled", s.enabled);
    s.wipeRecovery = ini.GetBool("Raids", "bWipeRecovery", s.wipeRecovery);
    s.xpScale = static_cast<float>(ini.GetFloat("Raids", "fXPScale", s.xpScale));
    s.guardianHealthMult = static_cast<float>(ini.GetFloat("Raids", "fGuardianHealthMult", s.guardianHealthMult));
    s.guardianShieldDamageMult = static_cast<float>(ini.GetFloat("Raids", "fGuardianShieldDamageMult", s.guardianShieldDamageMult));
    s.circuitHealthMult = static_cast<float>(ini.GetFloat("Raids", "fCircuitHealthMult", s.circuitHealthMult));
    s.drillHealthMult = static_cast<float>(ini.GetFloat("Raids", "fDrillHealthMult", s.drillHealthMult));
    s.squadHealthMult = static_cast<float>(ini.GetFloat("Raids", "fSquadHealthMult", s.squadHealthMult));
    s.generatorHealthMult = static_cast<float>(ini.GetFloat("Raids", "fGeneratorHealthMult", s.generatorHealthMult));
    s.terrorHealthMult = static_cast<float>(ini.GetFloat("Raids", "fTerrorHealthMult", s.terrorHealthMult));
    s.capStalkerDamage = ini.GetBool("Raids", "bCapStalkerDamage", s.capStalkerDamage);
    s.stalkerDamageCap = static_cast<float>(ini.GetFloat("Raids", "fStalkerDamageCap", s.stalkerDamageCap));
    for (std::size_t i = 0; i < kSoloGlobals.size(); ++i)
        s.soloGlobals[i] = static_cast<float>(ini.GetFloat("Raids", kSoloGlobals[i].key, s.soloGlobals[i]));
    return Clamp(s);
}

const RE::ActorValueInfo* Health()
{
    const auto* values = RE::ActorValue::GetSingleton();
    return values ? values->health : nullptr;
}

void BindObjectivePlayer()
{
    auto* quest = Lookup<RE::TESQuest>(forms::kMaster);
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!quest || !player) return;
    constexpr std::array<std::pair<std::uint16_t, std::uint32_t>, 5> keywords{{
        {10, 0x79A0A5}, {20, 0x797D13}, {30, 0x7A76DD}, {50, 0x7981E2}, {60, 0x7A76DE}}};
    std::size_t changed{};
    for (auto* objective : quest->objectives) {
        if (!objective) continue;
        for (const auto& [explore, keywordID] : keywords) {
            if (objective->index != explore && objective->index != explore + 5) continue;
            auto* keyword = Lookup<RE::BGSKeyword>(keywordID);
            if (!keyword) continue;
            for (std::uint32_t i = 0; i < objective->numTargets; ++i) {
                auto* target = objective->targets[i];
                if (!target) continue;
                for (auto* item = target->conditions.head; item; item = item->next) {
                    auto& data = item->data;
                    if (data.object != RE::CONDITIONITEMOBJECT::kTarget || data.aliasParams || data.packDataParams ||
                        data.functionData.function != RE::SCRIPT_OUTPUT::kScript_HasKeyword || data.functionData.param[0] != keyword) continue;
                    // FO4 quest markers supply the objective ref as Subject and leave Target empty.
                    data.object = RE::CONDITIONITEMOBJECT::kRef;
                    data.runOnRef = player->GetHandle();
                    ++changed;
                }
            }
        }
    }
    if (changed) spdlog::info("raid: bound {} objective marker conditions to the player", changed);
}

bool Running(const RE::TESQuest* quest)
{
    return quest && (quest->data.flags & static_cast<std::uint16_t>(RE::QuestFlag::kEnabled));
}

bool StageDone(RE::TESQuest* quest, std::uint16_t stage)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!quest || !player) return false;
    RE::TESConditionItem condition{};
    condition.data.value = 1;
    condition.data.functionData.function = RE::SCRIPT_OUTPUT::kScript_GetStageDone;
    condition.data.functionData.param[0] = quest;
    condition.data.functionData.param[1] = reinterpret_cast<void*>(static_cast<std::uintptr_t>(stage));
    return condition.IsTrue(player, player);
}

bool HasKeyword(RE::TESObjectREFR* ref, RE::BGSKeyword* keyword)
{
    if (!ref || !keyword) return false;
    RE::TESConditionItem condition{};
    condition.data.value = 1;
    condition.data.functionData.function = RE::SCRIPT_OUTPUT::kScript_HasKeyword;
    condition.data.functionData.param[0] = keyword;
    return condition.IsTrue(ref, ref);
}

bool HasPerk(RE::TESObjectREFR* ref, RE::BGSPerk* perk)
{
    if (!ref || !perk) return false;
    RE::TESConditionItem condition{};
    condition.data.value = 1;
    condition.data.functionData.function = RE::SCRIPT_OUTPUT::kScript_HasPerk;
    condition.data.functionData.param[0] = perk;
    return condition.IsTrue(ref, ref);
}

// Written at BeginRaid (ini override or record value) and restored at EndRaid, so the solo
// tuning never leaks outside a run.
void ApplySoloGlobals(bool raid)
{
    for (std::size_t i = 0; i < kSoloGlobals.size(); ++i) {
        auto* global = Lookup<RE::TESGlobal>(kSoloGlobals[i].global);
        if (!global || !recordGlobals[i]) continue;
        global->value = raid ? SoloGlobalValue(*recordGlobals[i], settings.soloGlobals[i], kSoloGlobals[i]) : *recordGlobals[i];
    }
    for (std::size_t i = 0; i < kGuardianScaledGlobals.size(); ++i) {
        auto* global = Lookup<RE::TESGlobal>(kGuardianScaledGlobals[i]);
        if (!global || !recordGuardianGlobals[i]) continue;
        global->value = *recordGuardianGlobals[i] * (raid ? settings.guardianHealthMult : 1.0F);
    }
}

RE::TESObjectREFR* Resolve(const Target& target, RE::TESQuest* quest)
{
    if (target.kind == TargetKind::Ref) return Lookup<RE::TESObjectREFR>(target.id);
    if (!quest || !Running(quest)) return nullptr;
    const auto handle = quest->GetAliasedRef(target.id);
    return handle.get().get();
}

RE::Actor* ResolveActor(const Target& target, RE::TESQuest* quest)
{
    auto* ref = Resolve(target, quest);
    return ref ? ref->As<RE::Actor>() : nullptr;
}

float MaximumHealth(RE::Actor* actor)
{
    const auto* health = Health();
    if (!actor || !health) return 0;
    return actor->GetActorValue(*health) - actor->GetModifier(RE::ACTOR_VALUE_MODIFIER::kDamage, *health);
}

// The base's FO76 PRPS health, or 0.
float RecordHealth(RE::Actor* actor)
{
    const auto* health = Health();
    const RE::BGSPropertySheet* sheet = actor ? actor->GetNPC() : nullptr;
    if (sheet && health && sheet->properties)
        for (const auto& entry : *sheet->properties)
            if (entry.first == health && entry.second.f > 0) return entry.second.f;
    return 0;
}

// Source (FO76 PRPS) health: the value the solo scaling uses, independent of the int16 auto-calc wrap.
float SourceHealth(RE::Actor* actor)
{
    if (const auto curve = actor ? npcstats::BaseHealth(*actor) : std::nullopt) return *curve;
    if (const auto record = RecordHealth(actor); record > 0) return record;
    const auto* health = Health();
    return actor && health ? actor->GetPermanentActorValue(*health) : 0;
}

// Overrides ApplySoloGlobals' multiplier once the Guardian's solo health is known; EndRaid restores the records.
void ScaleComponentDamage(float soloHealth, float recordHealth)
{
    for (std::size_t i = 0; i < kGuardianScaledGlobals.size(); ++i) {
        auto* global = Lookup<RE::TESGlobal>(kGuardianScaledGlobals[i]);
        if (!global || !recordGuardianGlobals[i]) continue;
        global->value = ComponentDamage(*recordGuardianGlobals[i], soloHealth, recordHealth, settings.guardianHealthMult);
        spdlog::info("raid: circuit damage {:06X} = {}", kGuardianScaledGlobals[i], global->value);
    }
}

void Heal(RE::Actor& actor)
{
    const auto* health = Health();
    if (!health) return;
    const auto missing = actor.GetPermanentActorValue(*health) - actor.GetActorValue(*health);
    if (std::isfinite(missing) && missing > 0) actor.RestoreActorValue(*health, missing);
}

RE::TESQuest* Controller() { return Lookup<RE::TESQuest>(kControllerQuest, kTales); }

template <class Pack>
bool Dispatch(RE::TESForm* target, std::uint32_t type, const char* script, const char* method, Pack&& pack)
{
    auto* game = RE::GameVM::GetSingleton();
    const auto vm = game ? game->GetVM() : nullptr;
    if (!vm || !target) return false;
    auto& policy = vm->GetObjectHandlePolicy();
    const auto handle = policy.GetHandleForObject(type, target);
    if (handle == policy.EmptyHandle()) return false;
    std::vector<RE::BSScript::Variable> values;
    if (!pack(*vm, values)) return false;
    return vm->DispatchMethodCall(handle, script, method,
        [values = std::move(values)](Args& out) {
            out.resize(static_cast<std::uint32_t>(values.size()));
            for (std::size_t i = 0; i < values.size(); ++i) out[static_cast<std::uint32_t>(i)] = values[i];
            return true;
        }, RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor>{});
}

void NotifyController(const char* method, RE::TESQuest* module)
{
    auto* controller = Controller();
    const bool sent = Dispatch(controller, RE::BSScript::GetVMTypeID<RE::TESQuest>(), kController, method,
        [module](RE::BSScript::IVirtualMachine& vm, std::vector<RE::BSScript::Variable>& values) {
            if (!module) return true;
            values.resize(1);
            return papyrus::PackForm(vm, RE::BSScript::GetVMTypeID<RE::TESQuest>(), module, values[0]);
        });
    if (!sent) spdlog::warn("raid: {}.{} not dispatched (controller {})", kController, method, controller ? "found" : "missing");
}

void SetStage(RE::TESQuest* quest, std::uint16_t stage)
{
    const bool sent = Dispatch(quest, RE::BSScript::GetVMTypeID<RE::TESQuest>(), "Quest", "SetStage",
        [stage](RE::BSScript::IVirtualMachine&, std::vector<RE::BSScript::Variable>& values) {
            values.resize(1);
            values[0] = static_cast<std::int32_t>(stage);
            return true;
        });
    spdlog::info("raid: {:08X} SetStage({}) {}", quest ? quest->GetFormID() : 0, stage, sent ? "queued" : "rejected");
}

bool Inside(RE::PlayerCharacter& player)
{
    for (auto* location = player.GetCurrentLocation(); location && instance; location = location->parentLoc)
        if (location == instance) return true;
    auto* cell = player.GetParentCell();
    return cell && cell == Lookup<RE::TESObjectCELL>(forms::kInstanceCell);
}

Point At(RE::TESObjectREFR* ref)
{
    auto* cell = ref && !ref->IsDeleted() ? ref->GetSaveParentCell() : nullptr;
    if (!cell) return {};
    return {cell, ref->GetPosition(), ref->data.angle.z, true};
}

Point Checkpoint()
{
    const auto explicitPoint = At(checkpoint.get().get());
    Point aliasPoint;
    if (master && Running(master)) {
        const auto handle = master->GetAliasedRef(forms::kMasterCheckpointAlias);
        aliasPoint = At(handle.get().get());
    }
    switch (PickCheckpoint(explicitPoint.valid, aliasPoint.valid, arrival.valid)) {
    case CheckpointSource::Explicit: return explicitPoint;
    case CheckpointSource::MasterAlias: return aliasPoint;
    case CheckpointSource::Arrival: return arrival;
    case CheckpointSource::None: break;
    }
    return {};
}

bool Position(const Point& point)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player || !point.valid || player->queuedTargetLoc.isValid) return false;
    auto& target = player->queuedTargetLoc;
    target = {};
    target.interior = point.cell->IsInterior() ? point.cell : nullptr;
    target.world = point.cell->IsInterior() ? nullptr : point.cell->worldSpace;
    target.location = point.position;
    target.angle = {0, 0, point.yaw};
    target.allowAutoSave = false;
    target.isValid = true;
    teams::ExpectArrival();
    // The engine consumes this outside F4SE's task lock; calling it here deadlocks loading jobs.
    return true;
}

void Delete(RE::TESObjectREFR* ref)
{
    if (!ref) return;
    ref->Disable();
    ref->SetWantsDelete(true);
    ref->MarkAsDeleted();
}

RE::TESObjectREFR* SpawnStandIn(RE::TESObjectREFR& host, float health)
{
    auto* data = RE::TESDataHandler::GetSingleton();
    auto* cell = host.GetParentCell();
    if (!data || !standInBase || !cell || !cell->IsAttached()) return nullptr;
    RE::NEW_REFR_DATA request;
    request.object = standInBase;
    request.interior = cell->IsInterior() ? cell : nullptr;
    request.world = cell->IsInterior() ? nullptr : cell->worldSpace;
    request.location = host.GetPosition();
    request.direction = host.data.angle;
    request.initiallyDisabled = true;
    const auto created = data->CreateReferenceAtLocation(request).get();
    auto* actor = created ? created->As<RE::Actor>() : nullptr;
    if (!actor) { Delete(created.get()); return nullptr; }
    if (const auto* value = Health()) {
        actor->SetBaseActorValue(*value, health);
        Heal(*actor);
    }
    actor->Enable(false);
    return actor;
}

// Stand-ins left in the save by an earlier session are deleted, never adopted: their health and
// slot bookkeeping were not saved.
void RemoveStrayStandIns(RE::TESObjectREFR& host)
{
    auto* tes = RE::TES::GetSingleton();
    if (!tes || !standInBase) return;
    std::vector<RE::TESObjectREFR*> strays;
    tes->ForEachReferenceInRange(&host, 128.0F, [&](RE::TESObjectREFR* ref) {
        if (ref && ref->GetObjectReference() == standInBase && !ref->IsDeleted()) strays.push_back(ref);
        return RE::BSContainer::ForEachResult::kContinue;
    });
    for (auto* ref : strays) Delete(ref);
}

void ArmGate(const GateSpec& spec, RE::TESQuest* quest)
{
    GateRuntime next;
    auto* boss = ResolveActor(spec.boss, quest);
    next.weakAV = Lookup<RE::ActorValueInfo>(spec.weakPartAV, kFallout4);
    next.vulnerableKeyword = Lookup<RE::BGSKeyword>(spec.vulnerableKeyword);
    next.dormantKeyword = Lookup<RE::BGSKeyword>(spec.dormantKeyword);
    next.vulnerableAV = Lookup<RE::ActorValueInfo>(spec.vulnerableAV);
    next.radius = spec.explosionRadius;
    next.shieldMult = settings.guardianShieldDamageMult;
    auto* parts = boss ? boss->GetBodyPartData() : nullptr;
    if (parts && next.weakAV) {
        for (std::uint32_t i = 0; i < std::size(parts->partArray); ++i) {
            const auto* part = parts->partArray[i];
            if (!part || part->data.actorValue != next.weakAV) continue;
            next.weakLimb = i;
            next.weakPercent = part->data.healthPercent;
            next.weakNode = part->nodeName;
            next.weakName = part->partName.c_str() ? part->partName.c_str() : "";
            break;
        }
    }
    if (!boss || next.weakLimb == 0xFFFFFFFF || !next.vulnerableKeyword) {
        spdlog::error("raid: damage gate unavailable (boss {}, weak part {}, keyword {})", boss != nullptr,
            next.weakLimb != 0xFFFFFFFF, next.vulnerableKeyword != nullptr);
        return;
    }
    next.boss = boss->GetFormID();
    spdlog::info("raid: damage gate armed on {:08X}, weak limb {} ({}%, node {})", next.boss, next.weakLimb,
        next.weakPercent, next.weakNode.c_str());
    std::lock_guard lock(gateMutex);
    gate = std::move(next);
    gateArmed = true;
}

void Disarm()
{
    gateArmed = false;
    std::lock_guard lock(gateMutex);
    gate = {};
}

void ApplyOverride(RE::Actor& actor, float value)
{
    const auto* health = Health();
    if (!health) return;
    if (std::abs(actor.GetBaseActorValue(*health) - value) > 0.5F) actor.SetBaseActorValue(*health, value);
}

void DeactivateLocked()
{
    for (auto& slot : active.standIns) Delete(slot.dummy.get().get());
    if (active.spec) spdlog::info("raid: {} deactivated", active.spec->name);
    active = {};
    Disarm();
    std::lock_guard lock(barMutex);
    bars.clear();
}

// touchWorld is false before a load: the refs belong to the session being left, and strays are
// removed on the next activation instead.
void ClearRaidLocked(bool touchWorld)
{
    if (touchWorld) DeactivateLocked();
    else {
        active = {};
        Disarm();
        std::lock_guard lock(barMutex);
        bars.clear();
    }
    raidActive = false;
    stalkerArmed = false;
    master = nullptr;
    instance = nullptr;
    exitMarker = {};
    checkpoint = {};
    arrival = {};
    recoveringUntil = {};
    std::lock_guard lock(overrideMutex);
    overrides.clear();
}

void RefreshBars()
{
    std::vector<EncounterBar> next;
    const auto* health = Health();
    if (active.spec && health) {
        std::uint32_t index{};
        for (const auto& spec : active.spec->bars) {
            auto* actor = ResolveActor(spec.target, active.quest);
            BarSample sample{actor && !actor->IsDisabled() && !actor->IsDeleted(), actor && actor->IsDead(false), 0, 0};
            if (actor && spec.value == BarValue::Health) {
                sample.current = actor->GetActorValue(*health);
                sample.maximum = MaximumHealth(actor);
            } else if (auto* av = actor ? Lookup<RE::ActorValueInfo>(spec.av, kFallout4) : nullptr) {
                sample.current = actor->GetActorValue(*av);
            }
            const auto fraction = BarFraction(spec.value, spec.maximum, sample);
            ++index;
            if (!fraction || next.size() >= kMaxBars) continue;
            const bool shielded = spec.shieldPerk && HasPerk(actor, Lookup<RE::BGSPerk>(spec.shieldPerk));
            std::string name = BarName(actor->GetDisplayFullName() ? actor->GetDisplayFullName() : "", shielded);
            if (spec.label == BarLabel::WeakPart) {
                std::lock_guard lock(gateMutex);
                if (!gate.weakName.empty()) name = gate.weakName;
            }
            // A health row keeps the actor's own id so the HUD's targeted-boss bar is not drawn twice.
            const auto id = spec.value == BarValue::Health ? actor->GetFormID() : actor->GetFormID() ^ (index << 28);
            next.push_back({id, std::move(name), *fraction, spec.friendly});
        }
    }
    std::lock_guard lock(barMutex);
    bars = std::move(next);
}

void Thresholds()
{
    const auto& rows = active.spec->thresholds;
    if (rows.empty()) return;
    auto* actor = ResolveActor(active.spec->thresholdActor, active.quest);
    const auto* health = Health();
    if (!actor || !health || actor->IsDead(false) || actor->IsDisabled()) return;
    const auto fraction = HealthFraction(actor->GetActorValue(*health), MaximumHealth(actor));
    if (!fraction) return;
    const auto count = std::min(rows.size(), active.thresholdsDone.size());
    for (const auto stage : CrossedStages(*fraction, rows.first(count), std::span<const bool>(active.thresholdsDone.data(), count))) {
        for (std::size_t i = 0; i < count; ++i) if (rows[i].stage == stage) active.thresholdsDone[i] = true;
        if (!StageDone(active.quest, stage)) SetStage(active.quest, stage);
    }
}

void StandIns()
{
    for (auto& slot : active.standIns) {
        auto* host = slot.host.get().get();
        if (!host) continue;
        auto dummyPtr = slot.dummy.get();
        auto* dummy = dummyPtr ? dummyPtr->As<RE::Actor>() : nullptr;
        const StandInState state{!host->IsDisabled() && !host->IsDeleted(), dummy && !dummy->IsDeleted(),
            dummy && dummy->IsDead(false), slot.deathHandled};
        switch (DecideStandIn(state)) {
        case StandInAction::Spawn:
            if (auto* created = SpawnStandIn(*host, ScaledHealth(slot.spec->baseHealth, Multiplier(settings, slot.spec->scale))))
                slot.dummy = created->GetHandle();
            break;
        case StandInAction::Destroyed:
            slot.deathHandled = true;
            host->Disable();
            spdlog::info("raid: stand-in for {:08X} destroyed", host->GetFormID());
            if (slot.spec->stage && !StageDone(active.quest, slot.spec->stage)) SetStage(active.quest, slot.spec->stage);
            break;
        case StandInAction::Respawn:
            Delete(dummy);
            slot.dummy = {};
            slot.deathHandled = false;
            break;
        case StandInAction::None: break;
        }
    }
}

// Enc04: each living eyebot whose unkeyed linked ref is a generator host heals that host's stand-in
// by RepairAmountPercentage x max health every RepairTickInterval (BACUP sets the link).
void EyebotRepairs()
{
    const auto* health = Health();
    auto* tes = RE::TES::GetSingleton();
    auto* fraction = Lookup<RE::TESGlobal>(forms::kRepairFractionGlobal);
    auto* interval = Lookup<RE::TESGlobal>(forms::kRepairIntervalGlobal);
    const auto now = Clock::now();
    if (!health || !tes || !eyebotBase || !fraction || !interval ||
        !RepairDue(std::chrono::duration<float>(now - lastRepair).count(), interval->value)) return;
    lastRepair = now;
    for (auto& slot : active.standIns) {
        auto* host = slot.host.get().get();
        const auto dummyPtr = slot.dummy.get();
        auto* dummy = dummyPtr ? dummyPtr->As<RE::Actor>() : nullptr;
        if (!host || host->IsDisabled() || !dummy || dummy->IsDead(false)) continue;
        int eyebots{};
        tes->ForEachReferenceInRange(host, forms::kEyebotLinkRadius, [&](RE::TESObjectREFR* ref) {
            auto* bot = ref ? ref->As<RE::Actor>() : nullptr;
            if (bot && bot->GetObjectReference() == eyebotBase && !bot->IsDead(false) && !bot->IsDisabled() &&
                bot->GetLinkedRef(nullptr) == host) ++eyebots;
            return RE::BSContainer::ForEachResult::kContinue;
        });
        const auto amount = RepairAmount(fraction->value, dummy->GetPermanentActorValue(*health), eyebots);
        if (amount > 0) dummy->RestoreActorValue(*health, amount);
    }
}

void Tick()
{
    std::lock_guard lock(mutex);
    if (!raidActive) return;
    {
        std::lock_guard overrideLock(overrideMutex);
        for (const auto& [id, value] : overrides)
            if (auto* actor = RE::TESForm::GetFormByID<RE::Actor>(id); actor && !actor->IsDead(false)) ApplyOverride(*actor, value);
    }
    if (!active.spec) {
        std::lock_guard barLock(barMutex);
        bars.clear();
        return;
    }
    Thresholds();
    StandIns();
    if (active.spec->eyebotRepair) EyebotRepairs();
    RefreshBars();
}

bool IsAvailable(std::monostate) { return installed && LoadSettings().enabled; }

bool TeleportToDoorArrival(std::monostate, RE::TESObjectREFR* door)
{
    auto* extra = door && door->extraList ? door->extraList->GetByType<RE::ExtraTeleport>() : nullptr;
    auto* teleport = extra ? extra->teleportData : nullptr;
    const auto linked = teleport ? teleport->linkedDoor.get() : RE::NiPointer<RE::TESObjectREFR>{};
    auto* cell = linked ? linked->GetSaveParentCell() : nullptr;
    if (!installed || !cell) {
        spdlog::warn("raid: door {:08X} has no usable teleport", door ? door->GetFormID() : 0);
        return false;
    }
    const Point point{cell, teleport->position, teleport->rotation.z, true};
    auto* tasks = F4SE::GetTaskInterface();
    if (!tasks) return false;
    const auto epoch = generation.load();
    tasks->AddTask([point, epoch, doorID = door->GetFormID()] {
        if (epoch != generation) return;
        if (!Position(point)) {
            spdlog::warn("raid: arrival refused through {:08X}", doorID);
            return;
        }
        std::lock_guard lock(mutex);
        arrival = point;
        spdlog::info("raid: arrival queued through {:08X} into {:08X}", doorID, point.cell->GetFormID());
    });
    return true;
}

void BeginRaid(std::monostate, RE::TESQuest* quest, RE::BGSLocation* location, RE::TESObjectREFR* exit)
{
    std::lock_guard lock(mutex);
    settings = LoadSettings();
    if (!installed || !settings.enabled) return;
    master = quest ? quest : Lookup<RE::TESQuest>(forms::kMaster);
    BindObjectivePlayer();
    instance = location ? location : Lookup<RE::BGSLocation>(forms::kInstanceLocation);
    exitMarker = exit ? exit->GetHandle() : RE::ObjectRefHandle{};
    {
        std::lock_guard gateLock(gateMutex);
        stalkerCap = settings.stalkerDamageCap;
    }
    raidActive = true;
    stalkerArmed = stalkerBase && settings.capStalkerDamage;
    ApplySoloGlobals(true);
    spdlog::info("raid: begun ({:08X})", master ? master->GetFormID() : 0);
}

void EndRaid(std::monostate)
{
    std::lock_guard lock(mutex);
    ClearRaidLocked(true);
    ApplySoloGlobals(false);
    spdlog::info("raid: ended");
}

bool ActivateEncounter(std::monostate, RE::TESQuest* module, RE::TESObjectREFR* checkpointRef)
{
    std::lock_guard lock(mutex);
    if (!installed || !module) return false;
    settings = LoadSettings();
    if (!settings.enabled) return false;
    const ModuleSpec* spec{};
    for (const auto& candidate : catalog::modules)
        if (Lookup<RE::TESQuest>(candidate.quest) == module) spec = &candidate;
    if (!spec) {
        spdlog::warn("raid: {:08X} is not a catalogued raid module", module->GetFormID());
        return false;
    }
    if (!raidActive) BeginRaid({}, nullptr, nullptr, nullptr);
    if (!raidActive) return false;
    if (active.quest && active.quest != module) DeactivateLocked();
    if (active.quest == module) DeactivateLocked();
    active.spec = spec;
    active.quest = module;
    lastRepair = Clock::now();
    if (checkpointRef) checkpoint = checkpointRef->GetHandle();
    for (const auto& scaled : spec->scaled) {
        auto* actor = ResolveActor(scaled.target, module);
        if (!actor) continue;
        const auto value = ScaledHealth(SourceHealth(actor), Multiplier(settings, scaled.scale));
        {
            std::lock_guard overrideLock(overrideMutex);
            overrides[actor->GetFormID()] = value;
        }
        ApplyOverride(*actor, value);
        if (!actor->IsDead(false)) Heal(*actor);
        spdlog::info("raid: {:08X} solo health {}", actor->GetFormID(), value);
        if (scaled.scale == Scale::Guardian) ScaleComponentDamage(value, RecordHealth(actor));
    }
    for (const auto& standIn : spec->standIns) {
        auto* host = Lookup<RE::TESObjectREFR>(standIn.host);
        if (!host) continue;
        RemoveStrayStandIns(*host);
        active.standIns.push_back({&standIn, host->GetHandle(), {}, false});
    }
    for (std::size_t i = 0; i < spec->thresholds.size() && i < active.thresholdsDone.size(); ++i)
        active.thresholdsDone[i] = StageDone(module, spec->thresholds[i].stage);
    if (spec->gate) ArmGate(*spec->gate, module);
    spdlog::info("raid: {} active ({} bars, {} stand-ins)", spec->name, spec->bars.size(), active.standIns.size());
    return true;
}

void DeactivateEncounter(std::monostate, RE::TESQuest* module)
{
    std::lock_guard lock(mutex);
    if (module && module == active.quest) DeactivateLocked();
}

void SetCheckpoint(std::monostate, RE::TESObjectREFR* ref)
{
    std::lock_guard lock(mutex);
    checkpoint = ref ? ref->GetHandle() : RE::ObjectRefHandle{};
}

std::vector<RE::TESForm*> GrantLeveledRewards(std::monostate, RE::TESLevItem* list, std::int32_t count)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    const auto rolls = ClampGrantCount(count);
    std::vector<std::pair<RE::TESBoundObject*, std::int32_t>> rows;
    if (list && player && rolls) {
        const leveled::ScopedSubject subject{{player, nullptr}};
        const auto level = static_cast<std::uint16_t>(std::max<std::int16_t>(1, player->GetLevel()));
        for (int roll = 0; roll < rolls; ++roll) {
            RE::BSScrapArray<RE::CALCED_OBJECT> calculated;
            list->CalculateCurrentFormList(level, 1, calculated);
            for (const auto& entry : calculated) {
                if (!entry.object || entry.object->GetFormType() == RE::ENUM_FORM_ID::kLVLI) continue;
                // FO76 curve-driven rows carry count 0 in the record; a local roll grants one.
                const auto amount = std::max(1, entry.count);
                const auto found = std::ranges::find(rows, entry.object, &decltype(rows)::value_type::first);
                if (found != rows.end()) found->second += amount;
                else rows.emplace_back(entry.object, amount);
            }
        }
    }
    std::vector<RE::TESForm*> forms;
    std::vector<std::int32_t> counts;
    for (const auto& [object, amount] : rows) {
        player->AddObjectToContainer(object, nullptr, amount, nullptr, RE::ITEM_REMOVE_REASON::kNone);
        forms.push_back(object);
        counts.push_back(amount);
    }
    spdlog::info("raid: granted {} reward rows from {:08X} x{}", rows.size(), list ? list->GetFormID() : 0, rolls);
    std::lock_guard lock(mutex);
    lastGrantCounts = std::move(counts);
    return forms;
}

std::vector<std::int32_t> LastGrantCounts(std::monostate)
{
    std::lock_guard lock(mutex);
    return lastGrantCounts;
}

float GetRaidSetting(std::monostate, std::string key)
{
    return SettingByName(LoadSettings(), key).value_or(0.0F);
}

// Same knowledge source as PlanKnowledge.cpp: the converter's B21_PlanLearned_<local id> global in
// the plan's own plugin is 1 once the recipe is learned.
bool IsPlanKnown(std::monostate, RE::TESForm* plan)
{
    auto* book = plan ? plan->As<RE::TESObjectBOOK>() : nullptr;
    auto* file = book ? book->GetFile(0) : nullptr;
    if (!file) return false;
    const auto id = book->GetFormID();
    const auto local = (id >> 24) == 0xFE ? id & 0xFFF : id & 0xFFFFFF;
    const auto editorID = std::format("B21_PlanLearned_{:06X}", local);
    auto* global = RE::TESForm::GetFormByEditorID<RE::TESGlobal>(editorID.c_str());
    if (!global)
        for (auto* candidate : RE::TESDataHandler::GetSingleton()->GetFormArray<RE::TESGlobal>())
            if (candidate && candidate->formEditorID.c_str() && editorID == candidate->formEditorID.c_str()) {
                global = candidate;
                break;
            }
    return global && global->GetFile(0) == file && global->GetValue() >= 1.0F;
}

bool ShowRewards(std::monostate, std::string title, std::vector<RE::TESForm*> items, std::vector<std::int32_t> counts,
    std::int32_t xp, std::int32_t caps, std::int32_t scrip)
{
    if (!installed || !ValidRewards(title.size(), items.size(), counts.size(), xp, caps, scrip)) return false;
    std::vector<raid_rewards::Row> rows;
    for (std::size_t i = 0; i < items.size(); ++i)
        if (items[i] && counts[i] > 0) rows.push_back({"", counts[i], items[i]->GetFormID()});
    return raid_rewards::Show(std::move(title), std::move(rows), xp, caps, scrip);
}

bool Bind(RE::BSScript::IVirtualMachine* vm)
{
    vm->BindNativeMethod(kScript, "IsAvailable", IsAvailable, true);
    vm->BindNativeMethod(kScript, "TeleportToDoorArrival", TeleportToDoorArrival, false);
    vm->BindNativeMethod(kScript, "BeginRaid", BeginRaid, false);
    vm->BindNativeMethod(kScript, "EndRaid", EndRaid, false);
    vm->BindNativeMethod(kScript, "ActivateEncounter", ActivateEncounter, false);
    vm->BindNativeMethod(kScript, "DeactivateEncounter", DeactivateEncounter, false);
    vm->BindNativeMethod(kScript, "SetCheckpoint", SetCheckpoint, false);
    vm->BindNativeMethod(kScript, "GrantLeveledRewards", GrantLeveledRewards, false);
    vm->BindNativeMethod(kScript, "ShowRewards", ShowRewards, false);
    vm->BindNativeMethod(kScript, "LastGrantCounts", LastGrantCounts, true);
    vm->BindNativeMethod(kScript, "GetRaidSetting", GetRaidSetting, true);
    vm->BindNativeMethod(kScript, "IsPlanKnown", IsPlanKnown, false);
    return true;
}
}

bool RegisterPapyrus()
{
    auto* papyrus = F4SE::GetPapyrusInterface();
    return papyrus && papyrus->Register(Bind);
}

void Install()
{
    std::lock_guard lock(mutex);
    if (installed) return;
    settings = LoadSettings();
    standInBase = Lookup<RE::TESNPC>(kStandInBase, kTales);
    stalkerBase = Lookup<RE::TESNPC>(forms::kStalkerBase);
    eyebotBase = Lookup<RE::TESNPC>(forms::kEyebotBase);
    // kGameDataReady precedes any save load, so these are the record values.
    for (std::size_t i = 0; i < kSoloGlobals.size(); ++i)
        if (auto* global = Lookup<RE::TESGlobal>(kSoloGlobals[i].global)) recordGlobals[i] = global->value;
    for (std::size_t i = 0; i < kGuardianScaledGlobals.size(); ++i)
        if (auto* global = Lookup<RE::TESGlobal>(kGuardianScaledGlobals[i])) recordGuardianGlobals[i] = global->value;
    if (!Lookup<RE::TESQuest>(forms::kMaster) || !F4SE::GetTaskInterface()) {
        spdlog::warn("raid: SeventySix raid records missing; raid support disabled");
        return;
    }
    if (auto* controller = Controller()) raid_rewards::SetController(controller);
    else spdlog::warn("raid: controller quest {:06X} missing", kControllerQuest);
    if (!standInBase) spdlog::warn("raid: stand-in actor {:06X} missing; circuits and generators stay unbreakable", kStandInBase);
    static std::once_flag ticking;
    std::call_once(ticking, [] {
        fusionframework::task::Every(std::chrono::milliseconds(100),
            [] { tickGeneration = generation.load(); return raidActive.load(); },
            [] { if (tickGeneration == generation) Tick(); });
    });
    installed = true;
    spdlog::info("raid: installed (enabled {}, controller {})", settings.enabled, Controller() != nullptr);
}

void BeforeLoad()
{
    ++generation;
    std::lock_guard lock(mutex);
    // The controller re-applies BeginRaid/ActivateEncounter from OnPlayerLoadGame.
    ClearRaidLocked(false);
}

void OnHitMe(RE::Actor* target, RE::HitData* hit)
{
    if (!hit || !target || (!gateArmed && !stalkerArmed)) return;
    if (hit->flags.any(RE::HitData::Flag::kPredictDamage, RE::HitData::Flag::kPredictBaseDamage)) return;
    const auto* health = Health();
    if (!health || !std::isfinite(hit->healthDamage)) return;
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (target == player) {
        if (!stalkerArmed || !stalkerBase) return;
        const auto attacker = hit->aggressor.get();
        if (!attacker || attacker->GetObjectReference() != stalkerBase) return;
        float cap;
        {
            std::lock_guard lock(gateMutex);
            cap = stalkerCap;
        }
        hit->healthDamage = CapStalkerDamage(hit->healthDamage, player->GetPermanentActorValue(*health), cap);
        return;
    }
    if (!gateArmed) return;
    GateRuntime snapshot;
    {
        std::lock_guard lock(gateMutex);
        if (target->GetFormID() != gate.boss) return;
        snapshot = gate;
    }
    const auto state = ResolveGateState(HasKeyword(target, snapshot.dormantKeyword),
        HasKeyword(target, snapshot.vulnerableKeyword),
        snapshot.vulnerableAV ? target->GetActorValue(*snapshot.vulnerableAV) : 0.0F);
    auto* source = hit->sourceRef.get().get();
    const bool explosion = hit->flags.any(RE::HitData::Flag::kExplosion) || (source && source->IsExplosion());
    bool nearWeakPart{};
    if (explosion && state == GateState::Shielded) {
        auto* root = target->Get3D();
        auto* node = root && !snapshot.weakNode.empty() ? root->GetObjectByName(snapshot.weakNode) : nullptr;
        const auto* raw = reinterpret_cast<const float*>(&hit->impactData);
        RE::NiPoint3 impact{raw[0], raw[1], raw[2]};
        if (impact.x == 0 && impact.y == 0 && impact.z == 0 && source) impact = source->GetPosition();
        nearWeakPart = node && (impact - node->world.translate).SqrLength() <= snapshot.radius * snapshot.radius;
    }
    const auto out = Gate({state, static_cast<std::uint32_t>(hit->damageLimb.underlying()) == snapshot.weakLimb, explosion,
        nearWeakPart, hit->healthDamage, hit->targetedLimbDamage, snapshot.shieldMult, target->GetPermanentActorValue(*health),
        snapshot.weakPercent});
    if (!out.changed) return;
    hit->healthDamage = out.healthDamage;
    hit->targetedLimbDamage = out.limbDamage;
    if (out.zeroTotals) hit->totalDamage = hit->physicalDamage = 0;
    if (out.manualShieldDamage > 0 && snapshot.weakAV)
        target->ModActorValue(RE::ACTOR_VALUE_MODIFIER::kDamage, *snapshot.weakAV, -out.manualShieldDamage);
}

DeathHandling ClassifyPlayerDeath(RE::PlayerCharacter& player)
{
    if (!raidActive) return DeathHandling::None;
    std::lock_guard lock(mutex);
    switch (DecideDeath({settings.enabled && settings.wipeRecovery, raidActive.load(), Inside(player),
        Clock::now() < recoveringUntil, Checkpoint().valid})) {
    case DeathAction::Absorb: return DeathHandling::Absorb;
    case DeathAction::Recover: return DeathHandling::DeathScreen;
    default: return DeathHandling::None;
    }
}

bool RecoverAfterDeath()
{
    Point destination;
    RE::TESQuest* module{};
    {
        std::lock_guard lock(mutex);
        if (!raidActive) return false;
        destination = Checkpoint();
        module = active.quest;
        recoveringUntil = Clock::now() + std::chrono::seconds(5);
    }
    if (!destination.valid) return false;
    if (auto* player = RE::PlayerCharacter::GetSingleton()) player->StopCombat();
    const bool moved = Position(destination);
    spdlog::info("raid: player death recovered at checkpoint ({})", moved ? "moved" : "position refused");
    if (module) NotifyController("OnRaidWipe", module);
    return true;
}

std::optional<float> HealthOverride(const RE::Actor* actor)
{
    if (!actor) return std::nullopt;
    std::lock_guard lock(overrideMutex);
    const auto found = overrides.find(actor->GetFormID());
    return found == overrides.end() ? std::nullopt : std::optional<float>{found->second};
}

std::vector<EncounterBar> GetEncounterBars()
{
    if (!raidActive) return {};
    std::lock_guard lock(barMutex);
    return bars;
}
}
