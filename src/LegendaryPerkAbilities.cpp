#include "pch.h"
#include "LegendaryPerkAbilities.h"
#include "LegendaryPerkCatalog.h"
#include "ItemRules.h"
#include "fusionframework/WeaponTypes.h"
#include "FormLookup.h"
#include "GameIDs.h"
#include "PerkVaultBoy.h"
#include "PlayerGhoul.h"
#include "RespawnHooks.h"
#include "Teams.h"
#include <RE/E/Explosion.h>
#include <RE/P/Projectile.h>
#include <mutex>
#include <random>
#include <unordered_map>
#include <nlohmann/json.hpp>

namespace b21tfa::legendary::abilities {
namespace {
using Json = nlohmann::json;
std::recursive_mutex mutex;
Timers timers;
std::array<std::uint8_t, kCards.size()> ranks{};
bool loaded{}, installed{}, hitHookReady{}, deathHookReady{}, validSave{true}, seenRecord{};
std::uint32_t generation{};
std::vector<std::pair<std::uint32_t, std::vector<std::uint8_t>>> preserved;
struct TargetEffects { Debuff follow, team; };
std::unordered_map<std::uint32_t, TargetEffects> effects;
struct KillingHit { unsigned melee{}, ranged{}, thrown{}; };
std::unordered_map<std::uint32_t, KillingHit> killingHits;
std::array<RE::AlchemyItem*, 2> chems{};
std::vector<RE::AlchemyItem*> reviveItems;
std::array<std::array<RE::BGSExplosion*, 4>, 3> killExplosions{};
RE::BGSExplosion* palmExplosion{};
RE::BGSExplosion* splashExplosion{};

unsigned Rank(std::string_view key)
{
    for (std::size_t i = 0; i < kCards.size(); ++i) if (key == kCards[i].key) return ranks[i];
    return 0;
}

float RandomPercent()
{
    static std::mt19937 engine{std::random_device{}()};
    return std::generate_canonical<float, 24>(engine) * 100;
}

bool Has(const RE::TESObjectWEAP::InstanceData* weapon, const char* keyword)
{
    return weapon && weapon->keywords && weapon->keywords->HasKeywordString(keyword);
}

bool OwnExplosion(const RE::HitData& hit)
{
    const auto ref = hit.sourceRef.get();
    const auto* base = ref ? ref->GetObjectReference() : nullptr;
    if (!base) return false;
    if (base == palmExplosion || base == splashExplosion) return true;
    for (const auto& group : killExplosions) for (const auto* explosion : group) if (base == explosion) return true;
    return false;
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
static_assert(offsetof(SpawnExplosionData, origin) == 0x40);
static_assert(offsetof(SpawnExplosionData, spawnRef) == 0x20);
static_assert(offsetof(SpawnExplosionData, scale) == 0x80);

void Explode(RE::BGSExplosion* base, RE::Actor& target)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!base || !player || !target.GetParentCell() || !target.Get3D()) return;
    SpawnExplosionData data{};
    data.base = base;
    data.cell = target.GetParentCell();
    data.owner = player;
    data.explodedRef = &target;
    data.origin = target.GetPosition();
    data.rotation.MakeIdentity();
    using Spawn = RE::Explosion* (*)(SpawnExplosionData&);
    static REL::Relocation<Spawn> spawn{ids::Explosion::SpawnExplosion};
    spawn(data);
}

template<class Work>
void Queue(RE::Actor& target, Work work)
{
    const auto epoch = generation;
    if (auto* tasks = F4SE::GetTaskInterface()) tasks->AddTask([handle = target.GetHandle(), epoch, work] {
        std::lock_guard lock(mutex);
        const auto ref = handle.get();
        auto* actor = ref ? ref->As<RE::Actor>() : nullptr;
        if (loaded && validSave && epoch == generation && actor) work(*actor);
    });
}

void Splash(RE::Actor& target, unsigned rank, float damage)
{
    auto* tes = RE::TES::GetSingleton();
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!tes || !player || !splashExplosion || !ValidRank(rank)) return;
    Explode(splashExplosion, target);
    const float radius = splashExplosion->data.outerRadius * (rank == 4 ? 1.5F : 1);
    tes->ForEachReferenceInRange(target.GetPosition(), radius, [&](RE::TESObjectREFR* ref) {
        auto* actor = ref ? ref->As<RE::Actor>() : nullptr;
        if (actor && actor != player && actor != &target && !actor->IsDead(false) &&
            !actor->IsDisabled() && actor->GetHostileToActor(player))
            actor->HandleHealthDamage(player, damage * kSplashFraction[rank - 1]);
        return RE::BSContainer::ForEachResult::kContinue;
    });
}

