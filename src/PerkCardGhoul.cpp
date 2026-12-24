#include "pch.h"
#include "PerkCardGhoul.h"
#include "PerkCardGhoulRules.h"
#include "PerkCards.h"
#include "PerkCardCombat.h"
#include "PerkCardDefense.h"
#include "PerkCardUtility.h"
#include "LegendaryPerks.h"
#include "PlayerGhoul.h"
#include "ItemRules.h"
#include "fusionframework/WeaponTypes.h"
#include "fusionframework/Explosions.h"
#include "FormLookup.h"
#include "GameIDs.h"
#include <RE/A/ActiveEffect.h>
#include <RE/B/BGSBodyPart.h>
#include <RE/E/Explosion.h>
#include <RE/P/Projectile.h>
#include "fusionframework/Hooks.h"
#include <atomic>
#include <charconv>
#include <fstream>
#include <mutex>

namespace b21tfa::perkghoul {
namespace {
using CardRanks = std::map<std::string, std::uint8_t>;
std::recursive_mutex mutex;
Rules rules;
std::map<unsigned, RE::TESForm*> formsBySource;
std::map<unsigned, std::pair<std::string, unsigned>> markers;
// FO76's GHL_LGN_FeralRage0N perks; Tales grants a synthetic legendary perk instead, so answer HasPerk from its rank.
std::map<unsigned, unsigned> feralRageRanks;
std::atomic<std::shared_ptr<const CardRanks>> cachedCards{std::make_shared<const CardRanks>()};
std::atomic_bool loaded{}, feralRageReady{};
bool installed{}, validSave{true}, seenRecord{}, radiationHook{}, energyReady{};
bool limbReady{}, accuracyReady{};
std::array<float, 4> appliedPassives{};
std::set<std::string> engineReady;
RE::ActorValueInfo* companionGlow{};
RE::BGSKeyword* ghoulKeyword{};
float nearestHostile{100000}, nearbySeconds{};
std::uint64_t generation{};
TimedEffect science;
std::map<unsigned, std::pair<RE::ObjectRefHandle, TimedEffect>> debuffs;
std::vector<std::pair<unsigned, std::string>> preserved;
struct GrenadeReceipt { RE::ObjectRefHandle projectile; float percent{}; };
std::map<std::uint32_t, GrenadeReceipt> grenades;
std::map<std::uint64_t, float> fired;
std::map<std::uint32_t, std::pair<RE::ObjectRefHandle, RE::ObjectRefHandle>> pendingExplosions;
std::map<std::uint32_t, RE::ObjectRefHandle> appliedExplosions;
std::map<unsigned, TimedEffect> pendingDebuffs;
std::map<unsigned, float> pendingGrenades;
std::set<unsigned> pendingAppliedExplosions;
thread_local RE::ActiveEffect* radiationEffect{};
thread_local bool ownExplosion{};
using ModifyFn = void (*)(RE::ActiveEffect*, RE::Actor*, float, const RE::ActorValueInfo*);
ModifyFn originalModify{};
struct NativeEntry {
    std::uintptr_t* vtable;
    std::uint8_t rank, priority, padding[6];
    std::uint8_t point, operation, conditionCount, padding2[5];
    void* data;
    RE::TESCondition* conditions;
    RE::BGSPerk* parent;
};
static_assert(sizeof(NativeEntry) == 0x30);

bool EngineKind(std::string_view kind)
{
    return kind == "brick_wall" || kind == "glowing_criticals" || kind == "glowing_gut" ||
        kind == "thick_skin" || kind == "arms_of_steel" || kind == "glowing_hunter";
}

struct Context {
    RE::PlayerCharacter* player{};
    RE::Actor* target{};
    const RE::TESObjectWEAP::InstanceData* weapon{};
    const RE::TESObjectWEAP* base{};
    ghoul::ResourceSnapshot resources;
    const CardRanks* cards{};
    bool powerAttack{}, bash{}, weakSpot{};
    RE::ActiveEffect* activeEffect{};
};

RE::TESForm* Resolve(std::string_view key)
{
    const auto colon = key.find(':');
    if (colon == std::string_view::npos) return nullptr;
    unsigned id{};
    const auto raw = key.substr(colon + 1);
    const auto parsed = std::from_chars(raw.data(), raw.data() + raw.size(), id, 16);
    return parsed.ec == std::errc{} && parsed.ptr == raw.data() + raw.size() ? forms::LookupForm(id, key.substr(0, colon)) : nullptr;
}

bool HasPerk(RE::PlayerCharacter& player, RE::BGSPerk& perk)
{
    RE::TESConditionItem condition{};
    condition.data.value = 1;
    condition.data.functionData.function = RE::SCRIPT_OUTPUT::kScript_HasPerk;
    condition.data.functionData.param[0] = &perk;
    return condition.IsTrue(&player, &player);
}

bool WeaponHas(const Context& context, unsigned id)
{
    const auto record = rules.records.find(id);
    if (record == rules.records.end()) return false;
    const auto& name = record->second.editorID;
    if (context.weapon && context.weapon->keywords && context.weapon->keywords->HasKeywordString(name.c_str())) return true;
    if (context.base && context.base->HasKeywordString(name.c_str())) return true;
    const auto type = context.weapon ? *context.weapon->type : RE::WEAPON_TYPE::kHandToHand;
    if (name == "WeaponTypeMeleeGeneral") return itemrules::IsMeleeWeaponType(type) || type == RE::WEAPON_TYPE::kHandToHand;
    if (name == "WeaponTypeRanged") return itemrules::IsRangedWeaponType(type);
    if (name == "WeaponTypeMelee1H") return type == RE::WEAPON_TYPE::kOneHandSword || type == RE::WEAPON_TYPE::kOneHandDagger || type == RE::WEAPON_TYPE::kOneHandAxe || type == RE::WEAPON_TYPE::kOneHandMace;
    if (name == "WeaponTypeMelee2H") return type == RE::WEAPON_TYPE::kTwoHandSword || type == RE::WEAPON_TYPE::kTwoHandAxe;
    if (name == "WeaponTypeThrown") return type == RE::WEAPON_TYPE::kGrenade || type == RE::WEAPON_TYPE::kMine;
    if (name == "WeaponTypeGrenade") return type == RE::WEAPON_TYPE::kGrenade;
    if (name == "WeaponTypeEnergy" && context.weapon && context.weapon->damageTypes)
        return std::ranges::any_of(*context.weapon->damageTypes, [](const auto& damage) { return damage.first && std::strcmp(damage.first->GetFormEditorID(), "dtEnergy") == 0 && damage.second.i > 0; });
    return false;
}

std::optional<float> Value(const Context& context, const Condition& condition)
{
    if (condition.function == 10017) return context.resources.active ? 1.0F : 0.0F;
    if (condition.function == 10018) return nearestHostile;
    if (condition.function == 568 && context.player) {
        RE::TESConditionItem sprint{};
        sprint.data.value = 1;
        sprint.data.functionData.function = static_cast<RE::SCRIPT_OUTPUT>(568);
        return sprint.IsTrue(context.player, context.player) ? 1.0F : 0.0F;
    }
    if (condition.function == 323) return context.player && context.player->IsInCombat() ? 1.0F : 0.0F;
    if (condition.function == 673) return context.powerAttack ? 1.0F : 0.0F;
    if (condition.function == 12001) return context.weakSpot ? 2.0F : 1.0F;
    if (condition.function == 46) return context.target && context.target->IsDead(false) ? 1.0F : 0.0F;
    if (condition.function == 77) return 0.0F;
    if (condition.function == 560) return WeaponHas(context, condition.parameter) ? 1.0F : 0.0F;
    const auto record = rules.records.find(condition.parameter);
    const auto form = formsBySource.find(condition.parameter);
    if (condition.function == 448) {
        // Ranks are cumulative: rank N owns perks 1..N.
        if (const auto legendaryRank = feralRageRanks.find(condition.parameter); legendaryRank != feralRageRanks.end())
            return legendary::AppliedRank("FeralRage") >= legendaryRank->second ? 1.0F : 0.0F;
        const auto marker = markers.find(condition.parameter);
        if (marker != markers.end() && context.cards) {
            const auto rank = context.cards->find(marker->second.first);
            return rank != context.cards->end() && rank->second >= marker->second.second ? 1.0F : 0.0F;
        }
        auto* perk = form != formsBySource.end() && form->second ? form->second->As<RE::BGSPerk>() : nullptr;
        return context.player && perk ? std::optional(HasPerk(*context.player, *perk) ? 1.0F : 0.0F) : std::nullopt;
    }
    if (record == rules.records.end()) return std::nullopt;
    if (condition.function == 14) {
        if (record->second.editorID == "Rads") return context.resources.glow;
        if (record->second.editorID == "GHL_SURV_Feral") return context.resources.feral;
        auto* value = form != formsBySource.end() && form->second ? form->second->As<RE::ActorValueInfo>() : nullptr;
        return context.player && value ? std::optional(context.player->GetActorValue(*value)) : std::nullopt;
    }
    auto* keyword = form != formsBySource.end() && form->second ? form->second->As<RE::BGSKeyword>() : nullptr;
    if (condition.function == 871) {
        const auto* effect = context.activeEffect && context.activeEffect->effect ? context.activeEffect->effect->effectSetting : nullptr;
        return effect && keyword ? std::optional(effect->HasKeyword(keyword) ? 1.0F : 0.0F) : std::optional(0.0F);
    }
    if (condition.function == 854) {
        const auto* effect = context.activeEffect && context.activeEffect->effect ? context.activeEffect->effect->effectSetting : nullptr;
        return effect && form != formsBySource.end() ? std::optional(effect == form->second ? 1.0F : 0.0F) : std::optional(0.0F);
    }
    if ((condition.function == 682 || condition.function == 722) && keyword && context.player) {
        if (record->second.editorID.starts_with("WeaponType")) return WeaponHas(context, condition.parameter) ? 1.0F : 0.0F;
        unsigned count{};
        if (auto* inventory = context.player->inventoryList) {
            const RE::BSAutoReadLock lock{inventory->rwLock};
            for (const auto& item : inventory->data) {
                const auto* armor = item.object ? item.object->As<RE::TESObjectARMO>() : nullptr;
                if (!armor || !armor->HasKeyword(keyword)) continue;
                for (auto stack = item.stackData; stack; stack = stack->nextStack)
                    if (stack->IsEquipped()) ++count;
            }
        }
        return condition.function == 722 ? static_cast<float>(count) : count > 0 ? 1.0F : 0.0F;
    }
    return std::nullopt;
}

bool Matches(const std::vector<Condition>& conditions, const Context& context)
{
    return Match(rules, conditions, [&](const Condition& condition) { return Value(context, condition); });
}

bool Matches(const Entry& entry, const Context& context)
{
    return std::ranges::all_of(entry.conditions, [&](const auto& tab) { return Matches(tab.second, context); });
}

Context PlayerContext(const CardRanks& cards)
{
    return {RE::PlayerCharacter::GetSingleton(), nullptr, nullptr, nullptr, ghoul::Resources(), &cards};
}

struct alignas(16) SpawnExplosionData {
    RE::BGSExplosion* base{};
    RE::TESObjectCELL* cell{};
    RE::TESObjectREFR* owner{};
    RE::TESObjectREFR* explodedRef{};
    RE::TESObjectREFR* spawnRef{};
    RE::MagicItem* spell{};
    RE::EffectItem* effect{};
    RE::MagicCaster* caster{};
    RE::NiPoint3 origin{};
    RE::NiMatrix3 rotation{};
    float scale{1};
};
static_assert(sizeof(SpawnExplosionData) == 0x90);

void QueueExplosion(RE::Actor& target, RE::BGSExplosion& explosion)
{
    const auto epoch = generation;
    if (auto* tasks = F4SE::GetTaskInterface()) tasks->AddTask([handle = target.GetHandle(), base = &explosion, epoch] {
        std::lock_guard lock(mutex);
        const auto reference = handle.get();
        auto* actor = reference ? reference->As<RE::Actor>() : nullptr;
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!loaded || !validSave || generation != epoch || !actor || !player || !actor->GetParentCell() || !actor->Get3D()) return;
        SpawnExplosionData data{};
        data.base = base; data.cell = actor->GetParentCell(); data.owner = player; data.explodedRef = actor;
        data.origin = actor->GetPosition(); data.rotation.MakeIdentity();
        const auto previous = ownExplosion;
        ownExplosion = true;
        using Spawn = RE::Explosion* (*)(SpawnExplosionData&);
        static REL::Relocation<Spawn> spawn{ids::Explosion::SpawnExplosion};
        spawn(data);
        ownExplosion = previous;
    });
}

void Modify(RE::ActiveEffect* effect, RE::Actor* target, float amount, const RE::ActorValueInfo* overrideValue)
{
    struct Scope {
        RE::ActiveEffect* previous{radiationEffect};
        ~Scope() { radiationEffect = previous; }
    } scope;
    radiationEffect = effect;
    originalModify(effect, target, amount, overrideValue);
}

// FusionFramework's explosion listener (order 0, ahead of NpcStats and B21_CND) feeds Bomb Scientist.
bool explosionsReady{};

bool SupportedKind(std::string_view kind)
{
    return kind == "science_monster" || kind == "wild_west_hands" || kind == "rad_reaver" ||
        kind == "radiation_power" || kind == "radioactive_strength" || kind == "faulty_spots" || kind == "feral_presence" ||
        (kind == "rad_specialist" && radiationHook) || (kind == "mad_scientist" && energyReady) ||
        (kind == "bomb_scientist" && explosionsReady) ||
        kind == "gun_tricks" || kind == "breathe_it_in" || kind == "action_ghoul" ||
        kind == "jaguar_speed" || kind == "battle_genes" ||
        (kind == "bone_shatterer" && limbReady) || (kind == "eye_of_the_hunter" && accuracyReady) ||
        (kind == "glowing_one" && companionGlow);
}

bool ReadyCondition(const Condition& condition, unsigned depth = 0)
{
    if (depth >= 16) return false;
    if (condition.function == 10017 || condition.function == 10018 || condition.function == 568 || condition.function == 323 ||
        condition.function == 673 || condition.function == 12001 || condition.function == 46 || condition.function == 77) return true;
    const auto record = rules.records.find(condition.parameter);
    if (record == rules.records.end()) return false;
    if (condition.function == 875) return record->second.signature == "CNDF" && std::ranges::all_of(record->second.conditions,
        [&](const Condition& next) { return ReadyCondition(next, depth + 1); });
    if (condition.function == 448 && (markers.contains(condition.parameter) || feralRageRanks.contains(condition.parameter))) return true;
    if (condition.function == 14 && (record->second.editorID == "Rads" || record->second.editorID == "GHL_SURV_Feral")) return true;
    if (condition.function != 14 && condition.function != 448 && condition.function != 501 && condition.function != 560 && condition.function != 682 && condition.function != 722 && condition.function != 871 && condition.function != 854) return false;
    const auto form = formsBySource.find(condition.parameter);
    return form != formsBySource.end() && form->second;
}

bool ReadyProfile(const Profile& profile)
{
    for (const auto& rank : profile.ranks) for (const auto& entry : rank) {
        for (const auto& [tab, conditions] : entry.conditions)
            if (tab > 2 || !std::ranges::all_of(conditions, [](const Condition& condition) { return ReadyCondition(condition); })) return false;
        if (entry.spell) for (const auto& effect : rules.records.at(entry.spell).effects) {
            if (!std::ranges::all_of(effect.conditions, [](const Condition& condition) { return ReadyCondition(condition); })) return false;
            const auto base = rules.records.find(effect.base);
            if (base == rules.records.end()) return false;
            if (base->second.associated) {
                const auto form = formsBySource.find(base->second.associated);
                const auto source = rules.records.find(base->second.associated);
                if (base->second.archetype == 35) {
                    if (source == rules.records.end() || source->second.signature != "SPEL") return false;
                    continue;
                }
                if (form == formsBySource.end() || !form->second || !form->second->As<RE::BGSExplosion>() || source == rules.records.end() ||
                    source->second.editorID != form->second->GetFormEditorID()) return false;
            }
        }
    }
    return true;
}

bool InstallEngine(const std::string& key, const Profile& profile)
{
    struct Rank { RE::BGSPerk* perk; std::vector<NativeEntry*> entries; };
    std::vector<Rank> pending;
    const auto rollback = [&] {
        for (const auto& rank : pending) for (auto* entry : rank.entries) {
            for (unsigned tab = 0; tab < entry->conditionCount; ++tab)
                for (auto* item = entry->conditions[tab].head; item;) { auto* next = item->next; RE::free(item); item = next; }
            RE::free(entry->conditions); RE::free(entry);
        }
        return false;
    };
    using Type = unsigned (*)(const void*);
    for (std::size_t i = 0; i < profile.perks.size(); ++i) {
        const auto target = formsBySource.find(profile.perks[i]);
        auto* perk = target != formsBySource.end() && target->second ? target->second->As<RE::BGSPerk>() : nullptr;
        if (!perk || perk->perkEntries.size() != profile.ranks[i].size()) return rollback();
        pending.push_back({perk, {}});
        for (std::size_t j = 0; j < profile.ranks[i].size(); ++j) {
            const auto& source = profile.ranks[i][j];
            const auto* original = reinterpret_cast<const NativeEntry*>(perk->perkEntries[j]);
            if (source.type != "EntryPoint" || !original || reinterpret_cast<Type>(original->vtable[4])(original) != 2 ||
                original->point != source.point || original->operation != source.operation || !original->data) return rollback();
            auto* copy = RE::calloc<NativeEntry>(1);
            auto* conditions = RE::calloc<RE::TESCondition>(original->conditionCount);
            if (!copy || !conditions) { RE::free(copy); RE::free(conditions); return rollback(); }
            *copy = *original; copy->conditions = conditions;
            pending.back().entries.push_back(copy);
            for (const auto& [tab, rows] : source.conditions) {
                if (tab >= copy->conditionCount) return rollback();
                auto** tail = &conditions[tab].head;
                for (const auto& check : rows) {
                    auto* item = RE::calloc<RE::TESConditionItem>(1);
                    if (!item) return rollback();
                    *tail = item; tail = &item->next;
                    item->data.value = check.comparison;
                    item->data.compareOr = check.flags & 1;
                    item->data.condition = check.flags >> 5;
                    item->data.object = static_cast<RE::CONDITIONITEMOBJECT>(check.runOn);
                    item->data.functionData.function = static_cast<RE::SCRIPT_OUTPUT>(check.function);
                    if (check.function == 10017) {
                        item->data.functionData.function = RE::SCRIPT_OUTPUT::kScript_GetIsReference;
                        item->data.functionData.param[0] = RE::PlayerCharacter::GetSingleton();
                    } else if (check.parameter) {
                        const auto record = rules.records.find(check.parameter);
                        if (record != rules.records.end() && record->second.editorID == "Rads" && check.function == 14)
                            item->data.functionData.param[0] = companionGlow;
                        else {
                            const auto form = formsBySource.find(check.parameter);
                            if (form == formsBySource.end() || !form->second) return rollback();
                            item->data.functionData.param[0] = form->second;
                        }
                    }
                }
            }
        }
    }
    for (const auto& rank : pending) {
        rank.perk->perkEntries.clear();
        for (auto* entry : rank.entries) rank.perk->perkEntries.push_back(reinterpret_cast<RE::BGSPerkEntry*>(entry));
    }
    engineReady.insert(key);
    return true;
}
}

