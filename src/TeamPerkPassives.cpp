#include "pch.h"
#include "TeamPerkPassives.h"
#include "TeamPerkPassiveRules.h"
#include "Teams.h"
#include "FormLookup.h"
#include "PerkCards.h"
#include "PlayerGhoul.h"
#include <fstream>
#include <atomic>
#include <mutex>
#include <nlohmann/json.hpp>

namespace b21tfa::teamperks {
namespace {
using Json = nlohmann::json;
std::recursive_mutex mutex;
Curves curves;
Modifiers applied{};
Bonuses bonuses;
std::atomic<bool> installed{};
bool loaded{}, validSave{true}, seenRecord{};
float refreshSeconds{};
std::vector<std::pair<std::uint32_t, std::vector<std::uint8_t>>> preserved;
struct Binding {
    std::uint32_t id;
    RE::BGSPerk* perk{};
    std::vector<RE::BGSPerkEntry*> original;
};
std::array<Binding, 11> bindings{{{0x1D2461}, {0x310BF5}, {0x323F92}, {0x323F94},
    {0x38AB94}, {0x38AB95}, {0x3896E8}, {0x1D246B}, {0x797E45}, {0x797E61}, {0x797E3C}}};

// BGSEntryPointPerkEntry/FunctionDataOneValue.
struct FunctionData {
    std::uintptr_t* vtable;
    RE::BGSPerk* parent;
    std::uint16_t id;
    std::uint8_t padding[6];
    float value;
    std::uint32_t padding2;
};
struct ExperienceEntry {
    std::uintptr_t* vtable;
    std::uint8_t rank, priority, padding[6];
    std::uint8_t entryPoint, function, conditionCount, padding2[5];
    FunctionData* data;
    RE::TESCondition* conditions;
    RE::BGSPerk* parent;
};
static_assert(sizeof(FunctionData) == 0x20 && offsetof(FunctionData, value) == 0x18);
static_assert(sizeof(ExperienceEntry) == 0x30 && offsetof(ExperienceEntry, data) == 0x18);
ExperienceEntry* experience{};

std::array<RE::ActorValueInfo*, StatCount> Values()
{
    const auto* av = RE::ActorValue::GetSingleton();
    return {av->strength, av->perception, av->endurance, av->charisma, av->intelligence, av->agility,
        av->luck, av->damageResistance, av->energyResistance, av->speedMult, av->apRateMult};
}

bool HasPerk(RE::PlayerCharacter& player, RE::BGSPerk* perk)
{
    if (!perk) return false;
    RE::TESConditionItem condition{};
    condition.data.value = 1;
    condition.data.functionData.function = RE::SCRIPT_OUTPUT::kScript_HasPerk;
    condition.data.functionData.param[0] = perk;
    return condition.IsTrue(&player, &player);
}

bool Sprinting(RE::PlayerCharacter& player)
{
    RE::TESConditionItem condition{};
    condition.data.value = 1;
    condition.data.functionData.function = RE::SCRIPT_OUTPUT::kScript_IsSprinting;
    return condition.IsTrue(&player, &player);
}

bool ReadCurves()
{
    try {
        const auto& catalog = perkcards::CatalogJson();
        if (catalog.is_null()) return false;
        const std::array<std::pair<const char*, std::vector<itemrules::CurvePoint>*>, 5> rows{{
            {"7C2818:SeventySix.esm", &curves.inspirational}, {"7BC540:SeventySix.esm", &curves.bodyguards},
            {"7C7788:SeventySix.esm", &curves.healer}, {"7AC881:SeventySix.esm", &curves.loneDamage},
            {"7AC882:SeventySix.esm", &curves.loneAP}}};
        for (const auto& [key, destination] : rows) {
            destination->clear();
            const auto& record = catalog.at("effect_records").at(key);
            if (record.at("signature") != "CURV") return false;
            for (const auto& point : record.at("curve").at("curve")) destination->push_back({point.at("x"), point.at("y")});
            if (!itemrules::SampleCurve(*destination, 1)) return false;
            for (const auto& point : *destination)
                if (point.value < 0 || point.value > 10000 || (destination == &curves.loneDamage && point.value > 1)) return false;
        }
        return true;
    } catch (const std::exception& error) {
        spdlog::error("team perks: cannot read generated CHA curves: {}", error.what());
        return false;
    }
}

ExperienceEntry* MakeExperienceEntry(RE::BGSPerk* owner)
{
    auto* rested = forms::LookupForm<RE::BGSPerk>(0x05C526, "Fallout4.esm");
    if (!rested || rested->perkEntries.size() != 1) return nullptr;
    const auto* source = reinterpret_cast<const ExperienceEntry*>(rested->perkEntries[0]);
    using Type = std::uint32_t (*)(const void*);
    if (!source || reinterpret_cast<Type>(source->vtable[4])(source) != 2 ||
        source->entryPoint != 22 || source->function != 3 || source->conditionCount != 3 || !source->data ||
        reinterpret_cast<Type>(source->data->vtable[1])(source->data) != 1) return nullptr;
    if (source->conditions)
        for (unsigned i = 0; i < source->conditionCount; ++i) if (source->conditions[i].head) return nullptr;
    auto* entry = RE::calloc<ExperienceEntry>(1);
    auto* data = RE::calloc<FunctionData>(1);
    auto* conditions = RE::calloc<RE::TESCondition>(3);
    if (!entry || !data || !conditions) { RE::free(entry); RE::free(data); RE::free(conditions); return nullptr; }
    *entry = *source;
    *data = *source->data;
    entry->rank = 0;
    entry->data = data;
    entry->conditions = conditions;
    entry->parent = owner;
    data->parent = owner;
    data->value = 1;
    return entry;
}

void SetEntries(Binding& binding)
{
    if (!binding.perk) return;
    binding.perk->perkEntries.clear();
    if (&binding == &bindings[0] && experience)
        binding.perk->perkEntries.push_back(reinterpret_cast<RE::BGSPerkEntry*>(experience));
}

void RemoveSourceAbilities(RE::PlayerCharacter& player, const Binding& binding)
{
    using Type = std::uint32_t (*)(const void*);
    using Remove = void (*)(const void*, RE::Actor*);
    for (const auto* entry : binding.original) {
        if (!entry) continue;
        const auto* table = *reinterpret_cast<std::uintptr_t* const*>(entry);
        // BGSPerkEntry: GetType slot 4; RemovePerkEntry(Actor*) slot 12.
        if (reinterpret_cast<Type>(table[4])(entry) == 1)
            reinterpret_cast<Remove>(table[12])(entry, &player);
    }
}

void MigrateAbilities(RE::PlayerCharacter& player)
{
    std::vector<std::pair<RE::BGSPerk*, std::uint8_t>> vanilla;
    for (const auto root : {0x1D2461U, 0x1D246BU}) {
        auto* perk = forms::LookupForm<RE::BGSPerk>(root, "Fallout4.esm");
        for (unsigned guard = 0; perk && guard < 16; ++guard, perk = perk->nextPerk)
            if (HasPerk(player, perk)) vanilla.emplace_back(perk, player.GetPerkRank(perk));
    }
    for (auto& binding : bindings) {
        RemoveSourceAbilities(player, binding);
        if (!HasPerk(player, binding.perk)) continue;
        const auto rank = player.GetPerkRank(binding.perk);
        // Keep the patched entry list during both operations so the XP cache cannot duplicate.
        player.RemovePerk(binding.perk);
        player.AddPerk(binding.perk, rank);
    }
    // Converted Inspirational/Lone Wanderer formerly aliased these vanilla abilities.
    for (const auto& [perk, rank] : vanilla) { player.RemovePerk(perk); player.AddPerk(perk, rank); }
}

Perks ActivePerks()
{
    const auto ranks = perkcards::EffectiveCardRanks();
    const auto rank = [&](const char* key, unsigned maximum) {
        const auto found = ranks.find(key);
        return found != ranks.end() && found->second <= maximum ? unsigned(found->second) : 0U;
    };
    return {rank("08D247:SeventySix.esm", 1) == 1, rank("310BF8:SeventySix.esm", 1) == 1,
        rank("3896EC:SeventySix.esm", 1) == 1, rank("08AD53:SeventySix.esm", 1) == 1,
        rank("323F96:SeventySix.esm", 2), rank("38AB97:SeventySix.esm", 2), rank("797E0A:SeventySix.esm", 3)};
}

void Refresh(RE::PlayerCharacter& player, const Perks& perks)
{
    const auto members = teams::Members();
    const bool ghoulMember = std::ranges::any_of(members, [](const teams::Member& member) { return member.ghoul; });
    const auto values = Values();
    bonuses = Calculate(curves, perks, members.size(), ghoulMember, ghoul::IsGhoul(), Sprinting(player),
        player.GetActorValue(*values[Charisma]) - applied[Charisma]);
    Reconcile(applied, bonuses.modifiers, [&](std::size_t stat, float delta) {
        player.ModActorValue(RE::ACTOR_VALUE_MODIFIER::kTemporary, *values[stat], delta);
    });
    experience->data->value = bonuses.xp;
}
}

void Install()
{
    std::lock_guard lock(mutex);
    if (installed || !ReadCurves()) return;
    for (auto& binding : bindings) {
        binding.perk = forms::LookupForm<RE::BGSPerk>(binding.id, "SeventySix.esm");
        if (!binding.perk) { spdlog::error("team perks: missing converted perk {:06X}", binding.id); return; }
        binding.original.assign(binding.perk->perkEntries.begin(), binding.perk->perkEntries.end());
    }
    experience = MakeExperienceEntry(bindings[0].perk);
    if (!experience) { spdlog::error("team perks: native ModExperience template unavailable"); return; }
    for (auto& binding : bindings) SetEntries(binding);
    installed = true;
    spdlog::info("team perks: source CHA curves and companion passives ready");
}

void BeforeLoad()
{
    std::lock_guard lock(mutex);
    loaded = false; bonuses = {}; refreshSeconds = 0;
    if (experience) experience->data->value = 1;
}

bool SupportsCard(std::string_view key)
{
    if (!installed.load(std::memory_order_acquire)) return false;
    const std::array keys{"08AD53:SeventySix.esm", "08D247:SeventySix.esm", "310BF8:SeventySix.esm",
        "323F96:SeventySix.esm", "38AB97:SeventySix.esm", "3896EC:SeventySix.esm", "797E0A:SeventySix.esm"};
    return std::ranges::any_of(keys, [&](const char* candidate) { return key == candidate; });
}

void OnGameLoaded()
{
    const auto perks = ActivePerks();
    std::lock_guard lock(mutex);
    auto* player = RE::PlayerCharacter::GetSingleton();
    loaded = installed && validSave && player;
    if (!loaded) return;
    MigrateAbilities(*player);
    Refresh(*player, perks);
}

void Update(RE::PlayerCharacter* player, float delta)
{
    const auto perks = ActivePerks();
    std::lock_guard lock(mutex);
    if (!loaded || !validSave || !player || !std::isfinite(delta) || delta <= 0 || delta > 1 || player->IsDead(false)) return;
    const auto* ui = RE::UI::GetSingleton();
    const auto* main = RE::Main::GetSingleton();
    if (!ui || !main || !main->gameActive || main->freezeTime || ui->menuMode || ui->itemMenuMode.load_unchecked()) return;
    refreshSeconds -= delta;
    if (refreshSeconds <= 0) { Refresh(*player, perks); refreshSeconds = .25F; }
    if (bonuses.healing > 0) {
        auto* health = RE::ActorValue::GetSingleton()->health;
        const float maximum = player->GetPermanentActorValue(*health) + player->GetModifier(RE::ACTOR_VALUE_MODIFIER::kTemporary, *health);
        const float missing = maximum - player->GetActorValue(*health);
        if (std::isfinite(missing) && missing > 0) player->RestoreActorValue(*health, std::min(missing, bonuses.healing * delta));
    }
}

float IncomingDamageMultiplier() { std::lock_guard lock(mutex); return loaded && validSave ? bonuses.incomingDamage : 1; }
bool HasActiveBonus()
{
    std::lock_guard lock(mutex);
    return loaded && validSave && (bonuses.xp != 1 || bonuses.incomingDamage != 1 || bonuses.healing > 0 ||
        std::ranges::any_of(applied, [](float value) { return value != 0; }));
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
    if (!serial->OpenRecord(kSaveTag, 1) || !serial->WriteRecordData(applied.data(), sizeof(applied)))
        spdlog::error("team perks: could not save applied modifiers");
}
bool LoadRecord(const F4SE::SerializationInterface* serial, std::uint32_t type, std::uint32_t version, std::uint32_t length)
{
    if (type != kSaveTag) return false;
    std::lock_guard lock(mutex);
    std::vector<std::uint8_t> bytes(length);
    const auto read = serial->ReadRecordData(bytes.data(), length);
    preserved.emplace_back(version, bytes);
    Modifiers next{};
    const bool valid = !seenRecord && version == 1 && length == sizeof(next) && read == length;
    seenRecord = true;
    if (valid) std::memcpy(next.data(), bytes.data(), sizeof(next));
    if (!valid || !ValidModifiers(next)) {
        validSave = false;
        spdlog::error("team perks: applied modifiers preserved and disabled; invalid co-save record");
    } else if (validSave) applied = next;
    return true;
}
}
