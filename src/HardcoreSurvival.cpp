#include "pch.h"
#include "HardcoreSurvival.h"
#include "HardcoreSurvivalRules.h"
#include "FormLookup.h"
#include "PerkCardDefense.h"
#include "PerkCardUtility.h"
#include "PlayerGhoul.h"
#include "PlayerMutations.h"
#include "fusionframework/Task.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <deque>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// CommonLibF4 declares this destructor without defining it; Finished below needs one.
RE::BSScript::IStackCallbackFunctor::~IStackCallbackFunctor() = default;

namespace b21tfa::hardcore {
namespace {
using namespace RE::BSScript;
using Clock = std::chrono::steady_clock;
constexpr auto kScript = "Hardcore:HC_ManagerScript";
// Vanilla removes a finished item, then waits WaitMenuMode(0.1) before starting the next, so a faster poll always
// sees the state between two items.
constexpr std::chrono::milliseconds kPollInterval{50};
constexpr auto kDispatchDelay = std::chrono::milliseconds(250);
constexpr auto kSnapshotLifetime = std::chrono::seconds(3);
constexpr auto kCallTimeout = std::chrono::seconds(10);

struct Snapshot {
    int foodPool{}, foodReqs{};
    float hunger{}, next{}, risk{};
    bool riskEvent{};
};

struct Call {
    const char* function{};
    std::vector<Variable> args;
};

// HC_ManagerScript as bound this session. The pointers lead into the script object, which `object` keeps alive.
struct Script {
    RE::BSTSmartPointer<Object> object;
    Variable *foodItems{}, *foodPool{}, *foodReqs{}, *drinkPool{}, *drinkReqs{}, *risk{}, *riskEvent{}, *next{},
        *immunodeficiency{}, *sustenanceRuleArg{}, *hungerEffects{}, *thirstEffects{}, *hungerValueArg{}, *thirstValueArg{};
    RE::TESGlobal *sustenanceRule{}, *diseaseRule{}, *fed{}, *starving{}, *hydrated{}, *severelyDehydrated{};
    RE::ActorValueInfo *hungerValue{}, *thirstValue{}, *cannibalValue{};
    RE::BGSKeyword* foodKeyword{};
    RE::AlchemyItem* immunodeficiencyPotion{};
    int foodCost{}, drinkCost{};
    float hoursPerTick{}, sleepMult{}, immunodeficiencyChance{};
    bool syringeFix{}, scaleFix{}, safeFix{}, drainFix{}, ghoulFix{}, vaccineFix{};
};

std::recursive_mutex mutex;
bool installed{}, loaded{};
std::atomic_bool polling{}, inFlight{};
std::atomic_uint32_t generation{};
RE::AlchemyItem* survivalSyringe{};
Script hc;
Clock::time_point nextBind{}, inFlightSince{}, queueEmptySince{}, idlePreAt{};
std::vector<std::size_t> queue;
std::optional<Snapshot> frontPre, idlePre;
std::deque<Call> calls;
std::optional<float> lastNext;
std::optional<bool> lastGhoul;
bool tickResync{}, vaccineApplied{};
unsigned polls{};
float foodRemainder{}, drinkRemainder{};

class Finished final : public IStackCallbackFunctor {
public:
    explicit Finished(std::uint32_t epoch) : epoch_(epoch) {}
    void CallQueued() override {}
    void CallCanceled() override { Done(); }
    void StartMultiDispatch() override {}
    void EndMultiDispatch() override {}
    void operator()(Variable) override { Done(); }

private:
    void Done() const { if (epoch_ == generation) inFlight = false; }
    std::uint32_t epoch_;
};

int Int(const Variable* value) { return value && value->is<std::int32_t>() ? get<std::int32_t>(*value) : 0; }
float Float(const Variable* value) { return value && value->is<float>() ? get<float>(*value) : 0; }
bool Bool(const Variable* value) { return value && value->is<bool>() && get<bool>(*value); }
template <class T> void Set(Variable* target, T value) { if (target) *target = value; }
bool IsInt(const Variable& value) { return value.is<std::int32_t>(); }
bool IsFloat(const Variable& value) { return value.is<float>(); }
bool IsBool(const Variable& value) { return value.is<bool>(); }
bool IsArray(const Variable& value) { return value.is<Array>(); }

Variable* Find(Object& object, const char* name)
{
    if (auto* property = object.GetProperty(name)) return property;
    for (auto* type = object.GetTypeInfo(); type && type->Valid(); type = type->GetParent()) {
        const auto* variables = type->GetVariableIter();
        const auto* parent = type->GetParent();
        const auto offset = parent ? parent->GetVariableCount() : 0;
        for (std::uint32_t i = 0; i < type->GetNumVariables(); ++i)
            if (variables[i].name == name) return &object.variables[offset + i];
    }
    return nullptr;
}

Variable* NeedVariable(Object& object, const char* name, bool (*valid)(const Variable&), std::string& missing)
{
    auto* value = Find(object, name);
    if (value && valid(*value)) return value;
    missing += missing.empty() ? name : std::string(", ") + name;
    return nullptr;
}

template <class T>
T* NeedForm(Object& object, const char* name, std::string& missing, Variable** argument = nullptr)
{
    auto* value = Find(object, name);
    const auto bound = value && value->is<Object>() ? get<Object>(*value) : nullptr;
    auto* form = bound ? static_cast<T*>(bound->Resolve(GetVMTypeID<T>())) : nullptr;
    if (!form) missing += missing.empty() ? name : std::string(", ") + name;
    else if (argument) *argument = value;
    return form;
}

// Dispatch fills no default arguments, so a Survival mod that changes a signature disables the dependent fix.
bool NeedFunction(const Object& object, const char* name, std::uint32_t params, std::string& missing)
{
    for (const auto* type = object.GetTypeInfo(); type && type->Valid(); type = type->GetParent()) {
        const auto* functions = type->GetMemberFuncIter();
        for (std::uint32_t i = 0; i < type->GetNumMemberFuncs(); ++i) {
            if (functions[i].func && functions[i].func->GetName() == name && functions[i].func->GetParamCount() == params)
                return true;
        }
    }
    missing += missing.empty() ? name : std::string(", ") + name;
    return false;
}

bool Bind()
{
    auto* game = RE::GameVM::GetSingleton();
    const auto vm = game ? game->GetVM() : nullptr;
    auto* quest = forms::LookupForm<RE::TESQuest>(0x00080E, "Fallout4.esm");
    if (!vm || !quest) return false;
    auto& policy = vm->GetObjectHandlePolicy();
    const auto handle = policy.GetHandleForObject(GetVMTypeID<RE::TESQuest>(), quest);
    RE::BSTSmartPointer<Object> object;
    if (handle == policy.EmptyHandle() || !vm->FindBoundObject(handle, kScript, false, object, false) || !object ||
        !object->IsInitialized()) return false;

    Script next{object};
    std::string missing;
    auto& o = *object;
    next.foodItems = NeedVariable(o, "FoodItems", IsArray, missing);
    next.foodPool = NeedVariable(o, "FoodPool", IsInt, missing);
    next.foodReqs = NeedVariable(o, "FoodReqs", IsInt, missing);
    next.drinkPool = NeedVariable(o, "DrinkPool", IsInt, missing);
    next.drinkReqs = NeedVariable(o, "DrinkReqs", IsInt, missing);
    next.risk = NeedVariable(o, "DiseaseRiskPool", IsFloat, missing);
    next.riskEvent = NeedVariable(o, "bHandleDiseaseRiskEvent", IsBool, missing);
    next.next = NeedVariable(o, "NextSustenanceTickDay", IsFloat, missing);
    next.immunodeficiency = NeedVariable(o, "ImmunodeficiencyMult", IsFloat, missing);
    next.hungerEffects = NeedVariable(o, "HungerEffects", IsArray, missing);
    next.thirstEffects = NeedVariable(o, "ThirstEffects", IsArray, missing);
    const auto* foodCost = NeedVariable(o, "FoodCostPerTick", IsInt, missing);
    const auto* drinkCost = NeedVariable(o, "DrinkCostPerTick", IsInt, missing);
    const auto* hoursPerTick = NeedVariable(o, "GamesHoursPerTick", IsFloat, missing);
    const auto* sleepMult = NeedVariable(o, "SustenanceTickWhileSleepingMult", IsFloat, missing);
    const auto* chance = NeedVariable(o, "ImmunodeficiencyDiseaseChanceMult", IsFloat, missing);
    next.foodCost = Int(foodCost);
    next.drinkCost = Int(drinkCost);
    next.hoursPerTick = Float(hoursPerTick);
    next.sleepMult = Float(sleepMult);
    next.immunodeficiencyChance = Float(chance);
    next.sustenanceRule = NeedForm<RE::TESGlobal>(o, "HC_Rule_SustenanceEffects", missing, &next.sustenanceRuleArg);
    next.diseaseRule = NeedForm<RE::TESGlobal>(o, "HC_Rule_DiseaseEffects", missing);
    next.fed = NeedForm<RE::TESGlobal>(o, "HC_HE_Fed", missing);
    next.starving = NeedForm<RE::TESGlobal>(o, "HC_HE_Starving", missing);
    next.hydrated = NeedForm<RE::TESGlobal>(o, "HC_TE_Hydrated", missing);
    next.severelyDehydrated = NeedForm<RE::TESGlobal>(o, "HC_TE_SeverelyDehyrdated", missing);
    next.hungerValue = NeedForm<RE::ActorValueInfo>(o, "HC_HungerEffect", missing, &next.hungerValueArg);
    next.thirstValue = NeedForm<RE::ActorValueInfo>(o, "HC_ThirstEffect", missing, &next.thirstValueArg);
    next.cannibalValue = NeedForm<RE::ActorValueInfo>(o, "HC_CannibalEffect", missing);
    next.foodKeyword = NeedForm<RE::BGSKeyword>(o, "ObjectTypeFood", missing);
    next.immunodeficiencyPotion = NeedForm<RE::AlchemyItem>(o, "HC_Effect_Immunodeficiency", missing);
    const bool applyEffect = NeedFunction(o, "ApplyEffect", 10, missing);
    const bool modFood = NeedFunction(o, "ModFoodPoolAndUpdateHungerEffects", 2, missing);
    const bool modDrink = NeedFunction(o, "ModDrinkPoolAndUpdateThirstEffects", 1, missing);
    const bool updateNext = NeedFunction(o, "UpdateNextSustenanceTickDay", 2, missing);
    const bool cureRavenous = NeedFunction(o, "CureRavenousHunger", 0, missing);
    const bool clearDisease = NeedFunction(o, "ClearDisease", 0, missing);

    const bool pools = next.foodPool && next.foodReqs && next.drinkPool && next.drinkReqs;
    const bool tiers = next.hungerValue && next.thirstValue && next.fed && next.hydrated;
    const bool effects = applyEffect && next.sustenanceRule && next.hungerEffects && next.thirstEffects;
    next.syringeFix = survivalSyringe && next.foodItems && pools && tiers && effects && updateNext;
    next.scaleFix = next.foodItems && next.foodPool && next.foodReqs && next.next && next.hungerValue &&
        next.cannibalValue && next.foodKeyword && modFood && effects;
    next.safeFix = next.foodItems && next.risk && next.riskEvent;
    next.drainFix = next.next && pools && tiers && next.starving && next.severelyDehydrated && next.cannibalValue &&
        modFood && modDrink && next.sustenanceRule && foodCost && drinkCost && hoursPerTick && sleepMult;
    next.ghoulFix = pools && tiers && effects && next.cannibalValue && next.risk && next.next && hoursPerTick &&
        cureRavenous && clearDisease;
    next.vaccineFix = next.immunodeficiency && next.immunodeficiencyPotion && chance && next.diseaseRule;
    hc = std::move(next);

    static bool reported{};
    if (!missing.empty() && !std::exchange(reported, true))
        spdlog::warn("survival: {} lacks or retyped {}; the corrections that need them stay off", kScript, missing);
    spdlog::info("survival: {} bound (syringe {}, meal scale {}, safe meals {}, tick drain {}, ghoul {}, Vaccinated {})",
        kScript, hc.syringeFix, hc.scaleFix, hc.safeFix, hc.drainFix, hc.ghoulFix, hc.vaccineFix);
    return true;
}

Snapshot Snap(RE::PlayerCharacter& player)
{
    return {Int(hc.foodPool), Int(hc.foodReqs), hc.hungerValue ? player.GetActorValue(*hc.hungerValue) : 0,
        Float(hc.next), Float(hc.risk), Bool(hc.riskEvent)};
}

std::vector<std::size_t> ReadQueue()
{
    std::vector<std::size_t> handles;
    const auto items = hc.foodItems && hc.foodItems->is<Array>() ? get<Array>(*hc.foodItems) : nullptr;
    if (!items) return handles;
    RE::BSAutoLock<RE::BSSpinLock> lock(items->elementsLock);
    for (std::uint32_t i = 0; i < items->size(); ++i) {
        const auto& element = (*items)[i];
        const auto object = element.is<Object>() ? get<Object>(element) : nullptr;
        handles.push_back(object ? object->GetHandle() : 0);
    }
    return handles;
}

RE::AlchemyItem* Consumable(std::size_t handle)
{
    auto* game = RE::GameVM::GetSingleton();
    const auto vm = game ? game->GetVM() : nullptr;
    if (!vm || !handle) return nullptr;
    auto& policy = vm->GetObjectHandlePolicy();
    const auto type = GetVMTypeID<RE::AlchemyItem>();
    return policy.HandleIsType(type, handle) && policy.IsHandleObjectAvailable(handle) ?
        static_cast<RE::AlchemyItem*>(policy.GetObjectForHandle(type, handle)) : nullptr;
}

template <class... T>
Call MakeCall(const char* function, T... values)
{
    Call call{function, std::vector<Variable>(sizeof...(T))};
    std::size_t index = 0;
    ((call.args[index++] = values), ...);
    return call;
}

Call ApplyEffect(bool hunger, bool display, bool bypassRule)
{
    return MakeCall("ApplyEffect", *hc.sustenanceRuleArg, *(hunger ? hc.hungerEffects : hc.thirstEffects),
        *(hunger ? hc.hungerValueArg : hc.thirstValueArg), false, std::int32_t{0}, false, display, true, false, bypassRule);
}

bool Dispatch(const Call& call)
{
    auto* game = RE::GameVM::GetSingleton();
    const auto vm = game ? game->GetVM() : nullptr;
    if (!vm || !hc.object) return false;
    const RE::BSTSmartPointer<IStackCallbackFunctor> callback{new Finished(generation)};
    return vm->DispatchMethodCall(hc.object, RE::BSFixedString(call.function),
        [&call](RE::BSScrapArray<Variable>& out) {
            for (const auto& argument : call.args) out.push_back(argument);
            return true;
        }, callback);
}

// One call at a time, and only once vanilla has finished its food queue, so ours never interleave with its own.
void Pump(Clock::time_point clock)
{
    if (inFlight && clock - inFlightSince > kCallTimeout) {
        spdlog::warn("survival: a {} call never returned; continuing", kScript);
        inFlight = false;
    }
    if (inFlight || calls.empty() || !queue.empty() || clock - queueEmptySince < kDispatchDelay) return;
    const auto call = std::move(calls.front());
    calls.pop_front();
    inFlight = true;
    inFlightSince = clock;
    if (!Dispatch(call)) {
        inFlight = false;
        spdlog::warn("survival: {}.{} was not dispatched", kScript, call.function);
    }
}

void SetNeeds(RE::PlayerCharacter& player)
{
    Set(hc.foodPool, 0);
    Set(hc.foodReqs, 0);
    Set(hc.drinkPool, 0);
    Set(hc.drinkReqs, 0);
    player.SetBaseActorValue(*hc.hungerValue, hc.fed->value);
    player.SetBaseActorValue(*hc.thirstValue, hc.hydrated->value);
}

void RestoreRisk(const Snapshot& pre)
{
    Set(hc.risk, std::min(Float(hc.risk), pre.risk));
    Set(hc.riskEvent, pre.riskEvent);
}

// Runs once vanilla's ProcessSingleFoodItem has finished `handle`; `pre` is the state just before it started.
void Correct(std::size_t handle, const std::optional<Snapshot>& pre, RE::PlayerCharacter& player, bool sustenance, bool isGhoul)
{
    auto* item = Consumable(handle);
    if (!item) return;
    if (item == survivalSyringe && sustenance && hc.syringeFix) {
        SetNeeds(player);
        if (pre && hc.safeFix) RestoreRisk(*pre);
        calls.push_back(ApplyEffect(true, false, false));
        calls.push_back(ApplyEffect(false, false, false));
        calls.push_back(MakeCall("UpdateNextSustenanceTickDay", true, std::int32_t{1}));
        spdlog::debug("survival: Survival Syringe filled food and drink");
        return;
    }
    if (isGhoul) return;
    if (sustenance && hc.scaleFix && item->HasKeyword(hc.foodKeyword)) {
        const auto scale = playermutations::FoodMultiplierFor(item);
        switch (ClassifyFood(scale)) {
        case FoodFix::Undo:
            if (pre) {
                Set(hc.foodPool, pre->foodPool);
                Set(hc.foodReqs, pre->foodReqs);
                // Vanilla's better tier also postponed the next tick (UpdateNextSustenanceTickDay); undo both.
                if (player.GetActorValue(*hc.hungerValue) != pre->hunger) {
                    player.SetBaseActorValue(*hc.hungerValue, pre->hunger);
                    Set(hc.next, pre->next);
                    calls.push_back(ApplyEffect(true, true, false));
                }
                spdlog::debug("survival: rejected meal {:08X} undone", item->GetFormID());
            }
            break;
        case FoodFix::Extra:
            if (player.GetActorValue(*hc.cannibalValue) <= 0) {
                const auto value = static_cast<int>(RE::TESValueForm::GetFormValue(item, nullptr));
                calls.push_back(MakeCall("ModFoodPoolAndUpdateHungerEffects", ExtraFood(scale, value), false));
                spdlog::debug("survival: meal {:08X} scaled x{}", item->GetFormID(), scale);
            }
            break;
        case FoodFix::None: break;
        }
    }
    if (pre && hc.safeFix && playermutations::FoodDiseaseImmuneFor(item)) RestoreRisk(*pre);
}

void ReconcileGhoul(RE::PlayerCharacter& player, bool sustenance, float now)
{
    if (sustenance && calls.empty() && !inFlight) {
        if (Int(hc.foodPool) || Int(hc.foodReqs) || Int(hc.drinkPool) || Int(hc.drinkReqs) ||
            player.GetActorValue(*hc.hungerValue) != hc.fed->value || player.GetActorValue(*hc.thirstValue) != hc.hydrated->value) {
            SetNeeds(player);
            calls.push_back(ApplyEffect(true, false, true));
            calls.push_back(ApplyEffect(false, false, true));
        }
        if (player.GetActorValue(*hc.cannibalValue) > 0) calls.push_back(MakeCall("CureRavenousHunger"));
    }
    // Keeping the next tick a day away means vanilla never drains a ghoul or shows a hunger/thirst message.
    if (sustenance && Float(hc.next) < now + .5F) {
        Set(hc.next, now + 1);
        lastNext = now + 1;
    }
    if (Float(hc.risk) != 0) Set(hc.risk, 0.0F);
}

void RefundTick(RE::PlayerCharacter& player, float now)
{
    const auto next = Float(hc.next);
    const auto previous = std::exchange(lastNext, next);
    if (tickResync || !previous) { tickResync = false; return; }
    const auto tick = DetectTick(*previous, next, now, hc.hoursPerTick, hc.sleepMult);
    if (!tick) return;
    const auto mutation = playermutations::SustenanceMultiplier(static_cast<float>(tick->ticks) * tick->daysPerTick);
    const auto drain = PatchedDrain(hc.foodCost, hc.drinkCost, tick->ticks, mutation, perkutility::SustenanceMultiplier(),
        foodRemainder, drinkRemainder);
    foodRemainder = drain.foodRemainder;
    drinkRemainder = drain.drinkRemainder;
    // A Ravenous cannibal's tick is not a FoodCostPerTick drain; the old patch left it alone too.
    const int food = player.GetActorValue(*hc.cannibalValue) > 0 ? 0 : hc.foodCost * tick->ticks - drain.food;
    const int drink = hc.drinkCost * tick->ticks - drain.drink;
    const auto giveBack = [&](int points, Variable* pool, Variable* reqs, RE::ActorValueInfo& value, RE::TESGlobal& top, RE::TESGlobal& bottom) {
        const auto tier = player.GetActorValue(value);
        const auto result = Refund({Int(pool), Int(reqs)}, points, tier == top.value, tier == bottom.value);
        Set(pool, result.pool);
        Set(reqs, result.reqs);
    };
    if (food > 0) giveBack(food, hc.foodPool, hc.foodReqs, *hc.hungerValue, *hc.fed, *hc.starving);
    else if (food < 0) calls.push_back(MakeCall("ModFoodPoolAndUpdateHungerEffects", static_cast<float>(food), false));
    if (drink > 0) giveBack(drink, hc.drinkPool, hc.drinkReqs, *hc.thirstValue, *hc.hydrated, *hc.severelyDehydrated);
    else if (drink < 0) calls.push_back(MakeCall("ModDrinkPoolAndUpdateThirstEffects", std::int32_t{drink}));
    spdlog::debug("survival: {} sustenance tick(s) drained {}/{} food/drink instead of {}/{}", tick->ticks, drain.food,
        drain.drink, hc.foodCost * tick->ticks, hc.drinkCost * tick->ticks);
}

bool HasActiveEffectFrom(RE::PlayerCharacter& player, const RE::MagicItem* item)
{
    auto* list = player.GetActiveEffectList();
    return list && std::any_of(list->data.begin(), list->data.end(), [&](const auto& effect) {
        return effect && effect->spell == item &&
            !effect->flags.any(RE::ActiveEffect::Flags::kDispelled, RE::ActiveEffect::Flags::kWornOff);
    });
}

void Vaccinate(RE::PlayerCharacter& player)
{
    const auto multiplier = perkdefense::DiseaseRiskMultiplier();
    if (multiplier >= 1 && !vaccineApplied) return;  // leave the value alone until Tales has a reason to own it
    const auto base = HasActiveEffectFrom(player, hc.immunodeficiencyPotion) ? hc.immunodeficiencyChance : 1.0F;
    const auto target = VaccinatedImmunodeficiency(base, multiplier);
    if (std::abs(Float(hc.immunodeficiency) - target) > 1e-4F) Set(hc.immunodeficiency, target);
    vaccineApplied = multiplier < 1;
}

void Poll()
{
    std::lock_guard lock(mutex);
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!loaded || !player) return;
    const auto clock = Clock::now();
    if (!hc.object) {
        if (clock < nextBind) return;
        nextBind = clock + std::chrono::seconds(2);
        if (!Bind()) return;
    }
    const bool sustenance = hc.sustenanceRule && hc.sustenanceRule->value > 0;
    const bool disease = hc.diseaseRule && hc.diseaseRule->value > 0;
    if (!sustenance && !disease) {
        queue.clear();
        frontPre.reset();
        calls.clear();
        tickResync = true;
        return;
    }
    const bool isGhoul = ghoul::IsGhoul();
    auto* calendar = RE::Calendar::GetSingleton();
    const float now = calendar && calendar->gameDaysPassed ? calendar->gameDaysPassed->value : 0;

