#include "pch.h"
#include "PerkCardSupport.h"
#include "PerkCardSupportRules.h"
#include "PerkCards.h"
#include "PerkVaultBoy.h"
#include "Teams.h"
#include "TeamPerkSupportRules.h"
#include "FormLookup.h"
#include "GameIDs.h"
#include "PapyrusCompat.h"
#include "fusionframework/Hooks.h"
#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <random>

namespace b21tfa::perksupport {
namespace {
std::recursive_mutex mutex;
bool installed{}, loaded{}, hooksReady{}, validSave{true}, seenRecord{};
float refreshSeconds{};
std::atomic<std::shared_ptr<const CardRanks>> cardRanks{std::make_shared<const CardRanks>()};
RE::BGSKeyword *liquorKeyword{}, *blockedLiquorKeyword{}, *stimpakKeyword{}, *convertedStimpakKeyword{};
RE::EffectSetting* revenantEffect{};
std::array<RE::AlchemyItem*, 4> vanillaLiquor{};
struct Binding {
    std::string_view key;
    unsigned perkID, spellID, effectID;
    float magnitude;
    int duration;
    RE::BGSPerk* perk{};
    RE::SpellItem* spell{};
    bool ready{};
};
std::array<Binding, 5> bindings{{
    {kHealingHands, 0x3896ED, 0x3896EF, 0x3B03E0, 100, 0},
    {kInjector, 0x38AB88, 0x38AB89, 0x51DE73, 18, 60},
    {kRevenant, 0x397CB3, 0x397CB6, 0x51DE74, 25, 120},
    {kQuackSurgeon, 0x12879F, 0, 0, 0, 0},
    {kDryNurse, 0x391F1E, 0, 0, 0, 0}}};
struct ManualAction {
    RE::ObjectRefHandle target;
    RE::TESBoundObject* selected{};
    bool liquor{}, used{}, accepted{};
};
std::map<unsigned, ManualAction> pending;
std::vector<SavedAction> savedActions;
std::vector<std::pair<unsigned, std::string>> preserved;
thread_local ManualAction* manualAction{};
using StartFn = void (*)(RE::PlayerCharacter*, RE::Actor&);
using FinishFn = bool (*)(RE::PlayerCharacter*);
using GetHealFn = RE::TESBoundObject* (*)(const RE::TESObjectREFR&, bool);
using HasHealFn = bool (*)(const RE::TESObjectREFR&);
using CanHealFn = bool (*)(const RE::Actor&);
// Member function returning ObjectRefHandle: MSVC passes the result slot after `this`.
using RemoveFn = RE::ObjectRefHandle* (*)(RE::TESObjectREFR*, RE::ObjectRefHandle*, RE::TESObjectREFR::RemoveItemData&);
StartFn originalStart{};
FinishFn originalFinish{};
GetHealFn originalGetHeal{};
HasHealFn originalHasHeal{};
CanHealFn originalCanHeal{};
RemoveFn originalRemove{};

template<class T> T* Form(unsigned id, const char* plugin = "SeventySix.esm")
{
    return forms::LookupForm<T>(id, plugin);
}

bool Down(const RE::Actor& actor) { return teamsupport::Down(actor.lifeState); }
bool Eligible(const RE::Actor& actor)
{
    return loaded && validSave && !actor.IsDead(false) && !const_cast<RE::Actor&>(actor).IsDisabled() &&
        Down(actor) && teams::IsMember(actor.GetFormID());
}

bool IsLiquor(RE::TESBoundObject* object)
{
    const auto* item = object ? object->As<RE::AlchemyItem>() : nullptr;
    if (!item || (blockedLiquorKeyword && item->HasKeyword(blockedLiquorKeyword)) ||
        item->HasKeywordString("BlockQuackSurgeon")) return false;
    return (liquorKeyword && item->HasKeyword(liquorKeyword)) || item->HasKeywordString("DrinkTypeLiquor") ||
        std::ranges::find(vanillaLiquor, item) != vanillaLiquor.end();
}

RE::TESBoundObject* Liquor(const RE::TESObjectREFR& owner, RE::TESBoundObject* selected = nullptr)
{
    if (!owner.inventoryList) return nullptr;
    RE::BSAutoReadLock read{owner.inventoryList->rwLock};
    for (const auto& item : owner.inventoryList->data)
        if ((!selected || item.object == selected) && item.GetCount() > 0 && IsLiquor(item.object)) return item.object;
    return nullptr;
}

bool IsStimpak(RE::TESBoundObject* object)
{
    const auto* item = object ? object->As<RE::AlchemyItem>() : nullptr;
    return item && ((stimpakKeyword && item->HasKeyword(stimpakKeyword)) ||
        (convertedStimpakKeyword && item->HasKeyword(convertedStimpakKeyword)) ||
        item->HasKeywordString("ObjectTypeStimpak"));
}

unsigned Count(const RE::TESObjectREFR& owner, RE::TESBoundObject* object)
{
    if (!owner.inventoryList) return 0;
    RE::BSAutoReadLock read{owner.inventoryList->rwLock};
    for (const auto& item : owner.inventoryList->data) if (item.object == object) return item.GetCount();
    return 0;
}

bool Live(const RE::ActiveEffect& effect)
{
    return !effect.flags.any(RE::ActiveEffect::Flags::kInactive, RE::ActiveEffect::Flags::kDispelled,
        RE::ActiveEffect::Flags::kWornOff, RE::ActiveEffect::Flags::kRemovedEffects) &&
        std::isfinite(effect.elapsedSeconds) && std::isfinite(effect.duration) &&
        (effect.duration <= 0 || effect.elapsedSeconds < effect.duration);
}

float RevenantMagnitude(RE::Actor& actor)
{
    float magnitude{};
    const auto* effects = actor.GetActiveEffectList();
    if (effects && revenantEffect) for (const auto& entry : effects->data) {
        const auto* active = entry.get();
        if (active && active->effect && active->effect->effectSetting == revenantEffect && Live(*active) &&
            std::isfinite(active->magnitude)) magnitude = std::max(magnitude, active->magnitude);
    }
    return magnitude;
}

bool Cast(RE::SpellItem* spell, RE::Actor& recipient)
{
    auto* game = RE::GameVM::GetSingleton();
    const auto vm = game ? game->GetVM() : nullptr;
    if (!vm || !spell) return false;
    RE::BSScript::Variable receiver;
    if (!papyrus::PackForm(*vm, RE::BSScript::GetVMTypeID<RE::SpellItem>(), spell, receiver)) return false;
    std::array<RE::BSScript::Variable, 2> values;
    if (!papyrus::PackForm(*vm, RE::BSScript::GetVMTypeID<RE::TESObjectREFR>(), &recipient, values[0])) return false;
    values[1] = values[0];
    const auto handle = vm->GetObjectHandlePolicy().GetHandleForObject(RE::BSScript::GetVMTypeID<RE::SpellItem>(), spell);
    return vm->DispatchMethodCall(handle, "Spell", "Cast",
        [values](RE::BSScrapArray<RE::BSScript::Variable>& out) {
            out.assign(values.begin(), values.end());
            return true;
        }, RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor>{});
}

RE::TESBoundObject* GetHealObject(const RE::TESObjectREFR& target, bool useTargetInventory)
{
    if (useTargetInventory) {
        std::lock_guard lock(mutex);
        const auto found = pending.find(target.GetFormID());
        if (loaded && found != pending.end() && found->second.liquor && found->second.used)
            if (auto* item = Liquor(target, found->second.selected)) return item;
    }
    if (auto* original = originalGetHeal(target, useTargetInventory)) return original;
    if (useTargetInventory) return nullptr;
    std::lock_guard lock(mutex);
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* actor = const_cast<RE::TESObjectREFR&>(target).As<RE::Actor>();
    if (!player || !actor || !Eligible(*actor) || !Rank(*cardRanks.load(), kQuackSurgeon)) return nullptr;
    using Human = bool (*)(const RE::TESObjectREFR&);
    static REL::Relocation<Human> human{ids::PerkSupport::PlayerCanStimpak};
    if (!human(target)) return nullptr;
    return Liquor(*player);
}

bool HasHealObject(const RE::TESObjectREFR& target)
{
    if (originalHasHeal(target)) return true;
    std::lock_guard lock(mutex);
    const auto found = pending.find(target.GetFormID());
    return loaded && found != pending.end() && found->second.liquor && found->second.used &&
        Liquor(target, found->second.selected);
}

bool CanHeal(const RE::Actor& target)
{
    if (originalCanHeal(target)) return true;
    std::lock_guard lock(mutex);
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player || !Eligible(target) || !Rank(*cardRanks.load(), kQuackSurgeon) || !Liquor(*player) ||
        !player->currentProcess || static_cast<unsigned>(player->currentProcess->GetCommandType()) != 0) return false;
    using Human = bool (*)(const RE::TESObjectREFR&);
    using Favor = bool (*)(const RE::Actor*, bool);
    using Close = bool (*)(const RE::PlayerCharacter*, const RE::TESObjectREFR*);
    static REL::Relocation<Human> human{ids::PerkSupport::PlayerCanStimpak};
    static REL::Relocation<Favor> favor{ids::PerkSupport::GetCanDoFavor};
    static REL::Relocation<Close> close{ids::PerkSupport::CloseEnoughForPlayerToActivate};
    return human(target) && (favor(&target, true) || (target.niFlags.flags & 0x04000000)) && close(player, &target);
}

RE::ObjectRefHandle* RemoveItem(RE::TESObjectREFR* owner, RE::ObjectRefHandle* result, RE::TESObjectREFR::RemoveItemData& removal)
{
    if (!manualAction || owner != RE::PlayerCharacter::GetSingleton() || removal.count != 1 || !removal.object)
        return originalRemove(owner, result, removal);
    manualAction->selected = removal.object;
    manualAction->liquor = IsLiquor(removal.object);
    static std::mt19937 random{std::random_device{}()};
    const auto rank = Rank(*cardRanks.load(), kDryNurse);
    if (KeepStimpak(rank, std::generate_canonical<float, 24>(random) * 100, IsStimpak(removal.object), true)) {
        manualAction->used = true;
        perkvaultboy::Show("DryNurse");
        *result = {};
        return result;
    }
    const auto before = Count(*owner, removal.object);
    originalRemove(owner, result, removal);
    manualAction->used = Count(*owner, removal.object) < before;
    return result;
}

void Start(RE::PlayerCharacter* player, RE::Actor& target)
{
    std::lock_guard lock(mutex);
    if (player != RE::PlayerCharacter::GetSingleton() || !Eligible(target)) {
        originalStart(player, target);
        return;
    }
    if (!GetHealObject(target, false)) return;
    auto& action = pending.insert_or_assign(target.GetFormID(), ManualAction{target.GetHandle()}).first->second;
    auto* previous = manualAction;
    manualAction = &action;
    originalStart(player, target);
    manualAction = previous;
    const auto found = pending.find(target.GetFormID());
    if (found != pending.end() && found->second.used) {
        found->second.accepted = !player->actorDoingPlayerCommand;
        if (ReviveCompleted(found->second.used, found->second.accepted, target.lifeState,
            target.IsDead(false), target.IsDisabled(), teams::IsMember(target.GetFormID()))) OnRevived(&target, player);
    } else pending.erase(target.GetFormID());
}

bool Finish(RE::PlayerCharacter* player)
{
    const auto target = player ? player->actorDoingPlayerCommand.get() : RE::NiPointer<RE::Actor>{};
    const auto accepted = originalFinish(player);
    std::lock_guard lock(mutex);
    if (accepted && target) {
        const auto found = pending.find(target->GetFormID());
        if (found != pending.end() && found->second.used) {
            found->second.accepted = true;
            if (ReviveCompleted(found->second.used, found->second.accepted, target->lifeState,
                target->IsDead(false), target->IsDisabled(), teams::IsMember(target->GetFormID()))) OnRevived(target.get(), player);
        }
    }
    return accepted;
}

bool InstallHooks()
{
    using fusionframework::hooks::Hook;
    const std::array<Hook, 5> hooks{{
        {ids::PerkSupport::StartCommandHealTarget, reinterpret_cast<void*>(&Start), reinterpret_cast<void**>(&originalStart)},
        {ids::PerkSupport::FinishCommandHealTarget, reinterpret_cast<void*>(&Finish), reinterpret_cast<void**>(&originalFinish)},
        {ids::PerkSupport::GetHealObjectForTarget, reinterpret_cast<void*>(&GetHealObject), reinterpret_cast<void**>(&originalGetHeal)},
        {ids::PerkSupport::HasHealObject, reinterpret_cast<void*>(&HasHealObject), reinterpret_cast<void**>(&originalHasHeal)},
        {ids::PerkSupport::PlayerCanCommandHealTarget, reinterpret_cast<void*>(&CanHeal), reinterpret_cast<void**>(&originalCanHeal)}}};
    if (!fusionframework::hooks::Install(hooks, "revive perks")) return false;
    REL::Relocation<std::uintptr_t> table{RE::VTABLE::PlayerCharacter[0]};
    originalRemove = reinterpret_cast<RemoveFn>(table.write_vfunc(0x6D, RemoveItem));
    return true;
}
}

