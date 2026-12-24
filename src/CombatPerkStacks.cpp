#include "pch.h"
#include "CatalogReaderSupport.h"
#include "FormLookup.h"
#include "CombatPerkStacks.h"
#include "CombatPerkAdapters.h"
#include "PerkCardProcs.h"
#include "PerkCardGhoul.h"
#include "ItemRules.h"
#include "fusionframework/WeaponTypes.h"

#include <RE/E/EquippedWeaponData.h>
#include <RE/M/MiddleHighProcessData.h>

#include <charconv>
#include <cmath>
#include <deque>
#include <fstream>
#include <mutex>
#include <nlohmann/json.hpp>
#include <unordered_map>

namespace b21tfa::combatperks {
namespace {
constexpr std::size_t kMaximumReceipts = 512;

std::recursive_mutex stateMutex;
StackState state;
EquippedCardsProvider cardsProvider{};
ItemBindings itemBindings;
std::unordered_map<std::uint64_t, AttackReceipt> attackReceipts;
std::deque<std::uint64_t> attackOrder;
struct ProjectileReceipt { RE::ObjectRefHandle source; AttackReceipt receipt; float multiplier{1}; };
std::unordered_map<std::uint32_t, ProjectileReceipt> projectileReceipts;
std::optional<std::uint32_t> loadedAmmo;
bool installed{};
bool loaded{};
bool catalogAvailable{};

std::optional<std::uint32_t> FormID(const nlohmann::json& key)
{
    const auto* form = b21tfa::catalog::ResolveFormKey(key);
    return form ? std::optional(form->formID) : std::nullopt;
}

bool LoadCatalog()
{
    try {
        const auto documents = b21tfa::catalog::KnownDocuments("CombatPerks", 1);
        if (documents.empty()) return false;
        const auto root = b21tfa::catalog::MergedSettings(documents);
        // The root "available" is false when any one item is missing (FO76 patches remove some, as Splinter's
        // OMOD); each item is bound on its own below, so a missing one only turns off its own effect.
        if (root.at("damage_ownership").value("owner", "") != "B21_TalesFromAppalachia" ||
            root.at("damage_ownership").value("converted_entry_points_active", true)) return false;
        std::map<std::string, nlohmann::json> items;
        for (const auto& document : documents)
            if (const auto found = document.json.find("items"); found != document.json.end())
                b21tfa::catalog::MergeSection(items, *found, [](const nlohmann::json&, const std::string& slug) -> std::optional<std::string> {
                    return slug.empty() ? std::nullopt : std::optional{slug};
                });
        const auto bind = [&](const char* key) -> std::optional<std::uint32_t> {
            const auto found = items.find(key);
            if (found == items.end() || !b21tfa::catalog::ValueOr(found->second, "available", false) || !found->second.contains("form")) return std::nullopt;
            return FormID(found->second.at("form"));
        };
        const auto finalWord = bind("final_word");
        const auto foundation = bind("foundations_vengeance");
        const auto furious = bind("furious");
        const auto splinter = bind("splinter");
        for (const auto& [name, bound] : std::array<std::pair<const char*, std::optional<std::uint32_t>>, 4>{{
                 {"final_word", finalWord}, {"foundations_vengeance", foundation}, {"furious", furious}, {"splinter", splinter}}})
            if (!bound) spdlog::warn("combat perks: {} not converted; its stacks are off", name);
        itemBindings.finalWord = finalWord.value_or(0);
        itemBindings.foundationsVengeance = foundation.value_or(0);
        itemBindings.furious = furious.value_or(0);
        itemBindings.splinter = splinter.value_or(0);
        itemBindings.convertedFuriousDamage = false;
        itemBindings.convertedSplinterDamage = false;
        return true;
    } catch (const std::exception& error) {
        spdlog::error("combat perks: invalid generated catalog: {}", error.what());
        return false;
    }
}

struct EquippedItem {
    RE::TESBoundObject* object{};
    RE::BSTSmartPointer<RE::TBO_InstanceData> instance;
    std::vector<std::uint32_t> attachments;
};

// The player's one equipped stack of the right-hand weapon; nothing when two stacks match.
std::optional<EquippedItem> EquippedWeapon()
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player || !player->inventoryList) return std::nullopt;
    RE::BGSObjectInstance equipped{nullptr, nullptr};
    player->GetEquippedItem(&equipped, RE::BGSEquipIndex{0});
    auto* weapon = equipped.object ? equipped.object->As<RE::TESObjectWEAP>() : nullptr;
    if (!weapon) return std::nullopt;
    std::optional<EquippedItem> selected;
    RE::BSAutoReadLock lock{player->inventoryList->rwLock};
    for (auto& item : player->inventoryList->data) {
        if (item.object != weapon) continue;
        std::uint32_t index{};
        for (auto* stack = item.stackData.get(); stack; stack = stack->nextStack.get(), ++index) {
            if (!stack->IsEquipped() || item.GetInstanceData(index) != equipped.instanceData.get()) continue;
            if (selected || !stack->count) return std::nullopt;
            selected = EquippedItem{weapon};
            const auto* extra = stack->extra ? stack->extra->GetByType<RE::ExtraInstanceData>() : nullptr;
            selected->instance.reset(extra ? extra->data.get() : nullptr);
            const auto* mods = stack->extra ? stack->extra->GetByType<RE::BGSObjectInstanceExtra>() : nullptr;
            if (mods && mods->values)
                for (const auto& mod : mods->GetIndexData()) if (!mod.disabled) selected->attachments.push_back(mod.objectID);
        }
    }
    return selected;
}

