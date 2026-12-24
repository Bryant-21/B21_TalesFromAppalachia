#include "pch.h"
#include "PerkCardDefense.h"
#include "PerkCardDefenseRules.h"
#include "PerkCardProcs.h"
#include "PerkCardExtras.h"
#include "ItemEffects.h"
#include "PerkCards.h"
#include "PerkVaultBoy.h"
#include "ItemRules.h"
#include "fusionframework/WeaponTypes.h"
#include "FormLookup.h"
#include "GameIDs.h"
#include "PlayerGhoul.h"
#include "EquipmentBonuses.h"
#include <fstream>
#include <mutex>
#include <random>

namespace b21tfa::perkdefense {
namespace {
std::recursive_mutex mutex;
bool installed{}, loaded{}, vatsHookReady{};
std::uint64_t generation{};
Cooldown cooldown;
std::vector<itemrules::CurvePoint> cooldownCurve;
struct Binding {
    const char* card;
    const char* stat;
    Profile profile;
    RE::BGSPerk* perk{};
    std::vector<RE::BGSPerkEntry*> original;
};
std::array<Binding, 6> bindings{{
    {"323F89:SeventySix.esm", "STAT_EvadeChance"},
    {"330B9E:SeventySix.esm", "STAT_EvadeChance"},
    {"330BA9:SeventySix.esm", "STAT_DeflectChance"},
    {"32DA6B:SeventySix.esm", "SURV_DiseaseResistance"},
    {"3701BE:SeventySix.esm", "STAT_VATSCritFillOnMiss"},
    {"3777F9:SeventySix.esm", "STAT_VATSAccuracy"}}};
RE::BGSKeyword *powerKeyword{}, *heavyKeyword{};
RE::ActorValueInfo *evadeCooldown{}, *deflectResistance{}, *reflectDamage{};

struct FunctionData {
    std::uintptr_t* vtable;
    RE::BGSPerk* parent;
    std::uint16_t id;
    std::uint8_t padding[6];
    float value;
    std::uint32_t padding2;
};
struct NativeEntry {
    std::uintptr_t* vtable;
    std::uint8_t rank, priority, padding[6];
    std::uint8_t entryPoint, function, conditionCount, padding2[5];
    FunctionData* data;
    RE::TESCondition* conditions;
    RE::BGSPerk* parent;
};
static_assert(sizeof(FunctionData) == 0x20 && offsetof(FunctionData, value) == 0x18);
static_assert(sizeof(NativeEntry) == 0x30 && offsetof(NativeEntry, data) == 0x18);
NativeEntry* accuracy{};
NativeEntry* gunAccuracy{};
RE::BGSPerk* gunAccuracyPerk{};
std::array<NativeEntry*, 3> eyeHunter{};
float (*eyeHunterBonus)(){};
std::array<NativeEntry*, 3> concentrated{};
float (*concentratedBonus)(){};

struct WeaponFiredEvent {
    const RE::BGSObjectInstanceT<RE::TESObjectWEAP>* weapon;
    RE::NiPointer<RE::TESObjectREFR> shooter;
    const RE::BSTArray<RE::NiPointer<RE::Projectile>, RE::BSScrapArrayAllocator>* projectiles;
};
static_assert(sizeof(WeaponFiredEvent) == 0x18);
using FiredFunction = RE::BSEventNotifyControl (*)(RE::VATS*, const RE::WeaponFiredEvent&, RE::BSTEventSource<RE::WeaponFiredEvent>*);
FiredFunction originalFired{};
using MeleeEventFunction = RE::BSEventNotifyControl (*)(RE::BSTEventSink<RE::TESHitEvent>*, const RE::TESHitEvent&, RE::BSTEventSource<RE::TESHitEvent>*);
MeleeEventFunction originalMelee{};
using CurrentActionFunction = bool (*)(const RE::VATS*, RE::BSTSmartPointer<RE::VATSCommand>&);
using CriticalRewardFunction = float (*)(const RE::ActorValueOwner&, const RE::BGSObjectInstanceT<RE::TESObjectWEAP>&);
using IncreaseCriticalFunction = void (*)(float, bool);
CurrentActionFunction currentAction{};
CriticalRewardFunction criticalReward{};
IncreaseCriticalFunction increaseCritical{};

template<class T>
T* Bind(const nlohmann::json& catalog, std::string_view key)
{
    const auto targets = catalog.find("target_forms");
    if (targets == catalog.end() || !targets->is_object()) return nullptr;
    const auto found = targets->find(std::string(key));
    if (found == targets->end() || found->is_null()) return nullptr;
    const auto& target = *found;
    const auto hex = target.at("object_id").get<std::string>();
    return forms::LookupForm<T>(static_cast<std::uint32_t>(std::stoul(hex, nullptr, 16)), target.at("plugin").get<std::string>());
}

NativeEntry* MakeAccuracy(RE::BGSPerk* perk, std::uint8_t conditionCount = 1)
{
    auto* sniper = forms::LookupForm<RE::BGSPerk>(0x04C92C, "Fallout4.esm");
    if (!sniper || sniper->perkEntries.empty()) return nullptr;
    const auto* source = reinterpret_cast<const NativeEntry*>(sniper->perkEntries[0]);
    using Type = std::uint32_t (*)(const void*);
    if (!source || reinterpret_cast<Type>(source->vtable[4])(source) != 2 || source->entryPoint != 122 ||
        source->function != 2 || source->conditionCount != 2 || !source->data ||
        reinterpret_cast<Type>(source->data->vtable[1])(source->data) != 1) return nullptr;
    auto* entry = RE::calloc<NativeEntry>(1);
    auto* data = RE::calloc<FunctionData>(1);
    auto* conditions = RE::calloc<RE::TESCondition>(conditionCount);
    if (!entry || !data || !conditions) { RE::free(entry); RE::free(data); RE::free(conditions); return nullptr; }
    *entry = *source;
    *data = *source->data;
    entry->rank = 0;
    entry->entryPoint = 123;
    entry->conditionCount = conditionCount;
    entry->data = data;
    entry->conditions = conditions;
    entry->parent = perk;
    data->parent = perk;
    data->value = 0;
    return entry;
}

float Value(RE::PlayerCharacter& player, unsigned id)
{
    const auto* av = RE::ActorValue::GetSingleton();
    const std::array values{av->strength, av->perception, av->endurance, av->charisma, av->intelligence, av->agility, av->luck};
    return id >= 0x2C2 && id <= 0x2C8 ? player.GetActorValue(*values[id - 0x2C2]) : 0;
}

float Worn(RE::PlayerCharacter& player, RE::BGSKeyword* keyword, const char* name)
{
    auto* command = RE::SCRIPT_FUNCTION::LocateScriptCommand(name);
    if (!keyword || !command || !command->conditionFunction) return 0;
    RE::ConditionCheckParams params{};
    params.actionRef = &player;
    params.targetRef = &player;
    params.scopeActor = &player;
    float result{};
    return command->conditionFunction(params, keyword, nullptr, result) && std::isfinite(result) ? result : 0;
}

Context PlayerContext(RE::PlayerCharacter& player)
{
    Context context;
    context.powerArmor = RE::PowerArmor::ActorInPowerArmor(player) || Worn(player, powerKeyword, "WornHasKeyword") > 0;
    context.heavyArmorPieces = static_cast<unsigned>(std::max(0.0F, Worn(player, heavyKeyword, "WornApparelHasKeywordCount")));
    const auto* av = RE::ActorValue::GetSingleton();
    context.overEncumbered = player.GetWeightInContainer() > player.GetActorValue(*av->carryWeight);
    const auto maximum = player.GetPermanentActorValue(*av->health) + player.GetModifier(RE::ACTOR_VALUE_MODIFIER::kTemporary, *av->health);
    context.healthRatio = maximum > 0 ? player.GetActorValue(*av->health) / maximum : 1;
    return context;
}

float EquippedArmorWeight(RE::PlayerCharacter& player)
{
    if (!player.inventoryList) return 0;
    float weight{};
    RE::BSAutoReadLock lock{player.inventoryList->rwLock};
    for (auto& item : player.inventoryList->data) {
        auto* armor = item.object ? item.object->As<RE::TESObjectARMO>() : nullptr;
        if (!armor) continue;
        unsigned index{};
        for (auto* stack = item.stackData.get(); stack; stack = stack->nextStack.get(), ++index) {
            if (!stack->IsEquipped()) continue;
            auto* instance = static_cast<RE::TESObjectARMO::InstanceData*>(item.GetInstanceData(index));
            if (!instance) instance = &armor->armorData;
            if (powerKeyword && armor->HasKeyword(powerKeyword, instance)) continue;
            if (std::isfinite(instance->weight)) weight += std::max(0.0F, instance->weight);
        }
    }
    return weight;
}

float Bonus(std::size_t index, RE::PlayerCharacter& player, const Context& context,
    const std::map<std::string, std::uint8_t>& ranks)
{
    const auto& binding = bindings[index];
    const auto found = ranks.find(binding.card);
    return binding.perk && found != ranks.end() && found->second == 1 ?
        Magnitude(binding.profile, context, [&](unsigned id) { return Value(player, id); }) : 0;
}

void Migrate(RE::PlayerCharacter& player)
{
    using Type = std::uint32_t (*)(const void*);
    using Remove = void (*)(const void*, RE::Actor*);
    for (const auto& binding : bindings) {
        if (!binding.perk) continue;
        for (const auto* entry : binding.original) {
            const auto* table = *reinterpret_cast<std::uintptr_t* const*>(entry);
            if (reinterpret_cast<Type>(table[4])(entry) == 1)
                reinterpret_cast<Remove>(table[12])(entry, &player);
        }
        RE::TESConditionItem has{};
        has.data.value = 1;
        has.data.functionData.function = RE::SCRIPT_OUTPUT::kScript_HasPerk;
        has.data.functionData.param[0] = binding.perk;
        if (has.IsTrue(&player, &player)) {
            const auto rank = player.GetPerkRank(binding.perk);
            player.RemovePerk(binding.perk);
            player.AddPerk(binding.perk, rank);
        }
    }
}

float RandomPercent()
{
    thread_local std::mt19937 engine{std::random_device{}()};
    return std::generate_canonical<float, 24>(engine) * 100;
}

void AwardMiss(RE::PlayerCharacter* player, const RE::BSTSmartPointer<RE::VATSCommand>& command,
    bool wasFired, const RE::BGSObjectInstanceT<RE::TESObjectWEAP>& weapon)
{
    if (!player || !command || wasFired || player->IsDead(false)) return;
    const auto ranks = perkcards::EffectiveCardRanks();
    std::lock_guard lock(mutex);
    if (!loaded) return;
    const auto fraction = Bonus(4, *player, PlayerContext(*player), ranks);
    if (fraction <= 0) return;
    const VATSShot shot{wasFired, static_cast<bool>(command->flags2.shotFired),
        static_cast<bool>(command->flags1.actionExecuteSuccess), static_cast<bool>(command->flags1.attackChanceHit),
        static_cast<bool>(command->flags2.criticalAttack)};
    const auto reward = MissedCriticalReward(shot, criticalReward(*player, weapon), fraction);
    if (reward > 0) increaseCritical(reward, false);
}

RE::BSEventNotifyControl Fired(RE::VATS* vats, const RE::WeaponFiredEvent& event,
    RE::BSTEventSource<RE::WeaponFiredEvent>* source)
{
    const auto& fired = reinterpret_cast<const WeaponFiredEvent&>(event);
    auto* player = RE::PlayerCharacter::GetSingleton();
    RE::BSTSmartPointer<RE::VATSCommand> command;
    bool wasFired{true};
    if (vats && player && fired.shooter.get() == player && vats->VATSAttacker.get() == player &&
        fired.weapon && fired.projectiles && !fired.projectiles->empty() && currentAction(vats, command))
        wasFired = command->flags2.shotFired;
    if (command && !wasFired) perkextras::OnVATSShot(*command);
    const auto result = originalFired(vats, event, source);
    if (fired.weapon) AwardMiss(player, command, wasFired, *fired.weapon);
    return result;
}

RE::BSEventNotifyControl Melee(RE::BSTEventSink<RE::TESHitEvent>* sink, const RE::TESHitEvent& event,
    RE::BSTEventSource<RE::TESHitEvent>* source)
{
    auto* vats = static_cast<RE::VATS*>(sink);
    auto* player = RE::PlayerCharacter::GetSingleton();
    RE::BSTSmartPointer<RE::VATSCommand> command;
    bool wasFired{true};
    const auto aggressor = event.hitData.aggressor.get();
    if (vats && player && event.usesHitData && aggressor.get() == player && vats->VATSAttacker.get() == player &&
        currentAction(vats, command) && command == event.hitData.VATSCommand && static_cast<unsigned>(command->action) <= 2)
        wasFired = command->flags2.shotFired;
    if (command && !wasFired) perkextras::OnVATSShot(*command);
    const auto result = originalMelee(sink, event, source);
    AwardMiss(player, command, wasFired, event.hitData.weapon);
    return result;
}

bool InstallVATS()
{
    try {
        currentAction = REL::Relocation<CurrentActionFunction>{ids::PerkDefense::GetCurrentVATSAction}.get();
        criticalReward = REL::Relocation<CriticalRewardFunction>{ids::PerkDefense::CalculateCriticalChargeReward}.get();
        increaseCritical = REL::Relocation<IncreaseCriticalFunction>{ids::PerkDefense::IncreaseCriticalCharge}.get();
        REL::Relocation<std::uintptr_t> table{RE::VATS::VTABLE[0]};
        originalFired = reinterpret_cast<FiredFunction>(table.write_vfunc(1, Fired));
        REL::Relocation<std::uintptr_t> meleeTable{ids::PerkDefense::VATSMeleeEventVtable};
        originalMelee = reinterpret_cast<MeleeEventFunction>(meleeTable.write_vfunc(1, Melee));
        return originalFired && originalMelee && currentAction && criticalReward && increaseCritical;
    } catch (const std::exception& error) {
        spdlog::warn("perk defense: missed VATS critical consumer unavailable: {}", error.what());
        return false;
    }
}
}

void Install()
{
    std::lock_guard lock(mutex);
    if (installed) return;
    installed = true;
    equipmentbonuses::InstallCombat();
    auto* thorn = forms::LookupForm<RE::BGSPerk>(0x5535F5, "SeventySix.esm");
    auto* enchantment = forms::LookupForm<RE::EnchantmentItem>(0x5535EE, "SeventySix.esm");
    auto* sneak = forms::LookupForm<RE::EffectSetting>(0x521921, "SeventySix.esm");
    if (thorn && enchantment && sneak) for (const auto* effect : enchantment->listOfEffects) {
        if (!effect || effect->effectSetting != sneak) continue;
        if (auto* entry = MakeAccuracy(thorn, 2)) {
            entry->entryPoint = static_cast<std::uint8_t>(RE::BGSEntryPoint::ENTRY_POINT::kModDetectionSneakSkill);
            entry->data->value = effect->data.magnitude;
            thorn->perkEntries.push_back(reinterpret_cast<RE::BGSPerkEntry*>(entry));
        }
        break;
    }
    gunAccuracyPerk = forms::LookupForm<RE::BGSPerk>(0x8A3B8A, "SeventySix.esm");
    if (gunAccuracyPerk && gunAccuracyPerk->perkEntries.empty()) {
        gunAccuracy = MakeAccuracy(gunAccuracyPerk, 2);
        if (gunAccuracy) {
            gunAccuracy->entryPoint = static_cast<std::uint8_t>(RE::BGSEntryPoint::ENTRY_POINT::kModConeOfFireMult);
            gunAccuracy->function = 3;
            gunAccuracy->data->value = 1;
            gunAccuracyPerk->perkEntries.push_back(reinterpret_cast<RE::BGSPerkEntry*>(gunAccuracy));
        }
    }
    try {
        const auto& catalog = perkcards::CatalogJson();
        if (catalog.is_null()) return;
        vatsHookReady = InstallVATS();
        powerKeyword = Bind<RE::BGSKeyword>(catalog, "04D8A1:SeventySix.esm");
        heavyKeyword = Bind<RE::BGSKeyword>(catalog, "7ACE7A:SeventySix.esm");
        evadeCooldown = Bind<RE::ActorValueInfo>(catalog, "7AE645:SeventySix.esm");
        deflectResistance = Bind<RE::ActorValueInfo>(catalog, "7ACE77:SeventySix.esm");
        reflectDamage = Bind<RE::ActorValueInfo>(catalog, "5F3A1F:SeventySix.esm");
        try { cooldownCurve = ReadEvasionCooldownCurve(catalog); }
        catch (const std::exception& error) { spdlog::warn("perk defense: evasion cooldown curve unavailable: {}", error.what()); }
        for (std::size_t i = 0; i < bindings.size(); ++i) {
            auto& binding = bindings[i];
            try {
                auto profile = ReadProfile(catalog, binding.card, binding.stat);
                auto* perk = Bind<RE::BGSPerk>(catalog, profile.perk);
                if (!perk || ((i == 0 || i == 1) && (!powerKeyword || !evadeCooldown || cooldownCurve.empty())) ||
                    (i == 2 && (!heavyKeyword || !deflectResistance || !reflectDamage)) ||
                    (i == 4 && !vatsHookReady)) continue;
                if (i == 5 && !(accuracy = MakeAccuracy(perk))) continue;
                binding.profile = std::move(profile);
                binding.perk = perk;
                binding.original.assign(perk->perkEntries.begin(), perk->perkEntries.end());
                perk->perkEntries.clear();
                if (i == 5) perk->perkEntries.push_back(reinterpret_cast<RE::BGSPerkEntry*>(accuracy));
                spdlog::info("perk defense: source adapter ready for {}", binding.card);
            } catch (const std::exception& error) { spdlog::warn("perk defense: {} unavailable: {}", binding.card, error.what()); }
        }
    } catch (const std::exception& error) { spdlog::warn("perk defense: source bindings unavailable: {}", error.what()); }
}

bool SupportsCard(std::string_view card)
{
    std::lock_guard lock(mutex);
    for (std::size_t i = 0; i < bindings.size(); ++i)
        if (card == bindings[i].card) return bindings[i].perk && (i >= 3 || ghoul::HitHookReady());
    return false;
}

bool DeflectReady()
{
    std::lock_guard lock(mutex);
    return installed && heavyKeyword && deflectResistance && reflectDamage && ghoul::HitHookReady();
}

void OnRealtimeVATSMiss(float reward)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player || player->IsDead(false)) return;
    const auto ranks = perkcards::EffectiveCardRanks();
    std::lock_guard lock(mutex);
    if (!loaded || !increaseCritical) return;
    const auto fraction = Bonus(4, *player, PlayerContext(*player), ranks);
    const auto awarded = MissedCriticalReward({.fired = true, .executed = true}, reward, fraction);
    if (awarded > 0) increaseCritical(awarded, false);
}

