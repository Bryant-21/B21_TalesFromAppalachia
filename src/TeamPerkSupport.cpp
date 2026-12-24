#include "pch.h"
#include "TeamPerkSupport.h"
#include "TeamPerkSupportRules.h"
#include "Teams.h"
#include "FormLookup.h"
#include "PlayerMutations.h"
#include "PapyrusCompat.h"
#include "PerkCards.h"
#include "PerkCardSupport.h"
#include "PerkCardSupportRules.h"
#include "PerkVaultBoy.h"
#include "PerkCardExtras.h"
#include <RE/E/Explosion.h>
#include <RE/P/Projectile.h>
#include <array>
#include <map>
#include <mutex>
#include <random>
#include <nlohmann/json.hpp>

namespace b21tfa::teamsupport {
namespace {
std::recursive_mutex mutex;
bool installed{}, loaded{}, validSave{true}, foundSave{};
float emtCooldown{};
std::map<unsigned, Healing> healing;
std::vector<std::pair<unsigned, std::string>> preserved;
RE::BGSKeyword *flameKeyword{}, *flamerKeyword{}, *turretKeyword{}, *foodKeyword{}, *drinkKeyword{};
RE::BGSKeyword *foodKeyword4{}, *drinkKeyword4{}, *turretKeyword76{};
RE::TESForm* fireDamage{};
RE::TESGlobal* radiusGlobal{};
RE::ActorValueInfo *hungerValue{}, *thirstValue{};
using DrinkFn = bool (*)(RE::Actor*, RE::AlchemyItem*, std::uint32_t);
DrinkFn originalDrink{};
struct PerkBinding {
    unsigned id;
    RE::BGSPerk* perk{};
    std::vector<RE::BGSPerkEntry*> original;
};
std::array<PerkBinding, 12> bindings{{{0x029285}, {0x3E956A}, {0x51ABC2}, {0x51ABC4},
    {0x382A4D}, {0x382A55}, {0x382A56}, {0x3808B0}, {0x3808BE}, {0x3808BF}, {0x505BCD}, {0x505BCE}}};

bool Drink(RE::Actor* actor, RE::AlchemyItem* item, std::uint32_t stack)
{
    const auto originalChance = item ? item->data.addictionChance : 0;
    if (item && actor == RE::PlayerCharacter::GetSingleton()) item->data.addictionChance = perkextras::AddictionChance(item, originalChance);
    const auto accepted = originalDrink(actor, item, stack);
    if (item) item->data.addictionChance = originalChance;
    if (accepted && item && actor == RE::PlayerCharacter::GetSingleton()) { Consumed(item); perkextras::Consumed(item); }
    return accepted;
}

template<class T> T* Form(unsigned id, const char* plugin = "SeventySix.esm")
{
    return forms::LookupForm<T>(id, plugin);
}
bool HasPerk(RE::PlayerCharacter* player, unsigned id)
{
    auto* perk = Form<RE::BGSPerk>(id);
    if (!player || !perk) return false;
    RE::TESConditionItem condition{};
    condition.data.value = 1;
    condition.data.functionData.function = RE::SCRIPT_OUTPUT::kScript_HasPerk;
    condition.data.functionData.param[0] = perk;
    return condition.IsTrue(player, player);
}
void SuppressConvertedEntries()
{
    for (auto& binding : bindings) {
        binding.perk = Form<RE::BGSPerk>(binding.id);
        if (!binding.perk) continue;
        binding.original.assign(binding.perk->perkEntries.begin(), binding.perk->perkEntries.end());
        binding.perk->perkEntries.clear();
    }
}
void RemoveSourceAbilities(RE::PlayerCharacter& player)
{
    using Type = std::uint32_t (*)(const void*);
    using Remove = void (*)(const void*, RE::Actor*);
    for (const auto& binding : bindings) {
        for (const auto* entry : binding.original) {
            if (!entry) continue;
            const auto* table = *reinterpret_cast<std::uintptr_t* const*>(entry);
            // BGSPerkEntry: GetType slot 4; RemovePerkEntry(Actor*) slot 12.
            if (reinterpret_cast<Type>(table[4])(entry) == 1)
                reinterpret_cast<Remove>(table[12])(entry, &player);
        }
        if (binding.perk && HasPerk(&player, binding.id)) {
            const auto rank = player.GetPerkRank(binding.perk);
            player.RemovePerk(binding.perk);
            player.AddPerk(binding.perk, rank);
        }
    }
}
float Radius()
{
    return radiusGlobal && std::isfinite(radiusGlobal->value) && radiusGlobal->value > 0 ? radiusGlobal->value : 768;
}
bool Near(RE::Actor* actor, RE::PlayerCharacter* player)
{
    if (!actor || !player || actor->IsDead(false) || actor->IsDisabled() || !actor->Get3D() ||
        !actor->GetParentCell() || !player->GetParentCell()) return false;
    if (actor->GetParentCell() != player->GetParentCell() &&
        (actor->GetParentCell()->IsInterior() || player->GetParentCell()->IsInterior())) return false;
    const auto difference = actor->GetPosition() - player->GetPosition();
    return Nearby(difference.Dot(difference), Radius());
}
unsigned StimKind(RE::AlchemyItem* item)
{
    if (item == Form<RE::AlchemyItem>(0x3078C2)) return 1;
    if (item == Form<RE::AlchemyItem>(0x023736, "Fallout4.esm") || item == Form<RE::AlchemyItem>(0x023736)) return 2;
    if (item == Form<RE::AlchemyItem>(0x117DF9)) return 3;
    return 0;
}
bool FlameHit(const RE::HitData& hit)
{
    auto instance = hit.weapon;
    if (!instance.object) {
        const auto source = hit.sourceRef.get();
        if (source) {
            if (const auto* projectile = source->IsProjectile()) instance = projectile->weaponSource;
            else if (const auto* explosion = source->IsExplosion()) instance = explosion->weaponSource;
        }
    }
    const auto* weapon = instance.object ? instance.object->As<RE::TESObjectWEAP>() : nullptr;
    if (!weapon) return false;
    const auto* data = instance.instanceData ? static_cast<const RE::TESObjectWEAP::InstanceData*>(instance.instanceData.get()) : &weapon->weaponData;
    if (*data->type == RE::WEAPON_TYPE::kGrenade || *data->type == RE::WEAPON_TYPE::kMine) return false;
    const auto has = [&](RE::BGSKeyword* key) { return key && (weapon->HasKeyword(key) || (data->keywords && data->keywords->HasKeyword(key))); };
    if (has(flameKeyword)) return true;
    if (hit.flags.any(RE::HitData::Flag::kExplosion)) return false;
    if (has(flamerKeyword)) return true;
    if (data->damageTypes && fireDamage)
        for (const auto& damage : *data->damageTypes) if (damage.first == fireDamage && damage.second.i > 0) return true;
    return false;
}
bool InSourceFriendlyHealing(RE::Actor* actor)
{
    auto* effects = actor ? actor->GetActiveEffectList() : nullptr;
    auto* setting = Form<RE::EffectSetting>(0x4FE04F);
    if (!effects || !setting) return false;
    for (const auto& item : effects->data) {
        const auto* active = item.get();
        if (!active || !active->effect || active->effect->effectSetting != setting ||
            active->flags.any(RE::ActiveEffect::Flags::kInactive, RE::ActiveEffect::Flags::kDispelled,
                RE::ActiveEffect::Flags::kWornOff, RE::ActiveEffect::Flags::kRemovedEffects) ||
            (active->duration > 0 && active->elapsedSeconds >= active->duration)) continue;
        return true;
    }
    return false;
}
void Heal(RE::Actor* actor, float fraction)
{
    auto* values = RE::ActorValue::GetSingleton();
    if (!actor || !values || fraction <= 0) return;
    const float maximum = actor->GetPermanentActorValue(*values->health) + actor->GetModifier(RE::ACTOR_VALUE_MODIFIER::kTemporary, *values->health);
    const float room = maximum - actor->GetActorValue(*values->health);
    if (std::isfinite(maximum) && maximum > 0 && std::isfinite(room) && room > 0)
        actor->RestoreActorValue(*values->health, std::min(room, maximum * fraction));
}
bool CastReviveBonus(RE::Actor* actor)
{
    auto* spell = Form<RE::SpellItem>(0x18731E);
    auto* game = RE::GameVM::GetSingleton();
    const auto vm = game ? game->GetVM() : nullptr;
    if (!vm || !spell || !actor) return false;
    RE::BSScript::Variable receiver;
    if (!papyrus::PackForm(*vm, RE::BSScript::GetVMTypeID<RE::SpellItem>(), spell, receiver)) return false;
    std::array<RE::BSScript::Variable, 2> values;
    if (!papyrus::PackForm(*vm, RE::BSScript::GetVMTypeID<RE::TESObjectREFR>(), actor, values[0])) return false;
    values[1] = values[0];
    const auto handle = vm->GetObjectHandlePolicy().GetHandleForObject(RE::BSScript::GetVMTypeID<RE::SpellItem>(), spell);
    return vm->DispatchMethodCall(handle, "Spell", "Cast",
        [values](RE::BSScrapArray<RE::BSScript::Variable>& out) {
            out.assign(values.begin(), values.end());
            return true;
        }, RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor>{});
}
bool Revive(RE::Actor* actor)
{
    if (!actor || actor->IsDead(false) || !Down(actor->lifeState)) return false;
    auto* values = RE::ActorValue::GetSingleton();
    if (!values || !CastReviveBonus(actor)) return false;
    actor->RestoreActorValue(*values->health, std::max(0.0F, 1.0F - actor->GetActorValue(*values->health)));
    actor->SetLifeState(RE::ACTOR_LIFE_STATE::kAlive);
    actor->InitiateGetUpPackage();
    if (Down(actor->lifeState)) return false;
    return true;
}
void ApplyTimers(const F4SE::SerializationInterface* serial, const nlohmann::json& data)
{
    const float cooldown = data.at("emt").get<float>();
    if (!std::isfinite(cooldown) || cooldown < 0 || cooldown > 180 || data.at("healing").size() > 256)
        throw std::runtime_error("invalid timers");
    std::map<unsigned, Healing> next;
    for (const auto& row : data.at("healing")) {
        if (!row.is_array() || row.size() != 6) throw std::runtime_error("invalid healing entry");
        Healing h{row[1], row[2], row[3], row[4], row[5]};
        for (float value : {h.friendlySeconds, h.friendlyRate, h.medicSeconds, h.medicBurstSeconds, h.medicRate})
            if (!std::isfinite(value) || value < 0 || value > 60) throw std::runtime_error("invalid healing timer");
        if (const auto id = serial->ResolveFormID(row[0].get<unsigned>())) next.insert_or_assign(*id, h);
    }
    emtCooldown = cooldown; healing = std::move(next);
}
}

bool OnHit(RE::Actor* target, const RE::HitData* hit)
{
    const auto ranks = perkcards::EffectiveCardRanks();
    std::lock_guard lock(mutex);
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!loaded || !validSave || !player || !target || !hit || target->IsDead(false) || target->IsDisabled() ||
        Down(target->lifeState) || !teams::IsMember(target->GetFormID()) || hit->aggressor.get().get() != player ||
        hit->flags.any(RE::HitData::Flag::kPredictDamage, RE::HitData::Flag::kPredictBaseDamage) ||
        (turretKeyword && target->HasKeyword(turretKeyword)) || (turretKeyword76 && target->HasKeyword(turretKeyword76))) return false;
    const auto rank = perksupport::Rank(ranks, "3E996E:SeventySix.esm");
    if (!rank || !FlameHit(*hit)) return false;
    if (!InSourceFriendlyHealing(target)) healing[target->GetFormID()].Friendly(rank);
    perkvaultboy::Show("FriendlyFire");
    return true;
}

