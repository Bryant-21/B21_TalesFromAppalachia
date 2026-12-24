#pragma once
#include "FormLookup.h"

#include "FishingRegions.h"
#include "FishingSelection.h"
#include <RE/Fallout.h>

namespace b21tfa::fishing {

struct Bait {
    std::uint32_t sourceID{};
    RE::TESBoundObject* item{};
    std::uint32_t count{};
};

struct Rod {
    Modifiers modifiers;
    RE::BSTSmartPointer<RE::ExtraDataList> extra;
    RE::BGSMod::Attachment::Mod* bobber{};
    std::uint32_t stackID{};
};

struct Environment {
    RE::PlayerCharacter* player{};
    RE::TESWeather* weather{};
    RE::TESWeather* campWeather{};
    std::uint32_t region{};  // CastRegion's region keyword; 0 tests the player's own location keywords
};

class GameData {
public:
    GameData(Catalog catalog, const std::vector<nlohmann::json>& regionLedger);

    template <class T>
    T* Form(std::uint32_t sourceID) const
    {
        const auto* target = catalog_.Target(sourceID);
        auto* form = target ? b21tfa::forms::LookupForm(target->objectID, target->plugin) : nullptr;
        return form ? form->As<T>() : nullptr;
    }

    const Catalog& Rules() const { return catalog_; }
    RE::TESObjectWEAP* FishingRod() const { return rod_; }
    RE::TESFurniture* Furniture() const { return furniture_; }
    std::vector<Bait> InventoryBait(RE::PlayerCharacter& player) const;
    std::optional<Rod> InventoryRod(RE::PlayerCharacter& player) const;
    Modifiers PlayerModifiers(RE::PlayerCharacter& player) const;
    WaterTarget WaterTargetFor(RE::PlayerCharacter& player, RE::TESObjectREFR** surface = nullptr) const;
    std::optional<float> GlobalValue(std::uint32_t sourceID) const;
    std::optional<float> EngineValue(const Condition& condition, const Environment& environment) const;
    bool WeatherHasKeyword(RE::TESWeather* weather, std::uint32_t keyword) const;
    // The FO76 region whose catch lists this cast runs: 0 in FO76's own places, which keep their location keywords
    // and FO76's no-region fallback; elsewhere the ledger's row for the location or worldspace, else a random region.
    std::uint32_t CastRegion(RE::PlayerCharacter& player, Random& random) const;

private:
    Catalog catalog_;
    RE::TESObjectWEAP* rod_{};
    RE::TESFurniture* furniture_{};
    std::vector<std::uint32_t> regions_;
    std::unordered_map<const RE::TESForm*, std::uint32_t> ledger_;
    std::unordered_map<std::uint32_t, std::uint32_t> sourceMods_;
    std::unordered_map<RE::TESWeather*, std::unordered_set<std::uint32_t>> weatherKeywords_;
};

}
