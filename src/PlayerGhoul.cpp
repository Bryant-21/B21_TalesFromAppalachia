#include "pch.h"
#include "CatalogReaderSupport.h"
#include "FormLookup.h"
#include "PlayerGhoul.h"
#include "PlayerGhoulState.h"
#include "PerkCards.h"
#include "PerkCardCombat.h"
#include "PerkCardGhoul.h"
#include "PerkCardDefense.h"
#include "PerkCardExtras.h"
#include "LegendaryPerks.h"
#include "LegendaryPerkAbilities.h"
#include "Teams.h"
#include "TeamPerkPassives.h"
#include "TeamPerkSupport.h"
#include "TalesSettings.h"
#include "Raid.h"
#include "RealtimeVATS.h"
#include "ResourceExists.h"
#include <atomic>
#include <charconv>
#include <fstream>
#include <mutex>
#include <random>
#include <unordered_map>
#include "fusionframework/Hooks.h"
#include "fusionframework/PlayerUpdate.h"

namespace b21tfa::ghoul {
namespace {
using Json = nlohmann::json;
std::recursive_mutex mutex;
State state;
Rules rules;
bool installed{}, loaded{}, validSave{true}, foundSave{}, reversePending{};
bool clearingHumanRads{};
std::atomic_bool ghoulActive{};
std::atomic_bool hitHookReady{};
std::atomic_uint64_t generation{};
float reconcileSeconds{}, maximumHealth{1};
std::array<std::array<float, 8>, 5> tierModifiers{};
std::vector<std::pair<unsigned, std::string>> preserved;
RE::BGSKeyword *ghoulKeyword{}, *disguiseKeyword{};
RE::ActorValueInfo *feralValue{}, *tierValue{}, *glowValue{};
RE::TESQuest* transformQuest{};
RE::BGSPerk* moralSupport{};
RE::BGSPerk* feralPerk{};
std::vector<std::pair<RE::BGSPerk*, float>> chemDiet;
std::unordered_map<unsigned, float> chems;
std::array<float, 3> evadeChances{};
float evadeGlowThreshold{};
// FO76 DamageRadiationEating/DamageRadiationWaterInjestion override FO4's food and water radiation effects.
std::array<RE::EffectSetting*, 2> ingestionEffects{};
RE::BGSKeyword* bonusRadiation{};
std::unordered_map<std::string, RE::BGSHeadPart*> headParts;
std::array<std::vector<RE::BGSHeadPart*>, 2> eyeParts;
RE::TESObjectARMO *ghoulSkin{}, *skinOriginal{};
RE::TESNPC* skinOwner{};
bool appearancePending{};
int appearanceRequest{1};
float appearanceRetry{};

template<class T> T* Resolve(const Json& binding)
{
    if (!binding.is_string()) return nullptr;
    const auto key = binding.get<std::string>();
    const auto colon = key.find(':');
    if (colon == std::string::npos || key.size() - colon != 7 || key.find_first_of("/\\") != std::string::npos) return nullptr;
    unsigned id{};
    const auto parsed = std::from_chars(key.data() + colon + 1, key.data() + key.size(), id, 16);
    if (parsed.ec != std::errc{} || parsed.ptr != key.data() + key.size() || !id) return nullptr;
    auto* data = RE::TESDataHandler::GetSingleton();
    return data ? b21tfa::forms::LookupForm<T>(id, key.substr(0, colon)) : nullptr;
}

bool HasPerk(RE::PlayerCharacter* player, RE::BGSPerk* perk)
{
    if (!perk) return false;
    RE::TESConditionItem condition{};
    condition.data.value = 1;
    condition.data.functionData.function = RE::SCRIPT_OUTPUT::kScript_HasPerk;
    condition.data.functionData.param[0] = perk;
    return condition.IsTrue(player, player);
}

bool QuestComplete(RE::PlayerCharacter* player)
{
    RE::TESConditionItem condition{};
    condition.data.value = 1;
    condition.data.functionData.function = RE::SCRIPT_OUTPUT::kScript_GetStageDone;
    condition.data.functionData.param[0] = transformQuest;
    condition.data.functionData.param[1] = reinterpret_cast<void*>(9000);
    return transformQuest && condition.IsTrue(player, player);
}

void Publish(RE::PlayerCharacter* player)
{
    ghoulActive = loaded && validSave && state.transformed;
    if (!player || !ghoulKeyword) return;
    if (player->HasKeyword(ghoulKeyword) != state.transformed) {
        if (state.transformed) player->AddKeyword(ghoulKeyword);
        else player->RemoveKeyword(ghoulKeyword);
    }
    if (feralValue) player->SetBaseActorValue(*feralValue, state.transformed ? state.feral : 0);
    if (tierValue) player->SetBaseActorValue(*tierValue, static_cast<float>(state.Tier(rules)));
    if (glowValue) player->SetBaseActorValue(*glowValue, state.transformed ? state.glow : 0);
    if (state.transformed && feralPerk && !HasPerk(player, feralPerk)) {
        player->AddPerk(feralPerk, 0);
        state.ownedFeralPerk = HasPerk(player, feralPerk);
    } else if (!state.transformed && state.ownedFeralPerk && feralPerk) {
        player->RemovePerk(feralPerk);
        state.ownedFeralPerk = false;
    }
}

void Reconcile(RE::PlayerCharacter* player)
{
    const auto* av = RE::ActorValue::GetSingleton();
    if (!av) return;
    const std::array values{av->strength, av->endurance, av->health, av->actionPoints,
        av->charisma, av->meleeDamage, av->radExposureResistance, av->apRateMult};
    const auto desired = state.transformed ? tierModifiers[state.Tier(rules)] : std::array<float, 8>{};
    for (std::size_t i = 0; i < values.size(); ++i) {
        if (values[i] && desired[i] != state.modifiers[i]) {
            player->ModActorValue(RE::ACTOR_VALUE_MODIFIER::kTemporary, *values[i], desired[i] - state.modifiers[i]);
            state.modifiers[i] = desired[i];
        }
    }
    maximumHealth = std::max(1.0F, player->GetPermanentActorValue(*av->health) +
        player->GetModifier(RE::ACTOR_VALUE_MODIFIER::kTemporary, *av->health));
    state.glow = std::min(state.glow, maximumHealth);
    Publish(player);
}

bool SafeTransition(RE::PlayerCharacter* player)
{
    auto* ui = RE::UI::GetSingleton();
    return player && !player->IsDead(false) && !RE::PowerArmor::ActorInPowerArmor(*player) && !player->IsInCombat() &&
        (!ui || !ui->menuMode);
}

bool Asset(const char* prefix, const char* path)
{
    if (!path || !*path) return false;
    std::string name(path);
    if (name.find("..") != std::string::npos || name.find(':') != std::string::npos) return false;
    std::ranges::replace(name, '/', '\\');
    if (_strnicmp(name.c_str(), prefix, std::strlen(prefix)) != 0) name = std::string(prefix) + name;
    return resource::Exists(name.c_str());
}

bool Textures(RE::BGSTextureSet* textures)
{
    if (!textures) return true;
    if (!textures->materialName.empty() && !Asset("Materials\\", textures->materialName.c_str())) return false;
    for (const auto& texture : textures->textures)
        if (!texture.textureName.empty() && !Asset("Textures\\", texture.textureName.c_str())) return false;
    return true;
}

std::vector<RE::BGSHeadPart*> DesiredHeadParts(std::monostate)
{
    std::lock_guard lock(mutex);
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!loaded || !state.transformed || !state.appearance || !player || !ghoulSkin || ghoulSkin->modelArray.empty()) return {};
    auto* human = b21tfa::forms::LookupForm<RE::TESRace>(0x013746, "Fallout4.esm");
    if (player->race != human) return {};
    const unsigned sex = player->GetSex() == RE::SEX::kFemale ? 1 : 0;
    for (const auto& entry : ghoulSkin->modelArray) {
        auto* addon = entry.armorAddon;
        if (!addon || (addon->formRace != human && std::ranges::find(addon->additionalRaces, human) == addon->additionalRaces.end()) ||
            !Asset("Meshes\\", addon->bipedModel[sex].GetModel()) ||
            !Asset("Meshes\\", addon->bipedModel1stPerson[sex].GetModel()) || !Textures(addon->skinTextures[sex])) return {};
    }
    const auto name = std::string(state.appearance == 2 ? "GHL_Smooth" : "GHL_") + (sex ? "FemaleHeadGhoul" : "MaleHeadGhoul");
    std::vector<RE::BGSHeadPart*> result;
    const auto append = [&](const std::string& key) {
        const auto found = headParts.find(key);
        if (found != headParts.end()) result.push_back(found->second);
    };
    append(name);
    if (result.empty()) return {};
    if (!sex) append(name + "Rear");
    if (!eyeParts[sex].empty()) result.push_back(eyeParts[sex][state.eye % eyeParts[sex].size()]);
    for (auto* part : result) {
        if (!part || !Asset("Meshes\\", part->GetModel()) || !Textures(part->textureSet)) return {};
        for (auto& morph : part->morphs) {
            const auto* model = morph.GetModel();
            if (model && *model && !Asset("Meshes\\", model)) return {};
        }
    }
    return result;
}

std::vector<RE::BGSHeadPart*> CurrentHeadParts(std::monostate)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* npc = player ? player->GetNPC() : nullptr;
    if (!npc) return {};
    const auto parts = npc->GetHeadParts();
    return {parts.begin(), parts.end()};
}

