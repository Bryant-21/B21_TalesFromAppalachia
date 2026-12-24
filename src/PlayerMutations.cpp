#include "pch.h"
#include "ItemRules.h"
#include "fusionframework/PlayerUpdate.h"
#include "fusionframework/WeaponTypes.h"
#include "FormLookup.h"
#include "PapyrusCompat.h"
#include "PerkCards.h"
#include "PlayerMutations.h"
#include "PlayerMutationState.h"
#include "PluginCatalog.h"
#include "PluginCatalogRules.h"
#include "Teams.h"
#include "UiText.h"

#include <atomic>
#include <map>
#include <mutex>
#include <random>
#include <unordered_map>
#include <unordered_set>
#include <nlohmann/json.hpp>

namespace b21tfa::playermutations {
namespace {
constexpr auto kPlugin = "B21_TalesFromAppalachia.esm";
constexpr auto kScript = "B21:B21_TFA_PlayerMutationsNative";
constexpr unsigned kBase = 0xFEA000, kExtra = 0xFEA800;
constexpr std::array<unsigned, kCount> kSerums{0x505BD4,0x50A5BC,0x50A5BF,0x50A5C6,0x50A5C9,
    0x50A5CB,0x50A5CD,0x50A5D2,0x50A5D0,0x50A5D6,0x50A5C4,0x50A5E3,0x50A5E7,0x50A5EA,
    0x50A5F0,0x50A5F3,0x50A5F6,0x50A5F9,0x50A5FC};
std::recursive_mutex mutex;
State state;
bool installed{}, loaded{}, validSave{true}, foundSave{}, enhanced{}, moving{};
std::atomic_uint32_t generation{};
unsigned classFreak{};
float reconcileSeconds{}, attackSeconds{};
std::array<float, 2> burstCooldown{};
std::array<std::array<RE::BGSPerk*, 24>, kCount> perks{};
std::unordered_map<unsigned, RE::BGSPerk*> extraPerks;
// EXTRA+0x52 Enhanced, +0x53/+0x54/+0x55 ClassFreak rank 1/2/3.
// Optional: kept out of extraPerks so a missing entry never trips its abort-on-null check.
std::array<RE::BGSPerk*, 4> mutationFlagPerks{};
std::unordered_map<unsigned, unsigned> triggers;
std::unordered_map<unsigned, int> foods;
std::unordered_set<unsigned> companions;
std::unordered_map<unsigned, std::unordered_map<RE::BGSPerk*, bool>> applied;
std::vector<std::pair<unsigned, std::vector<std::uint8_t>>> preserved;
RE::BGSKeyword *meatKeyword{}, *vegetableKeyword{}, *chemKeyword{}, *diseaseKeyword{}, *appalachianDiseaseKeyword{};
RE::ActorValueInfo* mutationCount{};
RE::NiPointer<RE::bhkCharacterController> gravityController;
float gravityOriginal{}, gravityApplied{};
std::mt19937 randomEngine{std::random_device{}()};

template<class T> T* Form(unsigned local, const char* plugin = kPlugin)
{
    auto* data = RE::TESDataHandler::GetSingleton();
    return data ? b21tfa::forms::LookupForm<T>(local, plugin) : nullptr;
}

unsigned Random(unsigned count) { return std::uniform_int_distribution<unsigned>(0, count - 1)(randomEngine); }

bool HasPerk(RE::Actor* actor, RE::BGSPerk* perk)
{
    if (!actor || !perk) return false;
    RE::TESConditionItem condition{};
    condition.data.value = 1;
    condition.data.functionData.function = static_cast<RE::SCRIPT_OUTPUT>(448);
    condition.data.functionData.param[0] = perk;
    return condition.IsTrue(actor, actor);
}

void SetPerk(RE::Actor* actor, RE::BGSPerk* perk, bool enabled)
{
    if (!actor || !perk) return;
    auto& actorPerks = applied[actor->GetFormID()];
    auto [it, first] = actorPerks.try_emplace(perk, enabled);
    if (!first && it->second == enabled) return;
    if (!first || HasPerk(actor, perk) != enabled) {
        if (enabled) actor->AddPerk(perk, 0);
        else actor->RemovePerk(perk);
    }
    it->second = enabled;
}

struct CardPerks {
    unsigned classFreak{};
    bool strange{}, starched{};
};

CardPerks ReadCardPerks()
{
    const auto cards = perkcards::EffectiveCardRanks();
    const auto rank = [&](const char* key) -> unsigned {
        const auto found = cards.find(key);
        return found == cards.end() ? 0 : found->second;
    };
    return {std::min(rank("391F13:SeventySix.esm"), 3U),
        rank("3860B7:SeventySix.esm") != 0, rank("397CB2:SeventySix.esm") != 0};
}

float Penalty() { return 1 - static_cast<float>(classFreak) * .25F; }

bool HasKeyword(RE::BGSKeywordForm* form, RE::BGSKeyword* keyword)
{
    return form && keyword && form->HasKeyword(keyword);
}

int FoodType(RE::TESForm* form)
{
    if (!form) return 0;
    if (const auto it = foods.find(form->GetFormID()); it != foods.end()) return it->second;
    auto* alch = form->As<RE::AlchemyItem>();
    if (!alch) return 0;
    if (HasKeyword(alch, meatKeyword)) return 1;
    if (HasKeyword(alch, vegetableKeyword)) return 2;
    return 0;
}

float FoodScale(RE::TESForm* form)
{
    const auto type = FoodType(form);
    const auto wanted = type == 1 ? Mutation::Carnivore : Mutation::Herbivore;
    const auto rejected = type == 1 ? Mutation::Herbivore : Mutation::Carnivore;
    if (!type) return 1;
    if (state.Positive(wanted)) return enhanced ? 2.5F : 2.0F;
    return state.Negative(rejected) ? 0.0F : 1.0F;
}

bool SafeFood(RE::TESForm* form)
{
    const auto type = FoodType(form);
    return type && state.Positive(type == 1 ? Mutation::Carnivore : Mutation::Herbivore);
}

bool Unarmored(RE::PlayerCharacter* player)
{
    auto* inventory = player->inventoryList;
    if (!inventory) return true;
    RE::BSAutoReadLock lock(inventory->rwLock);
    for (const auto& item : inventory->data) {
        const auto* armor = item.object ? item.object->As<RE::TESObjectARMO>() : nullptr;
        if (!armor || (!armor->armorData.rating &&
            !HasKeyword(const_cast<RE::TESObjectARMO*>(armor), Form<RE::BGSKeyword>(0x04D8A1, "Fallout4.esm")) &&
            !HasKeyword(const_cast<RE::TESObjectARMO*>(armor), Form<RE::BGSKeyword>(0x529A16, "SeventySix.esm")))) continue;
        for (auto* stack = item.stackData.get(); stack; stack = stack->nextStack.get()) {
            if (!stack->count || !stack->IsEquipped()) continue;
            return false;
        }
    }
    return true;
}

void RestoreGravity()
{
    if (gravityController && gravityController->gravity == gravityApplied) gravityController->gravity = gravityOriginal;
    gravityController.reset();
}

void Falling(RE::PlayerCharacter* player)
{
    auto* process = player->currentProcess;
    auto* controller = process && process->middleHigh ? process->middleHigh->charController.get() : nullptr;
    const bool falling = controller && controller->context.m_currentState == RE::hknpCharacterState::hknpCharacterStateType::kInAir &&
        controller->outVelocity.z < 0 && !player->IsSwimming() && state.Positive(Mutation::BirdBones);
    if (!falling || gravityController.get() != controller) RestoreGravity();
    if (!falling) return;
    if (!gravityController) {
        gravityController = controller;
        gravityOriginal = controller->gravity;
        gravityApplied = gravityOriginal * (enhanced ? .35F : .55F);
        controller->gravity = gravityApplied;
    }
}

void Reconcile(RE::PlayerCharacter* player, const CardPerks& cards)
{
    classFreak = cards.classFreak;
    std::unordered_set<unsigned> currentCompanions;
    const auto roster = teams::Members();
    for (const auto& member : roster) currentCompanions.insert(member.formID);
    std::unordered_set<unsigned> loadedActors;
    if (auto* world = RE::TES::GetSingleton(); world && applied.empty()) {
        world->ForEachReference([&](RE::TESObjectREFR* reference) {
            auto* actor = reference ? reference->As<RE::Actor>() : nullptr;
            if (actor && actor != player) loadedActors.insert(actor->GetFormID());
            return RE::BSContainer::ForEachResult::kContinue;
        });
    }
    enhanced = std::ranges::any_of(roster, [](const teams::Member& member) { return member.mutated; }) &&
        cards.strange;
    companions.insert(currentCompanions.begin(), currentCompanions.end());
    companions.insert(loadedActors.begin(), loadedActors.end());
    for (auto id : companions) {
        auto* actor = RE::TESForm::GetFormByID<RE::Actor>(id);
        for (unsigned i = 0; i < 2; ++i) SetPerk(actor, extraPerks[0x50 + i], currentCompanions.contains(id) &&
            state.Positive(Mutation::Empath) && enhanced == (i != 0));
    }
    companions = std::move(currentCompanions);
    RE::BGSObjectInstance equipped{nullptr, nullptr};
    player->GetEquippedItem(&equipped, RE::BGSEquipIndex{0});
    auto* weapon = equipped.object ? equipped.object->As<RE::TESObjectWEAP>() : nullptr;
    const bool unarmed = !weapon || weapon->weaponData.type == RE::WEAPON_TYPE::kHandToHand;
    const bool melee = unarmed || itemrules::IsMeleeWeaponType(*weapon->weaponData.type);
    bool energy = weapon && (HasKeyword(weapon, Form<RE::BGSKeyword>(0x092A84, "Fallout4.esm")) ||
        HasKeyword(weapon, Form<RE::BGSKeyword>(0x092A85, "Fallout4.esm")));
    const auto* weaponData = weapon ? (equipped.instanceData ? static_cast<RE::TESObjectWEAP::InstanceData*>(equipped.instanceData.get()) : &weapon->weaponData) : nullptr;
    if (weaponData && weaponData->damageTypes) for (const auto& type : *weaponData->damageTypes)
        energy |= type.first == Form<RE::TESForm>(0x060A81, "Fallout4.esm") || type.first == Form<RE::TESForm>(0x060A81, "SeventySix.esm");
    for (unsigned i = 0; i < kCount; ++i) {
        const auto mutation = static_cast<Mutation>(i);
        unsigned status = state.radXSeconds > 0 ? 20 : state.serumSeconds[i] > 0 ? 16 : 0;
        for (unsigned offset : {0U, 16U, 20U}) SetPerk(player, perks[i][offset], state.Has(mutation) && status == offset);
        bool positive = state.Positive(mutation), negative = state.Negative(mutation);
        if (mutation == Mutation::HerdMentality) { positive &= !companions.empty(); negative &= companions.empty(); }
        if (mutation == Mutation::Chameleon) positive &= !moving && attackSeconds == 0 && player->IsInCombat() && Unarmored(player);
        if (mutation == Mutation::Talons) positive &= unarmed;
        if (mutation == Mutation::TwistedMuscles) { positive &= melee; negative &= weapon && itemrules::IsRangedWeaponType(*weapon->weaponData.type); }
        if (mutation == Mutation::Grounded) negative &= energy;
        SetPerk(player, perks[i][4], positive && !enhanced);
        SetPerk(player, perks[i][6], positive && enhanced);
        for (unsigned rank = 0; rank < 4; ++rank) SetPerk(player, perks[i][8 + rank * 2], negative && classFreak == rank);
    }
    SetPerk(player, extraPerks[0x40], state.starched);
    // Native flags for the Pip-Boy display EFITs; SetPerk no-ops on a null perk, so a
    // stale ESM without these just leaves the display lines at their base (rank 0) values.
    SetPerk(player, mutationFlagPerks[0], enhanced);
    for (unsigned rank = 1; rank <= 3; ++rank) SetPerk(player, mutationFlagPerks[rank], classFreak == rank);
    SetPerk(player, extraPerks[0x90], true);
    for (unsigned boost = 0; boost < 2; ++boost)
        for (unsigned kills = 1; kills <= 10; ++kills)
            SetPerk(player, extraPerks[0x60 + boost * 16 + kills], state.Positive(Mutation::AdrenalReaction) &&
                enhanced == (boost != 0) && state.kills == kills);
    if (mutationCount && player->GetBaseActorValue(*mutationCount) != static_cast<float>(state.Count()))
        player->SetBaseActorValue(*mutationCount, static_cast<float>(state.Count()));
}

using ModifyFn = void (*)(RE::ActorValueOwner*, RE::ACTOR_VALUE_MODIFIER, const RE::ActorValueInfo&, float);
using BaseValueFn = void (*)(RE::ActorValueOwner*, const RE::ActorValueInfo&, float);
ModifyFn originalModify{};
BaseValueFn originalSetBase{}, originalModBase{};
thread_local unsigned radiationDepth{};

void Update(RE::PlayerCharacter* player, float delta)
{
    // The card ranks only feed Reconcile, which runs every .25 s.
    const auto reconcileDue = [&] { std::lock_guard peek(mutex); return reconcileSeconds <= delta; }();
    const auto cards = reconcileDue ? ReadCardPerks() : CardPerks{};
    std::lock_guard lock(mutex);
    if (!loaded || !validSave) return;
    if (player->IsDead(false)) { state.kills = 0; state.killSeconds = 0; RestoreGravity(); return; }
    auto* ui = RE::UI::GetSingleton();
    if (!std::isfinite(delta) || delta <= 0 || delta > 1 || (ui && ui->menuMode != 0)) return;
    state.Tick(delta);
    for (auto& cooldown : burstCooldown) cooldown = std::max(0.0F, cooldown - delta);
    attackSeconds = std::max(0.0F, attackSeconds - delta);
    if (player->meleeAttackState || static_cast<unsigned>(player->gunState) >= 7) attackSeconds = 2;
    auto* process = player->currentProcess;
    auto* controller = process && process->middleHigh ? process->middleHigh->charController.get() : nullptr;
    moving = controller && controller->outVelocity.Dot(controller->outVelocity) > .01F;
    if (moving) {
        auto* calendar = RE::Calendar::GetSingleton();
        if (calendar && calendar->timeScale) state.Moving(delta * calendar->timeScale->value / 86400, .5F * Penalty());
    }
    Falling(player);
    reconcileSeconds -= delta;
    if (reconcileSeconds <= 0) { Reconcile(player, cards); reconcileSeconds = .25F; }
    if (state.Positive(Mutation::HealingFactor) && !player->IsInCombat()) {
        const auto* values = RE::ActorValue::GetSingleton();
        const auto maximum = player->GetPermanentActorValue(*values->health);
        const auto rads = std::clamp(player->GetActorValue(*values->rads), 0.0F, 1000.0F);
        const auto room = maximum * (1 - rads / 1000) - player->GetActorValue(*values->health);
        if (room > 0) player->RestoreActorValue(*values->health, std::min(room, maximum * delta * (enhanced ? .0375F : .03F)));
    }
}

void ReceivedRadiation(RE::ActorValueOwner* owner, float received)
{
    const auto cards = ReadCardPerks();
    std::lock_guard lock(mutex);
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!loaded || !validSave || owner != static_cast<RE::ActorValueOwner*>(player) || player->IsDead(false)) return;
    if (const auto mutation = state.Radiation(received, player->GetLevel(), cards.starched, Random)) {
        const auto* name = perks[Index(*mutation)][0];
        RE::SendHUDMessage::ShowHUDMessage(i18n::Format("Mutation acquired: {}", name ? name->fullName.c_str() : "").c_str(), nullptr, true, false);
        reconcileSeconds = 0;
    }
}

template<class Apply> void ObserveRadiation(RE::ActorValueOwner* owner, const RE::ActorValueInfo& value, Apply apply)
{
    const auto* values = RE::ActorValue::GetSingleton();
    if (!values || &value != values->rads) { apply(); return; }
    const bool outer = radiationDepth++ == 0;
    const auto before = outer ? owner->GetActorValue(value) : 0;
    apply();
    --radiationDepth;
    if (outer) ReceivedRadiation(owner, owner->GetActorValue(value) - before);
}

void Modify(RE::ActorValueOwner* owner, RE::ACTOR_VALUE_MODIFIER modifier, const RE::ActorValueInfo& value, float delta)
{
    ObserveRadiation(owner, value, [&] { originalModify(owner, modifier, value, delta); });
}
void SetBase(RE::ActorValueOwner* owner, const RE::ActorValueInfo& value, float amount)
{
    ObserveRadiation(owner, value, [&] { originalSetBase(owner, value, amount); });
}
void ModBase(RE::ActorValueOwner* owner, const RE::ActorValueInfo& value, float delta)
{
    ObserveRadiation(owner, value, [&] { originalModBase(owner, value, delta); });
}

void Consume(unsigned action)
{
    const auto cards = ReadCardPerks();
    std::lock_guard lock(mutex);
    if (!loaded || !validSave) return;
    if (action < kCount) {
        const bool accepted = state.Add(static_cast<Mutation>(action), true);
        RE::SendHUDMessage::ShowHUDMessage((accepted ? i18n::Text("Mutation serum: drawbacks suppressed for one hour.") : i18n::Text("Carnivore and Herbivore cannot be combined.")).c_str(), nullptr, true, false);
    } else switch (action - static_cast<unsigned>(kCount)) {
    case 0:
        state.starched = !state.starched;
        RE::SendHUDMessage::ShowHUDMessage((state.starched ? i18n::Text("Starched Genes: mutation protection enabled.") : i18n::Text("Starched Genes: mutation protection disabled.")).c_str(), nullptr, true, false);
        break;
    case 1:
    case 4:
        if (state.Cure(30, cards.starched, Random)) RE::SendHUDMessage::ShowHUDMessage(i18n::Text("A mutation has been cured.").c_str(), nullptr, true, false);
        break;
    case 2: state.radXSeconds = 0; break;
    case 3: state.radXSeconds = 600; break;
    }
    reconcileSeconds = 0;
    if (auto* player = RE::PlayerCharacter::GetSingleton()) Reconcile(player, cards);
}

class Effects final : public RE::BSTEventSink<RE::TESMagicEffectApplyEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESMagicEffectApplyEvent& event, RE::BSTEventSource<RE::TESMagicEffectApplyEvent>*) override
    {
        if (event.target.get() != RE::PlayerCharacter::GetSingleton()) return RE::BSEventNotifyControl::kContinue;
        const auto found = triggers.find(event.magicEffectFormID);
        if (found != triggers.end()) {
            const auto epoch = generation.load();
            F4SE::GetTaskInterface()->AddTask([epoch, action = found->second] { if (epoch == generation) Consume(action); });
        }
        return RE::BSEventNotifyControl::kContinue;
    }
};

