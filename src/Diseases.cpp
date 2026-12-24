#include "pch.h"
#include "fusionframework/PlayerUpdate.h"
#include "CatalogReaderSupport.h"
#include "Diseases.h"
#include "DiseasesRules.h"
#include "FormLookup.h"
#include "GameIDs.h"
#include "TalesSettings.h"
#include "PapyrusCompat.h"
#include "PerkCardDefense.h"
#include "PerkCards.h"
#include "PlayerGhoul.h"
#include "PlayerMutations.h"
#include "Sustenance.h"
#include "Teams.h"
#include "UiText.h"

#include <atomic>
#include <chrono>
#include <fstream>
#include <map>
#include <mutex>
#include <nlohmann/json.hpp>
#include <random>
#include <unordered_map>
#include <unordered_set>

namespace b21tfa::diseases {
namespace {
constexpr auto kFeature = "Diseases";
constexpr int kCatalogVersion = 1;
constexpr float kSettingsInterval = 10;
// The engine applies a consumed item's effects and sends its equip event in the same call, but
// not in a promised order: effects wait this long for the item that explains them.
constexpr auto kEffectGrace = std::chrono::milliseconds(250);
constexpr auto kConsumedWindow = std::chrono::seconds(2);
constexpr std::size_t kMaxPending = 512;
// Loaded actors wait here for MarkCarrier; a cell load can queue hundreds, so each tick marks only a few.
constexpr std::size_t kMaxPendingLoads = 4096, kLoadsPerTick = 16;
// A disease caught in The Mire or Cranberry Bog runs 4x, in the Savage
// Divide or Ash Heap 3x, in Toxic Valley 2x. FO4 has no player that carries the spell for it.
constexpr std::uint32_t kDurationPerk = 0x3DF04B;
// Tick Blood Tequila: while the drink's effect runs, each melee or unarmed hit the player lands
// rolls a food vector.
constexpr std::uint32_t kTequilaEffect = 0x469856, kTequilaSpell = 0x469855;
// Backwoodsman 7: x0.7 on the disease chance of food and drink while its effect runs.
constexpr std::uint32_t kBackwoodsmanPerk = 0x30F5B5;
constexpr float kBackwoodsmanMult = 0.7F;
constexpr float kSurveyInterval = 1;
constexpr double kCastWindow = 30;
constexpr unsigned kMaxHitSymptoms = 4;

using Clock = std::chrono::steady_clock;

enum class Vector : std::uint8_t { Food, Drink, Water, Bed, Combat, Trap, Hazard };

struct Row {
    float chance{}, minimum{};
    RE::SpellItem* disease{};
    RE::BGSKeyword* preventedByWorn{};
    RE::BGSKeyword* preventedByEffect{};  // GHL_SURV_EffectTypeFeral
    RE::BGSLocation* requiredLocation{};
    RE::SpellItem* spellOnChance{};       // toxic air's 1 HP and image space per roll
    std::string message, chanceMessage, preventedMessage;
};
struct WaterRow : Row {
    WaterTier tier{};
    WaterDepth depth{};
};
struct HitRow {
    RE::BGSKeyword* aggressor{};
    std::unordered_set<const RE::TESRace*> races;
    RE::SpellItem* disease{};
    float chance{}, minimum{};
};
struct CarrierType {
    RE::BGSKeyword* actorType{};
    std::unordered_set<const RE::TESRace*> races;
    float chance{};
};
// The periodic and on-hit disease effects, whose scripts have no body after conversion.
struct Periodic {
    bool onStart{};
    std::string message;
    RE::SpellItem* spell{};
};
struct OnHit {
    RE::SpellItem* spell{};
    bool dispel{};
};
struct DiseaseInfo {
    float immunity{};  // specific immunity seconds
    float interval{};
    std::vector<Periodic> periodic;
    std::string finish;
    std::vector<OnHit> onHit;
};
struct Trigger {
    RE::TESFormID ref{};
    const RE::EffectSetting* effect{};
    Vec3 half;
};
struct ResistanceItem {
    float resistance{}, duration{};
};
struct VectorEffect {
    Vector kind{};
    std::vector<RE::SpellItem*> diseases;
};
struct Addiction {
    RE::SpellItem* spell{};
    RE::ActorValueInfo* value{};
};
struct SpellCarrier {
    Carrier ids;
    std::unordered_map<std::uint32_t, float> magnitudes;
};
struct Settings {
    bool enabled{true};
    float chance{1};
    bool creatures{true};
    bool messages{true}, symptoms{true}, warnings{true}, timers{true};
};

std::recursive_mutex mutex;
bool installed{}, loaded{};
Settings settings;
State state;
std::mt19937_64 random{std::random_device{}()};

float minPlayerLevel{}, globalImmunity{}, waterInterval{10}, hazardInterval{10};
RE::ActorValueInfo* resistance{};
std::unordered_map<Vector, RE::ActorValueInfo*> reductions;
RE::ActorValueInfo* genericReduction{};
std::vector<EnduranceRow> endurance;
std::unordered_map<const RE::SpellItem*, DiseaseInfo> diseaseInfo;
std::unordered_map<const RE::EffectSetting*, Row> hazardRows, trapRows;
std::vector<std::pair<RE::BGSKeyword*, Row>> bedRows;
std::optional<Row> sleepingBagRow;
std::vector<WaterRow> waterRows;
std::vector<HitRow> hits;
std::vector<CarrierType> carrierTypes;
std::unordered_set<const RE::BGSKeyword*> carrierIgnoreMinLevel, carrierExclude;
float carrierMinLevel{10}, transmissionMax{100}, transmissionLevelMult{};
std::unordered_map<const RE::EffectSetting*, VectorEffect> vectors;
const VectorEffect* foodVector{};
std::unordered_map<const RE::EffectSetting*, std::optional<int>> cures;  // effect -> MaxSeverityLevelToCure
float allowedLevel{}, allowedDistance{};
RE::TESFormID vault76Marker{};
std::vector<LocationSeverity> locationSeverity;
std::vector<Trigger> triggers;
std::unordered_map<const RE::AlchemyItem*, ResistanceItem> resistanceItems;
RE::BGSSoundDescriptorForm *contractSound{}, *cureSound{};
// FO4 gear that counts as SURV_DiseasePrevention_Inhalation / _InWater.
std::unordered_map<const RE::BGSKeyword*, std::unordered_set<const RE::TESForm*>> preventionAliases;
RE::BGSKeyword *inhalationPrevention{}, *powerArmorType{}, *headSlot{};
std::unordered_map<const RE::EffectSetting*, bool> addictionCures;  // effect -> cures all
std::vector<Addiction> addictions;
std::string antibioticCard;
std::array<float, 2> antibioticChances{};
std::unordered_set<const RE::TESForm*> stimpaks;
RE::SpellItem* dirtyContact{};
std::unordered_set<const RE::SpellItem*> contactSpells;
RE::BGSKeyword* bedIgnore{};
std::vector<SpellCarrier> spellCarriers;
RE::TESGlobal* survivalRule{};
RE::BGSKeyword *fo4FoodStandard{}, *fo4FoodHigh{}, *fo4SleepingBag{};
RE::ActorValueInfo *hungerValue{}, *thirstValue{};
RE::BGSPerk *durationPerk{}, *backwoodsmanPerk{};
RE::BGSKeyword *foodType{}, *drinkType{};
bool durationPerkChecked{};
const RE::EffectSetting* tequilaEffect{};
const SpellCarrier* tequila{};

// Event sinks only queue; the player update applies everything on the main thread.
std::mutex queueMutex;
std::vector<std::uint32_t> pendingItems;
std::vector<std::pair<std::uint32_t, Clock::time_point>> pendingEffects;
std::vector<std::uint32_t> pendingHits, pendingBeds;
std::unordered_set<std::uint32_t> pendingLoads;
unsigned pendingPlayerHits{}, pendingMeleeHits{};

std::vector<std::pair<std::uint32_t, Clock::time_point>> consumedEffects;
std::unordered_map<const RE::EffectSetting*, Exposure> hazardExposure;
Exposure waterExposure;
float settingsTimer{kSettingsInterval}, surveyTimer{};
std::map<std::uint32_t, Course> courses;
bool adoptCourses{true};
// Caught through Expose and not yet seen on the player (the cast goes through the Papyrus VM).
std::unordered_map<std::uint32_t, double> contracted;

// Read by the HUD and Pip-Boy threads.
std::mutex statusMutex;
std::atomic_bool atRisk{};
std::vector<Status> timers;


RE::TESForm* Binding(const nlohmann::json& value) { return catalog::ResolveFormKey(value); }

template <class T> T* Bound(const nlohmann::json& value)
{
    auto* form = Binding(value);
    return form ? form->As<T>() : nullptr;
}

void ReloadSettings()
{
    const auto ini = settings::Load();
    settings.enabled = ini.GetBool("Gameplay", "bDiseases", true);
    settings.chance = static_cast<float>(ini.GetFloat("Gameplay", "fDiseaseChanceMult", 1.0F));
    settings.creatures = ini.GetBool("Gameplay", "bDiseasedCreatures", true);
    settings.messages = ini.GetBool("Gameplay", "bDiseaseMessages", true);
    settings.symptoms = ini.GetBool("Gameplay", "bDiseaseSymptomMessages", true);
    settings.warnings = ini.GetBool("Gameplay", "bDiseaseRiskWarnings", true);
    settings.timers = ini.GetBool("Gameplay", "bDiseasePipboyTimers", true);
}

std::string Text(const nlohmann::json& row, const char* key)
{
    const auto found = row.find(key);
    return found != row.end() && found->is_string() ? found->get<std::string>() : std::string{};
}

std::unordered_set<const RE::TESRace*> Races(const nlohmann::json& row, const char* key)
{
    std::unordered_set<const RE::TESRace*> races;
    for (const auto& value : catalog::ValueOr(row, key, nlohmann::json::array()))
        if (auto* race = Bound<RE::TESRace>(value)) races.insert(race);
    return races;
}

bool HasKeyword(const RE::TESForm* form, const RE::BGSKeyword* keyword)
{
    const auto* keywords = form ? form->As<RE::BGSKeywordForm>() : nullptr;
    return keywords && keyword && keywords->HasKeyword(keyword);
}

// One unreadable row of a Diseases section costs only that row.
template <class Read>
void EachRow(const nlohmann::json& node, const char* section, Read&& read)
{
    for (const auto& row : catalog::ValueOr(node, section, nlohmann::json::array())) {
        try {
            read(row);
        } catch (const std::exception& error) {
            spdlog::warn("diseases: skipped {} row {}: {}", section, row.dump().substr(0, 80), error.what());
        }
    }
}

Row ReadRow(const nlohmann::json& row)
{
    Row result;
    result.chance = row.at("chance").get<float>();
    result.minimum = catalog::ValueOr(row, "minimum", 0.0F);
    result.disease = Bound<RE::SpellItem>(row.at("disease"));
    result.preventedByWorn = Bound<RE::BGSKeyword>(catalog::ValueOr(row, "prevented_by_worn", nlohmann::json{}));
    result.preventedByEffect = Bound<RE::BGSKeyword>(catalog::ValueOr(row, "prevented_by_effect_keyword", nlohmann::json{}));
    result.requiredLocation = Bound<RE::BGSLocation>(catalog::ValueOr(row, "required_location", nlohmann::json{}));
    result.spellOnChance = Bound<RE::SpellItem>(catalog::ValueOr(row, "spell_on_chance", nlohmann::json{}));
    result.message = Text(row, "gained_message");
    result.chanceMessage = Text(row, "chance_message");
    result.preventedMessage = Text(row, "prevented_message");
    if (!std::isfinite(result.chance) || result.chance < 0) throw std::runtime_error("invalid disease chance");
    return result;
}

void LoadCatalog()
{
    const auto documents = catalog::KnownDocuments(kFeature, kCatalogVersion);
    if (documents.empty()) throw std::runtime_error("Diseases catalog missing; rerun the BACUP conversion");
    // Settings are the former top-level fields; each keyed section merges later-plugin-wins into the array it was.
    auto catalog = catalog::MergedSettings(documents);
    auto carriersSettings = catalog::ValueOr(catalog, "carriers", nlohmann::json::object());
    carriersSettings["types"] = catalog::MergedArray(documents, "carriers", {"actor_type", "races"});
    catalog["carriers"] = std::move(carriersSettings);
    catalog["diseases"] = catalog::MergedArray(documents, "diseases", {"spell"});
    catalog["chance_rows"] = catalog::MergedArray(documents, "chance_rows", {"risk", "disease"});
    catalog["hits"] = catalog::MergedArray(documents, "hits", {"aggressor", "aggressor_races", "disease"});
    catalog["vectors"] = catalog::MergedArray(documents, "vectors", {"effect"});
    catalog["cures"] = catalog::MergedArray(documents, "cures", {"effect"});
    catalog["addiction_cures"] = catalog::MergedArray(documents, "addiction_cures", {"effect"});
    catalog["addictions"] = catalog::MergedArray(documents, "addictions", {"spell"});
    catalog["location_severity"] = catalog::MergedArray(documents, "location_severity", {"location"});
    catalog["triggers"] = catalog::MergedArray(documents, "triggers", {"ref"});
    catalog["resistance_items"] = catalog::MergedArray(documents, "resistance_items", {"item"});
    minPlayerLevel = catalog.at("min_player_level").get<float>();
    globalImmunity = catalog::ValueOr(catalog, "global_immunity_seconds", 0.0F);
    waterInterval = catalog::ValueOr(catalog.at("intervals"), "water", 10.0F);
    hazardInterval = catalog::ValueOr(catalog.at("intervals"), "hazard", 10.0F);
    resistance = Bound<RE::ActorValueInfo>(catalog.at("resistance"));
    const auto& multipliers = catalog.at("chance_multipliers");
    genericReduction = Bound<RE::ActorValueInfo>(catalog::ValueOr(multipliers, "generic", nlohmann::json{}));
    for (const auto& [name, kind] : {std::pair{"food", Vector::Food}, std::pair{"drink", Vector::Drink}, std::pair{"water", Vector::Water},
                                     std::pair{"bed", Vector::Bed}, std::pair{"combat", Vector::Combat}, std::pair{"trap", Vector::Trap},
                                     std::pair{"hazard", Vector::Hazard}})
        if (auto* value = Bound<RE::ActorValueInfo>(catalog::ValueOr(multipliers, name, nlohmann::json{}))) reductions[kind] = value;
    EachRow(catalog, "endurance_multipliers", [&](const nlohmann::json& row) {
        endurance.push_back({row.at("endurance").get<int>(), row.at("mult").get<float>()});
    });
    EachRow(catalog, "diseases", [&](const nlohmann::json& row) {
        auto* spell = Bound<RE::SpellItem>(row.at("spell"));
        if (!spell) return;
        DiseaseInfo info{catalog::ValueOr(row, "immunity_seconds", 0.0F)};
        // Every disease has one timer (ID 0).
        for (const auto& timer : catalog::ValueOr(row, "timers", nlohmann::json::array()))
            if (catalog::ValueOr(timer, "id", -1) == 0) info.interval = catalog::ValueOr(timer, "interval", 0.0F);
        for (const auto& periodic : catalog::ValueOr(row, "periodic", nlohmann::json::array())) {
            const bool onStart = catalog::ValueOr(periodic, "on_start", false);
            if (!onStart && catalog::ValueOr(periodic, "timer", -1) != 0) continue;
            info.periodic.push_back({onStart, Text(periodic, "message"), Bound<RE::SpellItem>(catalog::ValueOr(periodic, "spell", nlohmann::json{}))});
        }
        info.finish = Text(row, "finish_message");
        for (const auto& hit : catalog::ValueOr(row, "on_hit", nlohmann::json::array()))
            if (auto* cast = Bound<RE::SpellItem>(hit.at("spell"))) info.onHit.push_back({cast, catalog::ValueOr(hit, "dispel", false)});
        diseaseInfo[spell] = std::move(info);
    });
    bedIgnore = Bound<RE::BGSKeyword>(catalog::ValueOr(catalog, "bed_ignore_keyword", nlohmann::json{}));
    dirtyContact = Bound<RE::SpellItem>(catalog::ValueOr(catalog, "dirty_water_contact", nlohmann::json{}));

    EachRow(catalog, "chance_rows", [&](const nlohmann::json& json) {
        const auto type = json.at("type").get<std::string>();
        auto row = ReadRow(json);
        if (!row.disease) return;
        if (type == "water") {
            WaterRow water{row};
            const auto tier = json.at("tier").get<std::string>(), depth = json.at("state").get<std::string>();
            water.tier = tier == "toxic" ? WaterTier::Toxic : WaterTier::Dirty;
            water.depth = depth == "underwater" ? WaterDepth::Underwater : depth == "swimming" ? WaterDepth::Swimming : WaterDepth::Standing;
            waterRows.push_back(std::move(water));
            return;
        }
        if (type == "bed") {
            auto* keyword = Bound<RE::BGSKeyword>(json.at("risk"));
            if (catalog::ValueOr(json, "risk_editor_id", "") == "BedTypeSleepingBag") sleepingBagRow = row;
            if (keyword) bedRows.emplace_back(keyword, std::move(row));
            return;
        }
        auto* effect = Bound<RE::EffectSetting>(json.at("risk"));
        if (!effect) return;
        if (type == "hazard") hazardRows.emplace(effect, std::move(row));
        else if (type == "trap") trapRows.emplace(effect, std::move(row));
    });
    EachRow(catalog, "hits", [&](const nlohmann::json& row) {
        HitRow hit{Bound<RE::BGSKeyword>(row.at("aggressor")), Races(row, "aggressor_races"), Bound<RE::SpellItem>(row.at("disease")),
                   row.at("chance").get<float>(), catalog::ValueOr(row, "minimum", 0.0F)};
        if ((hit.aggressor || !hit.races.empty()) && hit.disease) hits.push_back(std::move(hit));
    });
    const auto& carriers = catalog.at("carriers");
    carrierMinLevel = catalog::ValueOr(carriers, "min_level", 10.0F);
    transmissionMax = catalog::ValueOr(carriers, "transmission_max", 100.0F);
    transmissionLevelMult = catalog::ValueOr(carriers, "transmission_level_mult", 0.0F);
    for (const auto& value : catalog::ValueOr(carriers, "ignore_min_level", nlohmann::json::array()))
        if (auto* keyword = Bound<RE::BGSKeyword>(value)) carrierIgnoreMinLevel.insert(keyword);
    for (const auto& value : catalog::ValueOr(carriers, "exclude", nlohmann::json::array()))
        if (auto* keyword = Bound<RE::BGSKeyword>(value)) carrierExclude.insert(keyword);
    EachRow(carriers, "types", [&](const nlohmann::json& row) {
        CarrierType type{Bound<RE::BGSKeyword>(row.at("actor_type")), Races(row, "races"), row.at("chance").get<float>()};
        if (type.actorType || !type.races.empty()) carrierTypes.push_back(std::move(type));
    });

    EachRow(catalog, "vectors", [&](const nlohmann::json& row) {
        auto* effect = Bound<RE::EffectSetting>(row.at("effect"));
        if (!effect) return;
        VectorEffect vector{row.at("kind") == "food" ? Vector::Food : Vector::Drink, {}};
        for (const auto& disease : row.at("diseases")) if (auto* spell = Bound<RE::SpellItem>(disease)) vector.diseases.push_back(spell);
        if (vector.diseases.empty()) return;
        vectors[effect] = std::move(vector);
        if (row.at("kind") == "food" && !foodVector) foodVector = &vectors[effect];
    });
    EachRow(catalog, "cures", [&](const nlohmann::json& row) {
        auto* effect = Bound<RE::EffectSetting>(row.at("effect"));
        if (!effect) return;
        const auto severity = row.find("max_severity");
        cures[effect] = severity != row.end() && severity->is_number_integer() ? std::optional{severity->get<int>()} : std::nullopt;
    });
    EachRow(catalog, "addiction_cures", [&](const nlohmann::json& row) {
        if (auto* effect = Bound<RE::EffectSetting>(row.at("effect"))) addictionCures[effect] = catalog::ValueOr(row, "all", false);
    });
    EachRow(catalog, "addictions", [&](const nlohmann::json& row) {
        if (auto* spell = Bound<RE::SpellItem>(row.at("spell"))) addictions.push_back({spell, Bound<RE::ActorValueInfo>(catalog::ValueOr(row, "value", nlohmann::json{}))});
    });
    try {
        const auto& antibiotic = catalog.at("antibiotic");
        antibioticCard = catalog::HexPluginKey(antibiotic.at("card").get<std::string>()).value_or("");
        for (std::size_t i = 0; i < antibioticChances.size() && i < antibiotic.at("chances").size(); ++i)
            antibioticChances[i] = antibiotic.at("chances")[i].get<float>();
        for (const auto& value : antibiotic.at("stimpaks")) if (auto* form = Binding(value)) stimpaks.insert(form);
    } catch (const std::exception& error) {
        antibioticCard.clear();
        spdlog::warn("diseases: Antibiotics card rules skipped: {}", error.what());
    }

    const auto allowed = catalog::ValueOr(catalog, "allowed", nlohmann::json::object());
    allowedLevel = catalog::ValueOr(allowed, "player_level", 0.0F);
    allowedDistance = catalog::ValueOr(allowed, "distance", 0.0F);
    if (auto* marker = Binding(catalog::ValueOr(allowed, "vault76_marker", nlohmann::json{}))) vault76Marker = marker->GetFormID();
    EachRow(catalog, "location_severity", [&](const nlohmann::json& row) {
        if (auto* location = Binding(row.at("location"))) locationSeverity.push_back({location->GetFormID(), catalog::ValueOr(row, "severity", 0)});
    });
    EachRow(catalog, "triggers", [&](const nlohmann::json& row) {
        const auto* ref = Binding(row.at("ref"));
        const auto* effect = Bound<RE::EffectSetting>(row.at("effect"));
        const auto& bounds = row.at("bounds");
        if (ref && effect && hazardRows.contains(effect) && bounds.size() == 3)
            triggers.push_back({ref->GetFormID(), effect, {bounds[0].get<float>(), bounds[1].get<float>(), bounds[2].get<float>()}});
    });
    EachRow(catalog, "resistance_items", [&](const nlohmann::json& row) {
        if (auto* item = Bound<RE::AlchemyItem>(row.at("item"))) resistanceItems[item] = {row.at("resistance").get<float>(), row.at("duration").get<float>()};
    });
    const auto sounds = catalog::ValueOr(catalog, "sounds", nlohmann::json::object());
    contractSound = Bound<RE::BGSSoundDescriptorForm>(catalog::ValueOr(sounds, "contract", nlohmann::json{}));
    cureSound = Bound<RE::BGSSoundDescriptorForm>(catalog::ValueOr(sounds, "cure", nlohmann::json{}));
}

// FO4's own gas masks, hazmat and diver suits, space helmets and power armor helmets lack
// SURV_DiseasePrevention_Inhalation and _InWater.
void IndexPreventionAliases()
{
    inhalationPrevention = forms::LookupForm<RE::BGSKeyword>(0x10A09B, "SeventySix.esm");
    auto* water = forms::LookupForm<RE::BGSKeyword>(0x30302D, "SeventySix.esm");
    powerArmorType = forms::LookupForm<RE::BGSKeyword>(0x04D8A1, "Fallout4.esm");  // ArmorTypePower
    headSlot = forms::LookupForm<RE::BGSKeyword>(0x10C418, "Fallout4.esm");        // ArmorBodyPartHead
    const auto add = [](RE::BGSKeyword* keyword, std::uint32_t id, const char* plugin) {
        if (auto* form = keyword ? forms::LookupForm(id, plugin) : nullptr) preventionAliases[keyword].insert(form);
    };
    for (const auto& [id, plugin] : {std::pair{0x0787D8u, "Fallout4.esm"},     // Armor_Raider_Gasmask
                                     std::pair{0x1184C1u, "Fallout4.esm"},     // Armor_Gasmask
                                     std::pair{0x07239Eu, "Fallout4.esm"},     // Armor_Raider_GreenHoodGasmask
                                     std::pair{0x0296B8u, "DLCNukaWorld.esm"}})  // DLC04_Armor_SpaceSuit_Helmet
        add(inhalationPrevention, id, plugin);
    for (const auto& [id, plugin] : {std::pair{0x0CEAC4u, "Fallout4.esm"},     // Armor_HazmatSuit
                                     std::pair{0x18B214u, "Fallout4.esm"},     // Armor_HazmatSuitDamaged
                                     std::pair{0x04885Au, "DLCCoast.esm"}}) {  // DLC03_Armor_DiverSuit
        add(inhalationPrevention, id, plugin);
        add(water, id, plugin);
    }
}

// Spells that carry a vector, so effects applied without a consumed item (drinking from water,
// fountains) are matched to the spell's own chance.
void IndexSpellCarriers()
{
    auto* data = RE::TESDataHandler::GetSingleton();
    if (!data) return;
    for (auto* spell : data->GetFormArray<RE::SpellItem>()) {
        if (!spell) continue;
        SpellCarrier carrier{{spell->GetFormID(), {}}, {}};
        for (auto* effect : spell->listOfEffects) {
            if (!effect || !effect->effectSetting) continue;
            carrier.ids.effects.push_back(effect->effectSetting->GetFormID());
            if (vectors.contains(effect->effectSetting)) carrier.magnitudes[effect->effectSetting->GetFormID()] += effect->data.magnitude;
        }
        if (!carrier.magnitudes.empty()) spellCarriers.push_back(std::move(carrier));
    }
    for (auto* water : data->GetFormArray<RE::TESWaterForm>())
        if (water && water->contactSpell) contactSpells.insert(water->contactSpell);
}

bool Live(const RE::ActiveEffect& effect)
{
    return !effect.flags.any(RE::ActiveEffect::Flags::kInactive, RE::ActiveEffect::Flags::kDispelled, RE::ActiveEffect::Flags::kWornOff) &&
           !(effect.duration > 0 && effect.elapsedSeconds >= effect.duration);
}

template <class Visit> void ForEachEffect(RE::Actor& actor, Visit&& visit)
{
    auto* list = actor.GetActiveEffectList();
    if (!list) return;
    for (const auto& effect : list->data)
        if (effect && Live(*effect)) visit(*effect);
}

bool HasSpellEffect(RE::Actor& actor, const RE::MagicItem* spell)
{
    bool found = false;
    ForEachEffect(actor, [&](const RE::ActiveEffect& effect) { found |= effect.spell == spell; });
    return found;
}

bool HasEffect(RE::Actor& actor, const RE::EffectSetting* setting)
{
    bool found = false;
    ForEachEffect(actor, [&](const RE::ActiveEffect& effect) { found |= effect.effect && effect.effect->effectSetting == setting; });
    return found;
}

bool Wears(RE::PlayerCharacter& player, const RE::BGSKeyword* keyword)
{
    auto* inventory = keyword ? player.inventoryList : nullptr;
    if (!inventory) return false;
    const auto aliases = preventionAliases.find(keyword);
    const auto prevents = [&](const RE::TESForm* armor) {
        return HasKeyword(armor, keyword) || (aliases != preventionAliases.end() && aliases->second.contains(armor)) ||
               (keyword == inhalationPrevention && HasKeyword(armor, powerArmorType) && HasKeyword(armor, headSlot));
    };
    RE::BSAutoReadLock lock(inventory->rwLock);
    for (const auto& item : inventory->data) {
        if (!item.object || !item.object->Is(RE::TESObjectARMO::FORM_ID) || !prevents(item.object)) continue;
        for (auto* stack = item.stackData.get(); stack; stack = stack->nextStack.get())
            if (stack->count && stack->IsEquipped()) return true;
    }
    return false;
}

bool InLocation(RE::PlayerCharacter& player, const RE::BGSLocation* location)
{
    if (!location) return true;
    auto* current = player.GetCurrentLocation();
    for (int guard = 0; current && guard < 16; ++guard, current = current->parentLoc)
        if (current == location) return true;
    return false;
}

std::optional<float> DistanceFromVault76(RE::PlayerCharacter& player)
{
    const auto* marker = vault76Marker ? RE::TESForm::GetFormByID<RE::TESObjectREFR>(vault76Marker) : nullptr;
    const auto* here = player.GetParentCell();
    const auto* there = marker ? marker->GetParentCell() : nullptr;
    if (!here || !there || here->IsInterior() || !here->worldSpace || here->worldSpace != there->worldSpace) return std::nullopt;
    return player.GetPosition().GetDistance(marker->GetPosition());
}

bool Active(RE::PlayerCharacter& player)
{
    return installed && loaded && settings.enabled && !(survivalRule && survivalRule->value > 0) && !ghoul::IsGhoul() &&
           !player.IsDead(false) &&
           DiseaseAllowed(static_cast<float>(player.GetLevel()), minPlayerLevel, allowedLevel, DistanceFromVault76(player), allowedDistance);
}

bool HasEffectKeyword(RE::Actor& actor, const RE::BGSKeyword* keyword)
{
    bool found = false;
    if (keyword) ForEachEffect(actor, [&](const RE::ActiveEffect& effect) {
        found |= effect.effect && effect.effect->effectSetting && effect.effect->effectSetting->HasKeyword(keyword);
    });
    return found;
}

void Notify(bool enabled, const std::string& text)
{
    if (enabled && !text.empty()) RE::SendHUDMessage::ShowHUDMessage(text.c_str(), nullptr, true, true);
}

void Play(RE::BGSSoundDescriptorForm* sound, RE::PlayerCharacter& player)
{
    auto* audio = RE::BSAudioManager::GetSingleton();
    RE::BSSoundHandle handle;
    if (!audio || !sound || !audio->GetSoundHandle(handle, sound, 0.0F, 0x10)) return;
    handle.SetPosition(player.GetPosition());
    handle.Play();
}

std::vector<std::uint32_t> LocationChain(RE::PlayerCharacter& player)
{
    std::vector<std::uint32_t> chain;
    auto* current = player.GetCurrentLocation();
    for (int guard = 0; current && guard < 16; ++guard, current = current->parentLoc) chain.push_back(current->GetFormID());
    return chain;
}

float Uniform(float maximum) { return std::uniform_real_distribution<float>(0, maximum)(random); }

double DurationOf(const RE::SpellItem& spell)
{
    double duration = 0;
    for (const auto* effect : spell.listOfEffects) if (effect) duration = std::max(duration, static_cast<double>(effect->data.duration));
    return duration;
}

bool Cast(RE::SpellItem& spell, RE::Actor& target)
{
    auto* game = RE::GameVM::GetSingleton();
    const auto vm = game ? game->GetVM() : nullptr;
    if (!vm) return false;
    std::array<RE::BSScript::Variable, 2> values;
    if (!papyrus::PackForm(*vm, RE::BSScript::GetVMTypeID<RE::TESObjectREFR>(), &target, values[0])) return false;
    values[1] = values[0];
    const auto handle = vm->GetObjectHandlePolicy().GetHandleForObject(RE::BSScript::GetVMTypeID<RE::SpellItem>(), &spell);
    return vm->DispatchMethodCall(handle, "Spell", "Cast",
        [values](RE::BSScrapArray<RE::BSScript::Variable>& out) {
            out.assign(values.begin(), values.end());
            return true;
        }, RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor>{});
}

float ReductionFor(RE::PlayerCharacter& player, Vector kind)
{
    float total = genericReduction ? player.GetActorValue(*genericReduction) : 0;
    if (const auto found = reductions.find(kind); found != reductions.end()) total += player.GetActorValue(*found->second);
    return total;
}

const char* VectorName(Vector kind)
{
    switch (kind) {
    case Vector::Food: return "food";
    case Vector::Drink: return "drink";
    case Vector::Water: return "water";
    case Vector::Bed: return "bed";
    case Vector::Combat: return "combat";
    case Vector::Trap: return "trap";
    default: return "hazard";
    }
}

// Starts both immunities and records where it was caught.
void Contracted(RE::PlayerCharacter& player, RE::SpellItem& disease)
{
    const auto found = diseaseInfo.find(&disease);
    state.Contract(disease.GetFormID(), DurationOf(disease), found == diseaseInfo.end() ? 0 : found->second.immunity, globalImmunity,
        SeverityAt(locationSeverity, LocationChain(player)));
    contracted[disease.GetFormID()] = state.clock;
    Play(contractSound, player);
}

// One exposure: rolls the chance once and gives one of the candidate diseases the player can catch.
void Expose(RE::PlayerCharacter& player, Vector kind, float base, float minimum, const std::vector<RE::SpellItem*>& candidates,
    const std::string& message, float cap = 100)
{
    if (!Active(player) || state.clock < state.globalUntil) return;
    std::vector<RE::SpellItem*> open;
    for (auto* disease : candidates)
        if (disease && !state.Immune(disease->GetFormID()) && !HasSpellEffect(player, disease)) open.push_back(disease);
    if (open.empty()) return;
    // Vaccinated and RadAway's penalty are applied by Tales, so they join the
    // SURV_DiseaseResistance AV here.
    const float resisted = (resistance ? player.GetActorValue(*resistance) : 0) + perkdefense::DiseaseResistanceBonus() + state.Penalty();
    const Roll roll{.base = base, .minimum = minimum,
        .endurance = EnduranceMultiplier(endurance, player.GetActorValue(*RE::ActorValue::GetSingleton()->endurance)),
        .resistance = resisted, .reduction = ReductionFor(player, kind), .setting = settings.chance, .cap = cap};
    const float chance = Chance(roll);
    if (!Rolled(chance, Uniform(100))) return;
    auto* disease = *Pick(open, std::uniform_real_distribution<double>(0, 1)(random));
    if (!Cast(*disease, player)) { spdlog::warn("diseases: could not queue {:08X}", disease->GetFormID()); return; }
    Contracted(player, *disease);
    Notify(settings.messages, message);
    const std::string name = disease->GetFullName() ? disease->GetFullName() : "a disease";
    spdlog::info("diseases: contracted {} ({:08X}) from {} at {:.1f}% (base {}, resistance {:.0f})", name, disease->GetFormID(),
        VectorName(kind), chance, base, resisted);
}

void Expose(RE::PlayerCharacter& player, Vector kind, const Row& row, float cap = 100)
{
    Expose(player, kind, row.chance, row.minimum, {row.disease}, row.message, cap);
}

// Disease Cure reaches diseases caught up to its severity limit; Cure All has no limit.
// The finish message and sound come from the survey when the effects end.
void CureAll(RE::PlayerCharacter& player, std::optional<int> maxSeverity)
{
    const auto cured = playermutations::CureDiseasesWhere(&player, [&](const RE::MagicItem& spell) {
        return Curable(state.SeverityOf(spell.GetFormID()), maxSeverity);
    });
    if (cured) spdlog::info("diseases: cured {} disease(s)", cured);
}

// The most permissive cure among `effects`, or nothing when none cures.
template <class Effects> std::optional<std::optional<int>> CureIn(Effects&& effects)
{
    std::optional<std::optional<int>> best;
    for (const auto* setting : effects) {
        const auto found = setting ? cures.find(setting) : cures.end();
        if (found == cures.end()) continue;
        if (!best || !found->second || (*best && *found->second > **best)) best = found->second;
    }
    return best;
}

bool Dispatch(RE::Actor& actor, const char* function, RE::SpellItem& spell)
{
    auto* game = RE::GameVM::GetSingleton();
    const auto vm = game ? game->GetVM() : nullptr;
    if (!vm) return false;
    RE::BSScript::Variable value;
    if (!papyrus::PackForm(*vm, RE::BSScript::GetVMTypeID<RE::SpellItem>(), &spell, value)) return false;
    const auto handle = vm->GetObjectHandlePolicy().GetHandleForObject(RE::BSScript::GetVMTypeID<RE::Actor>(), &actor);
    return vm->DispatchMethodCall(handle, "Actor", function,
        [value](RE::BSScrapArray<RE::BSScript::Variable>& out) {
            out.resize(1);
            out[0] = value;
            return true;
        }, RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor>{});
}

std::vector<const Addiction*> Addictions(RE::PlayerCharacter& player)
{
    std::vector<const Addiction*> current;
    for (const auto& addiction : addictions)
        if (std::ranges::find(player.addedSpells, addiction.spell) != player.addedSpells.end() || HasSpellEffect(player, addiction.spell))
            current.push_back(&addiction);
    return current;
}

// Removes the addiction ability and resets its counter.
void CureAddictions(RE::PlayerCharacter& player, bool all)
{
    auto current = Addictions(player);
    if (current.empty()) return;
    if (!all) current = {*Pick(current, std::uniform_real_distribution<double>(0, 1)(random))};
    for (const auto* addiction : current) {
        Dispatch(player, "RemoveSpell", *addiction->spell);
        if (addiction->value) player.RestoreActorValue(*addiction->value, 99999);
    }
    RE::SendHUDMessage::ShowHUDMessage((current.size() == 1 ? i18n::Text("Addiction cured.") : i18n::Text("Addictions cured.")).c_str(), nullptr, true, false);
    spdlog::info("diseases: cured {} addiction(s)", current.size());
}

// With the Antibiotic perk a stimpak may also cure one disease.
void Antibiotic(RE::PlayerCharacter& player)
{
    const auto ranks = perkcards::EffectiveCardRanks();
    const auto found = ranks.find(antibioticCard);
    if (found == ranks.end() || !found->second) return;
    const float chance = antibioticChances[std::min<std::size_t>(found->second, antibioticChances.size()) - 1];
    if (Rolled(chance, Uniform(100))) playermutations::CureOneDisease(&player);
}

bool HasPerk(RE::PlayerCharacter& player, RE::BGSPerk* perk)
{
    RE::TESConditionItem has{};
    has.data.value = 1;
    has.data.functionData.function = RE::SCRIPT_OUTPUT::kScript_HasPerk;
    has.data.functionData.param[0] = perk;
    return perk && has.IsTrue(&player, &player);
}

// The engine scales a cast's magnitude by Mod Spell Magnitude perks; Tales reads the item's own.
float ItemVectorMult(RE::PlayerCharacter& player, const RE::AlchemyItem& item)
{
    const bool foodOrDrink = HasKeyword(&item, foodType) || HasKeyword(&item, drinkType);
    return foodOrDrink && HasPerk(player, backwoodsmanPerk) ? kBackwoodsmanMult : 1.0F;
}

void Consumed(RE::PlayerCharacter& player, RE::AlchemyItem& item)
{
    const auto now = Clock::now();
    const float itemMult = ItemVectorMult(player, item);
    bool fo76Vector = false;
    std::optional<bool> addictionCure;
    std::vector<const RE::EffectSetting*> effects;
    for (auto* effect : item.listOfEffects) {
        const auto* setting = effect ? effect->effectSetting : nullptr;
        if (!setting) continue;
        consumedEffects.emplace_back(setting->GetFormID(), now);
        effects.push_back(setting);
        if (const auto found = addictionCures.find(setting); found != addictionCures.end()) addictionCure = addictionCure.value_or(false) || found->second;
        const auto vector = vectors.find(setting);
        if (vector == vectors.end()) continue;
        fo76Vector = true;
        // Carnivore/Herbivore: their food cannot cause disease.
        if (vector->second.kind == Vector::Food && playermutations::FoodDiseaseImmuneFor(&item)) continue;
        Expose(player, vector->second.kind, effect->data.magnitude * itemMult, 0, vector->second.diseases, {});
    }
    // FO4 and mod food has no disease vector; its Survival disease-risk keywords set the chance
    // (3% standard, 6% for Mirelurk-grade meat).
    if (!fo76Vector && foodVector && !playermutations::FoodDiseaseImmuneFor(&item)) {
        if (HasKeyword(&item, fo4FoodHigh)) Expose(player, Vector::Food, 6 * itemMult, 0, foodVector->diseases, {});
        else if (HasKeyword(&item, fo4FoodStandard)) Expose(player, Vector::Food, 3 * itemMult, 0, foodVector->diseases, {});
    }
    // The Survival Syringe carries Disease Cure's own effect, so it cures as much (Sustenance's
    // cure-one for it is the fallback when this module is off).
    if (const auto cure = CureIn(effects)) CureAll(player, *cure);
    if (addictionCure) CureAddictions(player, *addictionCure);
    if (stimpaks.contains(&item)) Antibiotic(player);
    if (const auto penalty = resistanceItems.find(&item); penalty != resistanceItems.end())
        state.Penalize(penalty->second.resistance, penalty->second.duration);
}

// Effects with no consumed item behind them: traps, water and fountains, companion cures.
void Applied(RE::PlayerCharacter& player, const std::vector<std::uint32_t>& applied)
{
    bool cured = false, addictionHandled = false;
    std::unordered_set<std::uint32_t> carriersUsed;
    for (const auto id : applied) {
        auto* setting = RE::TESForm::GetFormByID<RE::EffectSetting>(id);
        if (!setting) continue;
        if (const auto trap = trapRows.find(setting); trap != trapRows.end() && !HasEffectKeyword(player, trap->second.preventedByEffect))
            Expose(player, Vector::Trap, trap->second);
        if (const auto cure = cures.find(setting); cure != cures.end() && !cured) { cured = true; CureAll(player, cure->second); }
        if (const auto found = addictionCures.find(setting); found != addictionCures.end() && !addictionHandled) {
            addictionHandled = true;
            CureAddictions(player, found->second);
        }
        const auto vector = vectors.find(setting);
        if (vector == vectors.end()) continue;
        std::vector<Carrier> candidates;
        for (const auto& carrier : spellCarriers) candidates.push_back(carrier.ids);
        const auto match = MatchCarrier(candidates, applied, id);
        if (!match || !carriersUsed.insert(*match).second) continue;
        const auto& carrier = *std::ranges::find_if(spellCarriers, [&](const SpellCarrier& row) { return row.ids.id == *match; });
        Expose(player, vector->second.kind, carrier.magnitudes.at(id), 0, vector->second.diseases, {});
    }
}

bool IsCarrierActor(RE::Actor& actor)
{
    if (!settings.enabled || !settings.creatures || (survivalRule && survivalRule->value > 0) || carrierTypes.empty() ||
        actor.IsDead(false) || &actor == RE::PlayerCharacter::GetSingleton() || teams::IsMember(actor.GetFormID()))
        return false;
    for (const auto* keyword : carrierExclude) if (actor.HasKeywordHelper(keyword, nullptr)) return false;
    const auto* type = MatchActorType(carrierTypes,
        [&](const CarrierType& row) { return row.actorType && actor.HasKeywordHelper(row.actorType, nullptr); },
        [&](const CarrierType& row) { return row.races.contains(actor.race); });
    if (!type) return false;
    if (static_cast<float>(actor.GetLevel()) < carrierMinLevel &&
        std::ranges::none_of(carrierIgnoreMinLevel, [&](const RE::BGSKeyword* keyword) { return actor.HasKeywordHelper(keyword, nullptr); }))
        return false;
    if (!state.seed) state.seed = random() | 1;
    return IsCarrier(state.seed, actor.GetFormID(), type->chance);
}

std::string CarrierName(std::string_view base) { return i18n::Format("Diseased {}", base); }

// Carriers are named "Diseased <creature>". A legendary or other override name wins, and such an
// actor does not carry disease, so what the player reads is what they fight.
bool ShowsAsCarrier(RE::Actor& actor)
{
    const auto* npc = actor.GetNPC();
    const char* base = npc ? npc->GetFullName() : nullptr;
    const char* shown = actor.GetDisplayFullName();
    if (!base || !shown) return false;
    return std::string_view{shown} == base || shown == CarrierName(base);
}

void MarkCarrier(RE::Actor& actor)
{
    if (!actor.extraList || !IsCarrierActor(actor) || !ShowsAsCarrier(actor)) return;
    const auto* npc = actor.GetNPC();
    const auto name = CarrierName(npc->GetFullName());
    if (const char* shown = actor.GetDisplayFullName(); shown && name == shown) return;
    actor.extraList->SetOverrideName(name.c_str());
}

void Hit(RE::PlayerCharacter& player, RE::Actor& attacker)
{
    if (!IsCarrierActor(attacker) || !ShowsAsCarrier(attacker)) return;
    const auto* row = MatchActorType(hits, [&](const HitRow& hit) { return hit.aggressor && attacker.HasKeywordHelper(hit.aggressor, nullptr); },
        [&](const HitRow& hit) { return hit.races.contains(attacker.race); });
    if (!row) return;
    const float chance = CreatureHitChance(row->chance, static_cast<float>(attacker.GetLevel()), transmissionLevelMult);
    Expose(player, Vector::Combat, chance, row->minimum, {row->disease}, {}, transmissionMax);
}

// A risk row's roll: its warning and its spell each time, or the "prevented" message instead
// when worn gear blocks it.
void ExposeRow(RE::PlayerCharacter& player, Vector kind, const Row& row, bool prevented)
{
    if (!Active(player) || HasEffectKeyword(player, row.preventedByEffect)) return;
    if (prevented) { Notify(settings.warnings, row.preventedMessage); return; }
    Notify(settings.warnings, row.chanceMessage);
    if (row.spellOnChance) Cast(*row.spellOnChance, player);
    Expose(player, kind, row);
}

void Slept(RE::PlayerCharacter& player, RE::TESObjectREFR& bed)
{
    const auto* base = bed.GetObjectReference();
    if (!base || HasKeyword(base, bedIgnore)) return;
    for (const auto& [keyword, row] : bedRows)
        if (HasKeyword(base, keyword)) { ExposeRow(player, Vector::Bed, row, false); return; }
    if (sleepingBagRow && HasKeyword(base, fo4SleepingBag)) ExposeRow(player, Vector::Bed, *sleepingBagRow, false);
}

// The water row for where the player stands, if any (the standing rows only
// apply in The Mire).
const WaterRow* CurrentWaterRow(RE::PlayerCharacter& player)
{
    auto tier = WaterTier::Clean;
    ForEachEffect(player, [&](const RE::ActiveEffect& effect) {
        const auto* spell = effect.spell ? effect.spell->As<RE::SpellItem>() : nullptr;
        if (!spell || !contactSpells.contains(spell)) return;
        tier = std::max(tier, spell == dirtyContact ? WaterTier::Dirty : WaterTier::Toxic);
    });
    const auto depth = DepthOf(player.IsInWater(), player.IsSwimming(), player.boolFlags.all(RE::Actor::BOOL_FLAGS::kUnderwater));
    if (tier == WaterTier::Clean || depth == WaterDepth::Dry) return nullptr;
    const auto row = std::ranges::find_if(waterRows, [&](const WaterRow& row) { return row.tier == tier && row.depth == depth; });
    return row != waterRows.end() && InLocation(player, row->requiredLocation) ? &*row : nullptr;
}

// Hazmat and diver suits (SURV_DiseasePrevention_InWater) and sealed power armor keep water out.
bool WaterPrevented(RE::PlayerCharacter& player, const WaterRow& row)
{
    return RE::PowerArmor::PlayerInPowerArmor() || Wears(player, row.preventedByWorn);
}

void Water(RE::PlayerCharacter& player, float delta)
{
    const auto* row = CurrentWaterRow(player);
    if (waterExposure.Tick(row != nullptr, delta, waterInterval)) ExposeRow(player, Vector::Water, *row, WaterPrevented(player, *row));
}

// The disease trigger boxes apply the toxic air effect's row.
bool InTrigger(RE::PlayerCharacter& player, const RE::EffectSetting* setting)
{
    const auto* here = player.GetParentCell();
    for (const auto& trigger : triggers) {
        if (trigger.effect != setting) continue;
        auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(trigger.ref);
        const auto* cell = ref ? ref->GetParentCell() : nullptr;
        if (!cell || !here || ref->IsDisabled() || (cell->IsInterior() ? cell != here : here->IsInterior() || cell->worldSpace != here->worldSpace))
            continue;
        const auto point = player.GetPosition(), center = ref->GetPosition();
        if (InsideBox({point.x, point.y, point.z}, {center.x, center.y, center.z}, ref->data.angle.z, trigger.half)) return true;
    }
    return false;
}

bool InHazard(RE::PlayerCharacter& player, const RE::EffectSetting* setting)
{
    return HasEffect(player, setting) || InTrigger(player, setting);
}

void Hazards(RE::PlayerCharacter& player, float delta)
{
    for (const auto& [setting, row] : hazardRows)
        if (hazardExposure[setting].Tick(InHazard(player, setting), delta, hazardInterval))
            ExposeRow(player, Vector::Hazard, row, Wears(player, row.preventedByWorn));
}

// In toxic air or risky water without the gear that blocks it: the HUD's at-risk tile.
bool RiskNow(RE::PlayerCharacter& player)
{
    if (!Active(player)) return false;
    if (const auto* row = CurrentWaterRow(player); row && !WaterPrevented(player, *row) && !HasEffectKeyword(player, row->preventedByEffect))
        return true;
    for (const auto& [setting, row] : hazardRows)
        if (InHazard(player, setting) && !Wears(player, row.preventedByWorn) && !HasEffectKeyword(player, row.preventedByEffect)) return true;
    return false;
}

const DiseaseInfo* InfoFor(std::uint32_t id)
{
    const auto found = diseaseInfo.find(RE::TESForm::GetFormByID<RE::SpellItem>(id));
    return found == diseaseInfo.end() ? nullptr : &found->second;
}

// Dysentery and Parasites drain water and food with value modifiers on SURV_Thirst/SURV_Hunger,
// which Tales keeps as base values (Sustenance): those go through Sustenance instead of the cast.
void ApplyPeriodic(RE::PlayerCharacter& player, RE::SpellItem& spell)
{
    float hunger{}, thirst{};
    bool other{};
    for (const auto* effect : spell.listOfEffects) {
        const auto* setting = effect ? effect->effectSetting : nullptr;
        if (!setting) continue;
        if (hungerValue && setting->data.primaryAV == hungerValue) hunger += effect->data.magnitude;
        else if (thirstValue && setting->data.primaryAV == thirstValue) thirst += effect->data.magnitude;
        else other = true;
    }
    if ((hunger > 0 || thirst > 0) && sustenance::Worsen(hunger, thirst) && !other) return;
    Cast(spell, player);
}

std::string NameOf(const RE::SpellItem* spell)
{
    const char* name = spell ? spell->GetFullName() : nullptr;
    return name && *name ? name : i18n::Text("a disease");
}

// Every disease the player carries, however it was caught: the start message, the repeat
// every 90 or 45 s with its spell, and the recovery message, which
// also starts the specific immunity.
void Courses(RE::PlayerCharacter& player, const std::vector<std::uint32_t>& active)
{
    const auto events = TrackCourses(courses, active, state.clock, [](std::uint32_t id) {
        const auto* info = InfoFor(id);
        return info ? info->interval : 0.0F;
    }, adoptCourses);
    adoptCourses = false;
    for (const auto id : events.started) {
        auto* spell = RE::TESForm::GetFormByID<RE::SpellItem>(id);
        const auto* info = InfoFor(id);
        if (!spell || !info) continue;
        if (!contracted.erase(id)) Contracted(player, *spell);  // traps, scripts, the console
        bool announced{};
        for (const auto& periodic : info->periodic) {
            if (!periodic.onStart) continue;
            Notify(settings.messages, periodic.message);
            announced |= !periodic.message.empty();
            if (periodic.spell) ApplyPeriodic(player, *periodic.spell);
        }
        if (!announced) Notify(settings.messages, i18n::Format("You have contracted {}.", NameOf(spell)));
    }
    for (const auto id : events.repeated) {
        const auto* info = InfoFor(id);
        if (!info) continue;
        for (const auto& periodic : info->periodic) {
            if (periodic.onStart) continue;
            Notify(settings.symptoms, periodic.message);
            if (periodic.spell) ApplyPeriodic(player, *periodic.spell);
        }
    }
    for (const auto id : events.ended) {
        const auto* spell = RE::TESForm::GetFormByID<RE::SpellItem>(id);
        const auto* info = InfoFor(id);
        Notify(settings.messages, info && !info->finish.empty() ? info->finish : i18n::Format("You've recovered from {}!", NameOf(spell)));
        Play(cureSound, player);
        state.Recovered(id, info ? info->immunity : 0);
    }
    std::erase_if(contracted, [](const auto& row) { return state.clock - row.second > kCastWindow; });
}

void Survey(RE::PlayerCharacter& player)
{
    std::map<std::uint32_t, double> remaining;
    std::vector<Status> snapshot;
    ForEachEffect(player, [&](const RE::ActiveEffect& effect) {
        const auto* spell = effect.spell ? effect.spell->As<RE::SpellItem>() : nullptr;
        if (!spell || !diseaseInfo.contains(spell)) return;
        auto& left = remaining[spell->GetFormID()];
        if (effect.duration > 0) left = std::max(left, static_cast<double>(effect.duration - effect.elapsedSeconds));
    });
    std::vector<std::uint32_t> active;
    for (const auto& [id, left] : remaining) {
        active.push_back(id);
        snapshot.push_back({NameOf(RE::TESForm::GetFormByID<RE::SpellItem>(id)), left});
    }
    Courses(player, active);
    const bool risk = settings.warnings && RiskNow(player);
    std::lock_guard lock(statusMutex);
    atRisk = risk;
    timers = settings.timers ? std::move(snapshot) : std::vector<Status>{};
}

// Diseases that act on any hit the player takes (Weeping Sores, Shell Shock, Glowing Pustules).
void HitSymptoms(RE::PlayerCharacter& player, unsigned count)
{
    if (!count || !installed || !loaded || !settings.enabled) return;
    std::unordered_set<const RE::SpellItem*> carried;
    ForEachEffect(player, [&](const RE::ActiveEffect& effect) {
        const auto* spell = effect.spell ? effect.spell->As<RE::SpellItem>() : nullptr;
        if (const auto found = spell ? diseaseInfo.find(spell) : diseaseInfo.end(); found != diseaseInfo.end() && !found->second.onHit.empty())
            carried.insert(spell);
    });
    for (const auto* spell : carried) {
        for (const auto& hit : diseaseInfo.at(spell).onHit) {
            if (hit.dispel) Dispatch(player, "DispelSpell", *hit.spell);
            for (unsigned i = 0; i < (hit.dispel ? 1 : std::min(count, kMaxHitSymptoms)); ++i) Cast(*hit.spell, player);
        }
    }
}

void MeleeHits(RE::PlayerCharacter& player, unsigned count)
{
    if (!count || !tequila || !tequilaEffect || !HasEffect(player, tequilaEffect)) return;
    for (const auto& [id, magnitude] : tequila->magnitudes) {
        const auto vector = vectors.find(RE::TESForm::GetFormByID<RE::EffectSetting>(id));
        if (vector == vectors.end()) continue;
        for (unsigned i = 0; i < std::min(count, kMaxHitSymptoms); ++i)
            Expose(player, vector->second.kind, magnitude, 0, vector->second.diseases, {});
    }
}

// The FO4 player doesn't carry SURV_ScaleDiseaseDuration, so it gets it once per load.
void EnsureDurationPerk(RE::PlayerCharacter& player)
{
    if (durationPerkChecked || !durationPerk) return;
    durationPerkChecked = true;
    if (HasPerk(player, durationPerk)) return;
    player.AddPerk(durationPerk);
    spdlog::info("diseases: added SURV_ScaleDiseaseDuration to the player");
}

void Drain(RE::PlayerCharacter& player)
{
    std::vector<std::uint32_t> items, hitters, beds, loads, applied;
    unsigned playerHits{}, meleeHits{};
    const auto now = Clock::now();
    {
        std::lock_guard lock(queueMutex);
        playerHits = std::exchange(pendingPlayerHits, 0U);
        meleeHits = std::exchange(pendingMeleeHits, 0U);
        items.swap(pendingItems);
        hitters.swap(pendingHits);
        beds.swap(pendingBeds);
        for (auto next = pendingLoads.begin(); next != pendingLoads.end() && loads.size() < kLoadsPerTick;) {
            loads.push_back(*next);
            next = pendingLoads.erase(next);
        }
        std::erase_if(pendingEffects, [&](const auto& row) {
            if (now - row.second < kEffectGrace) return false;
            applied.push_back(row.first);
            return true;
        });
    }
    for (const auto id : items) if (auto* item = RE::TESForm::GetFormByID<RE::AlchemyItem>(id)) Consumed(player, *item);
    std::erase_if(consumedEffects, [&](const auto& row) { return now - row.second > kConsumedWindow; });
    std::erase_if(applied, [&](std::uint32_t id) {
        return std::ranges::any_of(consumedEffects, [&](const auto& row) { return row.first == id; });
    });
    if (!applied.empty()) Applied(player, applied);
    HitSymptoms(player, playerHits);
    MeleeHits(player, meleeHits);
    for (const auto id : hitters) if (auto* attacker = RE::TESForm::GetFormByID<RE::Actor>(id)) Hit(player, *attacker);
    for (const auto id : beds) if (auto* bed = RE::TESForm::GetFormByID<RE::TESObjectREFR>(id)) Slept(player, *bed);
    for (const auto id : loads) if (auto* actor = RE::TESForm::GetFormByID<RE::Actor>(id); actor && actor->Get3D()) MarkCarrier(*actor);
}

void Update(RE::PlayerCharacter* player, float delta)
{
    std::lock_guard lock(mutex);
    if (!loaded || !player || !std::isfinite(delta) || delta < 0 || delta > 1) return;
    if ((settingsTimer += delta) >= kSettingsInterval) { settingsTimer = 0; ReloadSettings(); }
    EnsureDurationPerk(*player);
    Drain(*player);
    if (const auto* ui = RE::UI::GetSingleton(); ui && ui->menuMode) return;
    state.clock += delta;
    if ((surveyTimer += delta) >= kSurveyInterval) { surveyTimer = 0; Survey(*player); }
    if (!Active(*player)) { waterExposure = {}; hazardExposure.clear(); return; }
    Water(*player, delta);
    Hazards(*player, delta);
}

template <class T> void Queue(std::vector<T>& queue, T value)
{
    std::lock_guard lock(queueMutex);
    if (queue.size() < kMaxPending) queue.push_back(std::move(value));
}

bool IsPlayer(const RE::TESObjectREFR* ref) { return ref && ref == RE::PlayerCharacter::GetSingleton(); }

class EquipSink final : public RE::BSTEventSink<RE::TESEquipEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESEquipEvent& event, RE::BSTEventSource<RE::TESEquipEvent>*) override
    {
        if (event.equipped && IsPlayer(event.actor.get())) {
            const auto* form = RE::TESForm::GetFormByID(event.baseObject);
            if (form && form->Is(RE::AlchemyItem::FORM_ID)) Queue(pendingItems, event.baseObject);
        }
        return RE::BSEventNotifyControl::kContinue;
    }
};