RE::TESObjectARMO* CurrentSkin(std::monostate)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* npc = player ? player->GetNPC() : nullptr;
    return npc ? npc->formSkin : nullptr;
}

bool ApplySkin(std::monostate, RE::TESObjectARMO* skin, int request)
{
    std::lock_guard lock(mutex);
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* npc = player ? player->GetNPC() : nullptr;
    if (!loaded || !npc || !SafeTransition(player) || request != appearanceRequest) return false;
    if (!skinOwner) { skinOwner = npc; skinOriginal = npc->formSkin; }
    npc->formSkin = skin;
    player->Reset3D(false, 0, true, 0);
    return true;
}

void DispatchAppearance()
{
    auto* game = RE::GameVM::GetSingleton();
    const auto vm = game ? game->GetVM() : nullptr;
    auto* data = RE::TESDataHandler::GetSingleton();
    auto* quest = data ? b21tfa::forms::LookupForm<RE::TESQuest>(0xFFF008, "B21_TalesFromAppalachia.esm") : nullptr;
    if (!vm || !quest) return;
    auto& policy = vm->GetObjectHandlePolicy();
    const auto handle = policy.GetHandleForObject(RE::BSScript::GetVMTypeID<RE::TESQuest>(), quest);
    const RE::BSTThreadScrapFunction<bool(RE::BSScrapArray<RE::BSScript::Variable>&)> args{
        [](RE::BSScrapArray<RE::BSScript::Variable>& out) { out.clear(); return true; }};
    if (handle != policy.EmptyHandle()) vm->DispatchMethodCall(handle,
        "B21:B21_TFA_PlayerConnectBridge", "ReconcileGhoulAppearance", args,
        RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor>{});
}