bool Install()
{
    std::lock_guard lock(mutex);
    if (installed) return true;
    if (!explosionsReady)
        explosionsReady = fusionframework::explosions::AddListener(0, [](RE::Explosion* explosion, const fusionframework::explosions::SpawnData& data) {
            OnExplosionSpawned(explosion, data.source);
        });
    try {
        const auto& catalog = ghoul::CatalogJson();
        if (!ghoul::Available() || !catalog.value("available", false)) return false;
        std::vector<std::string> skipped;
        rules = Rules::Read(catalog.at("native_rules"), &skipped);
        for (const auto& entry : skipped) spdlog::warn("perk ghoul: skipped {}", entry);
        ghoulKeyword = forms::LookupForm<RE::BGSKeyword>(0x0EAFB7, "Fallout4.esm");
        if (catalog.at("forms").at("glow").is_string())
            if (auto* form = Resolve(catalog.at("forms").at("glow").get<std::string>())) companionGlow = form->As<RE::ActorValueInfo>();
        for (const auto& [id, record] : rules.records) if (!record.binding.empty()) formsBySource[id] = Resolve(record.binding);
        for (const auto& [key, profile] : rules.cards)
            for (std::size_t i = 0; i < profile.perks.size(); ++i) markers[profile.perks[i]] = {key, static_cast<unsigned>(i + 1)};
        for (const auto& [id, record] : rules.records) {
            constexpr std::string_view prefix = "GHL_LGN_FeralRage0";
            if (record.signature != "PERK" || !record.editorID.starts_with(prefix) || record.editorID.size() != prefix.size() + 1) continue;
            const auto rank = static_cast<unsigned>(record.editorID.back() - '0');
            if (rank >= 1 && rank <= 4) feralRageRanks[id] = rank;
        }
        feralRageReady = feralRageRanks.size() == 4;
        for (const auto& [key, profile] : rules.cards) if (profile.kind == "mad_scientist" && ReadyProfile(profile)) {
            bool resolved = true;
            for (const auto id : profile.perks) {
                const auto form = formsBySource.find(id);
                resolved = resolved && form != formsBySource.end() && form->second && form->second->As<RE::BGSPerk>();
            }
            if (resolved) {
                for (const auto id : profile.perks) formsBySource.at(id)->As<RE::BGSPerk>()->perkEntries.clear();
                energyReady = perkcombat::InstallEnergyBonus(key, profile.perks, TypedEnergyBonus);
            }
        }
        for (const auto& [key, profile] : rules.cards) {
            if (!ReadyProfile(profile)) continue;
            if (EngineKind(profile.kind) && companionGlow) InstallEngine(key, profile);
            if (profile.kind == "bone_shatterer" || profile.kind == "eye_of_the_hunter") {
                bool resolved = true;
                for (const auto id : profile.perks) resolved &= formsBySource.contains(id) && formsBySource.at(id) && formsBySource.at(id)->As<RE::BGSPerk>();
                if (!resolved) continue;
                for (const auto id : profile.perks) formsBySource.at(id)->As<RE::BGSPerk>()->perkEntries.clear();
            }
            if (profile.kind == "bone_shatterer") limbReady = perkcombat::InstallLimbBonus(key, profile.perks, LimbBonus);
            if (profile.kind == "eye_of_the_hunter") accuracyReady = perkdefense::InstallEyeHunter(profile.perks, AccuracyBonus);
        }
        radiationHook = fusionframework::hooks::Install({ids::PerkGhoul::ModifyActorValue,
            reinterpret_cast<void*>(Modify), reinterpret_cast<void**>(&originalModify)}, "perk ghoul");
        installed = !rules.cards.empty();
        spdlog::info("perk ghoul: loaded {} source profiles; radiation context {}", rules.cards.size(), radiationHook);
    } catch (const std::exception& error) {
        rules = {}; formsBySource.clear(); markers.clear(); feralRageRanks.clear(); feralRageReady = false;
        spdlog::warn("perk ghoul: source native rules unavailable: {}", error.what());
    }
    return installed;
}