// The queued work calls PlayerGhoul outside the abilities mutex: PlayerGhoul calls into this module under its own lock.
void FeedOnKill(unsigned rank)
{
    const auto epoch = generation;
    if (auto* tasks = F4SE::GetTaskInterface()) tasks->AddTask([rank, epoch] {
        {
            std::lock_guard lock(mutex);
            if (!loaded || !validSave || epoch != generation) return;
        }
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player || player->IsDead(false)) return;
        player->RestoreActorValue(*RE::ActorValue::GetSingleton()->health, kActionDietHealth[rank - 1]);
        ghoul::ReduceFeral(kActionDietFeral[rank - 1]);
    });
}

class DeathWatch : public RE::BSTEventSink<RE::TESDeathEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESDeathEvent& event, RE::BSTEventSource<RE::TESDeathEvent>*) override
    {
        if (!event.dead || !event.actorDying) return RE::BSEventNotifyControl::kContinue;
        std::lock_guard lock(mutex);
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (const auto rank = Rank("ActionDiet"); loaded && validSave && ValidRank(rank) && player &&
            event.actorKiller.get() == player && event.actorDying.get() != player) FeedOnKill(rank);
        const auto id = event.actorDying->formID;
        const auto it = killingHits.find(id);
        if (it == killingHits.end()) return RE::BSEventNotifyControl::kContinue;
        const auto hit = it->second;
        killingHits.erase(it);
        effects.erase(id);
        if (!loaded || !validSave || event.actorKiller.get() != RE::PlayerCharacter::GetSingleton())
            return RE::BSEventNotifyControl::kContinue;
        auto* actor = event.actorDying->As<RE::Actor>();
        if (!actor) return RE::BSEventNotifyControl::kContinue;
        const std::array<unsigned, 3> eligible{hit.melee, hit.ranged, hit.thrown};
        for (std::size_t i = 0; i < eligible.size(); ++i) {
            const auto rank = eligible[i];
            if (Proc(rank, i == 2 ? kDetonationChance : kExplosionChance, RandomPercent())) {
                auto* explosion = killExplosions[i][rank - 1];
                Queue(*actor, [explosion](RE::Actor& dead) { Explode(explosion, dead); });
            }
        }
        return RE::BSEventNotifyControl::kContinue;
    }
};
DeathWatch deathWatch;

std::uint32_t Count(RE::PlayerCharacter& player, RE::AlchemyItem* item)
{
    std::uint32_t count{};
    if (item) player.GetItemCount(count, item, false);
    return count;
}

void GenerateChem(RE::PlayerCharacter& player, std::size_t slot, unsigned rank, float delta)
{
    if (!ValidRank(rank) || !chems[slot]) return;
    const auto rule = (slot == 0 ? kBrawling : kSurvival)[rank - 1];
    if (timers.generators[slot] + delta < rule.seconds) { timers.generators[slot] += delta; return; }
    const auto count = Generate(timers.generators[slot], rule, delta, Count(player, chems[slot]));
    if (!count) return;
    player.AddObjectToContainer(chems[slot], {}, static_cast<std::int32_t>(count), nullptr, RE::ITEM_REMOVE_REASON::kNone);
    perkvaultboy::Show(slot == 0 ? "LGNBrawlingChemist" : "LGNSurvivalShortcut");
}
}

void Install()
{
    std::lock_guard lock(mutex);
    if (installed) return;
    chems[0] = forms::LookupForm<RE::AlchemyItem>(0x5A5DB3, "SeventySix.esm");
    chems[1] = forms::LookupForm<RE::AlchemyItem>(0x5CBB7E, "SeventySix.esm");
    constexpr std::array<std::array<std::uint32_t, 4>, 3> ids{{
        {0x5A5E1B, 0x5A5E1C, 0x5A5E1D, 0x5A5E1E},
        {0x5A5E4A, 0x5A5E4B, 0x5A5E4C, 0x5A5E4D},
        {0x5A6094, 0x5A6095, 0x5A6096, 0x5A6097}}};
    for (std::size_t group = 0; group < ids.size(); ++group)
        for (std::size_t rank = 0; rank < 4; ++rank)
            killExplosions[group][rank] = forms::LookupForm<RE::BGSExplosion>(ids[group][rank], "SeventySix.esm");
    palmExplosion = forms::LookupForm<RE::BGSExplosion>(0x5A5DFA, "SeventySix.esm");
    splashExplosion = forms::LookupForm<RE::BGSExplosion>(0x5D29C0, "SeventySix.esm");
    if (auto* list = forms::LookupForm<RE::BGSListForm>(0x5A0178, "SeventySix.esm"))
        list->ForEachForm([](RE::TESForm* form) {
            if (auto* item = form->As<RE::AlchemyItem>()) reviveItems.push_back(item);
            return RE::BSContainer::ForEachResult::kContinue;
        });
    if (auto* item = forms::LookupForm<RE::AlchemyItem>(0x23736, "Fallout4.esm"); item &&
        std::find(reviveItems.begin(), reviveItems.end(), item) == reviveItems.end()) reviveItems.push_back(item);
    deathHookReady = respawnhooks::DeathHookReady();
    RE::TESDeathEvent::GetEventSource()->RegisterSink(&deathWatch);
    installed = true;
}

