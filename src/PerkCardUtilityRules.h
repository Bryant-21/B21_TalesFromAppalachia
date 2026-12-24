#pragma once
#include "ItemRules.h"
#include "PluginCatalogRules.h"
#include "fusionframework/ConditionCatalog.h"
#include <array>
#include <optional>
#include <string_view>

namespace b21tfa::perkutility {
inline constexpr std::string_view HardBargain = "39CF9B:SeventySix.esm";
inline constexpr std::string_view QuickHands = "3E8630:SeventySix.esm";
inline constexpr std::string_view HappyGoLucky = "0907EB:SeventySix.esm";
inline constexpr std::string_view HappyCamper = "3808C5:SeventySix.esm";
inline constexpr std::string_view MysteriousStranger = "3408AD:SeventySix.esm";
inline constexpr std::string_view Woodchucker = "4F9FD3:SeventySix.esm";
inline constexpr std::string_view MysteriousSavior = "39CFA1:SeventySix.esm";

struct SourceEntry {
    unsigned entryPoint{}, function{}, conditionCount{};
    float value{};
    std::vector<itemrules::PerkCondition> conditions;
};

inline std::vector<SourceEntry> ReadEntries(const nlohmann::json& record)
{
    if (record.at("signature") != "PERK") throw std::runtime_error("Utility source is not a PERK");
    std::vector<SourceEntry> result;
    SourceEntry entry;
    bool active{}, hasValue{};
    std::uint8_t tab{};
    for (const auto& saved : record.at("fields")) {
        itemrules::SourceField field{saved.at("signature").get<std::string>(), {}};
        const auto hex = saved.at("hex").get<std::string>();
        if (hex.size() % 2) throw std::runtime_error("Odd utility field hexadecimal length");
        for (std::size_t i = 0; i < hex.size(); i += 2)
            field.bytes.push_back(static_cast<std::uint8_t>(itemrules::ParseHex(std::string_view(hex).substr(i, 2))));
        if (field.signature == "PRKE") {
            active = field.Unsigned(0, 1) == 2;
            entry = {}; hasValue = false; tab = 0;
        } else if (active && field.signature == "DATA") {
            entry.entryPoint = field.Unsigned(0, 1);
            entry.function = field.Unsigned(1, 1);
            entry.conditionCount = field.Unsigned(2, 1);
        } else if (active && field.signature == "PRKC") {
            tab = static_cast<std::uint8_t>(field.Unsigned(0, 1));
        } else if (active && field.signature == "CTDA") {
            entry.conditions.push_back({static_cast<std::uint8_t>(field.Unsigned(0, 1)), tab,
                static_cast<std::uint16_t>(field.Unsigned(8, 2)), field.Unsigned(4),
                field.Unsigned(12), field.Unsigned(16), field.Unsigned(20), field.Unsigned(24)});
        } else if (active && field.signature == "EPFD") {
            entry.value = field.Float(); hasValue = true;
        } else if (field.signature == "PRKF") {
            if (active && hasValue) result.push_back(std::move(entry));
            active = false;
        }
    }
    return result;
}

struct Catalog {
    float barterCharisma{};
    std::vector<std::uint32_t> barterExclusions;
    std::array<float, 3> instantReloadChance{};
    std::array<float, 2> campDrain{1, 1};
    std::array<std::vector<std::uint32_t>, 2> campExclusions;
    std::array<std::array<float, 2>, 3> strangerChance{};
    std::array<std::string, 3> strangerMarkers;
    float woodMultiplier{1};
    std::string woodMarker;
    std::uint32_t woodKeyword{};
    bool woodReady{};
    std::array<float, 3> saviorChance{};
    std::array<std::string, 3> saviorMarkers;
    std::vector<std::uint32_t> vaultLocations;
    bool saviorReady{};
    bool barterReady{}, reloadReady{}, alcoholReady{}, campReady{}, strangerReady{};