bool SupportsCard(std::string_view key)
{
    std::lock_guard lock(mutex);
    const auto found = rules.cards.find(std::string(key));
    return installed && found != rules.cards.end() && (engineReady.contains(std::string(key)) || SupportedKind(found->second.kind)) && ReadyProfile(found->second) &&
        (found->second.kind != "wild_west_hands" || perkutility::InstantReloadReady()) &&
        (found->second.kind == "wild_west_hands" || found->second.kind == "rad_specialist" ||
         found->second.kind == "gun_tricks" || found->second.kind == "breathe_it_in" || found->second.kind == "action_ghoul" ||
         found->second.kind == "jaguar_speed" || found->second.kind == "battle_genes" || found->second.kind == "glowing_one" ||
         found->second.kind == "eye_of_the_hunter" || found->second.kind == "bone_shatterer" || EngineKind(found->second.kind) || ghoul::HitHookReady());
}

bool FeralRageReady() { return feralRageReady; }

bool OwnsEffects(std::string_view key)
{
    const auto found = rules.cards.find(std::string(key));
    return SupportsCard(key) && found != rules.cards.end() && found->second.kind != "mad_scientist" &&
        found->second.kind != "bone_shatterer" && found->second.kind != "eye_of_the_hunter" && !EngineKind(found->second.kind);
}