void SetHitHookReady(bool ready) { std::lock_guard lock(mutex); hitHookReady = ready; }

bool Ready(std::string_view key)
{
    if (key == "ActionDiet" && !ghoul::Available()) return false;
    std::lock_guard lock(mutex);
    if (!installed || !validSave) return false;
    if (key == "ActionDiet") return true;
    if (key == "BrawlingChemist") return chems[0] != nullptr;
    if (key == "SurvivalShortcut") return chems[1] != nullptr;
    if (key == "PowerArmorReboot") return deathHookReady && !reviveItems.empty();
    if (!hitHookReady) return false;
    if (key == "ElectricAbsorption" || key == "FollowThrough" || key == "TakingOneForTheTeam") return true;
    if (key == "ExplodingPalm") return palmExplosion != nullptr;
    if (key == "HackAndSlash") return splashExplosion && splashExplosion->data.outerRadius > 0;
    const auto group = key == "CollateralDamage" ? 0 : key == "FarFlungFireworks" ? 1 : key == "DetonationContagion" ? 2 : -1;
    return group >= 0 && std::all_of(killExplosions[group].begin(), killExplosions[group].end(), [](auto* p) { return p != nullptr; });
}

const RE::TESObjectWEAP::InstanceData* HitWeapon(const RE::HitData& hit)
{
    if (const auto* weapon = hit.weapon.object ? hit.weapon.object->As<RE::TESObjectWEAP>() : nullptr)
        return hit.weapon.instanceData ? static_cast<const RE::TESObjectWEAP::InstanceData*>(hit.weapon.instanceData.get()) : &weapon->weaponData;
    const auto source = hit.sourceRef.get();
    if (!source) return nullptr;
    if (const auto* explosion = source->IsExplosion(); explosion && explosion->weaponSource.object)
        if (const auto* weapon = explosion->weaponSource.object->As<RE::TESObjectWEAP>())
            return explosion->weaponSource.instanceData ? static_cast<const RE::TESObjectWEAP::InstanceData*>(explosion->weaponSource.instanceData.get()) : &weapon->weaponData;
    if (const auto* projectile = source->IsProjectile(); projectile && projectile->weaponSource.object)
        if (const auto* weapon = projectile->weaponSource.object->As<RE::TESObjectWEAP>())
            return projectile->weaponSource.instanceData ? static_cast<const RE::TESObjectWEAP::InstanceData*>(projectile->weaponSource.instanceData.get()) : &weapon->weaponData;
    return nullptr;
}

void SetRanks(std::span<const std::uint8_t> next)
{
    std::lock_guard lock(mutex);
    if (next.size() == ranks.size()) std::copy(next.begin(), next.end(), ranks.begin());
}