    // A card whose source effects are not the expected shape stays unready (and is named in `skipped`); the
    // other utility cards still load.
    static Catalog Read(const nlohmann::json& source, std::vector<std::string>* skipped = nullptr)
    {
        if (catalog::ValueOr(source, "schema_version", 0) != 1) throw std::runtime_error("Unsupported utility catalog");
        Catalog result;
        for (const auto& card : source.at("cards")) {
            const auto key = catalog::ValueOr(card, "key", "");
            if (key != HardBargain && key != QuickHands && key != HappyGoLucky && key != HappyCamper && key != MysteriousStranger && key != Woodchucker && key != MysteriousSavior) continue;
            const auto before = result;
            try {
                const auto& ranks = card.at("ranks");
                if (key == MysteriousSavior) {
                    if (ranks.size() != 3) throw std::runtime_error("Unexpected Savior rank count");
                    for (unsigned rank = 0; rank < ranks.size(); ++rank) {
                        result.saviorMarkers[rank] = ranks[rank].at("source_perk").get<std::string>();
                        const auto entries = ReadEntries(source.at("effect_records").at(result.saviorMarkers[rank]));
                        if (entries.size() != 1) throw std::runtime_error("Unexpected Savior effect count");
                        const auto& entry = entries.front();
                        if (entry.entryPoint != 175 || entry.function != 1 || entry.conditionCount != 1 ||
                            !std::isfinite(entry.value) || entry.value < 0 || entry.value > 1)
                            throw std::runtime_error("Unexpected Savior chance effect");
                        unsigned vault{}, exclusions{};
                        for (const auto& test : entry.conditions) {
                            if (test.tab || test.runOn || test.reference || test.parameter2)
                                throw std::runtime_error("Unsupported Savior subject");
                            if (test.function == 875 && test.flags == 0x20 && test.comparison == 0x3F800000 && test.parameter1 == 0x3F32B1) ++vault;
                            else if (test.function == 448 && !test.flags && !test.comparison && rank < 2) {
                                const auto next = ranks[rank + 1].at("source_perk").get<std::string>();
                                if (test.parameter1 != itemrules::ParseHex(std::string_view(next).substr(0, next.find(':'))))
                                    throw std::runtime_error("Unexpected Savior rank exclusion");
                                ++exclusions;
                            } else throw std::runtime_error("Unsupported Savior predicate");
                        }
                        if (vault != 1 || exclusions != (rank < 2 ? 1U : 0U)) throw std::runtime_error("Missing Savior predicates");
                        result.saviorChance[rank] = entry.value;
                    }
                    const auto& locations = source.at("effect_records").at("3F32B1:SeventySix.esm");
                    if (locations.at("signature") != "CNDF") throw std::runtime_error("Invalid Savior vault predicate");
                    for (const auto& saved : locations.at("fields")) {
                        if (saved.at("signature") != "CTDA") continue;
                        itemrules::SourceField field{"CTDA", {}};
                        const auto hex = saved.at("hex").get<std::string>();
                        for (std::size_t i = 0; i < hex.size(); i += 2)
                            field.bytes.push_back(static_cast<std::uint8_t>(itemrules::ParseHex(std::string_view(hex).substr(i, 2))));
                        if (field.bytes.size() != 32 || field.Unsigned(0, 1) != 1 || field.Unsigned(4) != 0x3F800000 ||
                            field.Unsigned(8, 2) != 359 || field.Unsigned(16) || field.Unsigned(20) || field.Unsigned(24))
                            throw std::runtime_error("Unsupported Savior vault location predicate");
                        result.vaultLocations.push_back(field.Unsigned(12));
                    }
                    if (result.vaultLocations.size() != 5) throw std::runtime_error("Missing Savior vault locations");
                    result.saviorReady = true;
                    continue;
                }
                if (key == Woodchucker) {
                    if (ranks.size() != 1) throw std::runtime_error("Unexpected wood harvest rank count");
                    result.woodMarker = ranks.front().at("source_perk").get<std::string>();
                    const auto entries = ReadEntries(source.at("effect_records").at(result.woodMarker));
                    if (entries.size() != 1) throw std::runtime_error("Unexpected wood harvest effect count");
                    const auto& entry = entries.front();
                    if (entry.entryPoint != 87 || entry.function != 3 || entry.conditionCount != 3 || entry.value != 2 || entry.conditions.size() != 1)
                        throw std::runtime_error("Unexpected wood harvest effect");
                    const auto& test = entry.conditions.front();
                    if (test.tab != 2 || test.function != 560 || test.flags || test.comparison != 0x3F800000 ||
                        test.parameter1 != 0x4F9FD2 || test.parameter2 || test.runOn || test.reference)
                        throw std::runtime_error("Unsupported wood harvest predicate");
                    result.woodKeyword = test.parameter1; result.woodMultiplier = entry.value; result.woodReady = true;
                    continue;
                }
                if (key == HappyGoLucky) {
                    if (ranks.size() != 2) throw std::runtime_error("Unexpected alcohol Luck rank count");
                    for (const auto& row : ranks)
                        if (!ReadEntries(source.at("effect_records").at(row.at("source_perk").get<std::string>())).empty())
                            throw std::runtime_error("Unexpected alcohol Luck perk entries");
                    result.alcoholReady = true;
                    continue;
                }
                if ((key == HardBargain && ranks.size() != 1) || (key == QuickHands && ranks.size() != 3) ||
                    (key == HappyCamper && ranks.size() != 2) || (key == MysteriousStranger && ranks.size() != 3))
                    throw std::runtime_error("Unexpected utility rank count");
                unsigned rank{};
                for (const auto& row : ranks) {
                    const auto entries = ReadEntries(source.at("effect_records").at(row.at("source_perk").get<std::string>()));
                    if (key == MysteriousStranger) {
                        if (entries.size() != 2) throw std::runtime_error("Unexpected Stranger effect count");
                        const auto sourceKey = row.at("source_perk").get<std::string>();
                        const auto markerID = itemrules::ParseHex(std::string_view(sourceKey).substr(0, sourceKey.find(':')));
                        std::array<bool, 2> found{};
                        for (const auto& effect : entries) {
                            if (effect.entryPoint != 168 || effect.function != 2 || !std::isfinite(effect.value) ||
                                effect.value < 0 || effect.value > 1)
                                throw std::runtime_error("Unexpected Stranger chance effect");
                            std::optional<unsigned> automatic;
                            bool marker{};
                            unsigned exclusions{};
                            for (const auto& test : effect.conditions) {
                                if (test.tab != 0 || test.runOn != 0 || test.flags != 0 || test.parameter2 != 0)
                                    throw std::runtime_error("Unsupported Stranger subject");
                                if (test.function == 682 && test.parameter1 == 0x04A0A2 &&
                                    (test.comparison == 0 || test.comparison == 0x3F800000))
                                    automatic = test.comparison != 0;
                                else if (test.function == 448 && test.parameter1 == markerID && test.comparison == 0x3F800000)
                                    marker = true;
                                else if (test.function == 448 && test.comparison == 0 && rank < 2) {
                                    const auto next = ranks.at(rank + 1).at("source_perk").get<std::string>();
                                    if (test.parameter1 != itemrules::ParseHex(std::string_view(next).substr(0, next.find(':'))))
                                        throw std::runtime_error("Unsupported Stranger rank exclusion");
                                    ++exclusions;
                                }
                                else throw std::runtime_error("Unsupported Stranger predicate");
                            }
                            if (!automatic || !marker || exclusions != (rank < 2 ? 1U : 0U) || found[*automatic])
                                throw std::runtime_error("Missing Stranger predicates");
                            found[*automatic] = true;
                            result.strangerChance[rank][*automatic] = effect.value;
                        }
                        result.strangerMarkers[rank] = sourceKey;
                        ++rank;
                        continue;
                    }
                    if (entries.size() != 1) throw std::runtime_error("Unexpected utility effect count");
                    const auto& entry = entries.front();
                    if (key == HappyCamper) {
                        if (entry.entryPoint != 29 || entry.function != 3 || !std::isfinite(entry.value) ||
                            entry.value < 0 || entry.value > 1)
                            throw std::runtime_error("Unexpected camp drain effect");
                        unsigned areas{}, needs{};
                        for (const auto& test : entry.conditions) {
                            if (test.runOn != 0 || test.parameter2 != 0)
                                throw std::runtime_error("Unsupported camp drain subject");
                            if (test.tab == 0 && test.function == 448 && test.flags == 0 && test.comparison == 0)
                                result.campExclusions[rank].push_back(test.parameter1);
                            else if (test.tab == 0 && test.parameter1 == 0 &&
                                (((test.function == 902 || test.function == 9001) && test.flags == 1 && test.comparison == 0x3F800000) ||
                                    (test.function == 842 && test.flags == 0x41 && test.comparison == 0))) ++areas;
                            else if (test.tab == 3 && test.function == 501 && test.flags == 1 && test.comparison == 0x3F800000 &&
                                (test.parameter1 == 0x3E35BC || test.parameter1 == 0x3E35BD)) ++needs;
                            else throw std::runtime_error("Unsupported camp drain predicate");
                        }
                        if (areas != 3 || needs != 2 || result.campExclusions[rank].size() != 1)
                            throw std::runtime_error("Missing camp drain predicates");
                        result.campDrain[rank] = entry.value;
                    } else if (key == HardBargain) {
                        if (entry.entryPoint != 174 || entry.function != 2 || !std::isfinite(entry.value) || entry.value < 0 || entry.value > 100)
                            throw std::runtime_error("Unexpected vendor Charisma effect");
                        for (const auto& test : entry.conditions) {
                            if (test.tab != 0 || test.runOn != 0 || test.function != 448 || test.flags != 0 || test.comparison != 0)
                                throw std::runtime_error("Unsupported vendor Charisma predicate");
                            result.barterExclusions.push_back(test.parameter1);
                        }
                        result.barterCharisma = entry.value;
                        result.barterReady = true;
                    } else {
                        if (entry.entryPoint != 182 || entry.function != 1 || entry.value != 1)
                            throw std::runtime_error("Unexpected instant reload effect");
                        std::optional<float> chance;
                        for (const auto& test : entry.conditions) {
                            if (test.tab != 0 || test.runOn != 0) throw std::runtime_error("Unsupported instant reload subject");
                            if (test.function == 77 && test.flags == 0xA0) chance = std::bit_cast<float>(test.comparison);
                            else if (test.function != 448 || test.flags != 0 || test.comparison != 0)
                                throw std::runtime_error("Unsupported instant reload predicate");
                        }
                        if (!chance || !std::isfinite(*chance) || *chance < 0 || *chance > 100)
                            throw std::runtime_error("Missing instant reload chance");
                        result.instantReloadChance[rank] = *chance;
                    }
                    ++rank;
                }
                if (key == QuickHands) result.reloadReady = true;
                if (key == HappyCamper) result.campReady = true;
                if (key == MysteriousStranger) result.strangerReady = true;
            } catch (const std::exception& error) {
                result = before;
                if (skipped) skipped->push_back(key + ": " + error.what());
            }
        }
        return result;
    }
};

inline float VendorCharisma(float current, float bonus, bool active, bool excluded)
{
    return active && !excluded && std::isfinite(current) && std::isfinite(bonus) && bonus >= 0 ? current + bonus : current;
}

struct MagazineObserver {
    std::uint64_t weapon{};
    std::optional<std::uint32_t> previous;