bool InstallEyeHunter(std::span<const std::uint32_t> rankPerks, float (*bonus)())
{
    std::lock_guard lock(mutex);
    if (eyeHunterBonus) return eyeHunterBonus == bonus;
    if (!bonus || rankPerks.size() != eyeHunter.size()) return false;
    std::array<RE::BGSPerk*, 3> perks;
    std::array<NativeEntry*, 3> entries;
    for (std::size_t i = 0; i < perks.size(); ++i) {
        perks[i] = forms::LookupForm<RE::BGSPerk>(rankPerks[i], "SeventySix.esm");
        if (!perks[i]) return false;
    }
    for (std::size_t i = 0; i < perks.size(); ++i) {
        entries[i] = MakeAccuracy(perks[i]);
        if (!entries[i]) {
            for (std::size_t j = 0; j < i; ++j) {
                RE::free(entries[j]->data);
                RE::free(entries[j]->conditions);
                RE::free(entries[j]);
            }
            return false;
        }
    }
    eyeHunter = entries;
    eyeHunterBonus = bonus;
    for (std::size_t i = 0; i < perks.size(); ++i)
        perks[i]->perkEntries.push_back(reinterpret_cast<RE::BGSPerkEntry*>(entries[i]));
    return true;
}

bool InstallConcentratedFire(std::span<const std::uint32_t> rankPerks, float (*bonus)())
{
    if (rankPerks.size() != concentrated.size() || !bonus || !vatsHookReady) return false;
    auto* donor = forms::LookupForm<RE::BGSPerk>(0x04D890, "Fallout4.esm");
    const NativeEntry* source{};
    using Type = unsigned (*)(const void*);
    if (donor) for (auto* candidate : donor->perkEntries) {
        const auto* entry = reinterpret_cast<const NativeEntry*>(candidate);
        if (entry && reinterpret_cast<Type>(entry->vtable[4])(entry) == 2 && entry->entryPoint == 109 &&
            entry->function == 1 && entry->conditionCount == 3 && entry->data &&
            reinterpret_cast<Type>(entry->data->vtable[1])(entry->data) == 1 && entry->data->value == 10) source = entry;
    }
    if (!source) return false;
    std::array<NativeEntry*, 3> pending{};
    std::array<RE::BGSPerk*, 3> perks{};
    for (std::size_t i = 0; i < rankPerks.size(); ++i) {
        auto* perk = forms::LookupForm<RE::BGSPerk>(rankPerks[i], "SeventySix.esm");
        auto* entry = RE::calloc<NativeEntry>(1);
        auto* data = RE::calloc<FunctionData>(1);
        auto* conditions = RE::calloc<RE::TESCondition>(3);
        if (!perk || !entry || !data || !conditions) {
            RE::free(entry); RE::free(data); RE::free(conditions);
            for (auto* previous : pending) if (previous) { RE::free(previous->conditions); RE::free(previous->data); RE::free(previous); }
            return false;
        }
        *entry = *source; *data = *source->data;
        entry->rank = 0; entry->parent = perk; entry->data = data; entry->conditions = conditions;
        data->parent = perk; data->value = 0;
        pending[i] = entry; perks[i] = perk;
    }
    concentrated = pending;
    for (std::size_t i = 0; i < perks.size(); ++i) {
        perks[i]->perkEntries.clear();
        perks[i]->perkEntries.push_back(reinterpret_cast<RE::BGSPerkEntry*>(concentrated[i]));
    }
    concentratedBonus = bonus;
    return true;
}