void Install()
{
    std::lock_guard lock(mutex);
    if (installed) return;
    liquorKeyword = Form<RE::BGSKeyword>(0x4878E3);
    blockedLiquorKeyword = Form<RE::BGSKeyword>(0x405E11);
    stimpakKeyword = Form<RE::BGSKeyword>(0x0F4AEB, "Fallout4.esm");
    convertedStimpakKeyword = Form<RE::BGSKeyword>(0x0F4AEB);
    revenantEffect = Form<RE::EffectSetting>(0x51DE74);
    const std::array<unsigned, 4> liquorIDs{0x0366C4, 0x0366C3, 0x145857, 0x0366C1};
    for (std::size_t i = 0; i < liquorIDs.size(); ++i) vanillaLiquor[i] = Form<RE::AlchemyItem>(liquorIDs[i], "Fallout4.esm");
    hooksReady = InstallHooks();
    for (auto& binding : bindings) {
        binding.perk = Form<RE::BGSPerk>(binding.perkID);
        binding.spell = binding.spellID ? Form<RE::SpellItem>(binding.spellID) : nullptr;
        binding.ready = hooksReady && binding.perk;
        if (binding.spellID) {
            binding.ready = false;
            if (binding.spell) for (const auto* effect : binding.spell->listOfEffects)
                if (effect && effect->effectSetting == Form<RE::EffectSetting>(binding.effectID) &&
                    effect->data.magnitude == binding.magnitude && effect->data.duration == binding.duration)
                    binding.ready = hooksReady && binding.perk;
        }
        if (binding.key == kDryNurse) binding.ready = binding.ready && stimpakKeyword;
        if (binding.ready) binding.perk->perkEntries.clear();
        else spdlog::warn("revive perks: {} lacks a complete native path", binding.key);
    }
    installed = true;
}

