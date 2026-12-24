#include "pch.h"
#include "PerkCardPassives.h"
#include "PerkCardPassivesRules.h"
#include "PerkCards.h"
#include "PerkVaultBoy.h"
#include "FormLookup.h"
#include "CombatPerkStacks.h"
#include "PerkCardCombat.h"
#include <fstream>
#include <atomic>
#include <chrono>
#include <mutex>
#include <nlohmann/json.hpp>

namespace b21tfa::perkpassives {
namespace {
using Json = nlohmann::json;
std::recursive_mutex mutex;
Curves curves;
Modifiers applied{};
bool installed{}, loaded{}, validSave{true}, seenRecord{};
std::atomic_uint16_t readyBindings{};
float refreshSeconds{};
// Nerd Rage's popup shows when it switches on; the first refresh after a load only records the state.
bool nerdRaging{}, nerdRageKnown{};
float junkCached{};
std::chrono::steady_clock::time_point junkCounted{};
std::vector<std::pair<std::uint32_t, std::vector<std::uint8_t>>> preserved;
struct Binding {
    const char* key;
    unsigned id;
    const char* spell;
    const char* curve;
    const char* input;
    bool requiresHealthy{};
    RE::BGSPerk* perk{};
    std::vector<RE::BGSPerkEntry*> original;
};
std::array<Binding, 13> bindings{{
    {"00BB40:SeventySix.esm", 0x04A0CF, "04A0D3:SeventySix.esm", "7AC883:SeventySix.esm", "c4020000"},
    {"03EB3B:SeventySix.esm", 0x04C926, "7AC998:SeventySix.esm", "7AC996:SeventySix.esm", "c6020000"},
    {"3E21EC:SeventySix.esm", 0x3E21E6, "3E21E7:SeventySix.esm", "7AE37D:SeventySix.esm", "94030000"},
    {"0907CF:SeventySix.esm", 0x04B24E, "04B252:SeventySix.esm", "7C776E:SeventySix.esm", "c2020000"},
    {"242E66:SeventySix.esm", 0x242E59, "242E5A:SeventySix.esm", "7BC53F:SeventySix.esm", "c2020000"},
    {"3701C5:SeventySix.esm", 0x0CA99D, "0CA9A0:SeventySix.esm", "7C97E5:SeventySix.esm", "c3020000"},
    {"3701C6:SeventySix.esm", 0x1D2479, "1FA241:SeventySix.esm", "7BC227:SeventySix.esm", "c4020000"},
    {"1870F2:SeventySix.esm", 0x185A2D, "185A3C:SeventySix.esm", "79BB9D:SeventySix.esm", "c4020000", true},
    {"2BA546:SeventySix.esm", 0x18712E, "187158:SeventySix.esm", "79BB9F:SeventySix.esm", "c4020000", true},
    {"2BA564:SeventySix.esm", 0x2BA547, "2BA548:SeventySix.esm", "79BB9E:SeventySix.esm", "c4020000", true},
    {"0907E9:SeventySix.esm", 0x0814FB, "7B3F0D:SeventySix.esm", "7B3F0B:SeventySix.esm", "c6020000"},
    {"25A7A0:SeventySix.esm", 0x04A0B9, "04C47E:SeventySix.esm", "7C280D:SeventySix.esm", "c4020000"},
    {"25A22F:SeventySix.esm", 0x04D886, "04D884:SeventySix.esm", "829439:SeventySix.esm", "92030000"}}};
RE::BGSKeyword *diseaseKeyword{}, *diseaseKeyword4{};
std::array<RE::BGSKeyword*, 5> armorKeywords{};

// BGSEntryPointPerkEntry/FunctionDataOneValue.
struct FunctionData {
    std::uintptr_t* vtable;
    RE::BGSPerk* parent;
    std::uint16_t id;
    std::uint8_t padding[6];
    float value;
    std::uint32_t padding2;
};
struct HealingEntry {
    std::uintptr_t* vtable;
    std::uint8_t rank, priority, padding[6];
    std::uint8_t entryPoint, function, conditionCount, padding2[5];
    FunctionData* data;
    RE::TESCondition* conditions;
    RE::BGSPerk* parent;
};
static_assert(sizeof(FunctionData) == 0x20 && offsetof(FunctionData, value) == 0x18);
static_assert(sizeof(HealingEntry) == 0x30 && offsetof(HealingEntry, data) == 0x18);
HealingEntry *healing{}, *radaway{};

bool ReadCurve(const Json& catalog, const char* key, std::vector<itemrules::CurvePoint>& points)
{
    const auto& record = catalog.at("effect_records").at(key);
    if (record.at("signature") != "CURV") return false;
    for (const auto& point : record.at("curve").at("curve")) points.push_back({point.at("x"), point.at("y")});
    if (!itemrules::SampleCurve(points, 1)) return false;
    for (const auto& point : points) if (point.value < 0 || point.value > 10000) return false;
    return true;
}

bool ValidSpell(const Json& catalog, const Binding& binding)
{
    const auto& record = catalog.at("effect_records").at(binding.spell);
    if (record.at("signature") != "SPEL") return false;
    if (std::string_view(binding.key) == "25A22F:SeventySix.esm") {
        std::vector<std::string> effects, tables, inputs, magnitudes;
        for (const auto& field : record.at("fields")) {
            const auto signature = field.at("signature").get<std::string>();
            const auto hex = field.at("hex").get<std::string>();
            if (signature == "EFID") effects.push_back(hex);
            if (signature == "CVT0") tables.push_back(hex);
            if (signature == "MAGA") inputs.push_back(hex);
            if (signature == "EFIT") magnitudes.push_back(hex);
            if (signature == "CTDA") return false;
        }
        const auto& effect = catalog.at("effect_records").at("43BA22:SeventySix.esm");
        if (effect.at("signature") != "MGEF") return false;
        bool nativeOutput{};
        for (const auto& field : effect.at("fields")) {
            if (field.at("signature") != "DATA") continue;
            const auto hex = field.at("hex").get<std::string>();
            nativeOutput = hex.size() == 320 && hex.substr(136, 16) == "2200000059030000";
        }
        return nativeOutput && effects == std::vector<std::string>{"22ba4300", "b06a4f00"} &&
            tables == std::vector<std::string>{"39948200", "38948200"} &&
            inputs == std::vector<std::string>{"92030000", "92030000"} &&
            magnitudes == std::vector<std::string>(2, "00000000000000000000000000000000");
    }
    unsigned curvesFound{}, inputsFound{}, conditionsFound{};
    const auto id = std::stoul(std::string(binding.curve, 6), nullptr, 16);
    const std::string digits = "0123456789abcdef";
    std::string expectedCurve;
    for (unsigned i = 0; i < 4; ++i) {
        const auto byte = (id >> (8 * i)) & 255;
        expectedCurve += digits[byte >> 4]; expectedCurve += digits[byte & 15];
    }
    for (const auto& field : record.at("fields")) {
        const auto signature = field.at("signature").get<std::string>();
        const auto hex = field.at("hex").get<std::string>();
        if (signature == "CVT0") { if (hex != expectedCurve) return false; ++curvesFound; }
        if (signature == "MAGA") { if (hex != binding.input) return false; ++inputsFound; }
        if (signature == "CTDA") {
            if (!binding.requiresHealthy || hex != "00000000000000006603000041dc3800000000000000000000000000ffffffff") return false;
            ++conditionsFound;
        }
    }
    return curvesFound && inputsFound == curvesFound && (!binding.requiresHealthy || conditionsFound == curvesFound);
}

bool BindBarbarian(const Json& catalog)
{
    const auto& record = catalog.at("effect_records").at("242E59:SeventySix.esm");
    if (record.at("signature") != "PERK") return false;
    std::vector<std::pair<std::string, std::string>> entry;
    bool ordinary{};
    for (const auto& field : record.at("fields")) {
        const auto signature = field.at("signature").get<std::string>();
        const auto hex = field.at("hex").get<std::string>();
        if (signature == "PRKE") ordinary = hex == "0200";
        if (ordinary) entry.emplace_back(signature, hex);
        if (signature == "PRKF") ordinary = false;
    }
    const std::vector<std::pair<std::string, std::string>> expected{
        {"PRKE", "0200"}, {"DATA", "1d030400"}, {"PRKC", "00"},
        {"CTDA", "0000000000000000aa020000a1d80400000000000000000000000000ffffffff"},
        {"CTDA", "0000000000000000aa020000e94a0f00000000000000000000000000ffffffff"},
        {"CTDA", "0000000000000000aa02000069c73300000000000000000000000000ffffffff"},
        {"PRKC", "01"}, {"CTDA", "000000000000803f480000005a2e2400000000000000000000000000ffffffff"},
        {"EPFT", "01"}, {"EPFB", "0000"}, {"EPFD", "00000040"}, {"PRKF", ""}};
    if (entry != expected) return false;
    const std::array keys{"04D8A1:SeventySix.esm", "0F4AE9:SeventySix.esm", "33C769:SeventySix.esm"};
    for (std::size_t i = 0; i < keys.size(); ++i) {
        const auto& target = catalog.at("target_forms").at(keys[i]);
        if (target.is_null() || target.at("signature") != "KYWD") return false;
        const auto id = std::stoul(target.at("object_id").get<std::string>(), nullptr, 16);
        const auto plugin = target.at("plugin").get<std::string>();
        armorKeywords[i] = forms::LookupForm<RE::BGSKeyword>(static_cast<unsigned>(id), plugin.c_str());
    }
    armorKeywords[3] = forms::LookupForm<RE::BGSKeyword>(0x04D8A1, "Fallout4.esm");
    armorKeywords[4] = forms::LookupForm<RE::BGSKeyword>(0x0F4AE9, "Fallout4.esm");
    return std::ranges::all_of(armorKeywords, [](const auto* keyword) { return keyword; });
}

HealingEntry* MakeHealingEntry(RE::BGSPerk* owner, bool radiation = false)
{
    auto* medic = forms::LookupForm<RE::BGSPerk>(0x04C926, "Fallout4.esm");
    const auto keywordID = radiation ? 0x06FA1BU : 0x04C948U;
    auto* keyword = forms::LookupForm<RE::BGSKeyword>(keywordID, "Fallout4.esm");
    auto* converted = forms::LookupForm<RE::BGSKeyword>(keywordID, "SeventySix.esm");
    const auto index = radiation ? 1U : 0U;
    if (!medic || medic->perkEntries.size() <= index || !keyword) return nullptr;
    const auto* source = reinterpret_cast<const HealingEntry*>(medic->perkEntries[index]);
    using Type = std::uint32_t (*)(const void*);
    if (!source || reinterpret_cast<Type>(source->vtable[4])(source) != 2 || source->entryPoint != 29 ||
        source->function != 2 || source->conditionCount != 3 || !source->data || !source->conditions ||
        reinterpret_cast<Type>(source->data->vtable[1])(source->data) != 1) return nullptr;
    const auto* check = source->conditions[1].head;
    if (!check || check->next || check->data.functionData.function != RE::SCRIPT_OUTPUT::kScript_EPMagic_SpellHasKeyword ||
        check->data.functionData.param[0] != keyword || check->data.value != 1 || check->data.condition ||
        check->data.valueIsGlobal || check->data.aliasParams || check->data.packDataParams ||
        check->data.swapsSubjectAndTarget) return nullptr;
    auto* entry = RE::calloc<HealingEntry>(1);
    auto* data = RE::calloc<FunctionData>(1);
    auto* conditions = RE::calloc<RE::TESCondition>(3);
    auto* checks = RE::calloc<RE::TESConditionItem>(converted && converted != keyword ? 2 : 1);
    if (!entry || !data || !conditions || !checks) {
        RE::free(entry); RE::free(data); RE::free(conditions); RE::free(checks); return nullptr;
    }
    *entry = *source;
    *data = *source->data;
    checks[0] = *check;
    checks[0].data.compareOr = 0;
    if (converted && converted != keyword) {
        checks[1] = *check;
        checks[1].data.functionData.param[0] = converted;
        checks[0].next = &checks[1];
        checks[0].data.compareOr = 1;
        checks[1].data.compareOr = 0;
    }
    conditions[1].head = checks;
    entry->rank = 0;
    entry->function = 3;
    entry->data = data;
    entry->conditions = conditions;
    entry->parent = owner;
    data->parent = owner;
    data->value = 1;
    return entry;
}

std::array<RE::ActorValueInfo*, StatCount> Values()
{
    const auto* av = RE::ActorValue::GetSingleton();
    return {av->health, av->damageResistance, av->energyResistance, av->carryWeight,
        av->fireResistance, av->frostResistance, av->poisonResistance, av->actionPoints,
        av->radExposureResistance, av->radIngestionResistance, av->weapReloadSpeedMult, av->apRateMult};
}

bool Unarmored(RE::PlayerCharacter& player)
{
    for (auto* keyword : armorKeywords) {
        RE::TESConditionItem condition{};
        condition.data.value = 1;
        condition.data.functionData.function = RE::SCRIPT_OUTPUT::kScript_WornHasKeyword;
        condition.data.functionData.param[0] = keyword;
        if (condition.IsTrue(&player, &player)) return false;
    }
    return true;
}

bool Diseased(RE::PlayerCharacter& player)
{
    auto* effects = player.GetActiveEffectList();
    if (!effects) return false;
    for (const auto& active : effects->data) {
        if (!active || !active->spell || !active->effect || !active->effect->effectSetting ||
            active->flags.any(RE::ActiveEffect::Flags::kInactive, RE::ActiveEffect::Flags::kDispelled, RE::ActiveEffect::Flags::kWornOff) ||
            (active->duration > 0 && active->elapsedSeconds >= active->duration)) continue;
        const auto* setting = active->effect->effectSetting;
        if (setting->data.archetype == RE::EffectArchetypes::ArchetypeID::kDispel) continue;
        if ((diseaseKeyword && (active->spell->HasKeyword(diseaseKeyword) || setting->HasKeyword(diseaseKeyword))) ||
            (diseaseKeyword4 && setting->HasKeyword(diseaseKeyword4))) return true;
    }
    return false;
}

float CountJunk(RE::PlayerCharacter& player)
{
    if (!player.inventoryList) return 0;
    RE::BSAutoReadLock lock{player.inventoryList->rwLock};
    std::uint64_t count{};
    for (const auto& item : player.inventoryList->data) {
        const auto* misc = item.object ? item.object->As<RE::TESObjectMISC>() : nullptr;
        if (misc && !misc->IsLooseMod() && misc->componentData && !misc->componentData->empty()) count += item.GetCount();
    }
    return static_cast<float>(count);
}

// The inventory walk holds its read lock, so Refresh (every .25 s) repeats it at most once a second.
float JunkCount(RE::PlayerCharacter& player)
{
    const auto now = std::chrono::steady_clock::now();
    if (junkCounted == std::chrono::steady_clock::time_point{} || now - junkCounted >= std::chrono::seconds(1)) {
        junkCached = CountJunk(player);
        junkCounted = now;
    }
    return junkCached;
}

bool HasPerk(RE::PlayerCharacter& player, RE::BGSPerk* perk)
{
    RE::TESConditionItem condition{};
    condition.data.value = 1;
    condition.data.functionData.function = RE::SCRIPT_OUTPUT::kScript_HasPerk;
    condition.data.functionData.param[0] = perk;
    return condition.IsTrue(&player, &player);
}

void MigrateAbilities(RE::PlayerCharacter& player)
{
    using Type = std::uint32_t (*)(const void*);
    using Remove = void (*)(const void*, RE::Actor*);
    for (const auto& binding : bindings) {
        if (!binding.perk) continue;
        for (const auto* entry : binding.original) {
            if (!entry) continue;
            const auto* table = *reinterpret_cast<std::uintptr_t* const*>(entry);
            // The removed converted abilities can survive in an existing save's spell list.
            if (reinterpret_cast<Type>(table[4])(entry) == 1)
                reinterpret_cast<Remove>(table[12])(entry, &player);
        }
        if (!HasPerk(player, binding.perk)) continue;
        const auto rank = player.GetPerkRank(binding.perk);
        player.RemovePerk(binding.perk);
        player.AddPerk(binding.perk, rank);
    }
}

void Refresh(RE::PlayerCharacter& player, const std::map<std::string, std::uint8_t>& ranks, float reloadSpeed)
{
    const auto has = [&](std::size_t index) {
        const auto found = ranks.find(bindings[index].key);
        return bindings[index].perk && found != ranks.end() && found->second == 1;
    };
    const auto* av = RE::ActorValue::GetSingleton();
    const auto maximumHealth = player.GetPermanentActorValue(*av->health) +
        player.GetModifier(RE::ACTOR_VALUE_MODIFIER::kTemporary, *av->health);
    const auto healthRatio = maximumHealth > 0 ? player.GetActorValue(*av->health) / maximumHealth : 1;
    auto bonuses = Calculate(curves, {has(0), has(1), has(2), has(3), has(4), has(5), has(6), has(7), has(8), has(9), has(10), has(11), has(12)},
        player.GetActorValue(*av->endurance), player.GetActorValue(*av->intelligence),
        player.GetActorValue(*av->luck), has(2) ? JunkCount(player) : 0,
        player.GetActorValue(*av->strength), player.GetActorValue(*av->perception),
        (has(7) || has(8) || has(9)) && Diseased(player), has(4) && Unarmored(player), healthRatio);
    const bool raging = has(12) && itemrules::SampleCurve(curves.nerdRage, healthRatio).value_or(0) > 0;
    if (raging && nerdRageKnown && !nerdRaging) perkvaultboy::Show("NerdRage");
    nerdRaging = raging;
    nerdRageKnown = true;
    bonuses.modifiers[ReloadSpeed] = reloadSpeed;
    if (!ValidModifiers(bonuses.modifiers) || !std::isfinite(bonuses.stimpak) || bonuses.stimpak < 1 ||
        !std::isfinite(bonuses.radaway) || bonuses.radaway < 1) return;
    const auto values = Values();
    Reconcile(applied, bonuses.modifiers, [&](std::size_t stat, float delta) {
        player.ModActorValue(RE::ACTOR_VALUE_MODIFIER::kTemporary, *values[stat], delta);
    });
    if (healing) healing->data->value = bonuses.stimpak;
    if (radaway) radaway->data->value = bonuses.radaway;
}
}

void Install()
{
    std::lock_guard lock(mutex);
    if (installed) return;
    installed = true;
    Json catalog;
    try {
        catalog = perkcards::CatalogJson();
        if (catalog.is_null()) return;
    } catch (const std::exception& error) {
        spdlog::error("perk card passives: cannot read generated catalog: {}", error.what()); return;
    }
    diseaseKeyword = forms::LookupForm<RE::BGSKeyword>(0x38DC41, "SeventySix.esm");
    diseaseKeyword4 = forms::LookupForm<RE::BGSKeyword>(0x00087C, "Fallout4.esm");
    const std::array<std::vector<itemrules::CurvePoint>*, 13> destinations{&curves.lifeGiver, &curves.firstAid,
        &curves.junkCount, &curves.strongBack, &curves.barbarian, &curves.refractor, &curves.radResistant,
        &curves.ironStomach, &curves.naturalResistance, &curves.thirstQuencher, &curves.pharmacist, &curves.leadBelly, &curves.nerdRage};
    for (std::size_t i = 0; i < bindings.size(); ++i) {
        auto& binding = bindings[i];
        try {
            const bool ready = ValidSpell(catalog, binding) && ReadCurve(catalog, binding.curve, *destinations[i]) &&
                (i != 2 || ReadCurve(catalog, "7AE37E:SeventySix.esm", curves.junkLuck)) &&
                (i != 4 || BindBarbarian(catalog)) &&
                (!binding.requiresHealthy || (diseaseKeyword && diseaseKeyword4));
            if (!ready) throw std::runtime_error("invalid source curve");
            auto* perk = forms::LookupForm<RE::BGSPerk>(binding.id, "SeventySix.esm");
            if (!perk) throw std::runtime_error("missing converted PERK");
            if (i == 1 || i == 10) {
                auto* entry = MakeHealingEntry(perk, i == 10);
                if (!entry) throw std::runtime_error("native healing entry template unavailable");
                if (i == 1) healing = entry; else radaway = entry;
            }
            binding.perk = perk;
            binding.original.assign(perk->perkEntries.begin(), perk->perkEntries.end());
            perk->perkEntries.clear();
            if (i == 1) perk->perkEntries.push_back(reinterpret_cast<RE::BGSPerkEntry*>(healing));
            if (i == 10) perk->perkEntries.push_back(reinterpret_cast<RE::BGSPerkEntry*>(radaway));
            readyBindings.fetch_or(static_cast<std::uint16_t>(1U << i), std::memory_order_release);
            spdlog::info("perk card passives: source-curve adapter ready for {}", binding.key);
        } catch (const std::exception& error) {
            spdlog::warn("perk card passives: {} unavailable: {}", binding.key, error.what());
        }
    }
}

bool SupportsCard(std::string_view key)
{
    const auto ready = readyBindings.load(std::memory_order_acquire);
    for (std::size_t i = 0; i < bindings.size(); ++i)
        if (key == bindings[i].key) return (ready & (1U << i)) != 0 &&
            (i != 12 || perkcombat::Supports(key));
    return false;
}

void BeforeLoad()
{
    std::lock_guard lock(mutex);
    loaded = false; refreshSeconds = 0; nerdRageKnown = false; junkCounted = {};
    if (healing) healing->data->value = 1;
    if (radaway) radaway->data->value = 1;
}

void OnGameLoaded()
{
    const auto ranks = perkcards::EffectiveCardRanks();
    const auto reloadSpeed = combatperks::ReloadSpeedBonus();
    std::lock_guard lock(mutex);
    auto* player = RE::PlayerCharacter::GetSingleton();
    loaded = installed && validSave && player;
    if (!loaded) return;
    MigrateAbilities(*player);
    Refresh(*player, ranks, reloadSpeed);
}

void Update(RE::PlayerCharacter* player, float delta)
{
    {
        std::lock_guard lock(mutex);
        if (!loaded || !validSave || !player || !std::isfinite(delta) || delta <= 0 || delta > 1) return;
        refreshSeconds -= delta;
        if (refreshSeconds > 0) return;
    }
    const auto ranks = perkcards::EffectiveCardRanksShared();
    const auto reloadSpeed = combatperks::ReloadSpeedBonus();
    std::lock_guard lock(mutex);
    if (!loaded || !validSave) return;
    Refresh(*player, *ranks, reloadSpeed);
    refreshSeconds = .25F;
}

void Revert()
{
    std::lock_guard lock(mutex);
    BeforeLoad(); applied = {}; validSave = true; seenRecord = false; preserved.clear();
}

void Save(const F4SE::SerializationInterface* serial)
{
    std::lock_guard lock(mutex);
    if (!validSave) {
        for (const auto& [version, bytes] : preserved)
            if (serial->OpenRecord(kSaveTag, version)) serial->WriteRecordData(bytes.data(), static_cast<std::uint32_t>(bytes.size()));
        return;
    }
    if (!serial->OpenRecord(kSaveTag, 2) || !serial->WriteRecordData(applied.data(), sizeof(applied)))
        spdlog::error("perk card passives: could not save applied modifiers");
}

bool LoadRecord(const F4SE::SerializationInterface* serial, std::uint32_t type,
    std::uint32_t version, std::uint32_t length)
{
    if (type != kSaveTag) return false;
    std::lock_guard lock(mutex);
    std::vector<std::uint8_t> bytes(length);
    const auto read = serial->ReadRecordData(bytes.data(), length);
    preserved.emplace_back(version, bytes);
    Modifiers next{};
    const bool valid = !seenRecord && read == length && ((version == 2 && length == sizeof(next)) ||
        (version == 1 && length == sizeof(float) * ActionPointRate));
    seenRecord = true;
    if (valid) std::memcpy(next.data(), bytes.data(), length);
    if (!valid || !ValidModifiers(next)) {
        validSave = false;
        spdlog::error("perk card passives: applied modifiers preserved and disabled; invalid co-save record");
    } else if (validSave) applied = next;
    return true;
}
}