class EffectSink final : public RE::BSTEventSink<RE::TESMagicEffectApplyEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESMagicEffectApplyEvent& event, RE::BSTEventSource<RE::TESMagicEffectApplyEvent>*) override
    {
        if (!IsPlayer(event.target.get())) return RE::BSEventNotifyControl::kContinue;
        const auto* setting = RE::TESForm::GetFormByID<RE::EffectSetting>(event.magicEffectFormID);
        if (setting && (vectors.contains(setting) || cures.contains(setting) || addictionCures.contains(setting) || trapRows.contains(setting)))
            Queue(pendingEffects, std::pair{event.magicEffectFormID, Clock::now()});
        return RE::BSEventNotifyControl::kContinue;
    }
};

class HitSink final : public RE::BSTEventSink<RE::TESHitEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESHitEvent& event, RE::BSTEventSource<RE::TESHitEvent>*) override
    {
        if (!IsPlayer(event.target.get())) {
            const bool melee = event.usesHitData && event.hitData.flags.any(RE::HitData::Flag::kMeleeAttack) &&
                               event.hitData.flags.none(RE::HitData::Flag::kBash, RE::HitData::Flag::kTimedBash);
            if (melee && IsPlayer(event.cause.get()) && event.target && event.target->As<RE::Actor>()) {
                std::lock_guard lock(queueMutex);
                if (pendingMeleeHits < kMaxPending) ++pendingMeleeHits;
            }
            return RE::BSEventNotifyControl::kContinue;
        }
        {
            std::lock_guard lock(queueMutex);
            if (pendingPlayerHits < kMaxPending) ++pendingPlayerHits;
        }
        auto* cause = event.cause.get();
        if (cause && !IsPlayer(cause) && cause->As<RE::Actor>()) Queue(pendingHits, cause->GetFormID());
        return RE::BSEventNotifyControl::kContinue;
    }
};