    void Reset() { weapon = 0; previous.reset(); }
    bool Observe(std::uint64_t identity, std::uint32_t loaded)
    {
        const bool emptied = identity && identity == weapon && previous && *previous > 0 && loaded == 0;
        weapon = identity; previous = loaded;
        return emptied;
    }
};

inline bool InstantReload(float chance, float randomPercent, bool emptied, bool hasReserve)
{
    return emptied && hasReserve && std::isfinite(chance) && chance > 0 && chance <= 100 &&
        std::isfinite(randomPercent) && randomPercent >= 0 && randomPercent < chance;
}

inline float AlcoholLuck(unsigned rank, bool alcoholActive)
{
    return alcoholActive && rank >= 1 && rank <= 2 ? float(rank + 1) : 0;
}

inline float CampSustenance(const std::array<float, 2>& multipliers, unsigned rank, bool ownedInside, bool excluded)
{
    if (!ownedInside || excluded || rank < 1 || rank > multipliers.size()) return 1;
    const float value = multipliers[rank - 1];
    return std::isfinite(value) && value >= 0 && value <= 1 ? value : 1;
}

inline float StrangerProbability(float sourceChance, float nativeChance, bool ownsNativePerk)
{
    if (!std::isfinite(sourceChance) || sourceChance < 0 || sourceChance > 1) return 0;
    return ownsNativePerk && std::isfinite(nativeChance) && nativeChance >= 0 && nativeChance <= 1 ?
        std::max(sourceChance, nativeChance) : sourceChance;
}

inline float WoodHarvestMultiplier(float sourceMultiplier, bool active, bool player, bool wood)
{
    return active && player && wood && std::isfinite(sourceMultiplier) && sourceMultiplier >= 1 ? sourceMultiplier : 1;
}

struct SaviorState {
    std::uint32_t actor{};
    float seconds{};
    std::uint8_t pending{}, essential{}, holder{}, noRecovery{};

    bool Valid() const {
        return pending <= 1 && essential <= 2 && holder <= 1 && noRecovery <= 1 &&
            (!essential || holder) && std::isfinite(seconds) && seconds >= 0 && seconds <= 6;
    }
};
static_assert(sizeof(SaviorState) == 12);

inline bool ValidLuckDelta(float applied);

struct SavedUtility {
    float luck{};
    SaviorState savior;
    bool Valid() const { return ValidLuckDelta(luck) && savior.Valid(); }
};

inline bool ValidLuckDelta(float applied)
{
    return std::isfinite(applied) && applied >= 0 && applied <= 3;
}

template<class Apply>
void ReconcileLuck(float& applied, float desired, Apply&& apply)
{
    if (applied != desired) apply(desired - applied);
    applied = desired;
}
}