void OnHit(RE::Actor* target, RE::HitData* hit)
{
    std::lock_guard lock(mutex);
    if (!loaded || !validSave || !target || !hit || target->IsDead(false) || !std::isfinite(hit->healthDamage) ||
        hit->healthDamage <= 0 || hit->flags.any(RE::HitData::Flag::kPredictDamage, RE::HitData::Flag::kPredictBaseDamage)) return;
    auto* player = RE::PlayerCharacter::GetSingleton();
    const auto aggressor = hit->aggressor.get();
    if (!player || !aggressor || aggressor.get() == target) return;
    if (const auto found = effects.find(target->formID); found != effects.end()) {
        const auto multiplier = found->second.follow.Multiplier() * found->second.team.Multiplier();
        hit->healthDamage *= multiplier;
    }
    killingHits.erase(target->formID);
    if (OwnExplosion(*hit) || hit->reflectedDamage > 0 || hit->flags.any(RE::HitData::Flag::kRicochet)) return;
    const auto* data = HitWeapon(*hit);
    const auto source = hit->sourceRef.get();
    const bool explosion = hit->flags.any(RE::HitData::Flag::kExplosion) || (source && source->IsExplosion());
    if (!data && (explosion || !hit->flags.any(RE::HitData::Flag::kMeleeAttack))) return;
    const auto type = data ? *data->type : RE::WEAPON_TYPE::kHandToHand;
    const bool bash = itemrules::IsBashHit(type, hit->flags.any(RE::HitData::Flag::kMeleeAttack),
        hit->flags.any(RE::HitData::Flag::kBash, RE::HitData::Flag::kTimedBash));
    const bool melee = !bash && (itemrules::IsMeleeWeaponType(type) || type == RE::WEAPON_TYPE::kHandToHand);
    const bool ranged = !bash && itemrules::IsRangedWeaponType(type);
    const bool thrown = type == RE::WEAPON_TYPE::kGrenade && explosion && Has(data, "WeaponTypeExplosive") &&
        (Has(data, "WeaponTypeThrown") || Has(data, "WeaponTypeGrenade"));
    if (aggressor.get() == player) {
        killingHits[target->formID] = {melee ? Rank("CollateralDamage") : 0, ranged ? Rank("FarFlungFireworks") : 0,
            thrown ? Rank("DetonationContagion") : 0};
        if (ranged && hit->flags.any(RE::HitData::Flag::kSneakAttack) && !explosion)
            effects[target->formID].follow.Apply(Rank("FollowThrough"));
        if (melee && !explosion) {
            const auto rank = Rank("ExplodingPalm");
            if (type == RE::WEAPON_TYPE::kHandToHand && Proc(rank, kPalmChance, RandomPercent()))
                Queue(*target, [](RE::Actor& actor) { Explode(palmExplosion, actor); });
            const auto splash = Rank("HackAndSlash");
            if (splash && !Has(data, "WeaponTypeAutomaticMelee"))
                Queue(*target, [splash, damage = hit->healthDamage](RE::Actor& actor) { Splash(actor, splash, damage); });
        }
    }
    if (target == player) {
        if (teams::HasMembers()) effects[aggressor->formID].team.Apply(Rank("TakingOneForTheTeam"));
        const auto rank = Rank("ElectricAbsorption");
        if (RE::PowerArmor::PlayerInPowerArmor() && (Has(data, "WeaponTypeLaser") || Has(data, "WeaponTypeEnergy")) &&
            !(aggressor->GetNPC() && aggressor->GetNPC()->HasKeywordString("HTO_EncounterKeyword")) &&
            Proc(rank, kExplosionChance, RandomPercent())) {
            Queue(*player, [](RE::Actor& actor) {
                if (actor.IsDead(false) || !RE::PowerArmor::PlayerInPowerArmor()) return;
                auto* value = RE::ActorValue::GetSingleton()->powerArmorBattery;
                const float charge = actor.GetActorValue(*value);
                // By name: CommonLib's fNewBatteryCapacity has only an OG id, so NG/AE read the wrong address.
                auto* settings = RE::GameSettingCollection::GetSingleton();
                const auto* capacity = settings ? settings->GetSetting("fNewBatteryCapacity") : nullptr;
                const float maximum = capacity ? capacity->GetFloat() : 0;
                if (std::isfinite(charge) && std::isfinite(maximum) && maximum > 0)
                    actor.RestoreActorValue(*value, std::clamp(maximum - charge, 0.0F, maximum * .1F));
                timers.electricHealing = 2;
            });
        }
    }
}

void Update(RE::PlayerCharacter* player, float delta)
{
    std::lock_guard lock(mutex);
    if (!loaded || !validSave || !player || !std::isfinite(delta) || delta <= 0 || delta > 1) return;
    timers.reboot.remaining = std::max(0.0F, timers.reboot.remaining - delta);
    for (auto it = effects.begin(); it != effects.end();) {
        it->second.follow.Tick(delta);
        it->second.team.Tick(delta);
        if (it->second.follow.remaining == 0 && it->second.team.remaining == 0) it = effects.erase(it);
        else ++it;
    }
    GenerateChem(*player, 0, Rank("BrawlingChemist"), delta);
    GenerateChem(*player, 1, Rank("SurvivalShortcut"), delta);
    if (timers.electricHealing > 0) {
        auto* health = RE::ActorValue::GetSingleton()->health;
        const float amount = player->GetPermanentActorValue(*health) * .05F * std::min(delta, timers.electricHealing);
        if (std::isfinite(amount) && amount > 0) player->RestoreActorValue(*health, amount);
        timers.electricHealing = std::max(0.0F, timers.electricHealing - delta);
    }
}