std::optional<std::uint32_t> LoadedAmmo()
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* process = player ? player->currentProcess : nullptr;
    auto* middle = process ? process->middleHigh : nullptr;
    if (!middle) return std::nullopt;
    const RE::BSAutoLock lock{middle->equippedItemsLock};
    for (const auto& item : middle->equippedItems) {
        if (item.equipIndex.index != 0 || !item.item.object || !item.item.object->As<RE::TESObjectWEAP>() || !item.data)
            continue;
        return static_cast<const RE::EquippedWeaponData*>(item.data.get())->ammoCount;
    }
    return std::nullopt;
}

bool RefreshConfiguration()
{
    if (!loaded || !catalogAvailable) return false;
    const auto equipped = EquippedWeapon();
    if (!equipped) {
        state.Reset();
        loadedAmmo.reset();
        return false;
    }
    const auto* weapon = equipped->object ? equipped->object->As<RE::TESObjectWEAP>() : nullptr;
    const auto* data = equipped->instance ?
        static_cast<const RE::TESObjectWEAP::InstanceData*>(equipped->instance.get()) :
        weapon ? &weapon->weaponData : nullptr;
    if (!weapon || !data) return false;
    Configuration next;
    next.catalogAvailable = true;
    next.cards = cardsProvider ? cardsProvider().value_or(EquippedCards{}) : EquippedCards{};
    next.item = AdaptEquippedItem(true, itemBindings, equipped->attachments);
    next.weapon.identity = reinterpret_cast<std::uintptr_t>(equipped->instance.get()) ^
        (std::uint64_t(weapon->formID) << 32);
    next.weapon.heavy = data->keywords && data->keywords->HasKeywordString("WeaponTypeHeavyGun");
    next.weapon.pistol = data->keywords && data->keywords->HasKeywordString("WeaponTypePistol");
    next.weapon.ranged = b21tfa::itemrules::IsRangedWeaponType(*weapon->weaponData.type);
    next.weapon.automatic = data->flags.all(RE::WEAPON_FLAGS::kAutomatic);
    const auto* values = RE::ActorValue::GetSingleton();
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (player && values && values->health) {
        const float maximum = player->GetPermanentActorValue(*values->health) +
            player->GetModifier(RE::ACTOR_VALUE_MODIFIER::kTemporary, *values->health);
        next.healthRatio = maximum > 0 ? player->GetActorValue(*values->health) / maximum : 1.0F;
    }
    state.Configure(next);
    return true;
}

bool GameplayActive()
{
    const auto* ui = RE::UI::GetSingleton();
    const auto* main = RE::Main::GetSingleton();
    const auto* player = RE::PlayerCharacter::GetSingleton();
    return loaded && ui && main && player && main->gameActive && !main->freezeTime && ui->menuMode == 0 &&
        ui->itemMenuMode.load_unchecked() == 0 && !player->IsDead(false);
}