class Deaths final : public RE::BSTEventSink<RE::TESDeathEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESDeathEvent& event, RE::BSTEventSource<RE::TESDeathEvent>*) override
    {
        std::lock_guard lock(mutex);
        if (loaded && validSave && event.dead && event.actorKiller && (event.actorKiller.get() == RE::PlayerCharacter::GetSingleton() || companions.contains(event.actorKiller->GetFormID()))) state.Kill();
        return RE::BSEventNotifyControl::kContinue;
    }
};

bool Ready(std::monostate) { std::lock_guard lock(mutex); return installed && loaded && validSave; }
float FoodMultiplier(std::monostate, RE::TESForm* item) { std::lock_guard lock(mutex); return loaded && validSave ? FoodScale(item) : 1; }
bool FoodDiseaseImmune(std::monostate, RE::TESForm* item) { std::lock_guard lock(mutex); return loaded && validSave && SafeFood(item); }
float HungerMultiplier(std::monostate, float elapsedGameDays)
{
    std::lock_guard lock(mutex);
    return loaded && validSave ? state.HungerMultiplier(elapsedGameDays) : 1;
}
bool Positive(std::monostate, std::int32_t index) { std::lock_guard lock(mutex); return loaded && validSave && index >= 0 && index < kCount && state.Positive(static_cast<Mutation>(index)); }
bool Enhanced(std::monostate) { std::lock_guard lock(mutex); return enhanced; }
void Decontaminate(std::monostate)
{
    const auto epoch = generation.load();
    F4SE::GetTaskInterface()->AddTask([epoch] { if (epoch == generation) Consume(static_cast<unsigned>(kCount) + 4); });
}
bool MeleeHit(std::monostate, RE::TESForm* source, bool bash)
{
    auto* weapon = source ? source->As<RE::TESObjectWEAP>() : nullptr;
    return bash || !source || (weapon && (itemrules::IsMeleeWeaponType(*weapon->weaponData.type) || weapon->weaponData.type == RE::WEAPON_TYPE::kHandToHand));
}
std::vector<RE::TESForm*> Nearby(std::monostate, float radius)
{
    std::vector<RE::TESForm*> result;
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* world = RE::TES::GetSingleton();
    if (!Ready({}) || !player || !world || !std::isfinite(radius) || radius <= 0 || radius > 320) return result;
    world->ForEachReference([&](RE::TESObjectREFR* reference) {
        auto* actor = reference ? reference->As<RE::Actor>() : nullptr;
        if (actor && actor != player && !actor->IsDisabled() && !actor->IsDead(false) && actor->GetDistanceFromReference(player, false, true) <= radius)
            result.push_back(actor);
        return result.size() >= 128 ? RE::BSContainer::ForEachResult::kStop : RE::BSContainer::ForEachResult::kContinue;
    });
    return result;
}
float Burst(std::monostate, std::int32_t index)
{
    std::lock_guard lock(mutex);
    if (!loaded || !validSave || index < 0 || index > 1) return -1;
    const auto mutation = index == 0 ? Mutation::ElectricallyCharged : Mutation::UnstableIsotope;
    if (!state.Positive(mutation) || burstCooldown[index] > 0) return -1;
    const bool success = Random(100) < (index == 0 ? 40U : 10U);
    burstCooldown[index] = success ? 3.0F : 1.0F;
    return success ? state.Negative(mutation) ? 8 * Penalty() : 0 : -1;
}

