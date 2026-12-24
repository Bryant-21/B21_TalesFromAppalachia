#include "pch.h"
#include "PerkCardCombat.h"
#include "PerkCardCombatRules.h"
#include "PerkCards.h"
#include "PerkCardSupport.h"
#include "PerkCardProcs.h"
#include "PlayerGhoul.h"
#include "CombatPerkStacks.h"
#include "ItemEffects.h"
#include "ItemRules.h"
#include "fusionframework/WeaponTypes.h"
#include "FormLookup.h"
#include <RE/B/BGSBodyPart.h>
#include <charconv>
#include <fstream>
#include <mutex>

namespace b21tfa::perkcombat {
namespace {
std::recursive_mutex mutex;
Rules rules;
KillStreak streak;
std::map<std::uint32_t, RE::ActorValueInfo*> values;
bool installed{}, loaded{}, deathSinkReady{};

// BGSEntryPointPerkEntry/FunctionDataOneValue.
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
struct NativeBinding {
    std::string card, stat;
    unsigned rank;
    RE::BGSPerk* perk;
    NativeEntry* entry;
    float (*bonus)(){};
};
std::vector<NativeBinding> nativeBindings;
constexpr std::array engineValues{0x392u, 0x395u, 0x399u, 0x39Bu};
std::array<RE::EffectSetting*, 6> vanillaStatuses{};

bool NativeStat(std::string_view stat)
{
    return stat == "STAT_DmgMultEnergy" || stat == "STAT_DmgMultFire" ||
        stat == "STAT_DmgMultCryo" || stat == "STAT_LimbDamageResistance" || stat == "STAT_DmgLimbs";
}

std::uint32_t LocalID(std::string_view hex)
{
    std::uint32_t id{};
    const auto parsed = std::from_chars(hex.data(), hex.data() + hex.size(), id, 16);
    return parsed.ec == std::errc{} && parsed.ptr == hex.data() + hex.size() ? id : 0;
}

bool SupportedStat(std::string_view stat)
{
    constexpr std::array names{"STAT_DmgAll", "STAT_DmgAP", "STAT_DmgVsFar", "STAT_DmgVsClose",
        "STAT_DmgVsWeakSpot", "STAT_DmgVsTorso", "STAT_DmgLimbs", "STAT_DmgMeleeUnarmed",
        "STAT_DmgExplosive", "STAT_DmgBash", "STAT_DmgPowerAttack", "STAT_DmgVsGlowing",
        "STAT_DmgVsCrippled", "STAT_DmgPerCrippled", "STAT_DmgVsBleeding", "STAT_DmgVsBurning",
        "STAT_DmgVsPoisoned", "STAT_DmgVsFreezing"};
    return std::ranges::find(names, stat) != names.end();
}

NativeEntry* CloneEntry(RE::BGSPerk* owner, std::string_view stat)
{
    const bool incoming = stat == "STAT_LimbDamageResistance";
    const bool outgoing = stat == "STAT_DmgLimbs";
    const bool typedDamage = !incoming && !outgoing;
    auto* donor = forms::LookupForm<RE::BGSPerk>(incoming ? 0x04C92D : outgoing ? 0x065E52 : 0x1D246F, "Fallout4.esm");
    const unsigned point = incoming ? 4 : outgoing ? 115 : 93;
    const unsigned tabs = typedDamage ? 4 : 3;
    using Type = std::uint32_t (*)(const void*);
    const NativeEntry* source{};
    if (donor) for (const auto* candidate : donor->perkEntries) {
        if (!candidate) continue;
        const auto* entry = reinterpret_cast<const NativeEntry*>(candidate);
        if (reinterpret_cast<Type>(entry->vtable[4])(entry) == 2 && entry->entryPoint == point &&
            entry->function == 3 && entry->conditionCount == tabs && entry->data &&
            reinterpret_cast<Type>(entry->data->vtable[1])(entry->data) == 1) { source = entry; break; }
    }
    auto* damage = !typedDamage ? nullptr : forms::LookupForm<RE::BGSDamageType>(
        stat == "STAT_DmgMultEnergy" ? 0x060A81 : stat == "STAT_DmgMultFire" ? 0x060A82 : 0x060A83, "Fallout4.esm");
    if (!source || (typedDamage && !damage)) return nullptr;
    auto* entry = RE::calloc<NativeEntry>(1);
    auto* data = RE::calloc<FunctionData>(1);
    auto* conditions = RE::calloc<RE::TESCondition>(tabs);
    auto* actor = RE::calloc<RE::TESConditionItem>(1);
    auto* typed = typedDamage ? RE::calloc<RE::TESConditionItem>(1) : nullptr;
    if (!entry || !data || !conditions || !actor || (typedDamage && !typed)) {
        RE::free(entry); RE::free(data); RE::free(conditions); RE::free(actor); RE::free(typed);
        return nullptr;
    }
    *entry = *source;
    *data = *source->data;
    entry->rank = 0;
    entry->data = data;
    entry->conditions = conditions;
    entry->parent = owner;
    data->parent = owner;
    data->id = static_cast<std::uint16_t>(0xFF00 + nativeBindings.size());
    data->value = 1;
    conditions[0].head = actor;
    actor->data.value = 1;
    actor->data.functionData.function = RE::SCRIPT_OUTPUT::kScript_GetIsReference;
    if (typed) {
        conditions[2].head = typed;
        typed->data.value = 1;
        typed->data.functionData.function = RE::SCRIPT_OUTPUT::kScript_EPIsDamageType;
        typed->data.functionData.param[0] = damage;
    }
    return entry;
}

void FreeEntry(NativeEntry* entry)
{
    if (!entry) return;
    for (unsigned tab = 0; tab < entry->conditionCount; ++tab)
        for (auto* condition = entry->conditions[tab].head; condition;) {
            auto* next = condition->next;
            RE::free(condition);
            condition = next;
        }
    RE::free(entry->conditions);
    RE::free(entry->data);
    RE::free(entry);
}

void InstallNative(const nlohmann::json& catalog)
{
    for (const auto& [card, profile] : rules.cards) for (std::size_t rank = 0; rank < profile.ranks.size(); ++rank) {
        const auto& effects = profile.ranks[rank].empty() ? profile.ranks.front() : profile.ranks[rank];
        std::set<std::string> stats;
        for (const auto& effect : effects) if (NativeStat(effect.stat)) stats.insert(effect.stat);
        if (stats.empty()) continue;
        const auto& targets = catalog.at("target_forms");
        const auto binding = targets.find(profile.perks[rank]);
        if (binding == targets.end() || !binding->is_object()) continue;
        auto* owner = forms::LookupForm<RE::BGSPerk>(LocalID(binding->at("object_id").get<std::string>()), binding->at("plugin").get<std::string>());
        if (!owner) continue;
        for (const auto& stat : stats) {
            auto* entry = CloneEntry(owner, stat);
            if (!entry) { spdlog::error("perk combat: {} native {} template unavailable", card, stat); continue; }
            owner->perkEntries.push_back(reinterpret_cast<RE::BGSPerkEntry*>(entry));
            nativeBindings.push_back({card, stat, static_cast<unsigned>(rank + 1), owner, entry});
        }
    }
}

const RE::TESObjectWEAP::InstanceData* Weapon(const RE::HitData& hit)
{
    if (const auto* base = hit.weapon.object ? hit.weapon.object->As<RE::TESObjectWEAP>() : nullptr)
        return hit.weapon.instanceData ? static_cast<const RE::TESObjectWEAP::InstanceData*>(hit.weapon.instanceData.get()) : &base->weaponData;
    const auto source = hit.sourceRef.get();
    if (!source) return nullptr;
    if (const auto* projectile = source->IsProjectile(); projectile && projectile->weaponSource.object)
        if (const auto* base = projectile->weaponSource.object->As<RE::TESObjectWEAP>())
            return projectile->weaponSource.instanceData ? static_cast<const RE::TESObjectWEAP::InstanceData*>(projectile->weaponSource.instanceData.get()) : &base->weaponData;
    if (const auto* explosion = source->IsExplosion(); explosion && explosion->weaponSource.object)
        if (const auto* base = explosion->weaponSource.object->As<RE::TESObjectWEAP>())
            return explosion->weaponSource.instanceData ? static_cast<const RE::TESObjectWEAP::InstanceData*>(explosion->weaponSource.instanceData.get()) : &base->weaponData;
    return nullptr;
}

float HealthRatio(RE::Actor& actor)
{
    const auto* av = RE::ActorValue::GetSingleton();
    if (!av || !av->health) return 1;
    const auto maximum = actor.GetPermanentActorValue(*av->health) + actor.GetModifier(RE::ACTOR_VALUE_MODIFIER::kTemporary, *av->health);
    return maximum > 0 ? actor.GetActorValue(*av->health) / maximum : 1;
}

std::optional<float> Value(RE::Actor& actor, std::uint32_t id)
{
    if (id == 0x395) return combatperks::CurrentStacks().second;
    if (id == 0x39B) return combatperks::CurrentStacks().first;
    if (id == 0x399) return static_cast<float>(streak.Count());
    if (id == 0x392) return HealthRatio(actor);
    const auto found = values.find(id);
    if (found == values.end() || !found->second) return std::nullopt;
    const auto result = actor.GetActorValue(*found->second);
    return std::isfinite(result) ? std::optional(result) : std::nullopt;
}

bool StreakEnabled(const std::map<std::string, std::uint8_t>& ranks)
{
    return ranks.contains("397CC5:SeventySix.esm") || itemeffects::Stat("EnableKillStreak") > 0;
}

void NeutralizeNative()
{
    for (auto& binding : nativeBindings) {
        binding.entry->data->value = 1;
        binding.entry->conditions[0].head->data.functionData.param[0] = nullptr;
    }
}

void RefreshNative(RE::PlayerCharacter& player, const std::map<std::string, std::uint8_t>& ranks)
{
    RE::BGSObjectInstance equipped{nullptr, nullptr};
    player.GetEquippedItem(&equipped, RE::BGSEquipIndex{0});
    const auto* weapon = equipped.object ? equipped.object->As<RE::TESObjectWEAP>() : nullptr;
    const auto* data = weapon ? (equipped.instanceData ? static_cast<const RE::TESObjectWEAP::InstanceData*>(equipped.instanceData.get()) :
        &weapon->weaponData) : nullptr;
    for (auto& binding : nativeBindings) {
        binding.entry->conditions[0].head->data.functionData.param[0] = &player;
        binding.entry->data->value = 1;
        const auto found = ranks.find(binding.card);
        if (found == ranks.end() || found->second != binding.rank) continue;
        if (binding.bonus) {
            binding.entry->data->value = NativeMultiplier(binding.stat, binding.bonus());
            continue;
        }
        const auto stats = Evaluate(rules, {{binding.card, found->second}}, [&](std::uint32_t id) { return Value(player, id); },
            [&](const Condition& condition) -> std::optional<float> {
                if (condition.function == 14) return Value(player, condition.parameter);
                if (condition.function == 430) return HealthRatio(player);
                if (condition.function == 682) {
                    const auto keyword = rules.keywords.find(condition.parameter);
                    if (keyword == rules.keywords.end()) return std::nullopt;
                    if (keyword->second == "WeaponTypeRanged") return data && itemrules::IsRangedWeaponType(*data->type) ? 1.0F : 0.0F;
                    if (keyword->second == "WeaponTypeMeleeGeneral") return !data || itemrules::IsMeleeWeaponType(*data->type) ||
                        *data->type == RE::WEAPON_TYPE::kHandToHand ? 1.0F : 0.0F;
                    return data && data->keywords && data->keywords->HasKeywordString(keyword->second.c_str()) ? 1.0F : 0.0F;
                }
                return std::nullopt;
            });
        const auto stat = stats.find(binding.stat);
        if (stat != stats.end()) binding.entry->data->value = NativeMultiplier(binding.stat, stat->second);
    }
}

void RefreshEntryCaches(RE::PlayerCharacter& player)
{
    std::set<RE::BGSPerk*> refreshed;
    for (const auto& binding : nativeBindings) {
        if (!refreshed.insert(binding.perk).second) continue;
        RE::TESConditionItem condition{};
        condition.data.value = 1;
        condition.data.functionData.function = RE::SCRIPT_OUTPUT::kScript_HasPerk;
        condition.data.functionData.param[0] = binding.perk;
        if (!condition.IsTrue(&player, &player)) continue;
        const auto rank = player.GetPerkRank(binding.perk);
        player.RemovePerk(binding.perk);
        player.AddPerk(binding.perk, rank);
    }
}

void TargetStatuses(RE::Actor& target, Context& context)
{
    const auto* effects = target.GetActiveEffectList();
    if (!effects) return;
    for (const auto& entry : effects->data) {
        const auto* active = entry.get();
        if (!active || !active->effect || !active->effect->effectSetting ||
            active->flags.any(RE::ActiveEffect::Flags::kInactive, RE::ActiveEffect::Flags::kDispelled,
                RE::ActiveEffect::Flags::kWornOff, RE::ActiveEffect::Flags::kRemovedEffects) ||
            !std::isfinite(active->elapsedSeconds) || !std::isfinite(active->duration) ||
            (active->duration > 0 && active->elapsedSeconds >= active->duration)) continue;
        const auto* magic = active->effect->effectSetting;
        if (!magic->data.flags.any(RE::EffectSetting::EffectSettingData::Flag::kHostile,
            RE::EffectSetting::EffectSettingData::Flag::kDetrimental)) continue;
        const bool vanillaCryo = magic == vanillaStatuses[3] || magic == vanillaStatuses[4] || magic == vanillaStatuses[5];
        context.bleeding |= magic == vanillaStatuses[0] || magic->HasKeywordString("DamageTypeBleed");
        // FO4's two cryo carrier effects have the fire keyword.
        context.burning |= !vanillaCryo && (magic == vanillaStatuses[1] || magic->HasKeywordString("DamageTypeFire"));
        context.poisoned |= magic == vanillaStatuses[2] || magic->HasKeywordString("DamageTypePoison");
        context.freezing |= vanillaCryo || magic->HasKeywordString("DamageTypeCyro");
    }
}

class Deaths final : public RE::BSTEventSink<RE::TESDeathEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESDeathEvent& event, RE::BSTEventSource<RE::TESDeathEvent>*) override
    {
        if (!event.dead) return RE::BSEventNotifyControl::kContinue;
        std::lock_guard lock(mutex);
        if (!loaded) return RE::BSEventNotifyControl::kContinue;
        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* dying = event.actorDying ? event.actorDying->As<RE::Actor>() : nullptr;
        if (dying == player) streak.Reset();
        else if (player && dying && event.actorKiller.get() == player && dying->GetHostileToActor(player)) {
            streak.Configure(StreakEnabled(perkcards::EffectiveCardRanks()));
            streak.Killed();
        }
        return RE::BSEventNotifyControl::kContinue;
    }
};
Deaths deaths;
}