void PollLoadedAmmo()
{
    const auto current = LoadedAmmo();
    if (!current) {
        loadedAmmo.reset();
        return;
    }
    if (loadedAmmo && *current > *loadedAmmo) state.Reloaded();
    loadedAmmo = current;
}

class Deaths final : public RE::BSTEventSink<RE::TESDeathEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESDeathEvent& event, RE::BSTEventSource<RE::TESDeathEvent>*) override
    {
        if (!event.dead) return RE::BSEventNotifyControl::kContinue;
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (event.actorDying.get() == player) OnPlayerDeath();
        else if (event.actorKiller.get() == player) OnPlayerKill();
        return RE::BSEventNotifyControl::kContinue;
    }
};
Deaths deaths;


}

void SetEquippedCardsProvider(EquippedCardsProvider provider)
{
    std::lock_guard lock(stateMutex);
    cardsProvider = provider;
    if (!provider) state.Reset();
}

bool Install()
{
    std::lock_guard lock(stateMutex);
    if (installed) return catalogAvailable;
    catalogAvailable = LoadCatalog();
    if (!catalogAvailable) {
        spdlog::warn("combat perks: generated combat catalog unavailable");
        return false;
    }
    if (auto* source = RE::TESDeathEvent::GetEventSource()) source->RegisterSink(&deaths);
    installed = true;
    return true;
}

void BeforeLoad()
{
    std::lock_guard lock(stateMutex);
    loaded = false;
    state.Reset();
    attackReceipts.clear();
    attackOrder.clear();
    projectileReceipts.clear();
    loadedAmmo.reset();
}

void OnGameLoaded()
{
    std::lock_guard lock(stateMutex);
    loaded = installed && catalogAvailable;
    state.Reset();
    attackReceipts.clear();
    attackOrder.clear();
    projectileReceipts.clear();
    loadedAmmo = LoadedAmmo();
}

void Revert() { BeforeLoad(); }

void OnPlayerDeath()
{
    std::lock_guard lock(stateMutex);
    state.Reset();
    attackReceipts.clear();
    attackOrder.clear();
    projectileReceipts.clear();
    loadedAmmo.reset();
}

void AdvanceHUD(float seconds) { Update(seconds, GameplayActive()); }

void Update(float gameplaySeconds, bool gameplayActive)
{
    std::lock_guard lock(stateMutex);
    if (!gameplayActive || !RefreshConfiguration()) return;
    PollLoadedAmmo();
    state.Advance(gameplaySeconds);
}

AttackReceipt OnPlayerWeaponFired(std::uint64_t token,
    const RE::BSTArray<RE::NiPointer<RE::Projectile>, RE::BSScrapArrayAllocator>& projectiles)
{
    perkprocs::OnWeaponFired(token, projectiles);
    perkghoul::OnWeaponFired(token, projectiles);
    std::lock_guard lock(stateMutex);
    if (!token || !RefreshConfiguration()) return {};
    const auto receipt = state.BeginAttack(token);
    if (!receipt.valid) return {};
    if (attackOrder.size() >= kMaximumReceipts) {
        attackReceipts.erase(attackOrder.front());
        attackOrder.pop_front();
    }
    attackReceipts.insert_or_assign(token, receipt);
    attackOrder.push_back(token);

    const auto modifiers = state.Effects(receipt, {.ranged = true});
    const float multiplier = 1.0F + modifiers.damagePercent / 100.0F;
    std::erase_if(projectileReceipts, [](const auto& entry) { return !entry.second.source.get(); });
    std::uint32_t projectileCount{};
    for (const auto& projectile : projectiles) {
        if (!projectile) continue;
        ++projectileCount;
        auto source = projectile->GetHandle();
        projectileReceipts.insert_or_assign(source.get_handle(), ProjectileReceipt{source, receipt, multiplier});
        if (std::isfinite(projectile->damage) && projectile->damage > 0 && std::isfinite(multiplier) && multiplier > 0)
            projectile->damage *= multiplier;
    }

    std::uint32_t ammoConsumed{};
    if (const auto current = LoadedAmmo()) {
        if (loadedAmmo) {
            if (*current > *loadedAmmo) state.Reloaded();
            else ammoConsumed = *loadedAmmo - *current;
        }
        loadedAmmo = current;
    }
    state.SpendAmmo(token, ammoConsumed, projectileCount);
    return receipt;
}