bool SupportsCard(std::string_view key)
{
    std::lock_guard lock(mutex);
    for (const auto& binding : bindings) if (key == binding.key) return binding.ready;
    return false;
}

void OnRevived(RE::Actor* target, RE::Actor* reviver)
{
    std::lock_guard lock(mutex);
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!loaded || !target || reviver != player || target->IsDead(false) || target->IsDisabled() ||
        target->lifeState != static_cast<unsigned>(RE::ACTOR_LIFE_STATE::kAlive) ||
        !teams::IsMember(target->GetFormID())) return;
    pending.erase(target->GetFormID());
    const auto plan = PlanRevive(*cardRanks.load(), RevenantMagnitude(*target));
    // These effects land on the teammate, where the converted popup script does nothing.
    constexpr std::array<std::string_view, 3> clips{"HealingHands", "Injector", "Revenant"};
    for (std::size_t i = 0; i < 3; ++i) {
        if (!bindings[i].ready || !std::array{plan.fullHealth, plan.injector, plan.revenant}[i]) continue;
        if (Cast(bindings[i].spell, *target)) perkvaultboy::Show(clips[i]);
        else spdlog::warn("revive perks: could not cast {} on {:08X}", bindings[i].key, target->GetFormID());
    }
}

float OutgoingDamageMultiplier(RE::Actor* attacker)
{
    std::lock_guard lock(mutex);
    if (!loaded || !attacker || !bindings[2].ready || !revenantEffect) return 1;
    float multiplier{1};
    const auto* effects = attacker->GetActiveEffectList();
    if (effects) for (const auto& entry : effects->data) {
        const auto* active = entry.get();
        if (active && active->effect && active->effect->effectSetting == revenantEffect)
            multiplier = std::max(multiplier, RevenantMultiplier(active->magnitude, active->elapsedSeconds, active->duration, Live(*active)));
    }
    return multiplier;
}