bool Become(RE::PlayerCharacter* player)
{
    const auto previous = state;
    if (!state.Become(rules, player->GetLevel(), QuestComplete(player), SafeTransition(player))) return false;
    ghoulActive = true;
    if (!perkcards::RefreshGhoulEligibility()) { state = previous; ghoulActive = false; return false; }
    // Clear the pre-transformation penalty once. The radiation hook owns subsequent exposure.
    const auto* av = RE::ActorValue::GetSingleton();
    clearingHumanRads = true;
    player->SetBaseActorValue(*av->rads, 0);
    const auto damage = player->GetModifier(RE::ACTOR_VALUE_MODIFIER::kDamage, *av->rads);
    if (damage != 0) player->ModActorValue(RE::ACTOR_VALUE_MODIFIER::kDamage, *av->rads, -damage);
    clearingHumanRads = false;
    Reconcile(player);
    legendary::RefreshGhoulEligibility();
    appearancePending = true;
    ++appearanceRequest;
    spdlog::info("player ghoul: quest transformation accepted; appearance queued with human animations");
    return true;
}

using ModifyFn = void (*)(RE::ActorValueOwner*, RE::ACTOR_VALUE_MODIFIER, const RE::ActorValueInfo&, float);
using BaseFn = void (*)(RE::ActorValueOwner*, const RE::ActorValueInfo&, float);
using DrinkFn = bool (*)(RE::Actor*, RE::AlchemyItem*, std::uint32_t);
using HitFn = void (*)(RE::Actor*, const RE::HitData*);
ModifyFn originalModify{};
BaseFn originalSetBase{}, originalModBase{};
DrinkFn originalDrink{};
HitFn originalHit{};

float Random()
{
    static std::mt19937 engine{std::random_device{}()};
    return std::generate_canonical<float, 24>(engine);
}