    const auto current = ReadQueue();
    const auto removed = RemovedFromFront<std::size_t>(queue, current);
    for (std::size_t i = 0; i < removed; ++i) Correct(queue[i], i == 0 ? frontPre : std::nullopt, *player, sustenance, isGhoul);
    // Only the first finished item had a known starting state; the next one has not started yet (vanilla's wait).
    if (removed) frontPre = current.empty() || inFlight ? std::nullopt : std::optional(Snap(*player));
    else if (queue.empty() && !current.empty())
        frontPre = idlePre && clock - idlePreAt < kSnapshotLifetime ? idlePre : std::nullopt;
    if (!current.empty()) idlePre.reset();
    else if (!queue.empty()) queueEmptySince = clock;
    queue = current;

    if (hc.ghoulFix && lastGhoul != isGhoul) {
        if (isGhoul) calls.push_back(MakeCall("ClearDisease"));
        else if (lastGhoul && sustenance && Float(hc.next) > now + hc.hoursPerTick / 24) {
            Set(hc.next, now + hc.hoursPerTick / 24);  // a former ghoul's hunger resumes on vanilla's clock
            lastNext = Float(hc.next);
        }
        lastGhoul = isGhoul;
    }
    if (isGhoul && hc.ghoulFix) ReconcileGhoul(*player, sustenance, now);
    if (!current.empty() || !calls.empty() || inFlight || !sustenance || isGhoul || !hc.drainFix) tickResync = true;
    else RefundTick(*player, now);
    if (disease && hc.vaccineFix && ++polls % 20 == 0) Vaccinate(*player);
    Pump(clock);
}

class Equips final : public RE::BSTEventSink<RE::TESEquipEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESEquipEvent& event, RE::BSTEventSource<RE::TESEquipEvent>*) override
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!event.equipped || !player || event.actor.get() != player) return RE::BSEventNotifyControl::kContinue;
        std::lock_guard lock(mutex);
        // Papyrus has not seen this equip yet. An empty FoodItems means no item is mid-processing, since vanilla
        // removes one only when it is done, so this is the state the item will start from.
        if (loaded && hc.object && !inFlight && ReadQueue().empty()) {
            idlePre = Snap(*player);
            idlePreAt = Clock::now();
        }
        return RE::BSEventNotifyControl::kContinue;
    }
};
}

