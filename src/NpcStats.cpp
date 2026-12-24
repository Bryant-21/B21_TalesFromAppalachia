#include "pch.h"
#include "NpcStats.h"

#include <array>
#include <atomic>
#include <fstream>
#include <unordered_map>
#include <vector>

#include "fusionframework/Api.h"
#include "fusionframework/Damage.h"
#include "fusionframework/Explosions.h"
#include "fusionframework/Hooks.h"
#include "fusionframework/contracts/B21ItemLevels.h"

#include "FormLookup.h"
#include "GameIDs.h"
#include "NpcStatsRules.h"
#include "PluginCatalog.h"

namespace b21tfa::npcstats {
namespace {

struct ValueKey {
    RE::TESFormID id;
    const char* key;
};
constexpr ValueKey kHealth{0x2D4, "Fallout4.esm:0002D4"};
constexpr ValueKey kDamageResist{0x2E3, "Fallout4.esm:0002E3"};
// The resistances FO4 rebuilds in ActorUtils::CalculateDamageTypeResistances.
constexpr std::array<ValueKey, 5> kTyped{{{0x2EB, "Fallout4.esm:0002EB"},
                                         {0x2EA, "Fallout4.esm:0002EA"},
                                         {0x2E4, "Fallout4.esm:0002E4"},
                                         {0x2E5, "Fallout4.esm:0002E5"},
                                         {0x2E7, "Fallout4.esm:0002E7"}}};

using TypeRows = std::unordered_map<const RE::BGSDamageType*, const Scaled*>;

struct WeaponRows {
    const Scaled* damage{};
    TypeRows types;
};

struct UnarmedRows {
    std::string damage;
    std::unordered_map<const RE::BGSDamageType*, std::string> types;
};

struct ResistRow {
    const RE::ActorValueInfo* resistance{};
    const Scaled* row{};
};

// Written once by Install before `ready`; read-only afterwards, from any thread.
struct State {
    Catalog catalog;
    const RE::TESForm* marker{};
    const RE::ActorValueInfo* health{};
    const RE::ActorValueInfo* damageResist{};
    std::vector<std::pair<const RE::ActorValueInfo*, std::string>> typed;
    std::unordered_map<const RE::TESRace*, std::string> raceKeys;
    std::unordered_map<const Race*, UnarmedRows> unarmed;
    std::unordered_map<const RE::TESObjectWEAP*, WeaponRows> weapons;
    std::unordered_map<const RE::BGSExplosion*, const Scaled*> explosions;
    std::unordered_map<const RE::TESObjectARMO*, std::vector<ResistRow>> armors;
    std::unordered_map<const RE::TESObjectARMO*, const Scaled*> armorRatings;  // physical rows, for item levels
    const B21ItemLevels_Api* itemLevels{};  // B21_ItemLevels, when installed
    float levelBonus{};
    int pointsPerLevel{};
};
State state;
std::atomic_bool ready{};

// B21_ItemLevels scales gear that has an item level itself (with the curves this file hands it); NPC stats leave it alone.
bool HasItemLevel(const RE::TBO_InstanceData* instance, bool armor)
{
    const auto* api = state.itemLevels;
    return instance && FUSIONFRAMEWORK_API_HAS(api, levelOf) && api->levelOf(instance, armor) != 0;
}

RE::TESForm* Resolve(const std::string& key)
{
    const auto split = SplitKey(key);
    return split ? forms::LookupForm(split->second, split->first) : nullptr;
}

float SheetValue(const RE::BGSPropertySheet* sheet, const RE::TESForm* value)
{
    if (!sheet || !sheet->properties || !value) return 0.0F;
    for (const auto& entry : *sheet->properties)
        if (entry.first == value) return entry.second.f;
    return 0.0F;
}

const Npc* EntryFor(const RE::TESNPC* npc)
{
    const RE::BGSPropertySheet* sheet = npc;
    if (!npc || !sheet->properties) return nullptr;
    for (const auto& entry : *sheet->properties) {
        if (entry.first != state.marker) continue;
        const auto found = state.catalog.npcs.find(static_cast<std::uint32_t>(entry.second.f));
        return found == state.catalog.npcs.end() ? nullptr : &found->second;
    }
    return nullptr;
}

const Race* RaceOf(const RE::TESRace* race, const Npc& entry)
{
    const auto key = state.raceKeys.find(race);
    return key == state.raceKeys.end() ? nullptr : RaceFor(state.catalog, entry, key->second);
}

float Level(const RE::TESNPC* npc) { return static_cast<float>(npc->GetLevel()); }

float HealthOf(const RE::TESNPC* npc, const Npc& entry)
{
    const auto* raceForm = npc->GetFormRace();
    const float level = Level(npc);
    const float raceBaked = SheetValue(raceForm, state.health);
    const int share = npc->HasAutoCalcStats()
                          ? ClassShare(npc->data.autoCalcHealth, npc->GetLevel(), state.levelBonus, raceBaked,
                                       SheetValue(npc, state.health), state.pointsPerLevel)
                          : 0;
    return Health(state.catalog, entry, RaceOf(raceForm, entry), level,
                  {.classShare = share, .raceBaked = raceBaked, .classValue = SheetValue(npc->cl, state.health)},
                  kHealth.key);
}

float DamageResistOf(const RE::TESNPC* npc, const Npc& entry)
{
    const auto* raceForm = npc->GetFormRace();
    return Resist(state.catalog, entry, RaceOf(raceForm, entry), kDamageResist.key, Level(npc),
                  {.raceBaked = SheetValue(raceForm, state.damageResist),
                   .classValue = SheetValue(npc->cl, state.damageResist)});
}

// TESNPC's ActorValueOwner::GetActorValue (slot 1): an actor with no stored base value for
// Health or DamageResist fills it from here (Actor::GetBaseActorValue), so every reset, level
// change and template roll reads FO76's value.
using GetValueFn = float (*)(const RE::ActorValueOwner*, const RE::ActorValueInfo&);
GetValueFn originalGetValue{};

float GetValue(const RE::ActorValueOwner* owner, const RE::ActorValueInfo& info)
{
    const float vanilla = originalGetValue(owner, info);
    if (!ready.load(std::memory_order_acquire) || (&info != state.health && &info != state.damageResist))
        return vanilla;
    const auto* npc = static_cast<const RE::TESNPC*>(owner);
    const auto* entry = EntryFor(npc);
    if (!entry) return vanilla;
    return &info == state.health ? HealthOf(npc, *entry) : DamageResistOf(npc, *entry);
}

// FO4 rebuilds each typed resistance from the race, class and base property sheets plus worn
// armor on every equip change and load (FusionFramework's resistance listener); add what FO76's values change on top.
const RE::TBO_InstanceData* InstanceOf(const RE::BGSInventoryItem::Stack& stack)
{
    const auto* extra = stack.extra ? stack.extra->GetByType<RE::ExtraInstanceData>() : nullptr;
    return extra ? extra->data.get() : nullptr;
}

// What a worn piece itself contributes to one resistance; wrapped (negative) values count as none.
float PieceResistance(const RE::TBO_InstanceData* instance, const RE::ActorValueInfo* resistance)
{
    const auto* types = instance ? static_cast<const RE::TESObjectARMO::InstanceData*>(instance)->damageTypes : nullptr;
    float total{};
    if (!types) return total;
    for (const auto& type : *types) {
        const auto* dmgt = type.first ? type.first->As<RE::BGSDamageType>() : nullptr;
        if (dmgt && dmgt->data.resistance == resistance)
            total += static_cast<float>(ScalableTypeValue(type.second.i).value_or(0));
    }
    return total;
}

// A covered actor's worn pieces with curves, at the wearer's level; pieces with an item level are B21_ItemLevels'.
void ArmorDeltas(RE::Actor& actor, float wearerLevel, std::unordered_map<const RE::ActorValueInfo*, float>& out)
{
    if (!actor.inventoryList || state.armors.empty()) return;
    RE::BSAutoReadLock lock(actor.inventoryList->rwLock);
    for (const auto& item : actor.inventoryList->data) {
        const auto* armor = item.object ? item.object->As<RE::TESObjectARMO>() : nullptr;
        const auto rows = armor ? state.armors.find(armor) : state.armors.end();
        if (rows == state.armors.end()) continue;
        const RE::BGSInventoryItem::Stack* worn = nullptr;
        for (auto* stack = item.stackData.get(); stack && !worn; stack = stack->nextStack.get())
            if (stack->IsEquipped()) worn = stack;
        if (!worn || HasItemLevel(InstanceOf(*worn), true)) continue;
        for (const auto& [resistance, row] : rows->second)
            out[resistance] += ClampedDelta(ArmorDelta(state.catalog, *row, wearerLevel),
                                            PieceResistance(InstanceOf(*worn), resistance));
    }
}

void Resistances(RE::Actor& actor)
{
    if (!ready.load(std::memory_order_acquire)) return;
    const auto* npc = actor.GetNPC();
    const auto* entry = EntryFor(npc);
    if (!entry) return;
    std::unordered_map<const RE::ActorValueInfo*, float> armor;
    const float level = Level(npc);
    const auto* race = RaceOf(actor.race, *entry);
    ArmorDeltas(actor, level, armor);
    for (const auto& [value, key] : state.typed) {
        const float delta = ResistDelta(state.catalog, *entry, race, key, level, SheetValue(actor.race, value),
                                        SheetValue(npc, value)) +
                            armor[value];
        if (delta != 0.0F) actor.ModBaseActorValue(*value, delta);
    }
}

// Kill XP: TESNPC::GetXPValue is race XP + the XP offset; the catalog's curve is added. The game's
// difficulty, perk and Intelligence multipliers still apply to the result.
using XpFn = std::int16_t (*)(const RE::TESNPC*, const RE::TBO_InstanceData*);
XpFn originalXp{};

std::int16_t XpValue(const RE::TESNPC* npc, const RE::TBO_InstanceData* instance)
{
    const auto vanilla = originalXp(npc, instance);
    if (!ready.load(std::memory_order_acquire)) return vanilla;
    const auto* entry = EntryFor(npc);
    if (!entry) return vanilla;
    const auto* race = npc->GetFormRace();
    const auto offset = static_cast<std::int16_t>(vanilla - (race ? race->data.xpValue : 0));
    const auto xp = Xp(state.catalog, *entry, RaceOf(race, *entry), Level(npc), offset);
    return xp ? static_cast<std::int16_t>(*xp) : vanilla;
}

struct Attacker {
    RE::Actor* actor{};
    const Npc* entry{};
    float level{};
};

std::optional<Attacker> Converted(RE::Actor* actor)
{
    const auto* npc = actor ? actor->GetNPC() : nullptr;
    const auto* entry = EntryFor(npc);
    if (!entry) return std::nullopt;
    return Attacker{actor, entry, Level(npc)};
}

// The FO76 unarmed weapon's curves, when `weapon` is the attacker's FO4 unarmed weapon.
const UnarmedRows* Unarmed(const Attacker& attacker, const RE::TESForm* weapon)
{
    using func_t = RE::BGSObjectInstanceT<RE::TESObjectWEAP>* (*)(RE::Actor*, RE::BGSObjectInstanceT<RE::TESObjectWEAP>*);
    static REL::Relocation<func_t> getUnarmed{ids::NpcStats::GetUnarmedWeapon};
    RE::BGSObjectInstanceT<RE::TESObjectWEAP> unarmed{nullptr, nullptr};
    getUnarmed(attacker.actor, &unarmed);
    if (!weapon || unarmed.object != weapon) return nullptr;
    const auto* race = RaceOf(attacker.actor->race, *attacker.entry);
    const auto found = race ? state.unarmed.find(race) : state.unarmed.end();
    return found == state.unarmed.end() ? nullptr : &found->second;
}

float BaseDamage(const RE::BGSObjectInstanceT<RE::TESObjectWEAP>& weapon)
{
    if (const auto* instance = static_cast<const RE::TESObjectWEAP::InstanceData*>(weapon.instanceData.get()))
        return instance->attackDamage;
    const auto* form = weapon.object ? weapon.object->As<RE::TESObjectWEAP>() : nullptr;
    return form ? form->weaponData.attackDamage : 0.0F;
}

// Physical damage, before the crit is computed from it (FusionFramework's hit modifier). Explosion hits are scaled
// through Explosion::damageMult instead; damage predictions are left alone.
float HitFactor(const RE::HitData& hit)
{
    if (!ready.load(std::memory_order_acquire) || HasItemLevel(hit.weapon.instanceData.get(), false)) return 1.0F;
    const auto attacker = Converted(hit.aggressor.get().get());
    if (!attacker) return 1.0F;
    const auto* weapon = hit.weapon.object ? hit.weapon.object->As<RE::TESObjectWEAP>() : nullptr;
    const auto rows = weapon ? state.weapons.find(weapon) : state.weapons.end();
    if (rows != state.weapons.end())
        return rows->second.damage ? Factor(state.catalog, *rows->second.damage, attacker->level) : 1.0F;
    if (const auto* unarmed = Unarmed(*attacker, hit.weapon.object))
        return UnarmedFactor(state.catalog, unarmed->damage, BaseDamage(hit.weapon), attacker->level);
    return 1.0F;
}

// Typed damage (FusionFramework's typed modifier).
float TypedFactor(const RE::HitData& hit, const RE::BGSDamageType& damageType, std::uint32_t value, RE::Actor* aggressor)
{
    if (!ready.load(std::memory_order_acquire) || HasItemLevel(hit.weapon.instanceData.get(), false)) return 1.0F;
    const auto attacker = Converted(aggressor);
    if (!attacker) return 1.0F;
    const auto* weapon = hit.weapon.object ? hit.weapon.object->As<RE::TESObjectWEAP>() : nullptr;
    const auto rows = weapon ? state.weapons.find(weapon) : state.weapons.end();
    if (rows != state.weapons.end()) {
        const auto row = rows->second.types.find(&damageType);
        return row == rows->second.types.end() ? 1.0F : Factor(state.catalog, *row->second, attacker->level);
    }
    const auto* unarmed = Unarmed(*attacker, hit.weapon.object);
    if (!unarmed) return 1.0F;
    const auto curve = unarmed->types.find(&damageType);
    if (curve == unarmed->types.end()) return 1.0F;
    return UnarmedFactor(state.catalog, curve->second, static_cast<float>(value), attacker->level);
}

template <class Function>
bool Hook(REL::VariantID id, Function replacement, Function& original, const char* name)
{
    return fusionframework::hooks::Install({id, reinterpret_cast<void*>(replacement), reinterpret_cast<void**>(&original)},
        std::string("npc stats: ") + name);
}

bool LoadCatalog()
{
    std::vector<nlohmann::json> documents;
    for (auto& document : catalog::LoadDocuments("NpcStats")) documents.push_back(std::move(document.json));
    if (documents.empty()) {
        spdlog::warn("npc stats: no NpcStats document for the active plugins; converted enemies keep the stats baked "
                     "into their records (regenerate SeventySix with the matching BACUP)");
        return false;
    }
    try {
        state.catalog = ParseCatalog(documents);
        for (const auto& skipped : state.catalog.skipped) spdlog::warn("npc stats: skipped {}", skipped);
    } catch (const std::exception& failure) {
        spdlog::error("npc stats: catalog rejected ({}); converted enemies keep their baked stats", failure.what());
        return false;
    }
    return true;
}

template <class T>
T* As(const std::string& key, std::size_t& unresolved)
{
    auto* form = Resolve(key);
    auto* typed = form ? form->As<T>() : nullptr;
    if (!typed) ++unresolved;
    return typed;
}

void ResolveForms(std::size_t& unresolved)
{
    auto& catalog = state.catalog;
    for (const auto& [output, races] : catalog.racesByOutput)
        if (auto* race = As<RE::TESRace>(output, unresolved)) state.raceKeys.emplace(race, output);
    const auto damageType = [&](const std::string& key) { return As<RE::BGSDamageType>(key, unresolved); };
    for (const auto& [key, race] : catalog.races) {
        if (!race.unarmed) continue;
        auto& rows = state.unarmed[&race];
        rows.damage = race.unarmed->damage;
        for (const auto& [type, curve] : race.unarmed->types)
            if (auto* form = damageType(type)) rows.types.emplace(form, curve);
    }
    for (const auto& [key, weapon] : catalog.weapons) {
        auto* form = As<RE::TESObjectWEAP>(key, unresolved);
        if (!form) continue;
        auto& rows = state.weapons[form];
        rows.damage = weapon.damage ? &*weapon.damage : nullptr;
        for (const auto& [type, row] : weapon.types)
            if (auto* dmgt = damageType(type)) rows.types.emplace(dmgt, &row);
    }
    for (const auto& [key, row] : catalog.explosions)
        if (auto* form = As<RE::BGSExplosion>(key, unresolved)) state.explosions.emplace(form, &row);
    for (const auto& [key, armor] : catalog.armors) {
        auto* form = As<RE::TESObjectARMO>(key, unresolved);
        if (!form) continue;
        auto& rows = state.armors[form];
        for (const auto& [type, row] : armor.types) {
            auto* dmgt = damageType(type);
            const auto typed = dmgt ? std::ranges::find_if(state.typed, [&](const auto& pair) {
                return pair.first == dmgt->data.resistance;
            }) : state.typed.end();
            // Physical armor rows don't reach DamageResist in FO4 (ResetArmorRating rebuilds it from the
            // armor rating alone), so only the typed resistances change; item levels move the rating itself.
            if (typed != state.typed.end()) rows.push_back({typed->first, &row});
            else if (dmgt && dmgt->data.resistance == state.damageResist) state.armorRatings.emplace(form, &row);
        }
    }
}

// B21_ItemLevels' per-item curves (contracts/B21ItemLevels.h): converted gear with an item level follows its own FO76
// curves; everything else follows B21_ItemLevels' generic curves.
const B21ItemLevels_Curves itemLevelCurves{
    .size = sizeof(B21ItemLevels_Curves),
    .weaponFactor = [](const RE::TESObjectWEAP* weapon, float level, float* factor) {
        const auto rows = weapon ? state.weapons.find(weapon) : state.weapons.end();
        if (rows == state.weapons.end()) return false;
        *factor = rows->second.damage ? Factor(state.catalog, *rows->second.damage, level) : 1.0F;
        return true;
    },
    .typedFactor = [](const RE::TESObjectWEAP* weapon, const RE::BGSDamageType* type, float level, float* factor) {
        const auto rows = weapon ? state.weapons.find(weapon) : state.weapons.end();
        if (rows == state.weapons.end()) return false;
        const auto row = rows->second.types.find(type);
        *factor = row == rows->second.types.end() ? 1.0F : Factor(state.catalog, *row->second, level);
        return true;
    },
    // Armor with catalog rows scales only along them.
    .armorRatingDelta = [](const RE::TESObjectARMO* armor, float level, float* delta) {
        if (const auto row = state.armorRatings.find(armor); row != state.armorRatings.end()) {
            *delta = ArmorDelta(state.catalog, *row->second, level);
            return true;
        }
        if (!state.armors.contains(armor)) return false;
        *delta = 0.0F;
        return true;
    },
    .resistanceDelta = [](const RE::TESObjectARMO* armor, const RE::ActorValueInfo* resistance, float level, float current,
                          float* delta) {
        const auto rows = state.armors.find(armor);
        if (rows == state.armors.end()) return false;
        *delta = 0.0F;
        for (const auto& [value, row] : rows->second)
            if (value == resistance) *delta += ClampedDelta(ArmorDelta(state.catalog, *row, level), current);
        return true;
    },
};

float SettingFloat(std::string_view name, float fallback)
{
    auto* settings = RE::GameSettingCollection::GetSingleton();
    const auto* setting = settings ? settings->GetSetting(name) : nullptr;
    return setting ? setting->GetFloat() : fallback;
}

int SettingInt(std::string_view name, int fallback)
{
    auto* settings = RE::GameSettingCollection::GetSingleton();
    const auto* setting = settings ? settings->GetSetting(name) : nullptr;
    return setting ? setting->GetInt() : fallback;
}

}  // namespace

bool Covers(const RE::TESNPC* npc)
{
    return ready.load(std::memory_order_acquire) && EntryFor(npc);
}

std::optional<float> BaseHealth(const RE::Actor& actor)
{
    if (!ready.load(std::memory_order_acquire)) return std::nullopt;
    const auto* npc = actor.GetNPC();
    const auto* entry = EntryFor(npc);
    return entry ? std::optional{HealthOf(npc, *entry)} : std::nullopt;
}

void OnExplosionSpawned(RE::Explosion* explosion, RE::BGSExplosion* base, RE::TESObjectREFR* owner)
{
    if (!ready.load(std::memory_order_acquire) || !explosion || !base || !owner) return;
    const auto row = state.explosions.find(base);
    auto* actor = row != state.explosions.end() ? owner->As<RE::Actor>() : nullptr;
    const auto* npc = actor ? actor->GetNPC() : nullptr;
    if (!EntryFor(npc)) return;
    // Multiplied, not set: the constructor has already applied the owner's perk entry point.
    explosion->damageMult *= Factor(state.catalog, *row->second, Level(npc));
}

bool Install()
{
    if (ready.load()) return true;
    if (!LoadCatalog()) return false;
    state.marker = Resolve(state.catalog.marker);
    state.health = forms::LookupForm<RE::ActorValueInfo>(kHealth.id, "Fallout4.esm");
    state.damageResist = forms::LookupForm<RE::ActorValueInfo>(kDamageResist.id, "Fallout4.esm");
    for (const auto& value : kTyped)
        if (auto* info = forms::LookupForm<RE::ActorValueInfo>(value.id, "Fallout4.esm")) state.typed.emplace_back(info, value.key);
    if (!state.marker || !state.health || !state.damageResist || state.typed.size() != kTyped.size()) {
        spdlog::error("npc stats: marker {} or a Fallout4.esm actor value is missing; the catalog doesn't match the "
                      "installed SeventySix.esm", state.catalog.marker);
        return false;
    }
    std::size_t unresolved{};
    ResolveForms(unresolved);
    state.levelBonus = SettingFloat("fNPCHealthLevelBonus", 5.0F);
    state.pointsPerLevel = SettingInt("iAVDhmsLevelUp", 5);

    state.itemLevels = fusionframework::api::Find<B21ItemLevels_Api>(kB21ItemLevelsApi);
    if (FUSIONFRAMEWORK_API_HAS(state.itemLevels, setCurves)) state.itemLevels->setCurves(&itemLevelCurves);
    // Order 10: B21_ItemLevels (100) scales gear with an item level, which these skip.
    if (!fusionframework::damage::AddResistanceListener(10, Resistances) ||
        !Hook(RE::ID::TESNPC::GetXPValue, &XpValue, originalXp, "kill XP") ||
        !fusionframework::damage::AddHitModifier(10, HitFactor) ||
        !fusionframework::damage::AddTypedModifier(10, TypedFactor))
        return false;
    REL::Relocation<std::uintptr_t> npcValues{RE::VTABLE::TESNPC[6]};
    originalGetValue = reinterpret_cast<GetValueFn>(npcValues.write_vfunc(1, &GetValue));

    ready.store(true, std::memory_order_release);
    if (!fusionframework::explosions::AddListener(10, [](RE::Explosion* explosion, const fusionframework::explosions::SpawnData& data) {
            OnExplosionSpawned(explosion, data.base, data.owner);
        }))
        spdlog::warn("npc stats: explosion listener unavailable; FO76 explosion damage stays baked");
    spdlog::info("npc stats: {} NPCs, {} races, {} weapons, {} explosions, {} armors from the catalog; {} forms "
                 "unresolved",
                 state.catalog.npcs.size(), state.catalog.races.size(), state.weapons.size(), state.explosions.size(),
                 state.armors.size(), unresolved);
    return true;
}

}  // namespace b21tfa::npcstats
