#pragma once

#include <algorithm>
#include <cstdint>
#include <optional>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <vector>

// FO76 benches switch between Craft and Modify in one menu. FO4 opens a type-5 bench in the
// recipe list (CookingMenu) and a type-2/7 bench in the modify list (ExamineMenu), so every
// converted bench keeps only one of its two modes. These rules give the other mode back and
// decide which items belong in a bench's modify list.
namespace b21tfa::workbenchmodes {

enum class Mode : std::uint8_t { kCraft, kModify };
enum class ItemKind : std::uint8_t { kOther, kWeapon, kArmor };

inline constexpr std::uint8_t kWeaponsBench = 2;
inline constexpr std::uint8_t kAlchemyBench = 5;
inline constexpr std::uint8_t kArmorBench = 7;

struct Recipe {
    std::uint32_t bench{};
    std::uint32_t created{};
    ItemKind kind{};
    bool moddable{};
    // CookingMenu drops a recipe without a recipe-filter category.
    bool listed{};
};

struct Catalog {
    std::unordered_map<std::uint32_t, std::vector<std::uint32_t>> creationBenches;
    std::unordered_set<std::uint32_t> benchKeywords;
    std::unordered_set<std::uint32_t> craftKeywords;
    std::unordered_set<std::uint32_t> modifyKeywords;
};

struct Modes {
    bool craft{};
    bool modify{};
};

inline Catalog BuildCatalog(std::span<const Recipe> recipes)
{
    Catalog catalog;
    for (const auto& recipe : recipes) {
        if (!recipe.bench || !recipe.created || recipe.kind == ItemKind::kOther) continue;
        auto& benches = catalog.creationBenches[recipe.created];
        if (std::ranges::find(benches, recipe.bench) == benches.end()) benches.push_back(recipe.bench);
        catalog.benchKeywords.insert(recipe.bench);
        if (recipe.listed) catalog.craftKeywords.insert(recipe.bench);
        if (recipe.moddable) catalog.modifyKeywords.insert(recipe.bench);
    }
    return catalog;
}

inline std::optional<Mode> NativeMode(std::uint8_t benchType)
{
    if (benchType == kWeaponsBench || benchType == kArmorBench) return Mode::kModify;
    if (benchType == kAlchemyBench) return Mode::kCraft;
    return std::nullopt;
}

inline bool AnyIn(std::span<const std::uint32_t> keywords, const std::unordered_set<std::uint32_t>& set)
{
    return std::ranges::any_of(keywords, [&](std::uint32_t keyword) { return set.contains(keyword); });
}

inline Modes Available(std::uint8_t benchType, std::span<const std::uint32_t> keywords, const Catalog& catalog)
{
    const auto native = NativeMode(benchType);
    if (!native) return {};
    if (*native == Mode::kCraft) return {true, AnyIn(keywords, catalog.modifyKeywords)};
    return {AnyIn(keywords, catalog.craftKeywords), true};
}

inline bool DualMode(const Modes& modes) { return modes.craft && modes.modify; }

inline std::optional<std::uint32_t> ModifyInventoryFilter(std::uint8_t benchType, const Modes& modes)
{
    if (benchType == kAlchemyBench && DualMode(modes)) return 2u | 4u;
    return std::nullopt;
}

inline bool CraftedHere(std::uint32_t item, std::span<const std::uint32_t> keywords, const Catalog& catalog)
{
    const auto found = catalog.creationBenches.find(item);
    return found != catalog.creationBenches.end() &&
        std::ranges::any_of(found->second,
            [&](std::uint32_t bench) { return std::ranges::find(keywords, bench) != keywords.end(); });
}

// An item is modified where it is crafted, as in FO76. A bench carrying none of the catalog's
// bench keywords is a vanilla FO4 bench and keeps the engine's list untouched.
inline bool ModifyLists(std::uint32_t item, ItemKind kind, std::uint8_t benchType,
    std::span<const std::uint32_t> keywords, const Catalog& catalog)
{
    if (!AnyIn(keywords, catalog.benchKeywords)) return true;
    if (catalog.creationBenches.contains(item)) return CraftedHere(item, keywords, catalog);
    if (kind == ItemKind::kWeapon) return benchType == kWeaponsBench;
    if (kind == ItemKind::kArmor) return benchType == kArmorBench;
    return NativeMode(benchType) == Mode::kModify;
}

struct BenchForm {
    std::uint8_t type{};
    std::vector<std::uint32_t> keywords;
};

using TypeKeywords = std::unordered_map<std::uint8_t, std::unordered_set<std::uint32_t>>;

// FO76's main weapons and armor benches share their FormIDs with FO4's, so the conversion keeps
// FO4's records, which lack the FO76 bench keyword the recipes name. Each weapons or armor bench
// is owed the bench keywords its type carries on the benches the conversion did write.
inline TypeKeywords BenchKeywordsByType(std::span<const BenchForm> benches, const Catalog& catalog)
{
    TypeKeywords result;
    for (const auto& bench : benches) {
        if (NativeMode(bench.type) != Mode::kModify) continue;
        for (const auto keyword : bench.keywords) {
            if (catalog.benchKeywords.contains(keyword)) result[bench.type].insert(keyword);
        }
    }
    return result;
}

inline Mode InitialMode(Mode native, const Modes& modes, bool anythingToModify)
{
    if (native == Mode::kModify && !anythingToModify && modes.craft) return Mode::kCraft;
    return native;
}
}