float InstantReloadChance()
{
    if (!loaded) return 0;
    const auto cards = cachedCards.load();
    const auto context = PlayerContext(*cards);
    if (!context.resources.active) return 0;
    float chance{};
    for (const auto& [key, profile] : rules.cards) {
        const auto rank = cards->find(key);
        if (profile.kind != "wild_west_hands" || rank == cards->end()) continue;
        Entries(profile, rank->second, [&](const Entry& entry) {
            if (entry.point != 182 || !Matches(entry, context)) return;
            for (const auto& [tab, conditions] : entry.conditions) for (const auto& condition : conditions)
                if (condition.function == 77 && condition.flags >> 5 == 5) chance = std::max(chance, condition.comparison / 100);
        });
    }
    return std::clamp(chance, 0.0F, 1.0F);
}

float TypedEnergyBonus()
{
    if (!loaded) return 0;
    const auto cards = cachedCards.load();
    const auto context = PlayerContext(*cards);
    if (!context.resources.active) return 0;
    float result{};
    for (const auto& [key, profile] : rules.cards) {
        const auto rank = cards->find(key);
        if (profile.kind != "mad_scientist" || rank == cards->end()) continue;
        Entries(profile, rank->second, [&](const Entry& entry) {
            if (entry.type != "Ability") return;
            for (const auto& effect : rules.records.at(entry.spell).effects)
                if (rules.records.at(effect.base).stat == "STAT_DmgEnergy" && Matches(effect.conditions, context)) result += effect.magnitude / 100;
        });
    }
    return result;
}