bool IsDisease(const RE::ActiveEffect* active)
{
    if (!active || !active->spell || !active->effect || !active->effect->effectSetting ||
        active->flags.any(RE::ActiveEffect::Flags::kInactive, RE::ActiveEffect::Flags::kDispelled, RE::ActiveEffect::Flags::kWornOff) ||
        (active->duration > 0 && active->elapsedSeconds >= active->duration)) return false;
    const auto* setting = active->effect->effectSetting;
    return setting->data.archetype != RE::EffectArchetypes::ArchetypeID::kDispel &&
        (HasKeyword(active->effect->effectSetting, diseaseKeyword) || HasKeyword(active->spell, appalachianDiseaseKeyword) ||
         HasKeyword(active->effect->effectSetting, appalachianDiseaseKeyword));
}

std::int32_t Diseases(std::monostate)
{
    std::lock_guard lock(mutex);
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* list = player ? player->GetActiveEffectList() : nullptr;
    std::unordered_set<RE::MagicItem*> diseases;
    if (list) for (const auto& active : list->data) {
        if (IsDisease(active.get())) diseases.insert(active->spell);
    }
    return static_cast<std::int32_t>(std::min<std::size_t>(4, diseases.size()));
}

bool Bind(RE::BSScript::IVirtualMachine* vm)
{
    vm->BindNativeMethod(kScript, "Ready", Ready);
    vm->BindNativeMethod(kScript, "Positive", Positive);
    vm->BindNativeMethod(kScript, "Enhanced", Enhanced);
    vm->BindNativeMethod(kScript, "Burst", Burst);
    vm->BindNativeMethod(kScript, "Diseases", Diseases);
    vm->BindNativeMethod(kScript, "Decontaminate", Decontaminate);
    vm->BindNativeMethod(kScript, "MeleeHit", MeleeHit);
    vm->BindNativeMethod(kScript, "Nearby", Nearby);
    return true;
}