void BeforeLoad()
{
    std::lock_guard lock(mutex);
    loaded = false;
    pending.clear();
    savedActions.clear();
    cardRanks.store(std::make_shared<const CardRanks>());
}

void OnGameLoaded()
{
    auto ranks = std::make_shared<const CardRanks>(perkcards::EffectiveCardRanks());
    std::lock_guard lock(mutex);
    cardRanks.store(std::move(ranks));
    pending.clear();
    refreshSeconds = 0;
    loaded = installed && hooksReady && validSave && RE::PlayerCharacter::GetSingleton();
    if (loaded) for (const auto& saved : savedActions) {
        auto* actor = RE::TESForm::GetFormByID<RE::Actor>(saved.target);
        auto* selected = RE::TESForm::GetFormByID<RE::TESBoundObject>(saved.selected);
        if (actor && selected && !actor->IsDead(false) && !actor->IsDisabled() && teams::IsMember(saved.target))
            pending.emplace(saved.target, ManualAction{actor->GetHandle(), selected, saved.liquor, true, saved.accepted});
    }
    savedActions.clear();
}

void Update(RE::PlayerCharacter* player, float delta)
{
    if (!std::isfinite(delta) || delta <= 0 || delta > 1) return;
    bool refresh{};
    {
        std::lock_guard lock(mutex);
        if (!loaded || player != RE::PlayerCharacter::GetSingleton()) return;
        refreshSeconds += delta;
        refresh = refreshSeconds >= .25F;
    }
    const auto ranks = refresh ? std::make_shared<const CardRanks>(perkcards::EffectiveCardRanks()) : nullptr;
    std::lock_guard lock(mutex);
    if (!loaded || player != RE::PlayerCharacter::GetSingleton()) return;
    if (ranks) { cardRanks.store(ranks); refreshSeconds = 0; }
    std::vector<RE::NiPointer<RE::Actor>> revived;
    for (auto it = pending.begin(); it != pending.end();) {
        const auto reference = it->second.target.get();
        auto* actor = reference ? reference->As<RE::Actor>() : nullptr;
        if (!actor || actor->IsDead(false) || actor->IsDisabled() || !teams::IsMember(it->first)) it = pending.erase(it);
        else if (ReviveCompleted(it->second.used, it->second.accepted, actor->lifeState,
            actor->IsDead(false), actor->IsDisabled(), teams::IsMember(it->first))) {
            revived.emplace_back(actor);
            it = pending.erase(it);
        }
        else ++it;
    }
    for (const auto& actor : revived) OnRevived(actor.get(), player);
}