float SourceBonus(std::string_view kind, std::string_view stat)
{
    if (!loaded) return 0;
    const auto cards = cachedCards.load();
    auto context = PlayerContext(*cards);
    if (!context.resources.active || !context.player) return 0;
    RE::BGSObjectInstance equipped{nullptr, nullptr};
    context.player->GetEquippedItem(&equipped, RE::BGSEquipIndex{0});
    context.base = equipped.object ? equipped.object->As<RE::TESObjectWEAP>() : nullptr;
    if (context.base) context.weapon = equipped.instanceData ? static_cast<const RE::TESObjectWEAP::InstanceData*>(equipped.instanceData.get()) : &context.base->weaponData;
    float result{};
    for (const auto& [key, profile] : rules.cards) {
        const auto rank = cards->find(key);
        if (profile.kind != kind || rank == cards->end()) continue;
        Entries(profile, rank->second, [&](const Entry& entry) {
            if (entry.type != "Ability") return;
            for (const auto& effect : rules.records.at(entry.spell).effects)
                if (rules.records.at(effect.base).stat == stat && Matches(effect.conditions, context)) result += effect.magnitude;
        });
    }
    return result;
}
float LimbBonus() { return SourceBonus("bone_shatterer", "STAT_DmgLimbs"); }
float AccuracyBonus() { return SourceBonus("eye_of_the_hunter", "STAT_VATSAccuracy"); }

float EnvironmentalRadiationMultiplier()
{
    if (!loaded || !radiationEffect) return 1;
    const auto cards = cachedCards.load();
    auto context = PlayerContext(*cards);
    if (!context.resources.active) return 1;
    context.activeEffect = radiationEffect;
    float multiplier = 1;
    for (const auto& [key, profile] : rules.cards) {
        const auto rank = cards->find(key);
        if (profile.kind != "rad_specialist" || rank == cards->end()) continue;
        Entries(profile, rank->second, [&](const Entry& entry) {
            if (entry.point == 203 && entry.operation == 3 && Matches(entry, context)) multiplier *= entry.value;
        });
    }
    return std::isfinite(multiplier) && multiplier > 0 ? multiplier : 1;
}