bool Attach(RE::AlchemyItem* target, RE::AlchemyItem* carrier, bool replace)
{
    if (!target || !carrier || carrier->listOfEffects.size() != 1) return false;
    auto* trigger = carrier->listOfEffects[0];
    for (auto* effect : target->listOfEffects) if (effect && effect->effectSetting == trigger->effectSetting) return true;
    if (replace) target->listOfEffects.clear();
    target->listOfEffects.push_back(trigger);
    return true;
}

void TagConsumables()
{
    auto* values = RE::ActorValue::GetSingleton();
    for (auto* item : RE::TESDataHandler::GetSingleton()->GetFormArray<RE::AlchemyItem>()) {
        if (!item) continue;
        const auto type = FoodType(item);
        const bool chem = HasKeyword(item, chemKeyword) || HasKeyword(item, Form<RE::BGSKeyword>(0x0F4AE7, "SeventySix.esm"));
        if (!type && !chem) continue;
        if (type) item->AddKeyword(Form<RE::BGSKeyword>(kExtra + (type == 1 ? 0x140 : 0x141)));
        if (chem) item->AddKeyword(Form<RE::BGSKeyword>(kExtra + 0x143));
        for (auto* effect : item->listOfEffects) {
            auto* base = effect ? effect->effectSetting : nullptr;
            if (!base || base->data.archetype == RE::EffectArchetypes::ArchetypeID::kScript) continue;
            const bool detrimental = base->data.flags.any(RE::EffectSetting::EffectSettingData::Flag::kDetrimental, RE::EffectSetting::EffectSettingData::Flag::kHostile);
            if (type && !detrimental && base->data.primaryAV != values->rads && base->data.primaryAV != values->radHealthMax)
                base->AddKeyword(Form<RE::BGSKeyword>(kExtra + 0x142));
            if (chem) base->AddKeyword(Form<RE::BGSKeyword>(kExtra + 0x144));
        }
    }
}
}