void Revert()
{
    BeforeLoad();
    std::lock_guard lock(mutex);
    validSave = true;
    seenRecord = false;
    preserved.clear();
}

void Save(const F4SE::SerializationInterface* serial)
{
    std::lock_guard lock(mutex);
    if (!validSave) {
        for (const auto& [version, bytes] : preserved)
            if (serial->OpenRecord(kSaveTag, version)) serial->WriteRecordData(bytes.data(), static_cast<unsigned>(bytes.size()));
        return;
    }
    auto entries = nlohmann::json::array();
    for (const auto& [id, action] : pending)
        if (action.used && action.selected) entries.push_back({id, action.selected->GetFormID(), action.liquor, action.accepted});
    const auto bytes = entries.dump();
    if (!serial->OpenRecord(kSaveTag, 1) || !serial->WriteRecordData(bytes.data(), static_cast<unsigned>(bytes.size())))
        spdlog::error("revive perks: could not save pending actions");
}

bool LoadRecord(const F4SE::SerializationInterface* serial, std::uint32_t type,
    std::uint32_t version, std::uint32_t length)
{
    if (type != kSaveTag) return false;
    std::lock_guard lock(mutex);
    std::string bytes(length, '\0');
    const auto read = serial->ReadRecordData(bytes.data(), length);
    preserved.emplace_back(version, bytes);
    try {
        if (seenRecord || version != 1 || read != length) throw std::runtime_error("incompatible pending revive record");
        auto actions = ReadActions(nlohmann::json::parse(bytes));
        savedActions.clear();
        for (auto action : actions) {
            const auto target = serial->ResolveFormID(action.target);
            const auto selected = serial->ResolveFormID(action.selected);
            if (target && selected) {
                action.target = *target;
                action.selected = *selected;
                savedActions.push_back(action);
            }
        }
        seenRecord = true;
    } catch (const std::exception& error) {
        validSave = false;
        savedActions.clear();
        spdlog::error("revive perks: {}", error.what());
    }
    return true;
}
}