void Hit(RE::Actor* target, const RE::HitData* hit)
{
    if (teamsupport::OnHit(target, hit)) return;
    raid::OnHitMe(target, const_cast<RE::HitData*>(hit));
    {
        std::lock_guard lock(mutex);
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (loaded && validSave && state.transformed && hit && target == player && !player->IsDead(false) &&
            std::isfinite(hit->healthDamage) && hit->healthDamage > 0 &&
            !hit->flags.any(RE::HitData::Flag::kPredictDamage, RE::HitData::Flag::kPredictBaseDamage) &&
            state.glow >= evadeGlowThreshold && !RE::PowerArmor::ActorInPowerArmor(*player)) {
            const auto attacker = hit->aggressor.get();
            const auto rank = perkcards::GhoulHyperReflexesRank();
            if (attacker && attacker.get() != player && rank > 0 && rank <= evadeChances.size() && Random() < evadeChances[rank - 1]) return;
        }
    }
    if (hit) {
        auto adjusted = *hit;
        if (target == RE::PlayerCharacter::GetSingleton()) adjusted.healthDamage *= teamperks::IncomingDamageMultiplier();
        realtimevats::OnHit(target, &adjusted);
        perkdefense::OnHit(target, &adjusted);
        const auto ghoulBonus = perkghoul::OnHit(target, &adjusted);
        perkcombat::OnHit(target, &adjusted, ghoulBonus);
        perkextras::OnHit(target, &adjusted);
        legendary::abilities::OnHit(target, &adjusted);
        originalHit(target, &adjusted);
    } else originalHit(target, hit);
}

bool Owns(RE::ActorValueOwner* owner)
{
    return loaded && validSave && state.transformed && !clearingHumanRads &&
        owner == static_cast<RE::ActorValueOwner*>(RE::PlayerCharacter::GetSingleton());
}

bool Ingesting(RE::PlayerCharacter* player)
{
    const auto active = [player](RE::SCRIPT_OUTPUT function, RE::TESForm* form) {
        if (!form) return false;
        RE::TESConditionItem condition{};
        condition.data.value = 1;
        condition.data.functionData.function = function;
        condition.data.functionData.param[0] = form;
        return condition.IsTrue(player, player);
    };
    return std::ranges::any_of(ingestionEffects, [&](auto* effect) { return active(RE::SCRIPT_OUTPUT::kScript_HasMagicEffect, effect); }) ||
        active(RE::SCRIPT_OUTPUT::kScript_HasMagicEffectKeyword, bonusRadiation);
}

void Radiation(RE::ActorValueOwner* owner, float amount)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!Owns(owner) || !player || player->IsDead(false)) return;
    const auto* av = RE::ActorValue::GetSingleton();
    const auto result = state.Radiate(rules, amount * perkghoul::EnvironmentalRadiationMultiplier(), player->GetActorValue(*av->health), maximumHealth,
        Ingesting(player));
    if (result.healing > 0) player->RestoreActorValue(*av->health, result.healing);
}

void Modify(RE::ActorValueOwner* owner, RE::ACTOR_VALUE_MODIFIER modifier, const RE::ActorValueInfo& value, float amount)
{
    if (owner == static_cast<RE::ActorValueOwner*>(RE::PlayerCharacter::GetSingleton()) && &value == RE::ActorValue::GetSingleton()->rads && amount > 0)
        amount = perkextras::Radiation(amount);
    std::lock_guard lock(mutex);
    const auto* av = RE::ActorValue::GetSingleton();
    if (av && Owns(owner) && std::isfinite(amount)) {
        if (&value == av->rads) {
            if (amount > 0) Radiation(owner, amount);
            else state.DrainGlow(-amount);
            return;
        }
        if (&value == av->health && modifier == RE::ACTOR_VALUE_MODIFIER::kDamage && amount < 0)
            amount = -state.Absorb(-amount);
    }
    originalModify(owner, modifier, value, amount);
}

void SetBase(RE::ActorValueOwner* owner, const RE::ActorValueInfo& value, float amount)
{
    if (owner == static_cast<RE::ActorValueOwner*>(RE::PlayerCharacter::GetSingleton()) && &value == RE::ActorValue::GetSingleton()->rads) {
        const auto old = owner->GetBaseActorValue(value);
        if (amount > old) amount = old + perkextras::Radiation(amount - old);
    }
    std::lock_guard lock(mutex);
    const auto* av = RE::ActorValue::GetSingleton();
    if (av && Owns(owner) && &value == av->rads && std::isfinite(amount)) {
        const auto increase = amount - owner->GetBaseActorValue(value);
        if (increase > 0) Radiation(owner, increase);
        else state.DrainGlow(-increase);
        return;
    }
    originalSetBase(owner, value, amount);
}