bool IsCompanion(unsigned formID)
{
    return teams::IsMember(formID);
}

bool SupportsCard(std::string_view key)
{
    std::lock_guard lock(mutex);
    return installed && (key == "3860B7:SeventySix.esm" || key == "391F13:SeventySix.esm" ||
        key == "397CB2:SeventySix.esm");
}

static unsigned CureDiseases(RE::Actor* actor, bool all, const std::function<bool(const RE::MagicItem&)>& cure = {})
{
    std::lock_guard lock(mutex);
    auto* list = actor ? actor->GetActiveEffectList() : nullptr;
    auto* game = RE::GameVM::GetSingleton();
    const auto vm = game ? game->GetVM() : nullptr;
    if (!list || !vm) return 0;
    diseaseKeyword = Form<RE::BGSKeyword>(0x00087C, "Fallout4.esm");
    appalachianDiseaseKeyword = Form<RE::BGSKeyword>(0x001EAE, "SeventySix.esm");
    std::unordered_set<RE::MagicItem*> selected;
    for (const auto& effect : list->data) {
        if (!IsDisease(effect.get()) || (cure && !cure(*effect->spell))) continue;
        selected.insert(effect->spell);
        if (!all) break;
    }
    auto& handles = vm->GetObjectHandlePolicy();
    for (const auto& effect : list->data) {
        if (!effect || !selected.contains(effect->spell) ||
            effect->flags.any(RE::ActiveEffect::Flags::kDispelled, RE::ActiveEffect::Flags::kWornOff)) continue;
        RE::BSScript::Variable object;
        if (!papyrus::PackActiveEffect(*vm, effect.get(), object)) continue;
        const auto handle = handles.GetHandleForObject(RE::BSScript::GetVMTypeID<RE::ActiveEffect>(), effect.get());
        // The engine must end the effects so FO4's disease OnEffectFinish handlers run.
        vm->DispatchMethodCall(handle, "ActiveMagicEffect", "Dispel",
            [](RE::BSScrapArray<RE::BSScript::Variable>& out) { out.clear(); return true; },
            RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor>{});
    }
    return static_cast<unsigned>(selected.size());
}

