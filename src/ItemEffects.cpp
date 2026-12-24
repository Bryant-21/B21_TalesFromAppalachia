#include "pch.h"
#include "ItemEffects.h"
#include "CatalogReaderSupport.h"
#include "Diseases.h"
#include "FormLookup.h"
#include "ItemEffectRules.h"
#include "PerkCardCombat.h"
#include "PerkCardExtras.h"
#include "PerkCards.h"
#include "PlayerGhoul.h"
#include "Sustenance.h"
#include "fusionframework/ItemInstance.h"
#include <RE/A/ActiveEffect.h>
#include <atomic>

namespace b21tfa::itemeffects {
namespace {
constexpr float kEquipmentInterval = 0.5F;
constexpr int kConstantEffect = 0;  // CommonLib only forward-declares MagicSystem::CastingType

struct Bound {
    Effect rules;
    RE::ActorValueInfo* input{};
};
struct Item {
    RE::MagicItem* form{};
    std::vector<Bound> effects;
    bool onHit{};
};
std::unordered_map<const RE::MagicItem*, Item> items;
std::unordered_map<std::uint32_t, CardRanks> grants;
std::atomic<std::shared_ptr<const perkcombat::Stats>> stats{std::make_shared<const perkcombat::Stats>()};
std::atomic<std::shared_ptr<const CardRanks>> ranks{std::make_shared<const CardRanks>()};
std::map<std::uint32_t, float> applied;
std::string unreadable;
float sinceEquipment{kEquipmentInterval};
bool loaded{};

bool ChangesActorValue(const RE::EffectSetting& setting)
{
    using Archetype = RE::EffectArchetypes::ArchetypeID;
    return setting.data.primaryAV && (setting.data.archetype == Archetype::kValueModifier || setting.data.archetype == Archetype::kPeakValueModifier);
}

float WeaponCondition(RE::PlayerCharacter& player)
{
    if (!player.inventoryList) return 1;
    RE::BSAutoReadLock lock{player.inventoryList->rwLock};
    for (auto& item : player.inventoryList->data) {
        if (!item.object || !item.object->Is(RE::ENUM_FORM_ID::kWEAP)) continue;
        for (auto* stack = item.stackData.get(); stack; stack = stack->nextStack.get())
            if (stack->IsEquipped()) return fusionframework::itemrules::InstanceHealth(stack->extra.get());
    }
    return 1;
}

std::optional<float> InputValue(RE::PlayerCharacter& player, const Bound& effect, const RE::ActorValueInfo* target)
{
    const auto& input = *effect.rules.input;
    if (input.engine == 0x393) return static_cast<float>(player.GetGoldAmount());
    if (input.engine == 0x39F) return WeaponCondition(player);
    if (input.engine) return perkcombat::EngineValue(player, input.engine);
    if (input.name == "HungerThirstTier") {
        // shortcut: FO4 Survival's own hunger is not read, add it if Survival players miss the bonus.
        const auto needs = sustenance::Current();
        return needs ? static_cast<float>(TiersLeft(needs->hunger, 0.2F) + TiersLeft(needs->thirst, 0.2F)) : 0;
    }
    if (input.name == "GHL_FeralTier") {
        const auto ghoul = ghoul::Current();
        return ghoul.active ? 2.0F * TiersLeft(ghoul.feral, 0.25F) : 0;
    }
    if (input.name == "AddictionCount") return static_cast<float>(diseases::AddictionCount(player));
    if (!effect.input) return std::nullopt;
    auto value = player.GetActorValue(*effect.input);
    if (input.name.starts_with("STAT_")) value += perkextras::Stat(input.name);
    // An effect that feeds on the value it raises would otherwise grow every frame.
    if (effect.input == target)
        if (const auto own = applied.find(target->GetFormID()); own != applied.end()) value -= own->second;
    return value;
}

std::optional<float> CurrentStrength(RE::PlayerCharacter& player, const Bound& effect, const RE::ActorValueInfo* target)
{
    return Strength(effect.rules, effect.rules.input ? InputValue(player, effect, target) : std::nullopt);
}

void Apply(RE::PlayerCharacter& player, std::map<std::uint32_t, float> desired)
{
    for (const auto& [id, value] : applied) desired.try_emplace(id, 0.0F);
    for (const auto& [id, value] : desired) {
        const auto old = applied.find(id);
        const auto change = value - (old == applied.end() ? 0 : old->second);
        auto* form = change ? RE::TESForm::GetFormByID<RE::ActorValueInfo>(id) : nullptr;
        if (form) player.ModActorValue(RE::ACTOR_VALUE_MODIFIER::kTemporary, *form, change);
    }
    std::erase_if(desired, [](const auto& row) { return row.second == 0; });
    applied = std::move(desired);
}

void RefreshCardRanks(RE::PlayerCharacter& player)
{
    CardRanks result;
    if (!grants.empty() && player.inventoryList) {
        RE::BSAutoReadLock lock{player.inventoryList->rwLock};
        for (auto& item : player.inventoryList->data) {
            if (!item.object || (!item.object->Is(RE::ENUM_FORM_ID::kWEAP) && !item.object->Is(RE::ENUM_FORM_ID::kARMO))) continue;
            for (auto* stack = item.stackData.get(); stack; stack = stack->nextStack.get()) {
                const auto* mods = stack->IsEquipped() && stack->extra ? stack->extra->GetByType<RE::BGSObjectInstanceExtra>() : nullptr;
                if (!mods || !mods->values) continue;
                for (const auto& attached : mods->GetIndexData())
                    if (const auto granted = attached.disabled ? grants.end() : grants.find(attached.objectID); granted != grants.end())
                        for (const auto& [card, count] : granted->second) result[card] += count;
            }
        }
    }
    ranks = std::make_shared<const CardRanks>(std::move(result));
}
}

void Install()
{
    if (!items.empty()) return;
    for (const auto& document : catalog::KnownDocuments("ItemEffects", 1)) {
        try {
            for (const auto& [key, row] : document.json.at("effects").items()) {
                auto* form = catalog::ResolveFormKey(nlohmann::json(key));
                auto* magic = form ? form->As<RE::MagicItem>() : nullptr;
                if (!magic) continue;
                Item item{magic, {}, form->Is(RE::ENUM_FORM_ID::kENCH) &&
                    static_cast<int>(magic->GetCastingType()) != kConstantEffect};
                for (auto& effect : ParseEffects(row.at("effects"))) {
                    if (effect.index >= magic->listOfEffects.size()) continue;
                    auto* input = effect.input && !effect.input->form.empty() ?
                        catalog::ResolveFormKey<RE::ActorValueInfo>(nlohmann::json(effect.input->form)) : nullptr;
                    item.effects.push_back({std::move(effect), input});
                }
                items[magic] = std::move(item);
            }
            const auto& cards = perkcards::CatalogJson();
            if (cards.is_object()) for (const auto& [key, perks] : document.json.at("card_grants").items())
                if (auto* mod = catalog::ResolveFormKey(nlohmann::json(key))) grants[mod->GetFormID()] = GrantedRanks(perks, cards.at("cards"));
        } catch (const std::exception& error) {
            spdlog::error("item effects: {}: {}", document.plugin, error.what());
        }
    }
    spdlog::info("item effects: {} enchantments and abilities, {} mods granting perk cards", items.size(), grants.size());
}

void BeforeLoad()
{
    loaded = false;
    stats = std::make_shared<const perkcombat::Stats>();
    ranks = std::make_shared<const CardRanks>();
}

void OnGameLoaded()
{
    loaded = true;
    sinceEquipment = kEquipmentInterval;
}

void Update(RE::PlayerCharacter& player, float seconds)
{
    if (!loaded || items.empty()) return;
    if ((sinceEquipment += seconds) >= kEquipmentInterval) {
        sinceEquipment = 0;
        RefreshCardRanks(player);
        // An on-hit enchantment runs on its target, so its strength has to be in the enchantment before the hit.
        for (auto& [form, item] : items) if (item.onHit)
            for (const auto& effect : item.effects) if (effect.rules.stat.empty())
                if (const auto strength = CurrentStrength(player, effect, nullptr))
                    if (auto* row = item.form->listOfEffects[effect.rules.index]) row->data.magnitude = *strength;
    }
    perkcombat::Stats bonuses;
    std::map<std::uint32_t, float> desired;
    if (const auto* active = player.GetActiveEffectList()) for (const auto& entry : active->data) {
        const auto* running = entry.get();
        const auto item = running ? items.find(running->spell) : items.end();
        if (item == items.end() || !running->effect || !running->effect->effectSetting ||
            running->conditionStatus == RE::ActiveEffect::ConditionStatus::kFalse ||
            running->flags.any(RE::ActiveEffect::Flags::kInactive, RE::ActiveEffect::Flags::kDispelled,
                RE::ActiveEffect::Flags::kWornOff, RE::ActiveEffect::Flags::kRemovedEffects)) continue;
        for (const auto& effect : item->second.effects) {
            if (item->second.form->listOfEffects[effect.rules.index] != running->effect) continue;
            const auto& setting = *running->effect->effectSetting;
            const bool native = effect.rules.stat.empty();
            if (native && !ChangesActorValue(setting)) continue;
            const auto strength = CurrentStrength(player, effect, native ? setting.data.primaryAV : nullptr);
            if (!strength) continue;
            if (native) desired[setting.data.primaryAV->GetFormID()] += Signed(effect.rules, *strength);
            else bonuses[effect.rules.stat] += Signed(effect.rules, *strength);
        }
    }
    Apply(player, std::move(desired));
    stats = std::make_shared<const perkcombat::Stats>(std::move(bonuses));
}

std::shared_ptr<const perkcombat::Stats> Stats() { return stats.load(); }

float Stat(std::string_view name)
{
    const auto snapshot = stats.load();
    const auto found = snapshot->find(std::string(name));
    return found == snapshot->end() ? 0 : found->second;
}

CardRanks WornCardRanks() { return *ranks.load(); }

std::optional<Description> Describe(const RE::MagicItem& item, unsigned index)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    const auto found = items.find(&item);
    if (!player || found == items.end()) return std::nullopt;
    for (const auto& effect : found->second.effects) if (effect.rules.index == index) {
        const auto strength = CurrentStrength(*player, effect, nullptr).value_or(0);
        return Description{strength, MaximumStrength(effect.rules, strength)};
    }
    return std::nullopt;
}