bool Install()
{
    std::lock_guard lock(mutex);
    if (installed) return true;
    try {
        const auto& catalog = perkcards::CatalogJson();
        if (catalog.is_null()) return false;
        std::vector<std::string> skipped;
        rules = ParseRules(catalog, false, &skipped);
        for (const auto& card : skipped) spdlog::warn("perk combat: skipped {}", card);
        for (const auto& [key, binding] : catalog.at("target_forms").items())
            if (binding.is_object() && catalog::ValueOr(binding, "signature", "") == "AVIF")
                values[LocalID(std::string_view(key).substr(0, 6))] = forms::LookupForm<RE::ActorValueInfo>(
                    LocalID(binding.at("object_id").get<std::string>()), binding.at("plugin").get<std::string>());
        InstallNative(catalog);
        vanillaStatuses = {forms::LookupForm<RE::EffectSetting>(0x2387E2, "Fallout4.esm"),
            forms::LookupForm<RE::EffectSetting>(0x1B88D1, "Fallout4.esm"),
            forms::LookupForm<RE::EffectSetting>(0x0628E8, "Fallout4.esm"),
            forms::LookupForm<RE::EffectSetting>(0x072DF5, "Fallout4.esm"),
            forms::LookupForm<RE::EffectSetting>(0x06F128, "Fallout4.esm"),
            forms::LookupForm<RE::EffectSetting>(0x084A52, "Fallout4.esm")};
        if (auto* source = RE::TESDeathEvent::GetEventSource()) { source->RegisterSink(&deaths); deathSinkReady = true; }
        installed = !rules.cards.empty();
        spdlog::info("perk combat: loaded {} source damage profiles", rules.cards.size());
    } catch (const std::exception& error) {
        rules = {};
        values.clear();
        spdlog::error("perk combat: source damage rules unavailable: {}", error.what());
    }
    return installed;
}