void CureOneDisease(RE::Actor* actor) { CureDiseases(actor, false); }
void CureOneDisease() { CureOneDisease(RE::PlayerCharacter::GetSingleton()); }
unsigned CureAllDiseases(RE::Actor* actor) { return CureDiseases(actor, true); }
unsigned CureDiseasesWhere(RE::Actor* actor, const std::function<bool(const RE::MagicItem&)>& cure)
{
    return CureDiseases(actor, true, cure);
}

float FoodMultiplierFor(RE::TESForm* item) { return FoodMultiplier({}, item); }
bool FoodDiseaseImmuneFor(RE::TESForm* item) { return FoodDiseaseImmune({}, item); }
float SustenanceMultiplier(float elapsedGameDays) { return HungerMultiplier({}, elapsedGameDays); }

bool RegisterPapyrus() { auto* papyrus = F4SE::GetPapyrusInterface(); return papyrus && papyrus->Register(Bind); }

void Install()
{
    if (installed) return;
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player || !F4SE::GetTaskInterface()) return;
    nlohmann::json catalog;
    try {
        constexpr std::array<const char*, 3> sections{"foods", "consumables", "decontamination"};
        std::array<std::map<std::string, nlohmann::json>, 3> merged;
        const auto formKey = [](const nlohmann::json& entry) {
            const auto found = entry.find("form");
            return found != entry.end() && found->is_string() ? b21tfa::catalog::ParseFormKey(found->get_ref<const std::string&>()) : std::nullopt;
        };
        const auto keyOf = [&](const nlohmann::json& entry, const std::string&) -> std::optional<std::string> {
            const auto key = formKey(entry);
            return key ? std::optional{key->plugin + ":" + std::to_string(key->id)} : std::nullopt;
        };
        for (const auto& document : b21tfa::catalog::LoadDocuments("PlayerMutations")) {
            const auto version = document.json.find("version");
            if (version == document.json.end() || !version->is_number_integer() || version->get<int>() != 1) {
                spdlog::warn("player mutations: {}.json has unsupported version; skipped", document.plugin);
                continue;
            }
            for (std::size_t i = 0; i < sections.size(); ++i)
                if (const auto found = document.json.find(sections[i]); found != document.json.end())
                    b21tfa::catalog::MergeSection(merged[i], *found, keyOf);
        }
        if (merged[0].empty()) throw std::runtime_error("catalog missing");
        for (std::size_t i = 0; i < sections.size(); ++i) {
            catalog[sections[i]] = nlohmann::json::array();
            for (const auto& [_, row] : merged[i]) {
                auto out = row;
                const auto key = formKey(row);
                out.erase("form");
                out["plugin"] = key->plugin;
                out["id"] = key->id;
                catalog[sections[i]].push_back(std::move(out));
            }
        }
        // A row with an unknown type or action is dropped on its own.
        const auto keep = [&](const char* section, auto&& valid) {
            auto& rows = catalog.at(section);
            for (auto row = rows.begin(); row != rows.end();) {
                bool ok{};
                try { ok = row->at("id").is_number_unsigned() && row->at("plugin").is_string() && valid(*row); }
                catch (const std::exception&) {}
                if (ok) { ++row; continue; }
                spdlog::warn("player mutations: skipped {} row {}", section, row->dump().substr(0, 80));
                row = rows.erase(row);
            }
        };
        keep("foods", [&](const nlohmann::json& row) {
            const int type = row.at("type");
            if (type != 1 && type != 2) return false;
            if (auto* form = Form<RE::AlchemyItem>(row.at("id"), row.at("plugin").get<std::string>().c_str())) foods[form->GetFormID()] = type;
            return true;
        });
        keep("consumables", [](const nlohmann::json& row) { return row.at("action").get<unsigned>() <= 4; });
        keep("decontamination", [](const nlohmann::json&) { return true; });
    } catch (const std::exception& error) { foods.clear(); spdlog::error("player mutations: catalog unavailable: {}", error.what()); return; }
    for (unsigned i = 0; i < kCount; ++i) {
        for (unsigned offset : {0U, 4U, 6U, 8U, 10U, 12U, 14U, 16U, 20U}) {
            perks[i][offset] = Form<RE::BGSPerk>(kBase + i * 0x40 + offset);
            if (!perks[i][offset]) { spdlog::error("player mutations: missing generated perk {:06X}", kBase + i * 0x40 + offset); return; }
        }
        auto* trigger = Form<RE::EffectSetting>(kBase + i * 0x40 + 24);
        if (!trigger || !Form<RE::AlchemyItem>(kBase + i * 0x40 + 25)) { spdlog::error("player mutations: missing serum carrier"); return; }
        triggers[trigger->GetFormID()] = i;
    }
    for (unsigned offset : {0x40U, 0x50U, 0x51U, 0x90U}) extraPerks[offset] = Form<RE::BGSPerk>(kExtra + offset);
    for (unsigned boost = 0; boost < 2; ++boost) for (unsigned kills = 1; kills <= 10; ++kills) {
        const auto offset = 0x60 + boost * 16 + kills;
        extraPerks[offset] = Form<RE::BGSPerk>(kExtra + offset);
    }
    for (const auto& [offset, perk] : extraPerks) if (!perk) { spdlog::error("player mutations: missing shared perk {:06X}", kExtra + offset); return; }
    // Optional: a stale ESM built before these existed must not abort the gameplay install.
    unsigned foundFlags = 0;
    for (unsigned i = 0; i < mutationFlagPerks.size(); ++i) {
        mutationFlagPerks[i] = Form<RE::BGSPerk>(kExtra + 0x52 + i);
        if (mutationFlagPerks[i]) ++foundFlags;
    }
    if (foundFlags != mutationFlagPerks.size())
        spdlog::warn("player mutations: {}/{} mutation flag perks found; Pip-Boy display lines show base values", foundFlags, mutationFlagPerks.size());
    for (unsigned action = 0; action < 5; ++action) {
        auto* trigger = Form<RE::EffectSetting>(kExtra + action * 4 + 2);
        if (!trigger) { spdlog::error("player mutations: missing consumable trigger"); return; }
        triggers[trigger->GetFormID()] = static_cast<unsigned>(kCount) + action;
    }
    unsigned serumCount = 0;
    for (unsigned i = 0; i < kCount; ++i) serumCount += Attach(Form<RE::AlchemyItem>(kSerums[i], "SeventySix.esm"), Form<RE::AlchemyItem>(kBase + i * 0x40 + 25), true);
    for (const char* plugin : {"Fallout4.esm", "SeventySix.esm"}) {
        Attach(Form<RE::AlchemyItem>(0x023742, plugin), Form<RE::AlchemyItem>(kExtra + 4), false);
        Attach(Form<RE::AlchemyItem>(0x024057, plugin), Form<RE::AlchemyItem>(kExtra + 12), false);
    }
    meatKeyword = Form<RE::BGSKeyword>(0x13486B, "SeventySix.esm");
    vegetableKeyword = Form<RE::BGSKeyword>(0x2944CE, "SeventySix.esm");
    chemKeyword = Form<RE::BGSKeyword>(0x0F4AE7, "Fallout4.esm");
    diseaseKeyword = Form<RE::BGSKeyword>(0x00087C, "Fallout4.esm");
    appalachianDiseaseKeyword = Form<RE::BGSKeyword>(0x001EAE, "SeventySix.esm");
    mutationCount = Form<RE::ActorValueInfo>(0x6C2DBA, "SeventySix.esm");
    for (const auto& row : catalog.at("consumables")) Attach(Form<RE::AlchemyItem>(row.at("id"), row.at("plugin").get<std::string>().c_str()), Form<RE::AlchemyItem>(kExtra + row.at("action").get<unsigned>() * 4), false);
    for (const auto& row : catalog.at("decontamination")) if (auto* form = Form<RE::EffectSetting>(row.at("id"), row.at("plugin").get<std::string>().c_str())) triggers[form->GetFormID()] = static_cast<unsigned>(kCount) + 4;
    TagConsumables();
    static Effects effects;
    static Deaths deaths;
    RE::TESMagicEffectApplyEvent::GetEventSource()->RegisterSink(&effects);
    RE::TESDeathEvent::GetEventSource()->RegisterSink(&deaths);
    fusionframework::player::OnUpdate(350, Update);
    REL::Relocation<std::uintptr_t> values{*reinterpret_cast<std::uintptr_t*>(static_cast<RE::ActorValueOwner*>(player))};
    originalSetBase = reinterpret_cast<BaseValueFn>(values.write_vfunc(4, SetBase));
    originalModBase = reinterpret_cast<BaseValueFn>(values.write_vfunc(5, ModBase));
    originalModify = reinterpret_cast<ModifyFn>(values.write_vfunc(6, Modify));
    installed = true;
    spdlog::info("player mutations: 19 mutations, {}/19 converted serums, {} classified foods", serumCount, foods.size());
}