void BeforeLoad() { std::lock_guard lock(mutex); loaded = false; cachedCards = std::make_shared<const CardRanks>(); fired.clear(); grenades.clear(); pendingExplosions.clear(); appliedExplosions.clear(); ++generation; }
void OnGameLoaded()
{
    auto cards = perkcards::EffectiveCardRanks();
    std::lock_guard lock(mutex);
    loaded = installed && validSave;
    cachedCards = std::make_shared<const CardRanks>(std::move(cards));
    for (const auto& [key, profile] : rules.cards) {
        if (!EngineKind(profile.kind)) continue;
        for (const auto id : profile.perks) {
            const auto form = formsBySource.find(id);
            auto* perk = form != formsBySource.end() && form->second ? form->second->As<RE::BGSPerk>() : nullptr;
            if (!perk) continue;
            for (auto* raw : perk->perkEntries) {
                const auto* entry = reinterpret_cast<const NativeEntry*>(raw);
                if (!entry || !entry->conditions) continue;
                for (unsigned tab = 0; tab < entry->conditionCount; ++tab)
                    for (auto* item = entry->conditions[tab].head; item; item = item->next)
                        if (item->data.functionData.function == RE::SCRIPT_OUTPUT::kScript_GetIsReference)
                            item->data.functionData.param[0] = RE::PlayerCharacter::GetSingleton();
            }
        }
    }
    for (const auto& [id, timer] : pendingDebuffs) {
        auto* form = RE::TESForm::GetFormByID(id);
        if (auto* actor = form ? form->As<RE::Actor>() : nullptr) debuffs.emplace(id, std::pair{actor->GetHandle(), timer});
    }
    for (const auto& [id, percent] : pendingGrenades) {
        auto* form = RE::TESForm::GetFormByID(id);
        auto* reference = form ? form->As<RE::TESObjectREFR>() : nullptr;
        if (auto* projectile = reference ? reference->IsProjectile() : nullptr) {
            auto handle = projectile->GetHandle();
            grenades.emplace(handle.get_handle(), GrenadeReceipt{handle, percent});
        }
    }
    for (const auto id : pendingAppliedExplosions) {
        auto* form = RE::TESForm::GetFormByID(id);
        auto* reference = form ? form->As<RE::TESObjectREFR>() : nullptr;
        if (auto* explosion = reference ? reference->IsExplosion() : nullptr) {
            auto handle = explosion->GetHandle();
            appliedExplosions.emplace(handle.get_handle(), handle);
        }
    }
    pendingDebuffs.clear(); pendingGrenades.clear(); pendingAppliedExplosions.clear();
}
void Update(RE::PlayerCharacter* player, float delta)
{
    auto cards = perkcards::EffectiveCardRanks();
    std::lock_guard lock(mutex);
    if (!loaded || !player) return;
    cachedCards = std::make_shared<const CardRanks>(cards);
    auto* ui = RE::UI::GetSingleton();
    if (!std::isfinite(delta) || delta <= 0 || delta > 1 || (ui && ui->menuMode)) return;
    const bool active = ghoul::IsGhoul() && !cards.empty();
    const auto* av = RE::ActorValue::GetSingleton();
    const std::array values{av->apRateMult, av->speedMult, av->weapReloadSpeedMult, av->radExposureResistance};
    const std::array<float, 4> desired{active ? SourceBonus("action_ghoul", "ActionPointsRateMult") : 0,
        active ? SourceBonus("jaguar_speed", "SpeedMult") : 0, active ? SourceBonus("gun_tricks", "WeapReloadSpeedMult") : 0,
        active ? -SourceBonus("breathe_it_in", "RadResistExposure") : 0};
    for (std::size_t i = 0; i < desired.size(); ++i) {
        const auto change = desired[i] - appliedPassives[i];
        if (std::isfinite(change) && change != 0) player->ModActorValue(RE::ACTOR_VALUE_MODIFIER::kTemporary, *values[i], change);
        appliedPassives[i] = desired[i];
    }
    if (!active) { science = {}; debuffs.clear(); return; }
    const auto heal = SourceBonus("battle_genes", "Health");
    if (heal > 0) player->RestoreActorValue(*av->health, heal * delta);
    nearbySeconds -= delta;
    if (nearbySeconds <= 0) {
        nearestHostile = 100000;
        if (auto* world = RE::TES::GetSingleton()) world->ForEachReference([&](RE::TESObjectREFR* reference) {
            auto* actor = reference ? reference->As<RE::Actor>() : nullptr;
            if (actor && actor != player && !actor->IsDead(false) && actor->GetHostileToActor(player))
                nearestHostile = std::min(nearestHostile, (actor->GetPosition() - player->GetPosition()).Length() / 70.0F);
            return RE::BSContainer::ForEachResult::kContinue;
        });
        nearbySeconds = .25F;
    }
    for (const auto& [key, profile] : rules.cards) {
        const auto rank = cards.find(key);
        if (profile.kind != "glowing_one" || rank == cards.end() || !companionGlow) continue;
        const auto context = PlayerContext(cards);
        float range{}, gain{};
        Entries(profile, rank->second, [&](const Entry& entry) {
            if (entry.type != "Ability") return;
            for (const auto& effect : rules.records.at(entry.spell).effects) {
                const auto& base = rules.records.at(effect.base);
                if (!Matches(effect.conditions, context)) continue;
                if (base.archetype == 35) range = std::max(range, effect.magnitude * 70);
                if (base.editorID == "GHL_GlowingOneUIDummyEffect") gain = std::max(gain, effect.magnitude);
            }
        });
        if (gain <= 0 || range <= 0) continue;
        if (auto* world = RE::TES::GetSingleton()) world->ForEachReference([&](RE::TESObjectREFR* reference) {
            auto* actor = reference ? reference->As<RE::Actor>() : nullptr;
            if (!actor || actor == player || actor->IsDead(false) || (actor->GetPosition() - player->GetPosition()).Length() > range ||
                !ghoulKeyword || !actor->HasKeyword(ghoulKeyword)) return RE::BSContainer::ForEachResult::kContinue;
            const auto capacity = actor->GetPermanentActorValue(*av->health) + actor->GetModifier(RE::ACTOR_VALUE_MODIFIER::kTemporary, *av->health);
            actor->SetBaseActorValue(*companionGlow, std::clamp(actor->GetBaseActorValue(*companionGlow) + gain * delta, 0.0F, std::max(0.0F, capacity)));
            return RE::BSContainer::ForEachResult::kContinue;
        });
    }
    science.Advance(delta);
    std::erase_if(debuffs, [&](auto& entry) { entry.second.second.Advance(delta); return !entry.second.second.remaining || !entry.second.first.get(); });
    std::erase_if(grenades, [](const auto& entry) { return !entry.second.projectile.get(); });
    std::erase_if(pendingExplosions, [](const auto& entry) { return !entry.second.first.get(); });
    std::erase_if(appliedExplosions, [](const auto& entry) { return !entry.second.get(); });
}