void ModBase(RE::ActorValueOwner* owner, const RE::ActorValueInfo& value, float amount)
{
    if (owner == static_cast<RE::ActorValueOwner*>(RE::PlayerCharacter::GetSingleton()) && &value == RE::ActorValue::GetSingleton()->rads && amount > 0)
        amount = perkextras::Radiation(amount);
    std::lock_guard lock(mutex);
    const auto* av = RE::ActorValue::GetSingleton();
    if (av && Owns(owner) && &value == av->rads && std::isfinite(amount)) {
        if (amount > 0) Radiation(owner, amount);
        else state.DrainGlow(-amount);
        return;
    }
    originalModBase(owner, value, amount);
}

bool Drink(RE::Actor* actor, RE::AlchemyItem* item, std::uint32_t stack)
{
    const auto accepted = originalDrink(actor, item, stack);
    if (!accepted || !item || actor != RE::PlayerCharacter::GetSingleton()) return accepted;
    std::lock_guard lock(mutex);
    const auto found = chems.find(item->GetFormID());
    if (!loaded || !validSave || found == chems.end()) return accepted;
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (player->IsDead(false)) return accepted;
    float multiplier = 1;
    const auto cardRank = perkcards::GhoulChemDietRank();
    for (unsigned i = 0; i < chemDiet.size(); ++i)
        if (cardRank == i + 1 || HasPerk(player, chemDiet[i].first)) multiplier = std::max(multiplier, chemDiet[i].second);
    if (state.Chem(found->second, multiplier)) Reconcile(player);
    return accepted;
}

void Update(RE::PlayerCharacter* player, float delta)
{
    std::lock_guard lock(mutex);
    if (!loaded || !validSave || player->IsDead(false)) return;
    auto* ui = RE::UI::GetSingleton();
    if (!std::isfinite(delta) || delta <= 0 || delta > 1 || (ui && ui->menuMode)) return;
    if (reversePending && SafeTransition(player)) {
        const auto previous = state;
        if (state.Reverse()) {
            ghoulActive = false;
            if (!perkcards::RefreshGhoulEligibility()) { state = previous; ghoulActive = true; }
            else {
                reversePending = false;
                Reconcile(player);
                legendary::RefreshGhoulEligibility();
                appearancePending = true;
                ++appearanceRequest;
                spdlog::info("player ghoul: reversed to human; quest remains consumed");
            }
        } else reversePending = false;
    }
    if (!state.transformed && !state.questConsumed) Become(player);
    appearanceRetry -= delta;
    if (appearancePending && appearanceRetry <= 0 && SafeTransition(player)) {
        appearanceRetry = 1;
        DispatchAppearance();
    }
    state.Tick(rules, delta, true, teams::HasMembers() && (HasPerk(player, moralSupport) || perkcards::GhoulMoralSupport()));
    reconcileSeconds -= delta;
    if (reconcileSeconds <= 0) { Reconcile(player); reconcileSeconds = .25F; }
}

void Reverse(std::monostate)
{
    const auto epoch = generation.load();
    F4SE::GetTaskInterface()->AddTask([epoch] {
        std::lock_guard lock(mutex);
        if (generation == epoch && loaded && validSave && state.transformed) reversePending = true;
    });
}