class SleepSink final : public RE::BSTEventSink<RE::TESSleepStopEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESSleepStopEvent& event, RE::BSTEventSource<RE::TESSleepStopEvent>*) override
    {
        if (const auto* bed = event.bedRef.get()) Queue(pendingBeds, bed->GetFormID());
        return RE::BSEventNotifyControl::kContinue;
    }
};

class LoadSink final : public RE::BSTEventSink<RE::TESObjectLoadedEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESObjectLoadedEvent& event, RE::BSTEventSource<RE::TESObjectLoadedEvent>*) override
    {
        if (!event.loaded || carrierTypes.empty()) return RE::BSEventNotifyControl::kContinue;
        const auto* form = RE::TESForm::GetFormByID(event.formID);
        if (!form || !form->Is(RE::Actor::FORM_ID)) return RE::BSEventNotifyControl::kContinue;
        std::lock_guard lock(queueMutex);
        if (pendingLoads.size() < kMaxPendingLoads) pendingLoads.insert(event.formID);
        return RE::BSEventNotifyControl::kContinue;
    }
};
}

void Install()
{
    std::lock_guard lock(mutex);
    if (installed) return;
    try {
        LoadCatalog();
    } catch (const std::exception& error) {
        spdlog::warn("diseases disabled: {}", error.what());
        return;
    }
    if (diseaseInfo.empty()) { spdlog::warn("diseases disabled: no disease spells resolved"); return; }
    IndexSpellCarriers();
    IndexPreventionAliases();
    hungerValue = forms::LookupForm<RE::ActorValueInfo>(0x01C5E6, "SeventySix.esm");  // SURV_Hunger
    thirstValue = forms::LookupForm<RE::ActorValueInfo>(0x01C5E8, "SeventySix.esm");  // SURV_Thirst
    survivalRule = forms::LookupForm<RE::TESGlobal>(0x00088A, "Fallout4.esm");        // HC_Rule_DiseaseEffects
    fo4FoodStandard = forms::LookupForm<RE::BGSKeyword>(0x000899, "Fallout4.esm");    // HC_DiseaseRisk_FoodStandard
    fo4FoodHigh = forms::LookupForm<RE::BGSKeyword>(0x00089A, "Fallout4.esm");        // HC_DiseaseRisk_FoodHigh
    fo4SleepingBag = forms::LookupForm<RE::BGSKeyword>(0x000816, "Fallout4.esm");     // HC_ObjType_SleepingBag
    durationPerk = forms::LookupForm<RE::BGSPerk>(kDurationPerk, "SeventySix.esm");
    backwoodsmanPerk = forms::LookupForm<RE::BGSPerk>(kBackwoodsmanPerk, "SeventySix.esm");
    foodType = forms::LookupForm<RE::BGSKeyword>(0x055ECC, "Fallout4.esm");   // ObjectTypeFood
    drinkType = forms::LookupForm<RE::BGSKeyword>(0x0F4AEC, "Fallout4.esm");  // ObjectTypeDrink
    tequilaEffect = forms::LookupForm<RE::EffectSetting>(kTequilaEffect, "SeventySix.esm");
    if (const auto* spell = forms::LookupForm<RE::SpellItem>(kTequilaSpell, "SeventySix.esm")) {
        const auto found = std::ranges::find_if(spellCarriers, [&](const SpellCarrier& row) { return row.ids.id == spell->GetFormID(); });
        if (found != spellCarriers.end() && foodVector) tequila = &*found;
    }
    ReloadSettings();
    using EquipSource = RE::BSTEventSource<RE::TESEquipEvent>* (*)();
    static REL::Relocation<EquipSource> equipSource{RE::ID::TESEquipEvent::GetEventSource};
    auto* equips = equipSource();
    auto* effects = RE::TESMagicEffectApplyEvent::GetEventSource();
    auto* hitEvents = RE::TESHitEvent::GetEventSource();
    auto* sleeps = RE::TESSleepStopEvent::GetEventSource();
    auto* loads = RE::TESObjectLoadedEvent::GetEventSource();
    if (!equips || !effects || !hitEvents || !sleeps || !loads) { spdlog::error("diseases disabled: event sources unavailable"); return; }
    static EquipSink equipSink;
    static EffectSink effectSink;
    static HitSink hitSink;
    static SleepSink sleepSink;
    static LoadSink loadSink;
    equips->RegisterSink(&equipSink);
    effects->RegisterSink(&effectSink);
    hitEvents->RegisterSink(&hitSink);
    sleeps->RegisterSink(&sleepSink);
    loads->RegisterSink(&loadSink);
    fusionframework::player::OnUpdate(370, Update);
    installed = true;
    spdlog::info("diseases: {} diseases, {} vectors, {} spell carriers, {} water/{} bed/{} hazard/{} trap rows, {} hit rows, "
        "{} carrier types, {} cures, {} addiction cures, {} triggers, {} severity rows", diseaseInfo.size(), vectors.size(), spellCarriers.size(), waterRows.size(),
        bedRows.size(), hazardRows.size(), trapRows.size(), hits.size(), carrierTypes.size(), cures.size(), addictionCures.size(),
        triggers.size(), locationSeverity.size());
}