float OnHit(RE::Actor* target, RE::HitData* hit)
{
    const auto cards = perkcards::EffectiveCardRanks();
    std::lock_guard lock(mutex);
    if (!loaded || !target || !hit || ownExplosion || target->IsDead(false) || !std::isfinite(hit->healthDamage) || hit->healthDamage <= 0 ||
        hit->reflectedDamage > 0 || hit->flags.any(RE::HitData::Flag::kPredictDamage, RE::HitData::Flag::kPredictBaseDamage, RE::HitData::Flag::kRicochet)) return 0;
    const auto attacker = hit->aggressor.get();
    if (!attacker) return 0;
    const auto source = hit->sourceRef.get();
    if (source && source->IsExplosion())
        for (const auto& [id, record] : rules.records) if (record.signature == "EXPL") {
            const auto form = formsBySource.find(id);
            if (form != formsBySource.end() && form->second == source->GetObjectReference()) return 0;
        }
    const auto selected = [&](std::string_view kind) {
        return std::ranges::any_of(rules.cards, [&](const auto& row) { return row.second.kind == kind && cards.contains(row.first); });
    };
    if (const auto debuff = debuffs.find(attacker->GetFormID()); selected("feral_presence") && debuff != debuffs.end() && debuff->second.second.remaining > 0) {
        const float multiplier = 1 - std::clamp(debuff->second.second.percent, 0.0F, 100.0F) / 100;
        hit->healthDamage *= multiplier; hit->targetedLimbDamage *= multiplier;
    }
    auto context = PlayerContext(cards);
    if (!context.player || !context.resources.active) return 0;
    context.target = target;
    if (target == context.player) {
        for (const auto& [key, profile] : rules.cards) {
            const auto rank = cards.find(key);
            if (profile.kind != "science_monster" || rank == cards.end()) continue;
            Entries(profile, rank->second, [&](const Entry& entry) {
                if (entry.point != 193 || !Matches(entry, context)) return;
                for (const auto& effect : rules.records.at(entry.spell).effects)
                    if (Matches(effect.conditions, context)) science.Set(effect.magnitude, effect.duration);
            });
        }
        return 0;
    }
    if (attacker.get() != context.player) return 0;
    const RE::BGSObjectInstance* weapon = &hit->weapon;
    if (!weapon->object && source) {
        if (auto* projectile = source->IsProjectile()) weapon = &projectile->weaponSource;
        else if (auto* explosion = source->IsExplosion()) weapon = &explosion->weaponSource;
    }
    if (weapon->object) {
        context.base = weapon->object->As<RE::TESObjectWEAP>();
        if (context.base) context.weapon = weapon->instanceData ? static_cast<const RE::TESObjectWEAP::InstanceData*>(weapon->instanceData.get()) : &context.base->weaponData;
    }
    context.powerAttack = hit->flags.any(RE::HitData::Flag::kPowerAttack);
    const auto type = context.weapon ? *context.weapon->type : RE::WEAPON_TYPE::kHandToHand;
    context.bash = itemrules::IsBashHit(type, hit->flags.any(RE::HitData::Flag::kMeleeAttack), hit->flags.any(RE::HitData::Flag::kBash, RE::HitData::Flag::kTimedBash));
    if (const auto* parts = target->GetBodyPartData(); parts && hit->damageLimb.underlying() < std::size(parts->partArray)) {
        const auto* part = parts->partArray[hit->damageLimb.underlying()];
        context.weakSpot = part && part->data.damageMult > 1;
    }
    float percent = selected("science_monster") && science.remaining > 0 ? science.percent : 0;
    for (const auto& [key, profile] : rules.cards) {
        const auto rank = cards.find(key);
        if (rank == cards.end() || !SupportedKind(profile.kind) || profile.kind == "wild_west_hands" || profile.kind == "rad_specialist") continue;
        Entries(profile, rank->second, [&](const Entry& entry) {
            if (entry.type == "Ability") {
                for (const auto& effect : rules.records.at(entry.spell).effects) {
                    if (!Matches(effect.conditions, context)) continue;
                    const auto& stat = rules.records.at(effect.base).stat;
                    if (stat == "STAT_DmgAll" || (stat == "STAT_DmgPowerAttack" && context.powerAttack) ||
                        (stat == "STAT_DmgBash" && context.bash) || (stat == "STAT_DmgVsWeakSpot" && context.weakSpot)) percent += effect.magnitude;
                }
            } else if (entry.point == 51 && entry.spell && Matches(entry, context)) {
                for (const auto& effect : rules.records.at(entry.spell).effects) {
                    if (!Matches(effect.conditions, context)) continue;
                    const auto& base = rules.records.at(effect.base);
                    if (profile.kind == "rad_reaver" && base.stat == "Rads") ghoul::GainGlow(effect.magnitude);
                    else if (entry.recipient == 3 && base.stat == "Rads") ghoul::SpendGlow(effect.magnitude);
                    else if (profile.kind == "feral_presence") debuffs[target->GetFormID()] = {target->GetHandle(), {effect.magnitude, effect.duration}};
                    else if (base.associated) {
                        const auto found = formsBySource.find(base.associated);
                        auto* explosion = found != formsBySource.end() && found->second ? found->second->As<RE::BGSExplosion>() : nullptr;
                        if (explosion) QueueExplosion(*target, *explosion);
                    }
                }
            }
        });
    }
    return percent;
}

void OnExplosionSpawned(RE::Explosion* explosion, RE::TESObjectREFR* source)
{
    std::lock_guard lock(mutex);
    if (!loaded || !explosion || !source || !source->IsProjectile()) return;
    auto handle = explosion->GetHandle();
    if (appliedExplosions.contains(handle.get_handle())) return;
    const auto receipt = grenades.find(source->GetHandle().get_handle());
    if (receipt == grenades.end()) {
        pendingExplosions[handle.get_handle()] = {handle, source->GetHandle()};
        return;
    }
    const float multiplier = 1 + receipt->second.percent / 100;
    explosion->damageMult *= multiplier;
    if (std::isfinite(explosion->calculatedDamage) && explosion->calculatedDamage >= 0) explosion->calculatedDamage *= multiplier;
    appliedExplosions[handle.get_handle()] = handle;
}