void Revert()
{
    BeforeLoad();
    applied.clear();
    unreadable.clear();
}

void Save(const F4SE::SerializationInterface* serial)
{
    const auto bytes = unreadable.empty() ? nlohmann::json{{"applied", applied}}.dump() : unreadable;
    if (!serial->OpenRecord(kSaveTag, 1) || !serial->WriteRecordData(bytes.data(), static_cast<std::uint32_t>(bytes.size())))
        spdlog::error("item effects: failed to save the applied strengths");
}

bool LoadRecord(const F4SE::SerializationInterface* serial, std::uint32_t type, std::uint32_t version, std::uint32_t length)
{
    if (type != kSaveTag) return false;
    std::string bytes(length, '\0');
    if (serial->ReadRecordData(bytes.data(), length) != length || version != 1) {
        spdlog::error("item effects: unreadable save record");
        unreadable = std::move(bytes);
        return true;
    }
    try {
        for (const auto& [id, value] : nlohmann::json::parse(bytes).at("applied").get<std::map<std::uint32_t, float>>())
            if (const auto resolved = serial->ResolveFormID(id); resolved && std::isfinite(value)) applied[*resolved] = value;
    } catch (const std::exception& error) {
        spdlog::error("item effects: unreadable save record: {}", error.what());
        unreadable = std::move(bytes);
    }
    return true;
}
}