void BeforeLoad() { std::lock_guard lock(mutex); loaded = false; ++generation; RestoreGravity(); }
void OnGameLoaded() { std::lock_guard lock(mutex); loaded = installed && validSave; reconcileSeconds = 0; burstCooldown = {}; attackSeconds = 0; companions.clear(); applied.clear(); }
void Revert() { BeforeLoad(); std::lock_guard lock(mutex); state = {}; validSave = true; foundSave = false; preserved.clear(); }
void Save(const F4SE::SerializationInterface* serial)
{
    std::lock_guard lock(mutex);
    if (!validSave) {
        for (const auto& [version, bytes] : preserved) if (serial->OpenRecord(kSaveTag, version)) serial->WriteRecordData(bytes.data(), static_cast<unsigned>(bytes.size()));
        return;
    }
    const auto bytes = state.Encode();
    if (!serial->OpenRecord(kSaveTag, 1) || !serial->WriteRecordData(bytes.data(), static_cast<unsigned>(bytes.size()))) spdlog::error("player mutations: failed to save state");
}

bool LoadRecord(const F4SE::SerializationInterface* serial, unsigned type, unsigned version, unsigned length)
{
    if (type != kSaveTag) return false;
    std::lock_guard lock(mutex);
    std::vector<std::uint8_t> bytes(length);
    const auto read = serial->ReadRecordData(bytes.data(), length);
    const auto decoded = State::Decode(bytes);
    preserved.emplace_back(version, std::move(bytes));
    if (foundSave || version != 1 || read != length || !decoded) {
        validSave = false;
        spdlog::error("player mutations: invalid or unsupported save record preserved; mutation changes disabled");
    } else state = *decoded;
    foundSave = true;
    return true;
}
}