void Consumed(RE::AlchemyItem* item)
{
    const auto ranks = perkcards::EffectiveCardRanks();
    std::lock_guard lock(mutex);
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!loaded || !validSave || !player || player->IsDead(false) || !item) return;
    const auto medic = perksupport::Rank(ranks, "3872E1:SeventySix.esm");
    const auto philanthropist = perksupport::Rank(ranks, "3808C0:SeventySix.esm");
    const auto epidemic = perksupport::Rank(ranks, "505BD1:SeventySix.esm");
    const auto stim = StimKind(item);
    const bool food = (foodKeyword && item->HasKeyword(foodKeyword)) || (foodKeyword4 && item->HasKeyword(foodKeyword4));
    const bool drink = (drinkKeyword && item->HasKeyword(drinkKeyword)) || (drinkKeyword4 && item->HasKeyword(drinkKeyword4));
    // Anti-Epidemic names exactly Disease Cure (3E08A8) and Antibiotics (3E08A9); FO4's Antibiotics stand in for the latter.
    const bool cure = item == Form<RE::AlchemyItem>(0x3E08A8) || item == Form<RE::AlchemyItem>(0x3E08A9) ||
        item == Form<RE::AlchemyItem>(0x0008AB, "Fallout4.esm");
    if (!(medic && stim) && !(philanthropist && (food || drink)) && !(epidemic && cure)) return;
    static std::mt19937 random{std::random_device{}()};
    const bool shareCure = epidemic && cure && (epidemic == 2 || std::uniform_int_distribution<unsigned>(0, 1)(random) == 0);
    bool healed{}, cured{};
    for (const auto& member : teams::Members()) {
        auto* actor = RE::TESForm::GetFormByID<RE::Actor>(member.formID);
        if (!Near(actor, player)) continue;
        if (medic && stim) { healing[member.formID].Medic(medic, stim); healed = true; }
        if (shareCure) { playermutations::CureOneDisease(actor); cured = true; }
        if (philanthropist) {
            for (auto* need : {food ? hungerValue : nullptr, drink ? thirstValue : nullptr}) {
                if (!need) continue;
                const float current = actor->GetBaseActorValue(*need);
                if (std::isfinite(current) && current > 0)
                    actor->SetBaseActorValue(*need, std::max(0.0F, current - 500 * philanthropist));
            }
        }
    }
    if (healed) perkvaultboy::Show("TeamMedic");
    if (cured) perkvaultboy::Show("AntiEpidemic");
}