bool InterceptPlayerDeath(RE::PlayerCharacter* player)
{
    std::lock_guard lock(mutex);
    if (!loaded || !validSave || !player) return false;
    const auto rank = Rank("PowerArmorReboot");
    auto* health = RE::ActorValue::GetSingleton()->health;
    const float before = player->GetActorValue(*health);
    if (!RebootEligible(rank, RE::PowerArmor::PlayerInPowerArmor(), !player->IsDead(false), before, timers.reboot.remaining)) return false;
    auto* manager = RE::ActorEquipManager::GetSingleton();
    if (!manager) return false;
    for (auto* item : reviveItems) {
        const auto held = Count(*player, item);
        if (!held) continue;
        const bool used = manager->EquipObject(player, RE::BGSObjectInstance{item, nullptr}, 0, 1, nullptr, false, true, true, true, false);
        if (used && Count(*player, item) < held) {
            const float current = player->GetActorValue(*health);
            if (current < 1) player->RestoreActorValue(*health, 1 - current);
            timers.reboot = {kRebootSeconds[rank - 1], kRebootSeconds[rank - 1]};
            spdlog::info("legendary perks: Power Armor Reboot consumed {:08X}; cooldown {}s", item->formID, timers.reboot.total);
            perkvaultboy::Show("LGNReboot");
            return true;
        }
    }
    return false;
}

Cooldown PowerArmorRebootCooldown()
{
    std::lock_guard lock(mutex);
    return loaded && validSave ? timers.reboot : Cooldown{};
}

void BeforeLoad() { std::lock_guard lock(mutex); loaded = false; ++generation; ranks.fill(0); killingHits.clear(); }
void OnGameLoaded() { std::lock_guard lock(mutex); loaded = validSave; }
void Revert()
{
    std::lock_guard lock(mutex);
    BeforeLoad(); timers = {}; effects.clear(); validSave = true; seenRecord = false; preserved.clear();
}

void Save(const F4SE::SerializationInterface* serial)
{
    std::lock_guard lock(mutex);
    if (!validSave) {
        for (const auto& [version, bytes] : preserved)
            if (serial->OpenRecord(kSaveTag, version)) serial->WriteRecordData(bytes.data(), static_cast<std::uint32_t>(bytes.size()));
        return;
    }
    Json rows = Json::array();
    for (const auto& [id, effect] : effects) rows.push_back({id, effect.follow.remaining, effect.follow.rank, effect.team.remaining, effect.team.rank});
    const auto text = Json{{"generators", timers.generators}, {"reboot", {timers.reboot.remaining, timers.reboot.total}},
        {"healing", timers.electricHealing}, {"targets", rows}}.dump();
    if (!serial->OpenRecord(kSaveTag, 1) || !serial->WriteRecordData(text.data(), static_cast<std::uint32_t>(text.size())))
        spdlog::error("legendary perks: could not save gameplay timers");
}

bool LoadRecord(const F4SE::SerializationInterface* serial, std::uint32_t type, std::uint32_t version, std::uint32_t length)
{
    if (type != kSaveTag) return false;
    std::lock_guard lock(mutex);
    std::vector<std::uint8_t> bytes(length);
    const auto read = serial->ReadRecordData(bytes.data(), length);
    preserved.emplace_back(version, bytes);
    try {
        if (seenRecord || version != 1 || length > 262144 || read != length) throw std::runtime_error("unsupported ability state");
        seenRecord = true;
        const auto data = Json::parse(bytes);
        Timers next;
        next.generators = data.at("generators").get<std::array<float, 2>>();
        next.reboot = {data.at("reboot").at(0), data.at("reboot").at(1)};
        next.electricHealing = data.at("healing");
        if (!next.Valid()) throw std::runtime_error("invalid timers");
        std::unordered_map<std::uint32_t, TargetEffects> targets;
        for (const auto& row : data.at("targets")) {
            TargetEffects effect{{row.at(1), row.at(2)}, {row.at(3), row.at(4)}};
            if (!effect.follow.Valid() || !effect.team.Valid()) throw std::runtime_error("invalid target effect");
            const auto id = serial->ResolveFormID(row.at(0).get<std::uint32_t>()).value_or(0);
            if (id) targets[id] = effect;
        }
        timers = next;
        effects = std::move(targets);
    } catch (const std::exception& error) {
        validSave = false;
        spdlog::error("legendary perks: gameplay state preserved and disabled: {}", error.what());
    }
    return true;
}
}