void BeforeLoad()
{
    std::lock_guard lock(mutex);
    loaded = false;
    std::lock_guard queue(queueMutex);
    pendingItems.clear(); pendingEffects.clear(); pendingHits.clear(); pendingBeds.clear(); pendingLoads.clear();
    pendingPlayerHits = 0;
    pendingMeleeHits = 0;
}

void OnGameLoaded()
{
    std::lock_guard lock(mutex);
    loaded = installed;
    consumedEffects.clear();
    waterExposure = {};
    hazardExposure.clear();
    settingsTimer = kSettingsInterval;
    surveyTimer = 0;
    courses.clear();
    contracted.clear();
    adoptCourses = true;
    durationPerkChecked = false;
    std::lock_guard status(statusMutex);
    atRisk = false;
    timers.clear();
}

void Save(const F4SE::SerializationInterface* serial)
{
    std::lock_guard lock(mutex);
    if (!serial->OpenRecord(kSaveTag, State::kVersion)) return;
    const auto bytes = state.Encode();
    serial->WriteRecordData(bytes.data(), static_cast<std::uint32_t>(bytes.size()));
}

bool LoadRecord(const F4SE::SerializationInterface* serial, std::uint32_t type, std::uint32_t version, std::uint32_t length)
{
    if (type != kSaveTag) return false;
    if (version < 1 || version > State::kVersion || length > State::kMaxBytes) { spdlog::error("diseases: unsupported co-save record"); return true; }
    std::vector<std::uint8_t> bytes(length);
    if (length && serial->ReadRecordData(bytes.data(), length) != length) return true;
    auto decoded = State::Decode(bytes, [&](std::uint32_t id) { return serial->ResolveFormID(id).value_or(0); }, version);
    if (!decoded) { spdlog::error("diseases: corrupt co-save record"); return true; }
    std::lock_guard lock(mutex);
    state = std::move(*decoded);
    return true;
}

void Revert()
{
    std::lock_guard lock(mutex);
    state = {};
}

bool AtRisk() { return atRisk; }

unsigned AddictionCount(RE::PlayerCharacter& player) { return static_cast<unsigned>(Addictions(player).size()); }

std::vector<Status> Timers()
{
    std::lock_guard lock(statusMutex);
    return timers;
}
}