void Update(RE::PlayerCharacter* player, float delta)
{
    const auto ranks = perkcards::EffectiveCardRanks();
    std::lock_guard lock(mutex);
    if (!loaded || !validSave || !player || player->IsDead(false) || !std::isfinite(delta) || delta <= 0 || delta > 1) return;
    emtCooldown = std::max(0.0F, emtCooldown - delta);
    for (auto it = healing.begin(); it != healing.end();) {
        auto* actor = RE::TESForm::GetFormByID<RE::Actor>(it->first);
        if (!actor || actor->IsDead(false) || actor->IsDisabled() || !teams::IsMember(it->first)) { it = healing.erase(it); continue; }
        Heal(actor, it->second.Tick(delta));
        if (it->second.Active()) ++it;
        else it = healing.erase(it);
    }
    if (emtCooldown > 0 || !perksupport::Rank(ranks, "18731C:SeventySix.esm")) return;
    for (const auto& member : teams::Members()) {
        auto* actor = RE::TESForm::GetFormByID<RE::Actor>(member.formID);
        if (Near(actor, player) && Revive(actor)) {
            emtCooldown = 180;
            perkvaultboy::Show("EMT");
            perksupport::OnRevived(actor, player);
            break;
        }
    }
}

void Install()
{
    if (installed) return;
    SuppressConvertedEntries();
    flameKeyword = Form<RE::BGSKeyword>(0x51850D);
    flamerKeyword = Form<RE::BGSKeyword>(0x225760, "Fallout4.esm");
    turretKeyword = Form<RE::BGSKeyword>(0x0B2BF3, "Fallout4.esm");
    foodKeyword = Form<RE::BGSKeyword>(0x055ECC);
    drinkKeyword = Form<RE::BGSKeyword>(0x0F4AEC);
    foodKeyword4 = Form<RE::BGSKeyword>(0x055ECC, "Fallout4.esm");
    drinkKeyword4 = Form<RE::BGSKeyword>(0x0F4AEC, "Fallout4.esm");
    turretKeyword76 = Form<RE::BGSKeyword>(0x0B2BF3);
    fireDamage = forms::LookupForm(0x060A82, "Fallout4.esm");
    radiusGlobal = Form<RE::TESGlobal>(0x3808AA);
    hungerValue = Form<RE::ActorValueInfo>(0x01C5E6);
    thirstValue = Form<RE::ActorValueInfo>(0x01C5E8);
    REL::Relocation<std::uintptr_t> table{RE::VTABLE::PlayerCharacter[0]};
    originalDrink = reinterpret_cast<DrinkFn>(table.write_vfunc(0x119, Drink));
    installed = true;
}
bool SupportsCard(std::string_view key)
{
    std::lock_guard lock(mutex);
    if (!installed) return false;
    if (key == "18731C:SeventySix.esm") return bindings[0].perk && Form<RE::SpellItem>(0x18731E);
    if (key == "3E996E:SeventySix.esm") return bindings[1].perk && (flameKeyword || flamerKeyword);
    if (key == "3872E1:SeventySix.esm") return bindings[4].perk && Form<RE::AlchemyItem>(0x023736, "Fallout4.esm");
    if (key == "3808C0:SeventySix.esm") return bindings[7].perk && hungerValue && thirstValue &&
        (foodKeyword || foodKeyword4) && (drinkKeyword || drinkKeyword4);
    if (key == "505BD1:SeventySix.esm") return bindings[10].perk &&
        (Form<RE::AlchemyItem>(0x3E08A8) || Form<RE::AlchemyItem>(0x3E08A9));
    return false;
}
void BeforeLoad() { std::lock_guard lock(mutex); loaded = false; }
void OnGameLoaded()
{
    std::lock_guard lock(mutex);
    auto* player = RE::PlayerCharacter::GetSingleton();
    loaded = installed && validSave && player;
    if (loaded) RemoveSourceAbilities(*player);
}
float EMTCooldown() { std::lock_guard lock(mutex); return loaded && validSave ? emtCooldown : 0; }
void Revert()
{
    std::lock_guard lock(mutex);
    loaded = false; validSave = true; foundSave = false;
    emtCooldown = 0; healing.clear(); preserved.clear();
}
void Save(const F4SE::SerializationInterface* serial)
{
    std::lock_guard lock(mutex);
    if (!validSave) {
        for (const auto& [version, bytes] : preserved) if (serial->OpenRecord(kSaveTag, version))
            serial->WriteRecordData(bytes.data(), static_cast<unsigned>(bytes.size()));
        return;
    }
    nlohmann::json entries = nlohmann::json::array();
    for (const auto& [id, h] : healing) entries.push_back({id, h.friendlySeconds, h.friendlyRate,
        h.medicSeconds, h.medicBurstSeconds, h.medicRate});
    const auto bytes = nlohmann::json{{"emt", emtCooldown}, {"healing", entries}}.dump();
    if (!serial->OpenRecord(kSaveTag, 1) || !serial->WriteRecordData(bytes.data(), static_cast<unsigned>(bytes.size())))
        spdlog::error("team support perks: could not save timers");
}
bool LoadRecord(const F4SE::SerializationInterface* serial, unsigned type, unsigned version, unsigned length)
{
    if (type != kSaveTag) return false;
    std::lock_guard lock(mutex);
    std::string bytes(length, '\0');
    const auto read = serial->ReadRecordData(bytes.data(), length);
    preserved.emplace_back(version, bytes);
    try {
        if (foundSave || version != 1 || read != length) throw std::runtime_error("incompatible timer record");
        ApplyTimers(serial, nlohmann::json::parse(bytes));
        foundSave = true;
    } catch (const std::exception& error) {
        validSave = false;
        spdlog::error("team support perks: {}", error.what());
    }
    return true;
}
bool LoadLegacyRecord(const F4SE::SerializationInterface* serial, unsigned version, std::string_view bytes)
{
    const auto data = nlohmann::json::parse(bytes, nullptr, false);
    if (!data.is_object() || !data.contains("emt")) return false;
    std::lock_guard lock(mutex);
    preserved.emplace_back(version, bytes);
    // A Savior that failed to load re-saved the team records it had swallowed ahead of this module's own,
    // so an older save can hold stale copies; the last one is current.
    try {
        if (version != 1) throw std::runtime_error("incompatible timer record");
        ApplyTimers(serial, data);
    } catch (const std::exception& error) {
        validSave = false;
        spdlog::error("team support perks: {}", error.what());
    }
    return true;
}
}