bool Supports(std::string_view card)
{
    std::lock_guard lock(mutex);
    const auto found = rules.cards.find(std::string(card));
    if (!installed || found == rules.cards.end()) return false;
    if (card == "397CC5:SeventySix.esm" && !deathSinkReady) return false;
    for (std::size_t rank = 0; rank < found->second.ranks.size(); ++rank) {
        const auto& effects = found->second.ranks[rank].empty() ? found->second.ranks.front() : found->second.ranks[rank];
        for (const auto& effect : effects) {
            if (!SupportedStat(effect.stat) && !NativeStat(effect.stat)) return false;
            if (!NativeStat(effect.stat) && !ghoul::HitHookReady()) return false;
            if (NativeStat(effect.stat) && !std::ranges::any_of(nativeBindings, [&](const NativeBinding& binding) {
                return binding.card == card && binding.rank == rank + 1 && binding.stat == effect.stat;
            })) return false;
            if (!effect.curve.empty() && effect.input != 0x392 && effect.input != 0x395 && effect.input != 0x399 && effect.input != 0x39B) {
                const auto input = values.find(effect.input);
                if (input == values.end() || !input->second) return false;
            }
        }
    }
    return true;
}

bool InstallEnergyBonus(std::string_view card, std::span<const std::uint32_t> rankPerks, float (*bonus)())
{
    std::lock_guard lock(mutex);
    if (!installed || !bonus || rankPerks.empty()) return false;
    std::vector<NativeBinding> pending;
    for (std::size_t rank = 0; rank < rankPerks.size(); ++rank) {
        auto* owner = forms::LookupForm<RE::BGSPerk>(rankPerks[rank], "SeventySix.esm");
        auto* entry = owner ? CloneEntry(owner, "STAT_DmgMultEnergy") : nullptr;
        auto* power = entry ? RE::calloc<RE::TESConditionItem>(1) : nullptr;
        if (!entry || !power) {
            FreeEntry(entry);
            for (const auto& binding : pending) FreeEntry(binding.entry);
            return false;
        }
        power->data.functionData.function = RE::SCRIPT_OUTPUT::kScript_IsPowerAttacking;
        entry->conditions[0].head->next = power;
        pending.push_back({std::string(card), "STAT_DmgMultEnergy", static_cast<unsigned>(rank + 1), owner, entry, bonus});
    }
    for (const auto& binding : pending) {
        binding.perk->perkEntries.push_back(reinterpret_cast<RE::BGSPerkEntry*>(binding.entry));
        nativeBindings.push_back(binding);
    }
    return true;
}