void OnPlayerDirectHit(std::uint64_t token)
{
    std::lock_guard lock(stateMutex);
    if (attackReceipts.contains(token) && RefreshConfiguration()) state.DirectHit(token);
}

void OnPlayerKill()
{
    std::lock_guard lock(stateMutex);
    if (RefreshConfiguration()) state.KilledTarget();
}

void OnPlayerReload()
{
    std::lock_guard lock(stateMutex);
    if (RefreshConfiguration()) {
        state.Reloaded();
        loadedAmmo = LoadedAmmo();
    }
}

void OnPlayerWeaponChanged()
{
    std::lock_guard lock(stateMutex);
    state.WeaponChanged();
    attackReceipts.clear();
    attackOrder.clear();
    projectileReceipts.clear();
    loadedAmmo = LoadedAmmo();
    RefreshConfiguration();
}

Modifiers AttackModifiers(std::uint64_t token, const AttackContext& attack)
{
    std::lock_guard lock(stateMutex);
    if (!RefreshConfiguration()) return {};
    const auto found = attackReceipts.find(token);
    return found == attackReceipts.end() ? Modifiers{} : state.Effects(found->second, attack);
}

float ApplyDamage(float damage, std::uint64_t token, const AttackContext& attack)
{
    if (!std::isfinite(damage) || damage <= 0) return damage;
    return damage * (1.0F + AttackModifiers(token, attack).damagePercent / 100.0F);
}

void ApplyHitDamage(RE::HitData& hit, const AttackContext& attack)
{
    std::lock_guard lock(stateMutex);
    if (!RefreshConfiguration() || !std::isfinite(hit.healthDamage) || hit.healthDamage <= 0) return;
    AttackReceipt receipt;
    float applied = 1;
    if (attack.bash) {
        receipt = {0, state.BulletStormStacks(), state.OnslaughtStacks(), true};
    } else {
        const auto source = hit.sourceRef.get();
        if (!source || !source->IsProjectile() || hit.flags.any(RE::HitData::Flag::kExplosion)) return;
        const auto found = projectileReceipts.find(hit.sourceRef.get_handle());
        if (found == projectileReceipts.end() || !found->second.source.get()) return;
        receipt = found->second.receipt;
        applied = found->second.multiplier;
    }
    const float multiplier = (1 + state.Effects(receipt, attack).damagePercent / 100) / applied;
    if (std::isfinite(multiplier) && multiplier > 0) {
        hit.healthDamage *= multiplier;
        hit.targetedLimbDamage *= multiplier;
    }
    if (receipt.token) state.DirectHit(receipt.token);
}

float ReloadSpeedBonus()
{
    std::lock_guard lock(stateMutex);
    if (!RefreshConfiguration()) return 0;
    const auto cards = cardsProvider ? cardsProvider().value_or(EquippedCards{}) : EquippedCards{};
    return cards.available && cards.guerrillaExpert && state.OnslaughtActive() ? state.OnslaughtStacks() * .01F : 0;
}

std::pair<std::uint8_t, std::uint8_t> CurrentStacks()
{
    std::lock_guard lock(stateMutex);
    return {state.BulletStormStacks(), state.OnslaughtStacks()};
}

bool Available()
{
    std::lock_guard lock(stateMutex);
    return loaded && catalogAvailable;
}
bool SupportsCard(std::string_view key)
{
    constexpr std::string_view cards[]{"31AF17:SeventySix.esm", "1C9D2E:SeventySix.esm", "16AFE9:SeventySix.esm",
        "32016B:SeventySix.esm", "31AEF9:SeventySix.esm", "25A792:SeventySix.esm", "31AF0E:SeventySix.esm", "31AF0F:SeventySix.esm"};
    return installed && catalogAvailable && std::ranges::find(cards, key) != std::end(cards);
}
}
