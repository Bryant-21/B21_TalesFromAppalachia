#include "pch.h"
#include "fusionframework/PlayerUpdate.h"
#include "FormLookup.h"
#include "TalesSettings.h"
#include "PapyrusCompat.h"
#include "PlayerGhoul.h"
#include "PlayerMutations.h"
#include "PerkCardUtility.h"
#include "Sustenance.h"
#include "SustenanceRules.h"

#include <atomic>
#include <mutex>

namespace b21tfa::sustenance {
namespace {
constexpr auto kPlugin = "B21_TalesFromAppalachia.esm";
constexpr auto kScript = "B21:B21_TFA_SustenanceNative";
constexpr float kFlushSeconds = .25F;
constexpr float kReconcileSeconds = 5;

std::mutex mutex;
bool installed{}, loaded{};
std::atomic_bool active{};
std::atomic_uint32_t generation{};
std::atomic<float> hungerFraction{-1}, thirstFraction{-1};
float pendingSeconds{}, reconcileSeconds{};
RE::ActorValueInfo *hungerValue{}, *thirstValue{};
RE::BGSPerk* perk{};
RE::AlchemyItem* survivalSyringe{};
RE::TESGlobal *activeGlobal{}, *survivalRule{};
std::array<RE::AlchemyItem*, 8> statusPotions{};
RE::EffectSetting *foodEffect{}, *drinkEffect{}, *chemThirstEffect{};
RE::BGSKeyword *foodKeyword{}, *nukaColaKeyword{};
std::vector<RE::BGSKeyword*> quenchesThirst, increasesThirst, increasesHunger, nonFood;

template<class T> T* Form(unsigned local, const char* plugin)
{
    return RE::TESDataHandler::GetSingleton() ? b21tfa::forms::LookupForm<T>(local, plugin) : nullptr;
}

std::vector<RE::BGSKeyword*> Keywords(std::initializer_list<unsigned> ids)
{
    std::vector<RE::BGSKeyword*> result;
    for (auto id : ids) if (auto* keyword = Form<RE::BGSKeyword>(id, "Fallout4.esm")) result.push_back(keyword);
    return result;
}

bool HasAny(RE::AlchemyItem* item, const std::vector<RE::BGSKeyword*>& keywords)
{
    return std::any_of(keywords.begin(), keywords.end(), [&](auto* keyword) { return item->HasKeyword(keyword); });
}

bool HasPerk(RE::Actor* actor)
{
    RE::TESConditionItem condition{};
    condition.data.value = 1;
    condition.data.functionData.function = static_cast<RE::SCRIPT_OUTPUT>(448);
    condition.data.functionData.param[0] = perk;
    return condition.IsTrue(actor, actor);
}

Needs Read(RE::PlayerCharacter* player)
{
    return {player->GetBaseActorValue(*hungerValue), player->GetBaseActorValue(*thirstValue)};
}

void Publish(const Needs& needs)
{
    hungerFraction = Fraction(needs.hunger, kHungerMax);
    thirstFraction = Fraction(needs.thirst, kThirstMax);
}

void Write(RE::PlayerCharacter* player, const Needs& needs)
{
    if (player->GetBaseActorValue(*hungerValue) != needs.hunger) player->SetBaseActorValue(*hungerValue, needs.hunger);
    if (player->GetBaseActorValue(*thirstValue) != needs.thirst) player->SetBaseActorValue(*thirstValue, needs.thirst);
    Publish(needs);
}

bool HasActiveEffectFrom(RE::PlayerCharacter* player, const RE::MagicItem* item)
{
    auto* list = player->GetActiveEffectList();
    if (!list) return false;
    return std::any_of(list->data.begin(), list->data.end(), [&](const auto& effect) {
        return effect && effect->spell == item &&
            !effect->flags.any(RE::ActiveEffect::Flags::kDispelled, RE::ActiveEffect::Flags::kWornOff);
    });
}

// FO4 lists survival status only from consumables, so HC_ManagerScript equips long-lived potions whose
// effects are conditioned on the tier; these carry the positive FO76 tiers the same way.
void EquipStatusPotions(RE::PlayerCharacter* player)
{
    auto* game = RE::GameVM::GetSingleton();
    const auto vm = game ? game->GetVM() : nullptr;
    if (!vm) return;
    auto& policy = vm->GetObjectHandlePolicy();
    const auto handle = policy.GetHandleForObject(RE::BSScript::GetVMTypeID<RE::Actor>(), player);
    if (handle == policy.EmptyHandle()) return;
    for (auto* potion : statusPotions) {
        if (HasActiveEffectFrom(player, potion)) continue;
        std::array<RE::BSScript::Variable, 3> values;
        if (!papyrus::PackForm(*vm, RE::BSScript::GetVMTypeID<RE::TESForm>(), potion, values[0])) continue;
        values[1] = false;
        values[2] = true;
        vm->DispatchMethodCall(handle, "Actor", "EquipItem",
            [values](RE::BSScrapArray<RE::BSScript::Variable>& out) {
                out.resize(static_cast<std::uint32_t>(values.size()));
                for (std::uint32_t i = 0; i < values.size(); ++i) out[i] = values[i];
                return true;
            }, RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor>{});
    }
}

void Reconcile(RE::PlayerCharacter* player)
{
    const bool enabled = settings::Load().GetBool("Gameplay", "bSustenance", true);
    const bool survival = survivalRule && survivalRule->value > 0;
    const bool next = enabled && !survival && !ghoul::IsGhoul();
    if (next != active) spdlog::info("sustenance: FO76 hunger/thirst {}", next ? "active" : !enabled ? "off (ini)" :
        survival ? "paused for Survival" : "paused for ghoul");
    active = next;
    activeGlobal->value = next ? 1.0F : 0.0F;
    if (HasPerk(player) != next) {
        if (next) player->AddPerk(perk, 0);
        else player->RemovePerk(perk);
    }
    if (!next) { hungerFraction = thirstFraction = -1; return; }
    EquipStatusPotions(player);
    Publish(Read(player));
}


void Update(RE::PlayerCharacter* player, float delta)
{
    std::lock_guard lock(mutex);
    if (!loaded || player->IsDead(false)) return;
    auto* ui = RE::UI::GetSingleton();
    if (!std::isfinite(delta) || delta <= 0 || delta > 1 || (ui && ui->menuMode != 0)) return;
    reconcileSeconds -= delta;
    if (reconcileSeconds <= 0) { Reconcile(player); reconcileSeconds = kReconcileSeconds; }
    if (!active) return;
    pendingSeconds += delta;
    if (pendingSeconds < kFlushSeconds) return;
    auto* calendar = RE::Calendar::GetSingleton();
    const auto gameDays = calendar && calendar->timeScale ? pendingSeconds * calendar->timeScale->value / 86400 : 0;
    Write(player, Drain(Read(player), pendingSeconds,
        playermutations::SustenanceMultiplier(gameDays) * perkutility::SustenanceMultiplier()));
    pendingSeconds = 0;
}

Item Describe(RE::AlchemyItem* item)
{
    Item facts;
    for (auto* effect : item->listOfEffects) {
        const auto* setting = effect ? effect->effectSetting : nullptr;
        if (!setting) continue;
        if (setting == foodEffect) facts.fo76Food += effect->data.magnitude;
        else if (setting == drinkEffect) facts.fo76Drink += effect->data.magnitude;
        else if (setting == chemThirstEffect) facts.fo76ThirstCost += effect->data.magnitude;
        else continue;
        facts.fo76 = true;
    }
    facts.value = item->data.costOverride;
    facts.food = item->HasKeyword(foodKeyword);
    facts.nukaCola = item->HasKeyword(nukaColaKeyword);
    facts.quenchesThirst = HasAny(item, quenchesThirst);
    facts.increasesThirst = HasAny(item, increasesThirst);
    facts.increasesHunger = HasAny(item, increasesHunger);
    return facts;
}

void Consume(RE::AlchemyItem* item)
{
    std::lock_guard lock(mutex);
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!loaded || !active || !player || HasAny(item, nonFood)) return;
    const auto change = Evaluate(Describe(item), playermutations::FoodMultiplierFor(item));
    if (change.hunger == 0 && change.thirst == 0) return;
    Write(player, Apply(Read(player), change));
    spdlog::debug("sustenance: {:08X} hunger {:+.0f} thirst {:+.0f}", item->GetFormID(), change.hunger, change.thirst);
}

bool WorsenNeeds(float hunger, float thirst)
{
    std::lock_guard lock(mutex);
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!loaded || !active || !player || !std::isfinite(hunger) || !std::isfinite(thirst)) return false;
    Write(player, Apply(Read(player), {-std::max(0.0F, hunger), -std::max(0.0F, thirst)}));
    return true;
}