bool InstallLimbBonus(std::string_view card, std::span<const std::uint32_t> rankPerks, float (*bonus)())
{
    std::lock_guard lock(mutex);
    if (!installed || !bonus || rankPerks.empty()) return false;
    std::vector<NativeBinding> pending;
    for (std::size_t rank = 0; rank < rankPerks.size(); ++rank) {
        auto* owner = forms::LookupForm<RE::BGSPerk>(rankPerks[rank], "SeventySix.esm");
        auto* entry = owner ? CloneEntry(owner, "STAT_DmgLimbs") : nullptr;
        if (!entry) { for (const auto& binding : pending) FreeEntry(binding.entry); return false; }
        pending.push_back({std::string(card), "STAT_DmgLimbs", static_cast<unsigned>(rank + 1), owner, entry, bonus});
    }
    for (const auto& binding : pending) {
        binding.perk->perkEntries.push_back(reinterpret_cast<RE::BGSPerkEntry*>(binding.entry));
        nativeBindings.push_back(binding);
    }
    return true;
}

bool OwnsEffects(std::string_view card)
{
    std::lock_guard lock(mutex);
    const auto found = rules.cards.find(std::string(card));
    return found != rules.cards.end() && found->second.ownsEffects && Supports(card);
}

void BeforeLoad() { std::lock_guard lock(mutex); loaded = false; streak.Configure(false); NeutralizeNative(); }
void OnGameLoaded()
{
    std::lock_guard lock(mutex);
    auto* player = RE::PlayerCharacter::GetSingleton();
    loaded = installed && player;
    streak.Configure(false);
    if (loaded) { RefreshEntryCaches(*player); RefreshNative(*player, perkcards::EffectiveCardRanks()); }
}
std::optional<float> EngineValue(RE::Actor& actor, std::uint32_t id)
{
    std::lock_guard lock(mutex);
    return std::ranges::find(engineValues, id) != engineValues.end() ? Value(actor, id) : std::nullopt;
}

