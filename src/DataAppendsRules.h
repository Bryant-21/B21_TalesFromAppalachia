#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

// Form edits applied in memory at data load, replacing the Tales quests that wrote them into saves.
namespace b21tfa::dataappends {
struct FormKey {
    std::string_view plugin;
    std::uint32_t id;
};

// A form appended to a form list's base array. The engine treats only the trailing scriptAddedFormCount entries as
// script-added, and BGSListForm::LoadGame skips a saved form the list already holds, so a save never carries it.
struct ListAppend {
    FormKey list;
    FormKey form;
};

// A leveled entry with chance none 0 and no extra data, like LeveledItem.AddForm.
struct LeveledAppend {
    FormKey list;
    FormKey form;
    std::uint16_t level;
    std::uint16_t count;
};

// Both directions of a faction pair as FACT XNAM combat reactions: 0 neutral, 1 enemy, 2 ally, 3 friend.
struct FactionPair {
    FormKey first;
    FormKey second;
    std::int8_t firstToSecond;
    std::int8_t secondToFirst;
};

inline constexpr ListAppend kWorkshopMenuRoot{{"Fallout4.esm", 0x106DA2}, {"B21_TalesFromAppalachia.esm", 0x000805}};

struct LeveledEntry {
    std::uint32_t form{};
    std::uint16_t level{};
    std::uint16_t count{};
    friend bool operator==(const LeveledEntry&, const LeveledEntry&) = default;
};

// Indices of the script-added entries to keep: a save made with the retired LegendaryLootInject quest restores its
// AddForm copies on load, on top of the native entries, and those copies would double their weight.
inline std::vector<std::size_t> ScriptAddedToKeep(std::span<const LeveledEntry> scriptAdded,
    std::span<const LeveledEntry> native)
{
    std::vector<std::size_t> keep;
    for (std::size_t i = 0; i < scriptAdded.size(); ++i)
        if (std::ranges::find(native, scriptAdded[i]) == native.end()) keep.push_back(i);
    return keep;
}
}