void OnWeaponFired(std::uint64_t token, const RE::BSTArray<RE::NiPointer<RE::Projectile>, RE::BSScrapArrayAllocator>& projectiles)
{
    const auto cards = perkcards::EffectiveCardRanks();
    std::lock_guard lock(mutex);
    if (!loaded || !token || projectiles.empty()) return;
    auto context = PlayerContext(cards);
    if (!context.resources.active) return;
    for (const auto& projectile : projectiles) {
        if (!projectile || !projectile->weaponSource.object) continue;
        context.base = projectile->weaponSource.object->As<RE::TESObjectWEAP>();
        if (!context.base) continue;
        context.weapon = projectile->weaponSource.instanceData ? static_cast<const RE::TESObjectWEAP::InstanceData*>(projectile->weaponSource.instanceData.get()) : &context.base->weaponData;
        if (*context.weapon->type != RE::WEAPON_TYPE::kGrenade) continue;
        auto handle = projectile->GetHandle();
        if (grenades.contains(handle.get_handle())) continue;
        float percent{};
        if (const auto prior = fired.find(token); prior != fired.end()) percent = prior->second;
        else {
            for (const auto& [key, profile] : rules.cards) {
                const auto rank = cards.find(key);
                if (profile.kind != "bomb_scientist" || rank == cards.end() || !SupportedKind(profile.kind)) continue;
                Entries(profile, rank->second, [&](const Entry& entry) {
                    if (entry.type == "Ability") {
                        for (const auto& effect : rules.records.at(entry.spell).effects)
                            if (rules.records.at(effect.base).stat == "STAT_DmgGrenade" && Matches(effect.conditions, context)) percent += effect.magnitude;
                    }
                });
                Entries(profile, rank->second, [&](const Entry& entry) {
                    if (entry.point != 170 || !Matches(entry, context)) return;
                    for (const auto& effect : rules.records.at(entry.spell).effects)
                        if (Matches(effect.conditions, context) && rules.records.at(effect.base).stat == "Rads") ghoul::SpendGlow(effect.magnitude);
                });
            }
            if (fired.size() >= 1024) fired.erase(fired.begin());
            fired[token] = percent;
        }
        grenades.insert_or_assign(handle.get_handle(), GrenadeReceipt{handle, percent});
        if (std::isfinite(projectile->damage) && projectile->damage > 0) projectile->damage *= 1 + percent / 100;
        for (auto it = pendingExplosions.begin(); it != pendingExplosions.end();) {
            if (it->second.second != handle) { ++it; continue; }
            const auto reference = it->second.first.get();
            if (auto* explosion = reference ? reference->IsExplosion() : nullptr) OnExplosionSpawned(explosion, projectile.get());
            it = pendingExplosions.erase(it);
        }
    }
}

void Revert() { BeforeLoad(); std::lock_guard lock(mutex); appliedPassives = {}; science = {}; debuffs.clear(); pendingDebuffs.clear(); pendingGrenades.clear(); pendingAppliedExplosions.clear(); validSave = true; seenRecord = false; preserved.clear(); }
void Save(const F4SE::SerializationInterface* serial)
{
    std::lock_guard lock(mutex);
    if (validSave) {
        nlohmann::json rows = nlohmann::json::array();
        for (const auto& [id, entry] : debuffs) rows.push_back({{"actor", id}, {"percent", entry.second.percent}, {"remaining", entry.second.remaining}});
        nlohmann::json projectiles = nlohmann::json::array(), explosions = nlohmann::json::array();
        for (const auto& [handle, receipt] : grenades)
            if (const auto projectile = receipt.projectile.get()) projectiles.push_back({{"projectile", projectile->GetFormID()}, {"percent", receipt.percent}});
        for (const auto& [handle, ref] : appliedExplosions)
            if (const auto explosion = ref.get()) explosions.push_back(explosion->GetFormID());
        const auto bytes = nlohmann::json{{"science", {{"percent", science.percent}, {"remaining", science.remaining}}}, {"debuffs", rows}, {"grenades", projectiles}, {"explosions", explosions}, {"passives", appliedPassives}}.dump();
        if (serial->OpenRecord(kSaveTag, 2)) serial->WriteRecordData(bytes.data(), static_cast<unsigned>(bytes.size()));
    }
    for (const auto& [version, bytes] : preserved) if (serial->OpenRecord(kSaveTag, version)) serial->WriteRecordData(bytes.data(), static_cast<unsigned>(bytes.size()));
}
bool LoadRecord(const F4SE::SerializationInterface* serial, std::uint32_t type, std::uint32_t version, std::uint32_t length)
{
    if (type != kSaveTag) return false;
    std::lock_guard lock(mutex);
    if (length > 1024 * 1024) { validSave = false; return true; }
    std::string bytes(length, '\0');
    if (serial->ReadRecordData(bytes.data(), length) != length) { validSave = false; return true; }
    if ((version != 1 && version != 2) || seenRecord) { validSave = false; preserved.emplace_back(version, std::move(bytes)); return true; }
    seenRecord = true;
    try {
        const auto json = nlohmann::json::parse(bytes);
        if (version == 2) {
            appliedPassives = json.at("passives").get<decltype(appliedPassives)>();
            for (const auto value : appliedPassives) if (!std::isfinite(value)) throw std::runtime_error("invalid ghoul passive lease");
        }
        const auto timed = [](const auto& row) {
            TimedEffect value{row.at("percent"), row.at("remaining")};
            if (!std::isfinite(value.percent) || value.percent < 0 || !std::isfinite(value.remaining) || value.remaining < 0) throw std::runtime_error("invalid ghoul timer");
            return value;
        };
        science = timed(json.at("science"));
        pendingDebuffs.clear(); pendingGrenades.clear(); pendingAppliedExplosions.clear();
        for (const auto& row : json.at("debuffs")) {
            const auto id = serial->ResolveFormID(row.at("actor").get<unsigned>());
            if (id) pendingDebuffs.emplace(*id, timed(row));
        }
        for (const auto& row : json.value("grenades", nlohmann::json::array())) {
            const float percent = row.at("percent");
            if (!std::isfinite(percent) || percent < 0) throw std::runtime_error("invalid ghoul grenade receipt");
            if (const auto id = serial->ResolveFormID(row.at("projectile").get<unsigned>())) pendingGrenades.emplace(*id, percent);
        }
        for (const auto& row : json.value("explosions", nlohmann::json::array()))
            if (const auto id = serial->ResolveFormID(row.get<unsigned>())) pendingAppliedExplosions.insert(*id);
    } catch (const std::exception&) { validSave = false; preserved.emplace_back(version, std::move(bytes)); }
    return true;
}
}
