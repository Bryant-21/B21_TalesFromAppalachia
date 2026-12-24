#pragma once

#include <optional>
#include <span>
#include <string>
#include <unordered_map>

#include "LeveledListCatalog.h"

namespace b21tfa::leveled {

RE::TESForm* ResolveKey(const std::string& key);

template <class T>
T* ResolveForm(const std::string& key)
{
    auto* form = ResolveKey(key);
    return form ? form->As<T>() : nullptr;
}

// Who a roll is for. `cell` is the subject's cell, or PlaceAtMe's cell when there is no ref.
struct RollContext {
    RE::TESObjectREFR* subject{};
    RE::TESObjectCELL* cell{};
    RE::TESObjectREFR* target{};
};

class ConditionTable {
public:
    // Builds an FO4 condition item for every native condition a roll of the list can
    // evaluate. False, with a reason, when one can't be built as FO76 authored it.
    bool Compile(const List& list, const Catalog& catalog, std::string& reason);
    bool Passes(std::span<const Condition> conditions, const Catalog& catalog, const RollContext& context) const;
    // ess.placed_locations -> loaded refs and locations. Call once after the catalog loads.
    void ResolvePlacedLocations(const Catalog& catalog);
    // The location 579 tests: the ref's encounter-zone location (the
    // placed actor's location, else its cell's zone), else its editor location; no ref: the cell's.
    RE::BGSLocation* EditorLocation(RE::TESObjectREFR* ref, RE::TESObjectCELL* cell) const;

private:
    struct NativeItem {
        RE::TESConditionItem item{};
        bool needsRef{};
    };

    std::optional<bool> Test(const Condition& condition, const Catalog& catalog, const RollContext& context) const;
    std::optional<float> Provider(const Condition& condition, const Catalog& catalog, const RollContext& context,
        RE::TESObjectREFR* ref) const;

    std::unordered_map<const Condition*, NativeItem> native_;
    std::unordered_map<RE::TESFormID, RE::BGSLocation*> placedLocations_;
    std::unordered_map<std::string, RE::TESFormID> nukeRegions_;  // 849 nuke region key -> runtime FormID
};

}