void Install()
{
    std::lock_guard lock(mutex);
    if (installed || !F4SE::GetTaskInterface()) return;
    auto* equips = RE::TESEquipEvent::GetEventSource();
    if (!equips) {
        spdlog::error("survival: equip events unavailable; {} corrections disabled", kScript);
        return;
    }
    survivalSyringe = forms::LookupForm<RE::AlchemyItem>(0x5CBB7E, "SeventySix.esm");
    static Equips sink;
    equips->RegisterSink(&sink);
    fusionframework::task::Every(kPollInterval, [] { return polling.load(); }, Poll);
    installed = true;
}

void BeforeLoad()
{
    std::lock_guard lock(mutex);
    loaded = false;
    polling = false;
    inFlight = false;
    ++generation;
    hc = {};
    nextBind = {};
    queue.clear();
    frontPre.reset();
    idlePre.reset();
    calls.clear();
    lastNext.reset();
    lastGhoul.reset();
    tickResync = vaccineApplied = false;
}

void OnGameLoaded()
{
    std::lock_guard lock(mutex);
    loaded = installed;
    polling = loaded;
    queueEmptySince = Clock::now();
}

void Revert()
{
    std::lock_guard lock(mutex);
    foodRemainder = drinkRemainder = 0;
}

void Save(const F4SE::SerializationInterface* serial)
{
    std::lock_guard lock(mutex);
    const std::array remainders{foodRemainder, drinkRemainder};
    if (!serial->OpenRecord(kSaveTag, 1) || !serial->WriteRecordData(remainders.data(), sizeof(remainders)))
        spdlog::error("survival: could not save CAMP drain remainders");
}

bool LoadRecord(const F4SE::SerializationInterface* serial, std::uint32_t type, std::uint32_t version, std::uint32_t length)
{
    if (type != kSaveTag) return false;
    std::lock_guard lock(mutex);
    std::array<float, 2> remainders{};
    if (version != 1 || length != sizeof(remainders) || serial->ReadRecordData(remainders.data(), length) != length) {
        spdlog::warn("survival: unreadable CAMP drain remainders (version {}, {} bytes); starting from zero", version, length);
        return true;
    }
    const auto valid = [](float value) { return std::isfinite(value) && value >= 0 && value < 1 ? value : 0.0F; };
    foodRemainder = valid(remainders[0]);
    drinkRemainder = valid(remainders[1]);
    return true;
}
}