void BeforeLoad()
{
    std::lock_guard lock(mutex);
    loaded = false;
    ++generation;
    cooldown.Reset();
    if (accuracy) accuracy->data->value = 0;
    if (gunAccuracy) gunAccuracy->data->value = 1;
    for (auto* entry : eyeHunter) if (entry) entry->data->value = 0;
    for (auto* entry : concentrated) if (entry) entry->data->value = 0;
}

void OnGameLoaded()
{
    std::lock_guard lock(mutex);
    auto* player = RE::PlayerCharacter::GetSingleton();
    loaded = installed && player;
    if (loaded) Migrate(*player);
}

void Update(RE::PlayerCharacter* player, float seconds)
{
    const auto ranks = perkcards::EffectiveCardRanks();
    float (*eyeBonus)();
    {
        std::lock_guard lock(mutex);
        eyeBonus = eyeHunterBonus;
    }
    const auto eyeValue = eyeBonus ? eyeBonus() : 0;
    std::lock_guard lock(mutex);
    if (!loaded || !player || !std::isfinite(seconds) || seconds <= 0 || seconds > 1) return;
    if (gunAccuracy) {
        const auto bonus = itemeffects::Stat("STAT_GunAccuracy");
        gunAccuracy->data->value = 1 - std::clamp(bonus / 100, 0.0F, 1.0F);
        RE::TESConditionItem has{};
        has.data.value = 1;
        has.data.functionData.function = RE::SCRIPT_OUTPUT::kScript_HasPerk;
        has.data.functionData.param[0] = gunAccuracyPerk;
        const bool applied = has.IsTrue(player, player);
        if (bonus > 0 && !applied) player->AddPerk(gunAccuracyPerk, 0);
        if (bonus <= 0 && applied) player->RemovePerk(gunAccuracyPerk);
    }
    cooldown.Advance(seconds);
    if (accuracy) accuracy->data->value = Bonus(5, *player, PlayerContext(*player), ranks) / 100;
    for (auto* entry : eyeHunter)
        if (entry) entry->data->value = std::isfinite(eyeValue) ? eyeValue / 100 : 0;
    const auto focus = concentratedBonus ? concentratedBonus() : 0;
    for (auto* entry : concentrated) if (entry) entry->data->value = std::isfinite(focus) ? focus : 0;
}