bool Bind(RE::BSScript::IVirtualMachine* vm)
{
    vm->BindNativeMethod("B21:B21_TFA_PlayerGhoulNative", "Reverse", Reverse);
    vm->BindNativeMethod("B21:B21_TFA_PlayerGhoulNative", "DesiredHeadParts", DesiredHeadParts);
    vm->BindNativeMethod("B21:B21_TFA_PlayerGhoulNative", "CurrentHeadParts", CurrentHeadParts);
    vm->BindNativeMethod("B21:B21_TFA_PlayerGhoulNative", "CurrentSkin", CurrentSkin);
    vm->BindNativeMethod("B21:B21_TFA_PlayerGhoulNative", "ApplySkin", ApplySkin);
    vm->BindNativeMethod("B21:B21_TFA_PlayerGhoulNative", "AppearanceRequest", +[](std::monostate) {
        std::lock_guard lock(mutex); return loaded && appearancePending ? appearanceRequest : 0; });
    vm->BindNativeMethod("B21:B21_TFA_PlayerGhoulNative", "AppearanceComplete", +[](std::monostate, int request) {
        std::lock_guard lock(mutex); if (request == appearanceRequest) appearancePending = false; });
    vm->BindNativeMethod("B21:B21_TFA_PlayerGhoulNative", "GhoulSkin", +[](std::monostate) { return ghoulSkin; });
    vm->BindNativeMethod("B21:B21_TFA_PlayerGhoulNative", "Appearance", +[](std::monostate) {
        std::lock_guard lock(mutex); return static_cast<int>(loaded && state.transformed ? state.appearance : 0); });
    vm->BindNativeMethod("B21:B21_TFA_PlayerGhoulNative", "SelectAppearance",
        +[](std::monostate, int style) { SelectAppearance(style); });
    return true;
}
}

Snapshot Current()
{
    std::lock_guard lock(mutex);
    return loaded && validSave && state.transformed ? Snapshot{true, state.Reserve(rules), state.glow / maximumHealth} : Snapshot{};
}
bool IsGhoul() { return ghoulActive; }
bool Available() { std::lock_guard lock(mutex); return installed; }
bool HitHookReady() { return hitHookReady; }
ResourceSnapshot Resources()
{
    std::lock_guard lock(mutex);
    return loaded && validSave && state.transformed ? ResourceSnapshot{true, state.feral, state.glow, maximumHealth} : ResourceSnapshot{};
}
bool SpendGlow(float amount)
{
    std::lock_guard lock(mutex);
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!loaded || !validSave || !player || player->IsDead(false) || !state.SpendGlow(amount)) return false;
    Publish(player);
    return true;
}
bool GainGlow(float amount)
{
    std::lock_guard lock(mutex);
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!loaded || !validSave || !state.transformed || !player || player->IsDead(false) || !std::isfinite(amount) || amount <= 0) return false;
    state.glow = std::min(maximumHealth, state.glow + amount);
    Publish(player);
    return true;
}
bool ReduceFeral(float amount)
{
    std::lock_guard lock(mutex);
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!loaded || !validSave || !player || player->IsDead(false) || !state.ReduceFeral(amount)) return false;
    Reconcile(player);
    return true;
}
void SelectAppearance(int style)
{
    std::lock_guard lock(mutex);
    if (!loaded || !state.transformed || style < -1 || style > 2) return;
    if (style == -1) state.eye = (state.eye + 1) % 4096;
    else state.appearance = static_cast<unsigned>(style);
    appearancePending = true;
    ++appearanceRequest;
}
void RequestReverse() { Reverse({}); }
bool RegisterPapyrus() { auto* vm = F4SE::GetPapyrusInterface(); return vm && vm->Register(Bind); }

// The raid damage gate shares this DoHitMe detour (MinHook allows one per function), so the hook
// is installed even when the ghoul controller itself stays disabled.
bool InstallHitHook()
{
    static bool hooked = false;
    if (hooked) return true;
    if (!fusionframework::hooks::Install(fusionframework::hooks::Hook{RE::ID::Actor::DoHitMe, reinterpret_cast<void*>(Hit),
            reinterpret_cast<void**>(&originalHit)}, "player ghoul"))
        return false;
    hooked = true;
    hitHookReady = true;
    return true;
}

const Json& CatalogJson()
{
    static const Json merged = [] {
        const auto documents = catalog::KnownDocuments("PlayerGhoul", 1);
        if (documents.empty()) return Json::object();
        auto result = catalog::MergedSettings(documents);
        result["schema_version"] = 1;
        // PerkCards names its cards "HEX:Plugin"; the native rules were written under FormKeys.
        if (const auto rules = result.find("native_rules"); rules != result.end() && rules->contains("cards")) {
            Json cards = Json::object();
            for (const auto& [key, profile] : (*rules)["cards"].items())
                if (const auto internal = catalog::HexPluginKey(key)) cards[*internal] = profile;
            (*rules)["cards"] = std::move(cards);
        }
        result["cards"] = catalog::MergedArray(documents, "cards", {"source"});
        result["chems"] = catalog::MergedArray(documents, "chems", {"form"});
        result["appearance"] = catalog::MergedArray(documents, "appearance", {"source"});
        return result;
    }();
    return merged;
}