void Update(float seconds, bool gameplayActive)
{
    std::lock_guard lock(mutex);
    if (!loaded) return;
    const auto ranks = perkcards::EffectiveCardRanks();
    streak.Configure(StreakEnabled(ranks));
    if (auto* player = RE::PlayerCharacter::GetSingleton()) RefreshNative(*player, ranks);
    if (gameplayActive) streak.Advance(seconds);
}

void OnHit(RE::Actor* target, RE::HitData* hit, float ghoulBonus)
{
    std::lock_guard lock(mutex);
    if (!loaded || !target || !hit || target->IsDead(false) || !std::isfinite(hit->healthDamage) || hit->healthDamage <= 0 ||
        hit->reflectedDamage > 0 || hit->flags.any(RE::HitData::Flag::kPredictDamage, RE::HitData::Flag::kPredictBaseDamage, RE::HitData::Flag::kRicochet)) return;
    auto* player = RE::PlayerCharacter::GetSingleton();
    const auto aggressor = hit->aggressor.get();
    if (!player || !aggressor || aggressor.get() == target) return;
    perkprocs::OnHit(target, hit);
    const auto support = perksupport::OutgoingDamageMultiplier(aggressor.get());
    hit->healthDamage *= support;
    hit->targetedLimbDamage *= support;
    if (target != player && aggressor.get() != player) return;
    const auto ranks = perkcards::EffectiveCardRanks();
    RefreshNative(*player, ranks);
    const auto* data = Weapon(*hit);
    const auto type = data ? *data->type : RE::WEAPON_TYPE::kHandToHand;
    Context context;
    context.bash = itemrules::IsBashHit(type, hit->flags.any(RE::HitData::Flag::kMeleeAttack),
        hit->flags.any(RE::HitData::Flag::kBash, RE::HitData::Flag::kTimedBash));
    context.ranged = !context.bash && itemrules::IsRangedWeaponType(type);
    context.meleeUnarmed = !context.bash && (itemrules::IsMeleeWeaponType(type) || type == RE::WEAPON_TYPE::kHandToHand);
    auto stats = Evaluate(rules, ranks, [&](std::uint32_t id) { return Value(*player, id); }, [&](const Condition& condition) -> std::optional<float> {
        if (condition.function == 14) return Value(*player, condition.parameter);
        if (condition.function == 430) return HealthRatio(*player);
        if (condition.function != 682) return std::nullopt;
        const auto keyword = rules.keywords.find(condition.parameter);
        if (keyword == rules.keywords.end()) return std::nullopt;
        if (keyword->second == "WeaponTypeRanged") return context.ranged ? 1.0F : 0.0F;
        if (keyword->second == "WeaponTypeMeleeGeneral") return context.meleeUnarmed ? 1.0F : 0.0F;
        return data && data->keywords && data->keywords->HasKeywordString(keyword->second.c_str()) ? 1.0F : 0.0F;
    });
    const auto items = itemeffects::Stats();
    const auto item = [&](const char* name) { const auto found = items->find(name); return found == items->end() ? 0 : found->second; };
    if (target == player) {
        hit->targetedLimbDamage *= NativeMultiplier("STAT_LimbDamageResistance", item("STAT_LimbDamageResistance"));
        return;
    }
    if (aggressor.get() != player || (!data && !hit->flags.any(RE::HitData::Flag::kMeleeAttack))) return;
    if (std::isfinite(ghoulBonus)) stats["STAT_DmgAll"] += ghoulBonus;
    for (const auto& [name, value] : *items) stats[name] += value;
    context.meleeWeapon = !context.bash && itemrules::IsMeleeWeaponType(type);
    context.singleShotPistol = context.ranged && data && data->keywords && data->keywords->HasKeywordString("WeaponTypePistol") &&
        !data->flags.any(RE::WEAPON_FLAGS::kAutomatic);
    context.explosion = hit->flags.any(RE::HitData::Flag::kExplosion);
    context.powerAttack = hit->flags.any(RE::HitData::Flag::kPowerAttack);
    context.actionPointCost = data ? std::max(0.0F, data->attackActionPointCost) : 0;
    context.distance = player->GetPosition().GetDistance(target->GetPosition());
    TargetStatuses(*target, context);
    const auto* npc = target->GetNPC();
    context.glowing = npc && (npc->HasKeywordString("ActorTypeGlowing") || npc->HasKeywordString("ActorTypeFeralGhoulGlowingOne"));
    const auto* parts = target->GetBodyPartData();
    const auto limb = hit->damageLimb.underlying();
    if (parts) {
        if (limb < std::size(parts->partArray)) {
            const auto* part = parts->partArray[limb];
            context.weakSpot = part && std::isfinite(part->data.damageMult) && part->data.damageMult > 1;
            context.torso = part && part->data.type == RE::BGSBodyPartData::Torso;
        }
        std::set<RE::ActorValueInfo*> counted;
        for (const auto* part : parts->partArray) {
            auto* value = part ? part->data.actorValue : nullptr;
            if (value && counted.insert(value).second && target->GetPermanentActorValue(*value) > 0 && target->GetActorValue(*value) <= 0)
                ++context.crippledLimbs;
        }
    }
    const auto modifiers = Damage(stats, context);
    hit->healthDamage *= modifiers.health;
    hit->targetedLimbDamage *= modifiers.health * NativeMultiplier("STAT_DmgLimbs", item("STAT_DmgLimbs"));
    combatperks::ApplyHitDamage(*hit, {.ranged = context.ranged, .weakSpot = context.weakSpot, .closeTarget = context.distance <= 850,
        .vatsCritical = hit->VATSCommand && hit->flags.any(RE::HitData::Flag::kCritical), .powerAttack = context.powerAttack, .bash = context.bash});
}
}
