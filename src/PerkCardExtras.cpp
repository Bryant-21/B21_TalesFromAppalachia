#include "pch.h"
#include "CatalogReaderSupport.h"
#include "PerkCardExtras.h"
#include "PerkCardExtrasRules.h"
#include "PapyrusCompat.h"
#include "PerkCardCombatRules.h"
#include "PerkCards.h"
#include "ItemEffects.h"
#include "PerkVaultBoy.h"
#include "MasterInfiltrator.h"
#include "PerkCardDefense.h"
#include "GameIDs.h"
#include "PerkCardUtilityRules.h"
#include "FormLookup.h"
#include "ItemRules.h"
#include "fusionframework/ItemInstance.h"
#include "PerkCardGhoulRules.h"
#include "PlayerGhoul.h"
#include "RealtimeVATS.h"
#include "fusionframework/Api.h"
#include "fusionframework/contracts/B21FoodSpoilage.h"
#include <RE/W/Workshop.h>
#include <RE/E/Explosion.h>
#include <RE/A/ActiveEffect.h>
#include <fstream>
#include <atomic>
#include <mutex>
#include <random>

namespace b21tfa::perkextras {
namespace {
std::recursive_mutex mutex;
perkcombat::Rules rules;
nlohmann::json source;
std::map<unsigned, RE::TESForm*> formsBySource;
std::set<std::string> supported, owned;
std::set<RE::SpellItem*> replacedSpells;
std::map<unsigned, std::pair<std::string, unsigned>> markers;
std::array<float, 5> applied{};
std::atomic<std::shared_ptr<const perkcombat::Stats>> current{std::make_shared<const perkcombat::Stats>()};
bool loaded{}, validSave{true}, seen{};
std::vector<std::pair<unsigned, std::string>> preserved;
using FindTargets = void (*)(RE::Explosion*);
FindTargets originalTargets{};
std::uint32_t focusedTarget{}, focusedLimb{}, focusShots{};
std::set<std::uint16_t> durationReceipts;
bool concentratedReady{};
float smartMultiplier{1};
bool smartReady{}, hatReady{};
std::map<std::uint32_t, RE::ObjectRefHandle> hatReceipts;
bool foodCatalogReady{};
std::vector<std::pair<RE::AlchemyItem*, unsigned>> meat;
std::array<float, 3> meatChance{};
float meatCooldown{}, meatCooldownMaximum{60}, meatRadiationMaximum{1000};
std::array<float, 2> meatRadiationMultiplier{.5F, 1.5F};
std::map<unsigned, RE::ObjectRefHandle> explosionReceipts;
RE::BGSKeyword *stimKeyword{}, *alcoholKeyword{}, *workshopKeyword{}, *turretKeyword{};
RE::ActorValueInfo *hunger{}, *thirst{};
RE::BSTSmartPointer<RE::TBO_InstanceData> charging;
ChargeLease chargeLease;
unsigned chargingWeapon{}, savedChargingWeapon{};
ChargeLease savedChargeLease;
perkghoul::Rules survival;
std::map<unsigned, float> survivalApplied;
bool externalReady{};
class FoodMatch : public RE::BGSInventoryItem::StackDataCompareFunctor {
public:
    FoodMatch(RE::BGSInventoryItem::Stack* stack, unsigned count, float health) : stack_(stack), count_(count), health_(health) {}
    bool CompareData(const RE::BGSInventoryItem::Stack& stack) override { return &stack == stack_ && stack.count == count_ && itemrules::InstanceHealth(stack.extra.get()) == health_; }
private:
    RE::BGSInventoryItem::Stack* stack_;
    unsigned count_;
    float health_;
};
class ChargeWrite : public RE::BGSInventoryItem::StackDataWriteFunctor {
public:
    ChargeWrite() { shouldSplitStacks = false; }
    void WriteDataImpl(RE::TESBoundObject& object, RE::BGSInventoryItem::Stack& stack) override {
        if (!stack.extra) stack.extra.reset(new RE::ExtraDataList());
        created.reset(stack.extra->CreateInstanceData(&object, false));
    }
    RE::BSTSmartPointer<RE::TBO_InstanceData> created;
};

RE::TESForm* Binding(const nlohmann::json& value) { return catalog::ResolveFormKey(value); }
float Random()
{
    static std::mt19937 engine{std::random_device{}()};
    return std::generate_canonical<float, 24>(engine);
}
void RestoreCharge()
{
    if (auto* data = charging ? static_cast<RE::TESObjectWEAP::InstanceData*>(charging.get()) : nullptr) {
        chargeLease.Restore(data->fullPowerSeconds, data->attackDelaySec);
    }
    charging.reset(); chargeLease = {}; chargingWeapon = 0;
}

constexpr std::string_view selected[]{"03C969", "32CB33", "32CB34", "287C5C", "356A1C", "356A1D",
    "073680", "0907D6", "25A29B", "323F90", "32992F", "393F6A", "3BD596", "3D2951", "35206C", "38AB93", "31AF18", "3808AF", "52415D", "391F26"};

RE::TESForm* Form(unsigned id)
{
    const auto found = formsBySource.find(id);
    return found == formsBySource.end() ? nullptr : found->second;
}
std::optional<float> ConditionValue(RE::PlayerCharacter& player, const std::map<std::string, std::uint8_t>& cards,
    const perkcombat::Condition& condition, unsigned depth = 0)
{
    if (depth > 16) return std::nullopt;
    if (condition.function == 10017) return ghoul::IsGhoul() ? 1.0F : 0.0F;
    if (condition.function == 448) {
        const auto marker = markers.find(condition.parameter);
        if (marker != markers.end()) {
            const auto rank = cards.find(marker->second.first);
            return rank != cards.end() && rank->second >= marker->second.second ? 1.0F : 0.0F;
        }
    }
    if (condition.function == 890) {
        const auto rank = cards.find(perkcombat::SourceKey(condition.parameter));
        return rank != cards.end() && rank->second >= condition.parameter2 ? 1.0F : 0.0F;
    }
    if (condition.function == 875) {
        const auto row = source.at("effect_records").find(perkcombat::SourceKey(condition.parameter));
        if (row == source.at("effect_records").end() || row->value("signature", "") != "CNDF") return std::nullopt;
        bool group{}, result{true}, trailing{};
        for (const auto& field : row->at("fields")) {
            if (field.at("signature") != "CTDA") continue;
            const auto hex = field.at("hex").get<std::string>();
            perkcombat::Condition check{static_cast<std::uint8_t>(perkcombat::Word(hex)), static_cast<std::uint16_t>(perkcombat::Word(hex, 8)),
                perkcombat::Word(hex, 12), std::bit_cast<float>(perkcombat::Word(hex, 4)), perkcombat::Word(hex, 16), perkcombat::Word(hex, 20)};
            if (check.flags & 4) {
                auto* form = Form(perkcombat::Word(hex, 4));
                const auto* global = form ? form->As<RE::TESGlobal>() : nullptr;
                if (!global) return std::nullopt;
                check.comparison = global->value; check.flags &= ~4;
            }
            const auto value = ConditionValue(player, cards, check, depth + 1);
            group |= value && perkcombat::Compare(*value, check);
            trailing = check.flags & 1;
            if (!(check.flags & 1)) { result &= group; group = false; }
        }
        return result && (!trailing || group) ? 1.0F : 0.0F;
    }
    if (condition.function > 817) return std::nullopt;
    auto& command = RE::SCRIPT_FUNCTION::GetScriptFunctions()[condition.function];
    if (!command.conditionFunction) return std::nullopt;
    void* parameter{};
    if (condition.parameter) {
        parameter = Form(condition.parameter);
        if (!parameter) return std::nullopt;
    }
    RE::ConditionCheckParams params{};
    params.actionRef = &player; params.targetRef = &player; params.scopeActor = &player;
    float value{};
    return command.conditionFunction(params, parameter, reinterpret_cast<void*>(static_cast<std::uintptr_t>(condition.parameter2)), value) &&
        std::isfinite(value) ? std::optional(value) : std::nullopt;
}

std::optional<float> Value(RE::PlayerCharacter& player, unsigned id)
{
    auto* form = Form(id);
    const auto* value = form ? form->As<RE::ActorValueInfo>() : nullptr;
    return value ? std::optional(player.GetActorValue(*value)) : std::nullopt;
}

void Targets(RE::Explosion* explosion)
{
    if (loaded && explosion && explosion->owner.get().get() == RE::PlayerCharacter::GetSingleton() &&
        !explosion->flags.any(RE::Explosion::Flags::kTargetsFound) &&
        explosionReceipts.emplace(explosion->GetHandle().get_handle(), explosion->GetHandle()).second) {
        const auto scale = 1 + std::clamp(Stat("STAT_ExplosionRadius"), 0.0F, 100.0F) / 100;
        explosion->innerRadius *= scale; explosion->outerRadius *= scale; explosion->imageSpaceRadius *= scale;
    }
    originalTargets(explosion);
}
}

void Install()
{
    std::lock_guard lock(mutex);
    try {
        source = perkcards::CatalogJson();
        if (source.is_null()) throw std::runtime_error("PerkCards catalog is not installed");
        // A malformed binding or card costs only itself.
        for (const auto& [key, binding] : source.at("target_forms").items()) {
            if (!binding.is_object()) continue;
            try {
                formsBySource[static_cast<unsigned>(std::stoul(key.substr(0, 6), nullptr, 16))] =
                    forms::LookupForm(static_cast<unsigned>(std::stoul(binding.at("object_id").get<std::string>(), nullptr, 16)), binding.at("plugin").get<std::string>());
            } catch (const std::exception& error) { spdlog::warn("perk extras: binding {} skipped: {}", key, error.what()); }
        }
        for (const auto& card : source.at("cards")) {
            const auto key = catalog::ValueOr(card, "key", "");
            try {
                for (unsigned i = 0; i < card.at("ranks").size(); ++i) {
                    const auto perk = card.at("ranks")[i].at("source_perk").get<std::string>();
                    markers[static_cast<unsigned>(std::stoul(perk.substr(0, 6), nullptr, 16))] = {key, i + 1};
                }
            } catch (const std::exception& error) {
                spdlog::warn("perk extras: {} rank markers skipped: {}", key, error.what());
                continue;
            }
            if (std::ranges::find(selected, std::string_view(key).substr(0, 6)) == std::end(selected)) continue;
            try {
                auto one = source;
                one["cards"] = nlohmann::json::array({card});
                auto parsed = perkcombat::ParseRules(one, true);
                if (!parsed.cards.contains(key)) continue;
                bool foundAll = true;
                for (const auto& rank : card.at("ranks")) {
                    auto* form = Form(static_cast<unsigned>(std::stoul(rank.at("source_perk").get<std::string>().substr(0, 6), nullptr, 16)));
                    foundAll &= form && form->As<RE::BGSPerk>();
                }
                constexpr std::string_view stats[]{"STAT_Lockpicking", "STAT_LockpickingTier", "STAT_HackingTier", "BloodyMess", "STAT_ArmorBonus", "HealthBonus",
                    "STAT_EvadeChance", "STAT_SneakAttackBonus", "STAT_ExplosionRadius", "PASprintDrainRate", "ConcentratedFireRank", "STAT_StealthBoyDuration",
                    "WeaponChargeUpSpeedMult", "RadSponge", "SURV_FoodSpoilageRateMult", "PainTrain"};
                for (const auto& effects : parsed.cards.at(key).ranks) for (const auto& effect : effects)
                    foundAll &= std::ranges::find(stats, effect.stat) != std::end(stats) && (!effect.input || Form(effect.input));
                if (!foundAll) continue;
                if (parsed.cards.at(key).ownsEffects) owned.insert(key);
                rules.cards.emplace(key, std::move(parsed.cards.at(key)));
                supported.insert(key);
            } catch (const std::exception& error) { spdlog::warn("perk extras: {} source rejected: {}", key, error.what()); }
        }
        REL::Relocation<std::uintptr_t> table{RE::Explosion::VTABLE[0]};
        originalTargets = reinterpret_cast<FindTargets>(table.write_vfunc(0xC8, Targets));
        infiltrator::Install();
        for (const auto& card : source.at("cards")) {
            const auto key = card.at("key").get<std::string>();
            if (key == "31AEF7:SeventySix.esm" || key == "32235E:SeventySix.esm") {
                bool valid = true;
                try {
                    for (const auto& rank : card.at("ranks")) valid &= Form(static_cast<unsigned>(std::stoul(rank.at("source_perk").get<std::string>().substr(0, 6), nullptr, 16))) != nullptr;
                } catch (const std::exception&) { valid = false; }
                if (valid) { supported.insert(key); owned.insert(key); }
            }
            if (key != "2EBD31:SeventySix.esm" && key != "563B8F:SeventySix.esm") continue;
            bool valid = true;
            try {
                for (const auto& rank : card.at("ranks")) {
                    const auto entries = perkutility::ReadEntries(source.at("effect_records").at(rank.at("source_perk").get<std::string>()));
                    valid &= entries.size() == 1;
                    if (!valid) break;
                    const auto& entry = entries.front();
                    valid &= entry.entryPoint == (key == "2EBD31:SeventySix.esm" ? 204 : 205) &&
                        entry.function == (key == "2EBD31:SeventySix.esm" ? 3 : 2) && std::isfinite(entry.value);
                    if (key == "2EBD31:SeventySix.esm") {
                        valid &= entry.value == 1.25F && entry.conditions.size() == 2;
                        for (const auto& test : entry.conditions) valid &= (test.function == 703 || test.function == 773) &&
                            test.tab == 0 && !test.flags && test.comparison == 0x3F800000;
                        smartMultiplier = entry.value;
                    } else {
                        valid &= entry.value == 1 && entry.conditions.size() == 2;
                        for (const auto& test : entry.conditions) valid &= test.function == 560 && test.tab == 1 && test.flags == 1 &&
                            test.comparison == 0x3F800000 && (test.parameter1 == 0x17F4FB || test.parameter1 == 0x3879A4);
                    }
                }
            } catch (const std::exception& error) {
                valid = false;
                spdlog::warn("perk extras: {} source rejected: {}", key, error.what());
            }
            if (valid) { supported.insert(key); if (key == "2EBD31:SeventySix.esm") smartReady = true; else hatReady = true; }
        }
        const auto concentrated = rules.cards.find("35206C:SeventySix.esm");
        if (concentrated != rules.cards.end()) {
            std::vector<unsigned> ranks;
            for (const auto& key : concentrated->second.perks) ranks.push_back(static_cast<unsigned>(std::stoul(key.substr(0, 6), nullptr, 16)));
            concentratedReady = perkdefense::InstallConcentratedFire(ranks, ConcentratedAccuracy);
        }
        alcoholKeyword = forms::LookupForm<RE::BGSKeyword>(0x10C416, "Fallout4.esm");
        workshopKeyword = forms::LookupForm<RE::BGSKeyword>(0x054BA6, "Fallout4.esm");
        turretKeyword = forms::LookupForm<RE::BGSKeyword>(0x0B2BF3, "SeventySix.esm");
        hunger = forms::LookupForm<RE::ActorValueInfo>(0x01C5E6, "SeventySix.esm");
        thirst = forms::LookupForm<RE::ActorValueInfo>(0x01C5E8, "SeventySix.esm");
        for (const auto* key : {"0907E6:SeventySix.esm", "3777F8:SeventySix.esm", "3896F9:SeventySix.esm",
            "51ABC9:SeventySix.esm", "51ABCA:SeventySix.esm", "51ABCB:SeventySix.esm", "391F26:SeventySix.esm"}) {
            const auto found = std::ranges::find_if(source.at("cards"), [&](const auto& card) { return card.at("key") == key; });
            if (found == source.at("cards").end()) continue;
            bool ready = true;
            for (const auto& rank : found->at("ranks")) ready &= Form(static_cast<unsigned>(std::stoul(rank.at("source_perk").template get<std::string>().substr(0, 6), nullptr, 16))) != nullptr;
            if (std::string_view(key) == "0907E6:SeventySix.esm") ready &= alcoholKeyword != nullptr;
            if (std::string_view(key) == "3896F9:SeventySix.esm") ready &= workshopKeyword && turretKeyword;
            if (std::string_view(key) == "391F26:SeventySix.esm") for (auto id : {0x04D89B, 0x065E3C, 0x065E3D}) ready &= forms::LookupForm<RE::BGSPerk>(id, "Fallout4.esm") != nullptr;
            if (ready) { supported.insert(key); owned.insert(key); }
        }
        // Mystery Meat, Good With Salt and the survival cards each stand alone.
        const auto documents = catalog::KnownDocuments("PerkCardExtras", 1);
        if (documents.empty()) spdlog::warn("perk extras metadata unavailable: no PerkCardExtras document");
        const auto extra = documents.empty() ? nlohmann::json::object() : catalog::MergedSettings(documents);
        if (!documents.empty()) externalReady = true;
        if (!documents.empty()) try {
            const auto& mystery = extra.at("mystery_meat");
            meatChance = mystery.at("chances").get<decltype(meatChance)>();
            meatCooldownMaximum = mystery.at("cooldown"); meatRadiationMaximum = mystery.at("radiation_maximum");
            meatRadiationMultiplier = mystery.at("radiation_multiplier").get<decltype(meatRadiationMultiplier)>();
            if (!std::isfinite(meatCooldownMaximum) || meatCooldownMaximum <= 0 || !std::isfinite(meatRadiationMaximum) || meatRadiationMaximum <= 0 ||
                !std::isfinite(meatRadiationMultiplier[0]) || !std::isfinite(meatRadiationMultiplier[1]) || meatRadiationMultiplier[0] < 0 || meatRadiationMultiplier[1] < meatRadiationMultiplier[0])
                throw std::runtime_error("invalid mystery meat timing");
            for (auto chance : meatChance) if (!std::isfinite(chance) || chance < 0 || chance > 1) throw std::runtime_error("invalid meat chance");
            auto* stim = Binding(mystery.at("stimpak_keyword"));
            stimKeyword = stim ? stim->As<RE::BGSKeyword>() : nullptr;
            for (const auto& row : catalog::MergedArray(documents, "meat", {"form"})) {
                auto* form = Binding(catalog::ValueOr(row, "form", nlohmann::json{}));
                auto* item = form ? form->As<RE::AlchemyItem>() : nullptr;
                const auto maximum = catalog::ValueOr(row, "maximum", 0u);
                if (item && maximum && maximum <= 100) meat.emplace_back(item, maximum);
                else spdlog::warn("perk extras: mystery meat reward {} skipped", row.dump().substr(0, 80));
            }
            if (stimKeyword && !meat.empty()) { supported.insert("3472CE:SeventySix.esm"); owned.insert("3472CE:SeventySix.esm"); }
        } catch (const std::exception& error) {
            meat.clear();
            spdlog::warn("perk extras: Mystery Meat unavailable: {}", error.what());
        }
        if (!documents.empty()) try {
            // Good With Salt slows B21_FoodSpoilage's inventory spoilage; without that mod the card has nothing to do.
            const auto* food = fusionframework::api::Find<B21FoodSpoilage_Api>(kB21FoodSpoilageApi);
            foodCatalogReady = FUSIONFRAMEWORK_API_HAS(food, setPlayerRateBonus) && food->enabled();
            if (foodCatalogReady) food->setPlayerRateBonus([] { return Stat("SURV_FoodSpoilageRateMult"); });
            if (foodCatalogReady) { supported.insert("52415D:SeventySix.esm"); owned.insert("52415D:SeventySix.esm"); }
            std::vector<std::string> skipped;
            survival = perkghoul::Rules::Read(extra.at("survival"), &skipped);
            for (const auto& entry : skipped) spdlog::warn("perk extras: survival skipped {}", entry);
            for (const auto& [id, record] : survival.records) if (auto* form = Binding(record.binding.empty() ? nlohmann::json{} : nlohmann::json(record.binding))) formsBySource[id] = form;
            if (const auto* values = RE::ActorValue::GetSingleton()) for (const auto& [id, record] : survival.records)
                if (record.signature == "AVIF" && record.editorID == "ActionPointsRateMult") formsBySource[id] = values->apRateMult;
            bool survivalReady = true;
            const auto spells = catalog::MergedArray(documents, "survival_spells", {"form"});
            survivalReady &= !spells.empty();
            for (const auto& row : spells) {
                const auto key = catalog::ParseFormKey(catalog::ValueOr(row, "form", ""));
                survivalReady &= key && survival.records.contains(key->id);
            }
            for (const auto& [id, record] : survival.records) if (record.signature == "AVIF")
                survivalReady &= Form(id) && Form(id)->As<RE::ActorValueInfo>();
            if (survivalReady) { supported.insert("3DE593:SeventySix.esm"); owned.insert("3DE593:SeventySix.esm"); }
        } catch (const std::exception& error) { spdlog::warn("perk extras: survival cards unavailable: {}", error.what()); }
    } catch (const std::exception& error) { spdlog::warn("perk extras unavailable: {}", error.what()); }
    if (!source.is_object()) return;
    for (const auto& card : source.value("cards", nlohmann::json::array())) {
        const auto key = card.at("key").get<std::string>();
        if (!OwnsEffects(key)) continue;
        for (const auto& rank : card.at("ranks")) {
            auto* form = Form(static_cast<unsigned>(std::stoul(rank.at("source_perk").get<std::string>().substr(0, 6), nullptr, 16)));
            auto* perk = form ? form->As<RE::BGSPerk>() : nullptr;
            if (!perk) continue;
            std::vector<RE::BGSPerkEntry*> kept;
            using Type = unsigned (*)(const void*);
            for (auto* entry : perk->perkEntries) {
                if (!entry) continue;
                std::uintptr_t* table{};
                std::memcpy(&table, entry, sizeof(table));
                if (reinterpret_cast<Type>(table[4])(entry) == 1) {
                    RE::SpellItem* spell{};
                    std::memcpy(&spell, reinterpret_cast<const std::byte*>(entry) + 0x10, sizeof(spell));
                    if (spell) replacedSpells.insert(spell);
                } else kept.push_back(entry);
            }
            perk->perkEntries.clear();
            for (auto* entry : kept) perk->perkEntries.push_back(entry);
        }
    }
}
bool SupportsCard(std::string_view key) { return supported.contains(std::string(key)) && (key != "35206C:SeventySix.esm" || concentratedReady) &&
    (key != "52415D:SeventySix.esm" || externalReady) && (key != "3808AF:SeventySix.esm" || (hunger && thirst)); }
bool OwnsEffects(std::string_view key) { return SupportsCard(key) && owned.contains(std::string(key)); }
float Stat(std::string_view key)
{
    const auto snapshot = current.load();
    const auto found = snapshot->find(std::string(key));
    return found == snapshot->end() ? 0 : found->second;
}
float EvadeChance() { return Stat("STAT_EvadeChance"); }
float DodgyAPCost() { return perkcards::EffectiveCardRanks().contains("3D2951:SeventySix.esm") ? 30.0F : 0.0F; }
float ConcentratedAccuracy() { return Stat("ConcentratedFireRank"); }
void OnVATSShot(const RE::VATSCommand& command)
{
    if (!loaded || command.flags2.shotFired) return;
    auto handle = command.target;
    const auto target = handle.get_handle(), limb = command.limb.underlying();
    if (target != focusedTarget || limb != focusedLimb) { focusedTarget = target; focusedLimb = limb; focusShots = 0; }
    ++focusShots;
}
void OnRealtimeVATSShot(std::uint32_t target, std::uint32_t limb)
{
    if (!loaded) return;
    if (target != focusedTarget || limb != focusedLimb) { focusedTarget = target; focusedLimb = limb; focusShots = 0; }
    ++focusShots;
}
float ModifyDrain(const RE::ActorValueInfo& value, float amount)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    const auto* values = RE::ActorValue::GetSingleton();
    const bool battery = &value == values->powerArmorBattery;
    if (!loaded || !player || amount >= 0 || (!battery && &value != values->actionPoints)) return amount;
    const auto saving = battery ? Stat("PASprintDrainRate") : Stat("STAT_SprintAPCost") / 100;
    if (!saving) return amount;
    perkcombat::Condition sprint{0, 568, 0, 1};
    const auto cards = perkcards::EffectiveCardRanks();
    return ConditionValue(*player, cards, sprint) == 1 ? amount * (1 - std::clamp(saving, 0.0F, 1.0F)) : amount;
}
void BeforeLoad() { RestoreCharge(); loaded = false; current = std::make_shared<const perkcombat::Stats>(); focusedTarget = focusedLimb = focusShots = 0; durationReceipts.clear(); hatReceipts.clear(); explosionReceipts.clear(); savedChargingWeapon = 0; savedChargeLease = {}; infiltrator::SetCardTiers(0, 0); }
void OnGameLoaded() {
    loaded = validSave;
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!loaded || !player) return;
    if (auto* effects = player->GetActiveEffectList()) {
        const auto copy = effects->data;
        auto* game = RE::GameVM::GetSingleton();
        const auto vm = game ? game->GetVM() : nullptr;
        if (vm) for (const auto& effect : copy) if (effect && effect->spell && replacedSpells.contains(effect->spell->As<RE::SpellItem>())) {
            RE::BSScript::Variable object;
            if (!papyrus::PackActiveEffect(*vm, effect.get(), object)) continue;
            const auto handle = vm->GetObjectHandlePolicy().GetHandleForObject(RE::BSScript::GetVMTypeID<RE::ActiveEffect>(), effect.get());
            vm->DispatchMethodCall(handle, "ActiveMagicEffect", "Dispel",
                [](RE::BSScrapArray<RE::BSScript::Variable>& out) { out.clear(); return true; },
                RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor>{});
        }
    }
    if (savedChargingWeapon) {
        RE::BGSObjectInstance equipped{nullptr, nullptr};
        player->GetEquippedItem(&equipped, RE::BGSEquipIndex{0});
        if (equipped.object && equipped.object->GetFormID() == savedChargingWeapon && equipped.instanceData) {
            auto* data = static_cast<RE::TESObjectWEAP::InstanceData*>(equipped.instanceData.get());
            savedChargeLease.Restore(data->fullPowerSeconds, data->attackDelaySec);
        }
        savedChargingWeapon = 0; savedChargeLease = {};
    }
}
void Update(RE::PlayerCharacter* player, float seconds)
{
    if (!player || !std::isfinite(seconds) || seconds <= 0 || seconds > 1) return;
    if (const auto* ui = RE::UI::GetSingleton(); ui && ui->menuMode) return;
    perkcards::RefreshEquipmentRanks();
    const auto cards = perkcards::EffectiveCardRanks();
    std::lock_guard lock(mutex);
    if (!loaded) return;
    std::erase_if(hatReceipts, [](const auto& row) { return !row.second.get(); });
    std::erase_if(explosionReceipts, [](const auto& row) { return !row.second.get(); });
    std::set<std::uint16_t> aliveEffects;
    auto bonuses = perkcombat::Evaluate(rules, cards, [&](unsigned id) { return Value(*player, id); },
        [&](const perkcombat::Condition& check) { return ConditionValue(*player, cards, check); });
    for (const auto& [name, value] : *itemeffects::Stats()) bonuses[name] += value;
    current = std::make_shared<const perkcombat::Stats>(std::move(bonuses));
    meatCooldown = std::max(0.0F, meatCooldown - seconds);
    RE::BGSObjectInstance equipped{nullptr, nullptr};
    player->GetEquippedItem(&equipped, RE::BGSEquipIndex{0});
    auto* weapon = equipped.object ? equipped.object->As<RE::TESObjectWEAP>() : nullptr;
    const auto charge = std::max(0.0F, Stat("WeaponChargeUpSpeedMult"));
    if (charge && weapon && !equipped.instanceData && player->inventoryList &&
        weapon->weaponData.flags.any(RE::WEAPON_FLAGS::kChargingAttack, RE::WEAPON_FLAGS::kHoldInputToPower)) {
        RE::BSTSmartPointer<RE::BGSInventoryItem::Stack> identity;
        unsigned index{};
        {
            RE::BSAutoReadLock inventoryLock{player->inventoryList->rwLock};
            for (auto& item : player->inventoryList->data) if (item.object == weapon) {
                unsigned currentIndex{};
                for (auto* stack = item.stackData.get(); stack; stack = stack->nextStack.get(), ++currentIndex)
                    if (stack->count && stack->IsEquipped()) { identity.reset(stack); index = currentIndex; break; }
                break;
            }
        }
        if (identity) {
            FoodMatch match(identity.get(), identity->count, itemrules::InstanceHealth(identity->extra.get()));
            ChargeWrite write;
            player->FindAndWriteStackDataForInventoryItem(weapon, match, write);
            if (write.created) if (auto* manager = RE::ActorEquipManager::GetSingleton()) {
                const RE::BGSObjectInstance instance{weapon, write.created.get()};
                if (manager->UnequipObject(player, &equipped, 1, nullptr, index, false, true, false, true, nullptr))
                    manager->EquipObject(player, instance, index, 1, nullptr, false, true, false, true, false);
            }
        }
    }
    if (charging.get() != equipped.instanceData.get() || !charge) RestoreCharge();
    if (charge && weapon && !charging && equipped.instanceData) {
        auto* data = static_cast<RE::TESObjectWEAP::InstanceData*>(equipped.instanceData.get());
        if (data->flags.any(RE::WEAPON_FLAGS::kChargingAttack, RE::WEAPON_FLAGS::kHoldInputToPower)) {
            charging = equipped.instanceData;
            chargingWeapon = weapon->GetFormID();
        }
    }
    if (charging) {
        auto* data = static_cast<RE::TESObjectWEAP::InstanceData*>(charging.get());
        chargeLease.Apply(data->fullPowerSeconds, data->attackDelaySec, charge);
    }
    std::map<unsigned, float> desiredSurvival;
    auto without = cards; without.erase("3DE593:SeventySix.esm");
    if (externalReady && cards.contains("3DE593:SeventySix.esm") && !ghoul::IsGhoul()) {
        for (const auto id : {0x026841u, 0x054DF3u}) {
            const auto spell = survival.records.find(id);
            if (spell == survival.records.end()) continue;
            for (const auto& effect : spell->second.effects) {
                const auto magic = survival.records.find(effect.base);
                if (magic == survival.records.end() || magic->second.archetype != 0 || magic->second.stat.empty()) continue;
                const auto match = [&](const auto& selected) {
                    bool enabled{true}, group{};
                    for (const auto& test : effect.conditions) {
                        perkcombat::Condition condition{static_cast<std::uint8_t>(test.flags), static_cast<std::uint16_t>(test.function), test.parameter, test.comparison, 0, test.runOn};
                        const auto value = ConditionValue(*player, selected, condition);
                        group |= value && perkcombat::Compare(*value, condition);
                        if (!(condition.flags & 1)) { enabled &= group; group = false; }
                    }
                    return enabled && (effect.conditions.empty() || !(effect.conditions.back().flags & 1) || group);
                };
                const auto difference = int(match(cards)) - int(match(without));
                if (!difference) continue;
                for (const auto& [avID, record] : survival.records)
                    if (record.signature == "AVIF" && record.editorID == magic->second.stat && Form(avID) && Form(avID)->As<RE::ActorValueInfo>())
                        desiredSurvival[avID] += difference * effect.magnitude * (magic->second.flags & 4 ? -1.0F : 1.0F);
            }
        }
    }
    for (const auto& [id, value] : survivalApplied) desiredSurvival.try_emplace(id, 0);
    for (const auto& [id, value] : desiredSurvival) if (auto* form = Form(id); form && form->As<RE::ActorValueInfo>()) {
        const auto change = value - survivalApplied[id];
        if (change) player->ModActorValue(RE::ACTOR_VALUE_MODIFIER::kTemporary, *form->As<RE::ActorValueInfo>(), change);
    }
    survivalApplied = std::move(desiredSurvival);
    auto* vats = RE::VATS::GetSingleton();
    const bool vatsAttacking = realtimevats::SessionActive() || (vats && vats->VATSAttacker.get() == player);
    if (!vatsAttacking || !Stat("ConcentratedFireRank")) focusShots = focusedTarget = focusedLimb = 0;
    if (auto* active = player->GetActiveEffectList()) for (auto& item : active->data) {
        auto* effect = item.get();
        if (!effect || !effect->effect || !effect->effect->effectSetting || effect->duration <= 0 ||
            effect->flags.any(RE::ActiveEffect::Flags::kRemovedEffects, RE::ActiveEffect::Flags::kInactive, RE::ActiveEffect::Flags::kDispelled)) continue;
        if (!effect->effect->effectSetting->GetFormEditorID() || std::string_view(effect->effect->effectSetting->GetFormEditorID()).find("StealthBoy") == std::string_view::npos) continue;
        aliveEffects.insert(effect->uniqueID);
        if (effect->elapsedSeconds > seconds + .001F || !durationReceipts.insert(effect->uniqueID).second) continue;
        effect->duration *= 1 + std::max(0.0F, Stat("STAT_StealthBoyDuration")) / 100;
    }
    std::erase_if(durationReceipts, [&](const auto id) { return !aliveEffects.contains(id); });
    const auto* av = RE::ActorValue::GetSingleton();
    const auto reload = cards.contains("31AEF7:SeventySix.esm") ? std::max(0.0F, player->GetActorValue(*av->speedMult) - 100) * .005F : 0;
    const std::array values{av->health, av->damageResistance, av->bloodyMess, av->lockpicking, av->weapReloadSpeedMult};
    const std::array desired{Stat("HealthBonus"), Stat("STAT_ArmorBonus"), Stat("BloodyMess"), Stat("STAT_Lockpicking"), reload};
    for (unsigned i = 0; i < desired.size(); ++i) {
        if (std::isfinite(desired[i]) && desired[i] != applied[i])
            player->ModActorValue(RE::ACTOR_VALUE_MODIFIER::kTemporary, *values[i], desired[i] - applied[i]);
        applied[i] = desired[i];
    }
    infiltrator::SetCardTiers(static_cast<std::uint8_t>(std::clamp(Stat("STAT_LockpickingTier"), 0.0F, 3.0F)),
        static_cast<std::uint8_t>(std::clamp(Stat("STAT_HackingTier"), 0.0F, 3.0F)));
}
void OnHit(RE::Actor* target, RE::HitData* hit)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!loaded || !target || target == player || !hit || hit->healthDamage <= 0 ||
        hit->flags.any(RE::HitData::Flag::kPredictDamage, RE::HitData::Flag::kPredictBaseDamage)) return;
    const auto cards = perkcards::EffectiveCardRanks();
    const auto attacker = hit->aggressor.get();
    if (attacker && attacker.get() != player) {
        const auto home = cards.find("3896F9:SeventySix.esm");
        auto* workshop = workshopKeyword ? attacker->GetLinkedRef(workshopKeyword) : nullptr;
        if (home != cards.end() && turretKeyword && attacker->HasKeyword(turretKeyword) && workshop) {
            auto* game = RE::GameVM::GetSingleton();
            const auto vm = game ? game->GetVM() : nullptr;
            RE::BSTSmartPointer<RE::BSScript::Object> script;
            if (vm && vm->FindBoundObject(vm->GetObjectHandlePolicy().GetHandleForObject(RE::BSScript::GetVMTypeID<RE::TESObjectREFR>(), workshop), "WorkshopScript", false, script, false) && script) {
                const auto* owned = script->GetProperty("OwnedByPlayer");
                if (owned && owned->is<bool>() && RE::BSScript::get<bool>(*owned)) {
                    const auto multiplier = 1 + .25F * (home->second + 1);
                    hit->healthDamage *= multiplier; hit->targetedLimbDamage *= multiplier;
                }
            }
        }
        return;
    }
    if (!attacker || attacker.get() != player) return;
    float multiplier = 1;
    if (hit->flags.any(RE::HitData::Flag::kSneakAttack)) multiplier += std::max(0.0F, Stat("STAT_SneakAttackBonus")) / 100;
    const bool realtimeFocus = !hit->VATSCommand && realtimevats::SessionActive() &&
        target->GetHandle().get_handle() == focusedTarget && hit->damageLimb.underlying() == focusedLimb;
    if (realtimeFocus || (hit->VATSCommand && hit->VATSCommand->target.get_handle() == focusedTarget && hit->VATSCommand->limb.underlying() == focusedLimb))
        multiplier += std::max(0.0F, static_cast<float>(focusShots ? focusShots - 1 : 0) * Stat("ConcentratedFireRank")) / 100;
    if (smartReady && cards.contains("2EBD31:SeventySix.esm")) {
        const auto* parts = target->GetBodyPartData();
        const auto index = hit->damageLimb.underlying();
        const bool weak = parts && index < std::size(parts->partArray) && parts->partArray[index] && parts->partArray[index]->data.damageMult > 1;
        if (weak && ConditionValue(*player, cards, {0, 703, 0, 1}) == 1 && ConditionValue(*player, cards, {0, 773, 0, 1}) == 1)
            multiplier *= smartMultiplier;
    }
    hit->healthDamage *= multiplier; hit->targetedLimbDamage *= multiplier;
    if (cards.contains("32235E:SeventySix.esm") && hit->targetedLimbDamage > 0) {
        if (const auto* parts = target->GetBodyPartData()) for (unsigned i = 0; i < std::size(parts->partArray); ++i) {
            const auto* part = parts->partArray[i];
            if (i != hit->damageLimb.underlying() && part && part->data.actorValue)
                target->ModActorValue(RE::ACTOR_VALUE_MODIFIER::kDamage, *part->data.actorValue, -hit->targetedLimbDamage * .2F);
        }
    }
    const auto hat = cards.find("563B8F:SeventySix.esm");
    const auto sourceRef = hit->sourceRef.get();
    auto* projectile = sourceRef ? sourceRef->IsProjectile() : nullptr;
    const auto* weapon = hit->weapon.object ? hit->weapon.object->As<RE::TESObjectWEAP>() : nullptr;
    const auto* data = weapon ? (hit->weapon.instanceData ? static_cast<const RE::TESObjectWEAP::InstanceData*>(hit->weapon.instanceData.get()) : &weapon->weaponData) : nullptr;
    auto* bow = Form(0x17F4FB) ? Form(0x17F4FB)->As<RE::BGSKeyword>() : nullptr;
    auto* thrown = Form(0x3879A4) ? Form(0x3879A4)->As<RE::BGSKeyword>() : nullptr;
    if (!hatReady || hat == cards.end() || !projectile || !weapon || !data ||
        !((bow && weapon->HasKeyword(bow, data)) || (thrown && weapon->HasKeyword(thrown, data))) ||
        !hatReceipts.emplace(projectile->GetHandle().get_handle(), projectile->GetHandle()).second) return;
    std::vector<RE::Actor*> candidates;
    if (auto* world = RE::TES::GetSingleton()) world->ForEachReference([&](RE::TESObjectREFR* reference) {
        auto* actor = reference ? reference->As<RE::Actor>() : nullptr;
        if (actor && actor != target && actor != player && !actor->IsDead(false) && actor->GetHostileToActor(player) &&
            (actor->GetPosition() - target->GetPosition()).Length() <= 1000) {
            RE::TESConditionItem sight{};
            sight.data.value = 1; sight.data.functionData.function = RE::SCRIPT_OUTPUT::kScript_GetLineOfSight;
            sight.data.functionData.param[0] = actor;
            if (sight.IsTrue(target, actor)) candidates.push_back(actor);
        }
        return RE::BSContainer::ForEachResult::kContinue;
    });
    std::ranges::sort(candidates, [&](const auto* a, const auto* b) { return (a->GetPosition() - target->GetPosition()).SqrLength() < (b->GetPosition() - target->GetPosition()).SqrLength(); });
    auto damage = hit->healthDamage;
    for (unsigned i = 0; i < hat->second && i < candidates.size(); ++i) { damage *= .7F; candidates[i]->HandleHealthDamage(player, damage); }
}
float AddictionChance(RE::AlchemyItem* item, float original)
{
    if (!loaded || !item) return original;
    const auto cards = perkcards::EffectiveCardRanks();
    if (cards.contains("0907E6:SeventySix.esm") && alcoholKeyword && item->HasKeyword(alcoholKeyword)) return 0;
    const auto chem = cards.find("3777F8:SeventySix.esm");
    return chem == cards.end() ? original : original * (chem->second == 1 ? .5F : 0.0F);
}
void Consumed(RE::AlchemyItem* item)
{
    if (!loaded || !externalReady || !item || !stimKeyword || !item->HasKeyword(stimKeyword) || meatCooldown > 0) return;
    const auto cards = perkcards::EffectiveCardRanks();
    const auto rank = cards.find("3472CE:SeventySix.esm");
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (rank == cards.end() || !player || rank->second > meatChance.size() || meat.empty()) return;
    const auto rads = std::clamp(player->GetActorValue(*RE::ActorValue::GetSingleton()->rads) / meatRadiationMaximum, 0.0F, 1.0F);
    if (Random() >= meatChance[rank->second - 1] * std::lerp(meatRadiationMultiplier[0], meatRadiationMultiplier[1], rads)) return;
    const auto& reward = meat[std::min(meat.size() - 1, static_cast<std::size_t>(Random() * meat.size()))];
    const auto count = 1 + static_cast<unsigned>(Random() * reward.second);
    player->AddObjectToContainer(reward.first, {}, count, nullptr, RE::ITEM_REMOVE_REASON::kNone);
    meatCooldown = meatCooldownMaximum;
    perkvaultboy::Show("MysteryMeat");
}
float Radiation(float amount)
{
    if (!loaded || !std::isfinite(amount) || amount <= 0 || !hunger || !thirst) return amount;
    const auto fraction = std::clamp(Stat("RadSponge"), 0.0F, 1.0F);
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!fraction || !player) return amount;
    for (const auto* value : {hunger, thirst}) player->ModBaseActorValue(*value, -std::min(player->GetBaseActorValue(*value), amount * fraction));
    // Radiation arrives every tick while exposed; the popup waits 30 s before it repeats.
    perkvaultboy::Show("RadSponge", 30);
    return amount * (1 - fraction);
}
void Revert() { BeforeLoad(); applied = {}; survivalApplied.clear(); meatCooldown = 0; validSave = true; seen = false; preserved.clear(); }
void Save(const F4SE::SerializationInterface* serial)
{
    if (!validSave) { for (const auto& [version, bytes] : preserved) if (serial->OpenRecord(kSaveTag, version)) serial->WriteRecordData(bytes.data(), static_cast<unsigned>(bytes.size())); return; }
    const auto bytes = nlohmann::json{{"applied", applied}, {"survival", survivalApplied}, {"meat_cooldown", meatCooldown},
        {"charge", {{"weapon", chargingWeapon}, {"original", chargeLease.original}, {"applied", chargeLease.applied}, {"multiplier", chargeLease.multiplier}}}}.dump();
    if (serial->OpenRecord(kSaveTag, 4)) serial->WriteRecordData(bytes.data(), static_cast<unsigned>(bytes.size()));
}
bool LoadRecord(const F4SE::SerializationInterface* serial, unsigned type, unsigned version, unsigned length)
{
    if (type != kSaveTag) return false;
    if (length > 4096) { validSave = false; return true; }
    std::string bytes(length, '\0');
    const auto read = serial->ReadRecordData(bytes.data(), length);
    preserved.emplace_back(version, bytes);
    if (seen || (version < 1 || version > 4) || read != length) { validSave = false; return true; }
    seen = true;
    try { auto row = nlohmann::json::parse(bytes); if (version == 1) row.push_back(0);
        if (version >= 3) { applied = row.at("applied").get<decltype(applied)>(); survivalApplied = row.at("survival").get<decltype(survivalApplied)>(); meatCooldown = row.at("meat_cooldown"); }
        else applied = row.get<decltype(applied)>();
        if (version == 4) {
            const auto& lease = row.at("charge");
            savedChargingWeapon = serial->ResolveFormID(lease.at("weapon").get<unsigned>()).value_or(0);
            savedChargeLease.original = lease.at("original").get<decltype(savedChargeLease.original)>();
            savedChargeLease.applied = lease.at("applied").get<decltype(savedChargeLease.applied)>();
            savedChargeLease.multiplier = lease.at("multiplier");
            if (!std::isfinite(savedChargeLease.multiplier) || savedChargeLease.multiplier < 0) throw std::runtime_error("invalid charge lease");
            for (const auto value : savedChargeLease.original) if (!std::isfinite(value) || value < 0) throw std::runtime_error("invalid charge baseline");
            for (const auto value : savedChargeLease.applied) if (!std::isfinite(value) || value < 0) throw std::runtime_error("invalid charge value");
        }
        for (auto value : applied) if (!std::isfinite(value)) throw std::runtime_error("invalid extras lease");
        for (const auto& [id, value] : survivalApplied) if (!std::isfinite(value)) throw std::runtime_error("invalid survival lease");
        if (!std::isfinite(meatCooldown) || meatCooldown < 0 || meatCooldown > std::max(60.0F, meatCooldownMaximum)) throw std::runtime_error("invalid meat cooldown");
        preserved.clear(); }
    catch (const std::exception&) { validSave = false; }
    return true;
}
}