void Install()
{
    const bool hitHooked = InstallHitHook();
    legendary::abilities::SetHitHookReady(hitHooked);
    if (!hitHooked) spdlog::error("player ghoul: DoHitMe hook unavailable; ghoul evasion and raid damage gate disabled");
    std::lock_guard lock(mutex);
    if (installed || !settings::Load().GetBool("World", "bPlayableGhoul", true)) return;
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player || !F4SE::GetTaskInterface()) return;
    try {
        const auto& catalog = CatalogJson();
        if (catalog.empty() || !catalog.at("available").get<bool>()) throw std::runtime_error("missing or incomplete conversion");
        const auto& row = catalog.at("rules");
        rules = {row.at("radiation_fraction"), row.at("feral_maximum"), row.at("feral_rate"), row.at("team_feral_rate"),
            row.at("thresholds").get<std::array<float, 4>>()};
        if (!rules.Valid()) throw std::runtime_error("invalid rules");
        evadeChances = catalog.at("hyper_reflexes").at("chances").get<decltype(evadeChances)>();
        evadeGlowThreshold = catalog.at("hyper_reflexes").at("glow_threshold");
        if (!std::isfinite(evadeGlowThreshold) || evadeGlowThreshold <= 0 ||
            std::ranges::any_of(evadeChances, [](float chance) { return !std::isfinite(chance) || chance <= 0 || chance > 1; }))
            throw std::runtime_error("invalid Hyper Reflexes rules");
        tierModifiers = catalog.at("modifiers").get<decltype(tierModifiers)>();
        for (const auto& tier : tierModifiers) for (auto value : tier)
            if (!std::isfinite(value)) throw std::runtime_error("invalid modifier");
        const auto& forms = catalog.at("forms");
        ghoulKeyword = Resolve<RE::BGSKeyword>(forms.at("keyword"));
        disguiseKeyword = Resolve<RE::BGSKeyword>(forms.at("disguise"));
        feralValue = Resolve<RE::ActorValueInfo>(forms.at("feral"));
        tierValue = Resolve<RE::ActorValueInfo>(forms.at("tier"));
        glowValue = Resolve<RE::ActorValueInfo>(forms.at("glow"));
        feralPerk = Resolve<RE::BGSPerk>(forms.at("feral_perk"));
        transformQuest = Resolve<RE::TESQuest>(forms.at("quest"));
        if (!ghoulKeyword || !disguiseKeyword || !feralValue || !tierValue || !glowValue || !feralPerk || !transformQuest) throw std::runtime_error("missing forms");
        // Chems, Chem Diet and appearance pieces fail on their own; only the core forms above are required.
        for (const auto& item : catalog::ValueOr(catalog, "chems", Json::array())) {
            const float recovery = catalog::ValueOr(item, "recovery", 0.0F);
            auto* form = Resolve<RE::AlchemyItem>(catalog::ValueOr(item, "form", Json{}));
            if (form && std::isfinite(recovery) && recovery > 0) chems[form->GetFormID()] = recovery;
            else spdlog::warn("player ghoul: skipped chem {}", item.dump().substr(0, 80));
        }
        for (const auto& item : catalog::ValueOr(catalog, "chem_diet", Json::array())) {
            const float multiplier = catalog::ValueOr(item, "multiplier", 0.0F);
            if (std::isfinite(multiplier) && multiplier >= 1 && multiplier <= 10)
                chemDiet.emplace_back(Resolve<RE::BGSPerk>(catalog::ValueOr(item, "form", Json{})), multiplier);
        }
        if (chemDiet.size() != 3) {
            spdlog::warn("player ghoul: Chem Diet rules incomplete; Chem Diet has no effect");
            chemDiet.clear();
        }
        moralSupport = Resolve<RE::BGSPerk>(catalog::ValueOr(catalog, "moral_support", Json{}));
        ingestionEffects = {forms::LookupForm<RE::EffectSetting>(0x024056, "Fallout4.esm"),
            forms::LookupForm<RE::EffectSetting>(0x0B8587, "Fallout4.esm")};
        bonusRadiation = forms::LookupForm<RE::BGSKeyword>(0x7FFFB7, "SeventySix.esm");
        for (const auto& item : catalog::ValueOr(catalog, "appearance", Json::array())) {
            const auto eid = catalog::ValueOr(item, "editor_id", "");
            const auto converted = catalog::ValueOr(item, "converted", Json{});
            if (eid == "GHL_SkinGhoulNaked") ghoulSkin = Resolve<RE::TESObjectARMO>(converted);
            if (catalog::ValueOr(item, "signature", "") == "HDPT" && !eid.empty()) {
                if (auto* part = Resolve<RE::BGSHeadPart>(converted)) {
                    headParts[eid] = part;
                    if (eid.starts_with("GHL_MaleEyes")) eyeParts[0].push_back(part);
                    if (eid.starts_with("GHL_FemaleEyes")) eyeParts[1].push_back(part);
                }
            }
        }
    } catch (const std::exception& error) {
        chems.clear(); chemDiet.clear();
        spdlog::warn("player ghoul: disabled: {}", error.what()); return;
    }
    if (!hitHooked) {
        spdlog::error("player ghoul: hit hook unavailable; controller disabled"); return;
    }
    REL::Relocation<std::uintptr_t> table{RE::VTABLE::PlayerCharacter[0]};
    fusionframework::player::OnUpdate(340, Update);
    originalDrink = reinterpret_cast<DrinkFn>(table.write_vfunc(0x119, Drink));
    REL::Relocation<std::uintptr_t> values{*reinterpret_cast<std::uintptr_t*>(static_cast<RE::ActorValueOwner*>(player))};
    originalSetBase = reinterpret_cast<BaseFn>(values.write_vfunc(4, SetBase));
    originalModBase = reinterpret_cast<BaseFn>(values.write_vfunc(5, ModBase));
    originalModify = reinterpret_cast<ModifyFn>(values.write_vfunc(6, Modify));
    installed = true;
    spdlog::info("player ghoul: source radiation fraction {}, {} chems; appearance fallback active", rules.radiationFraction, chems.size());
}