void OnHit(RE::Actor* target, RE::HitData* hit)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player || target != player || !hit || player->IsDead(false) || !std::isfinite(hit->healthDamage) || hit->healthDamage <= 0 ||
        hit->reflectedDamage > 0 || hit->flags.any(RE::HitData::Flag::kPredictDamage, RE::HitData::Flag::kPredictBaseDamage, RE::HitData::Flag::kRicochet)) return;
    const auto aggressor = hit->aggressor.get();
    if (!aggressor || aggressor.get() == player) return;
    const auto ranks = perkcards::EffectiveCardRanks();
    const auto deflectBonus = perkprocs::DeflectChanceBonus(player);
    const auto extraEvade = perkextras::EvadeChance();
    const auto apCost = perkextras::DodgyAPCost();
    std::lock_guard lock(mutex);
    if (!loaded) return;
    auto context = PlayerContext(*player);
    const auto* weapon = hit->weapon.object ? hit->weapon.object->As<RE::TESObjectWEAP>() : nullptr;
    const auto* data = weapon ? (hit->weapon.instanceData ? static_cast<const RE::TESObjectWEAP::InstanceData*>(hit->weapon.instanceData.get()) : &weapon->weaponData) : nullptr;
    const auto type = data ? *data->type : RE::WEAPON_TYPE::kHandToHand;
    const bool bash = itemrules::IsBashHit(type, hit->flags.any(RE::HitData::Flag::kMeleeAttack), hit->flags.any(RE::HitData::Flag::kBash, RE::HitData::Flag::kTimedBash));
    context.ranged = data && !bash && itemrules::IsRangedWeaponType(type);
    context.melee = bash || hit->flags.any(RE::HitData::Flag::kMeleeAttack);
    const auto source = hit->sourceRef.get();
    context.explosion = hit->flags.any(RE::HitData::Flag::kExplosion) || (source && source->IsExplosion());
    const auto* ap = RE::ActorValue::GetSingleton()->actionPoints;
    const bool useAP = apCost > 0 && player->GetActorValue(*ap) >= apCost;
    const bool canEvade = apCost > 0 ? useAP : cooldown.Ready();
    const auto evasive = canEvade ? Bonus(0, *player, context, ranks) : 0;
    const auto serendipity = canEvade ? Bonus(1, *player, context, ranks) : 0;
    const auto evade = canEvade ? evasive + serendipity + extraEvade : 0;
    const auto ricochet = Bonus(2, *player, context, ranks);
    const auto reduction = deflectResistance ? player->GetActorValue(*deflectResistance) : 0;
    const auto reflected = reflectDamage ? player->GetActorValue(*reflectDamage) : 0;
    const auto evadeRoll = RandomPercent();
    const auto deflectRoll = RandomPercent();
    const auto result = Decide(evade, ricochet, deflectBonus, context, evadeRoll, deflectRoll, reduction, 1 + reflected / 100);
    // The rolls are shared with other cards; only the slice a card adds by itself shows its Vault Boy.
    if (result.evaded && evadeRoll >= evasive && evadeRoll < evasive + serendipity) perkvaultboy::Show("Serendipity");
    if (result.deflected && deflectRoll < ricochet) perkvaultboy::Show("Ricochet");
    if (result.evaded) {
        if (useAP) player->ModActorValue(RE::ACTOR_VALUE_MODIFIER::kDamage, *ap, -apCost);
        const auto* health = RE::ActorValue::GetSingleton()->health;
        const auto maximum = player->GetPermanentActorValue(*health) + player->GetModifier(RE::ACTOR_VALUE_MODIFIER::kTemporary, *health);
        if (!useAP) cooldown.Evaded(EvasionCooldown(cooldownCurve, player->GetActorValue(*evadeCooldown), hit->healthDamage,
            maximum, EquippedArmorWeight(*player)));
    }
    if (result.deflected && result.reflectedMultiplier > 0) {
        const auto epoch = generation;
        if (auto* tasks = F4SE::GetTaskInterface()) tasks->AddTask([epoch, handle = aggressor->GetHandle(), damage = hit->healthDamage * result.reflectedMultiplier] {
            std::lock_guard queuedLock(mutex);
            const auto ref = handle.get();
            auto* actor = ref ? ref->As<RE::Actor>() : nullptr;
            auto* owner = RE::PlayerCharacter::GetSingleton();
            if (loaded && generation == epoch && actor && owner && !actor->IsDead(false)) actor->HandleHealthDamage(owner, damage);
        });
    }
    hit->healthDamage *= result.damageMultiplier;
    hit->targetedLimbDamage *= result.damageMultiplier;
}

float DiseaseResistanceBonus()
{
    const auto ranks = perkcards::EffectiveCardRanks();
    std::lock_guard lock(mutex);
    auto* player = RE::PlayerCharacter::GetSingleton();
    return loaded && player ? Bonus(3, *player, PlayerContext(*player), ranks) : 0;
}

float DiseaseRiskMultiplier() { return ResistanceMultiplier(DiseaseResistanceBonus()); }
}