void Consumed(std::monostate, RE::TESForm* form)
{
    auto* item = form ? form->As<RE::AlchemyItem>() : nullptr;
    if (!item) return;
    const auto epoch = generation.load();
    F4SE::GetTaskInterface()->AddTask([epoch, item] {
        if (epoch != generation) return;
        if (item == survivalSyringe) playermutations::CureOneDisease();
        Consume(item);
    });
}

bool Bind(RE::BSScript::IVirtualMachine* vm)
{
    vm->BindNativeMethod(kScript, "Consumed", Consumed);
    return true;
}
}

std::optional<Fractions> Current()
{
    if (!active) return std::nullopt;
    const float hunger = hungerFraction, thirst = thirstFraction;
    if (hunger < 0 || thirst < 0) return std::nullopt;
    return Fractions{hunger, thirst};
}

bool Worsen(float hunger, float thirst) { return WorsenNeeds(hunger, thirst); }
bool RegisterPapyrus() { auto* papyrus = F4SE::GetPapyrusInterface(); return papyrus && papyrus->Register(Bind); }
bool IsInstalled() { return installed; }

void Install()
{
    if (installed || !F4SE::GetTaskInterface()) return;
    survivalSyringe = Form<RE::AlchemyItem>(0x5CBB7E, "SeventySix.esm");
    hungerValue = Form<RE::ActorValueInfo>(0x01C5E6, "SeventySix.esm");
    thirstValue = Form<RE::ActorValueInfo>(0x01C5E8, "SeventySix.esm");
    foodEffect = Form<RE::EffectSetting>(0x026874, "SeventySix.esm");
    drinkEffect = Form<RE::EffectSetting>(0x134836, "SeventySix.esm");
    chemThirstEffect = Form<RE::EffectSetting>(0x0197D3, "SeventySix.esm");
    perk = Form<RE::BGSPerk>(0xFE5001, kPlugin);
    activeGlobal = Form<RE::TESGlobal>(0xFE5000, kPlugin);
    survivalRule = Form<RE::TESGlobal>(0x000854, "Fallout4.esm");  // HC_Rule_SustenanceEffects
    for (unsigned i = 0; i < statusPotions.size(); ++i) statusPotions[i] = Form<RE::AlchemyItem>(0xFE5010 + i, kPlugin);
    if (!hungerValue || !thirstValue || !foodEffect || !drinkEffect || !perk || !activeGlobal || !survivalRule ||
        std::find(statusPotions.begin(), statusPotions.end(), nullptr) != statusPotions.end()) {
        spdlog::error("sustenance: SeventySix or Tales records missing; FO76 hunger/thirst disabled");
        return;
    }
    // HC_ManagerScript's own classification of FO4 consumables (quest 00080E properties).
    foodKeyword = Form<RE::BGSKeyword>(0x055ECC, "Fallout4.esm");
    nukaColaKeyword = Form<RE::BGSKeyword>(0x249F30, "Fallout4.esm");
    quenchesThirst = Keywords({0x055ECB, 0x000884});
    increasesThirst = Keywords({0x10C416, 0x0F4AE7, 0x0F4AEB, 0x000883});
    increasesHunger = Keywords({0x249F7A});
    nonFood = Keywords({0x00087C, 0x000878, 0x000879, 0x00087A, 0x245F04, 0x249F52, 0x249F65});
    fusionframework::player::OnUpdate(360, Update);
    installed = true;
    spdlog::info("sustenance: installed (chem thirst effect {})", chemThirstEffect ? "found" : "missing");
}

void BeforeLoad()
{
    std::lock_guard lock(mutex);
    loaded = false;
    active = false;
    ++generation;
    hungerFraction = thirstFraction = -1;
}

void OnGameLoaded()
{
    std::lock_guard lock(mutex);
    loaded = installed;
    reconcileSeconds = pendingSeconds = 0;
}
}