void BeforeLoad() {
    std::lock_guard lock(mutex);
    if (skinOwner && skinOwner->formSkin == ghoulSkin) skinOwner->formSkin = skinOriginal;
    skinOwner = nullptr; skinOriginal = nullptr;
    loaded = false; ghoulActive = false; reversePending = appearancePending = false; ++generation; ++appearanceRequest;
    appearanceRetry = 0;
}
void Revert() { BeforeLoad(); std::lock_guard lock(mutex); state = {}; validSave = true; foundSave = false; preserved.clear(); }
void OnGameLoaded()
{
    std::lock_guard lock(mutex);
    auto* player = RE::PlayerCharacter::GetSingleton();
    loaded = installed && validSave && player;
    if (!loaded) return;
    if (!foundSave && player->HasKeyword(ghoulKeyword)) {
        // Old keyword-only saves do not prove ownership of a player race or modifiers.
        validSave = false; loaded = false;
        spdlog::error("player ghoul: legacy keyword without owned co-save; migration needs an explicit character audit");
        return;
    }
    state.feral = std::min(state.feral, rules.feralMaximum);
    Reconcile(player);
    legendary::RefreshGhoulEligibility();
    appearancePending = true;
    reconcileSeconds = 0;
}

void Save(const F4SE::SerializationInterface* serial)
{
    std::lock_guard lock(mutex);
    const auto write = [&](unsigned version, const std::string& bytes) {
        if (!serial->OpenRecord(kSaveTag, version) || !serial->WriteRecordData(bytes.data(), static_cast<unsigned>(bytes.size())))
            spdlog::error("player ghoul: failed to save state");
    };
    if (validSave) write(1, state.Encode());
    else for (const auto& [version, bytes] : preserved) write(version, bytes);
}

bool LoadRecord(const F4SE::SerializationInterface* serial, unsigned type, unsigned version, unsigned length)
{
    if (type != kSaveTag) return false;
    std::lock_guard lock(mutex);
    const bool duplicate = foundSave;
    foundSave = true;
    if (length > 65536) { validSave = false; return false; }
    std::string bytes(length, '\0');
    const auto read = serial->ReadRecordData(bytes.data(), length);
    const auto decoded = version == 1 && read == length ? State::Decode(bytes) : std::nullopt;
    preserved.emplace_back(version, std::move(bytes));
    if (duplicate || !decoded) { validSave = false; spdlog::error("player ghoul: invalid/future co-save preserved; controller disabled"); }
    else if (validSave) state = *decoded;
    return true;
}
}
