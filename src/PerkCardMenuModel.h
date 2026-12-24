#pragma once

#include "PerkCardCatalog.h"
#include "UiText.h"

namespace b21tfa::perkcards {

inline nlohmann::json CardFrame(const GeneratedCatalog& catalog, const State& state, const Copy& copy,
    std::uint32_t level, bool unowned = false)
{
    const auto& card = catalog.rules.cards.at(copy.card);
    const auto& text = catalog.text.at(copy.card);
    const auto& rank = card.ranks.at(copy.rank - 1);
    const bool equipped = std::find(state.equipped.begin(), state.equipped.end(), copy.id) != state.equipped.end();
    auto ranks = nlohmann::json::array();
    for (std::size_t index = 0; index < card.ranks.size(); ++index)
        ranks.push_back({{"rank", index}, {"description", text.descriptions[index]}, {"pointCost", card.ranks[index].cost}});
    const auto duplicates = unowned ? 0 : std::count_if(state.owned.begin(), state.owned.end(), [&](const auto& other) {
        return other.id != copy.id && other.card == copy.card && other.rank == copy.rank && !state.Referenced(other.id);
    });
    const bool foilDuplicate = std::any_of(state.owned.begin(), state.owned.end(), [&](const auto& other) {
        return other.id != copy.id && other.card == copy.card && other.rank == copy.rank && other.foil;
    });
    return {{"uniqueID", copy.id}, {"basePerkID", text.menuID}, {"perkID", text.menuID},
        {"text", text.name}, {"clipName", text.art}, {"description", text.descriptions.at(copy.rank - 1)},
        {"SPECIALIndex", card.special}, {"supportedGameMode", 0}, {"rank", copy.rank - 1}, {"totalRanks", card.ranks.size()},
        {"maxRank", card.ranks.size()}, {"atMaxRank", copy.rank == card.ranks.size()},
        {"perkRankDataA", std::move(ranks)}, {"flavorText", ""}, {"scrapValue", 2U * copy.rank},
        {"canConsume", !unowned && copy.rank == 1 && !state.Referenced(copy.id)},
        {"canRankUp", !unowned && copy.rank < card.ranks.size() && (!card.ranks[copy.rank].perk.empty() || card.ranks[copy.rank].nativeAdapter)},
        {"pointCost", rank.cost}, {"levelRequirement", card.minLevel}, {"playerRaceRestriction", text.race},
        {"available", (!rank.perk.empty() || rank.nativeAdapter) && level >= card.minLevel && state.RaceEligible(card) && (card.race != 2 || rank.available)},
        {"effectAvailable", rank.available && state.RaceEligible(card)}, {"equipped", equipped},
        {"isUnowned", unowned}, {"isAnimatedPerk", copy.foil}, {"isNew", false},
        {"isShared", false}, {"isTeammateCard", false}, {"isTaggedForSearch", false},
        {"equipStateChanged", false}, {"hasDuplicateGold", foilDuplicate}, {"unequippedDuplicateCount", duplicates},
        {"isUnequippedDuplicate", false}};
}

inline nlohmann::json MenuFrame(const GeneratedCatalog& catalog, const State& state, std::uint32_t level,
    std::uint64_t generation, std::uint32_t coins, bool legendaryAvailable)
{
    using Json = nlohmann::json;
    Json owned = Json::array(), unowned = Json::array(), picks = Json::array(), revealed = Json::array(), shared = Json::array();
    std::set<std::string> ownedKeys;
    for (const auto& copy : state.owned) {
        owned.push_back(CardFrame(catalog, state, copy, level));
        ownedKeys.insert(copy.card);
    }
    for (const auto& [key, card] : catalog.rules.cards) {
        auto entry = CardFrame(catalog, state, {0, key, 1, false}, level, true);
        if (!ownedKeys.contains(key)) unowned.push_back(entry);
        picks.push_back(std::move(entry));
    }
    for (auto id : state.lastPack)
        if (const auto* copy = state.Find(id)) revealed.push_back(CardFrame(catalog, state, *copy, level));
    if (state.active) {
        for (const auto& [key, rank] : state.sharedCards) {
            const auto& card = catalog.rules.cards.at(key);
            if (!card.ranks.at(rank - 1).available || !state.RaceEligible(card)) continue;
            auto entry = CardFrame(catalog, state, {0, key, rank, false}, level, true);
            entry["text"] = i18n::Format("{} (Shared)", catalog.text.at(key).name);
            entry["teammateID"] = 0;
            entry["isShared"] = true;
            entry["isTeammateCard"] = true;
            entry["isUnowned"] = false;
            entry["equipped"] = true;
            entry["available"] = true;
            entry["scrapValue"] = 0;
            shared.push_back(std::move(entry));
        }
    }
    Json character = {{"level", level}, {"isGhoul", state.ghoul}, {"playerRace", state.ghoul ? 2 : 1}, {"hasSeenPVPTutorial", true}};
    constexpr std::array names{"STR", "PER", "END", "CHA", "INT", "AGI", "LCK"};
    for (std::size_t index = 0; index < names.size(); ++index) {
        character[std::string(names[index]) + "_base"] = state.allocation[index];
        character[std::string(names[index]) + "_bonus"] = state.bonuses[index] + state.legendaryBonuses[index];
        character[names[index]] = state.allocation[index] + state.bonuses[index] + state.legendaryBonuses[index];
    }
    Json packs = Json::array();
    if (state.packs) packs.push_back({{"itemServerHandleID", 1}, {"count", state.packs}});
    return {{"revision", std::to_string(state.revision)}, {"generation", std::to_string(generation)},
        {"character", std::move(character)},
        {"shared", {{"sharedPerkID", 0}, {"canSharePerks", false}}},
        {"legendary", {{"menuRequirementMet", legendaryAvailable && level >= 50}, {"perkCardCurrencyAmount", coins}}},
        {"packs", {{"itemData", std::move(packs)}, {"openedPackCardData", std::move(revealed)},
            {"cardPackOpenLimit", std::min<std::uint64_t>(kMaxCopies - state.owned.size(), UINT32_MAX - state.nextID) / 4},
            {"viewedOpenedPack", state.lastPack.empty()}, {"suppressPrompt", state.suppressPackPrompt}}},
        {"perks", {{"fromPipboy", true}, {"isLimitedViewMode", false}, {"isLevelBoostAvailable", false},
            {"SPECIALCap", 15}, {"equippedCardIDs", state.equipped},
            {"perkCardDataA", std::move(owned)}, {"teammateCardDataA", std::move(shared)},
            {"unownedPerkCardDataA", std::move(unowned)}, {"levelUpPerkCardDataA", std::move(picks)},
            {"numLevelUpPoints", state.picks}, {"specialPointsAvailable", state.specialPoints + state.bonusPoints},
            {"permanentBonusPoints", state.bonusPoints}, {"allocatedSPECIAL", state.allocation},
            {"allowEditsToCardsAndDecks", state.active}, {"shouldIgnorePerkCardRequirements", false}}}};
}

struct ActionResult {
    bool changed{};
    std::uint32_t coins{};
};

inline bool CanOpenPacks(const State& state, const GeneratedCatalog& catalog, std::uint32_t level,
    std::uint32_t count = 1)
{
    if (!state.active || !state.lastPack.empty() || !count || count > state.packs || !catalog.pack.Valid(catalog.rules) ||
        count > (kMaxCopies - state.owned.size()) / catalog.pack.slots.size() ||
        std::uint64_t(count) * catalog.pack.slots.size() > UINT32_MAX - state.nextID) return false;
    return CanDrawPack(catalog.pack, catalog.rules, level);
}

inline ActionResult ApplyMenuAction(State& state, const GeneratedCatalog& catalog, std::uint32_t level,
    std::uint64_t generation, std::string_view action, const nlohmann::json& payload,
    std::uint32_t coinCapacity, std::optional<std::uint64_t> packSeed = std::nullopt)
{
    try {
        if (!state.active || payload.at("generation") != std::to_string(generation) ||
            payload.at("revision") != std::to_string(state.revision)) return {};
        const auto number = [&](const char* key, std::uint32_t maximum = UINT32_MAX) {
            return ReadUnsigned(payload.at(key), maximum);
        };
        if (action == "SuppressPackPrompt" && !state.suppressPackPrompt) {
            state.suppressPackPrompt = true;
            ++state.revision;
            return {true};
        }
        if (action == "EquipCard") return {state.Equip(catalog.rules, number("uniqueID"), level)};
        if (action == "UnequipCard") return {state.Unequip(number("uniqueID"))};
        if (action == "RankUpCard") return {state.Upgrade(catalog.rules, number("rankUpID"), number("consumeID"), level)};
        if (action == "ScrapCard") {
            const auto coins = state.Scrap(number("uniqueID"), coinCapacity);
            return {coins.has_value(), coins.value_or(0)};
        }
        if (action == "AddLevelUpCard") {
            std::optional<std::uint8_t> stat;
            if (payload.contains("SPECIALToLevel") && !payload.at("SPECIALToLevel").is_null())
                stat = static_cast<std::uint8_t>(number("SPECIALToLevel", 6));
            if (payload.at("basePerkID").is_null()) return {stat && state.Allocate(*stat)};
            const auto found = catalog.menuKeys.find(number("basePerkID"));
            if (found == catalog.menuKeys.end()) return {};
            return {state.Pick(catalog.rules, found->second, level, stat)};
        }
        if (action == "RespecSPECIALPoint") {
            const auto from = number("SPECIALToDeduct", 6), to = number("SPECIALToAdd", 6);
            if (from == to || state.allocation[from] <= 1 || state.allocation[to] >= 15) return {};
            auto stats = state.allocation;
            --stats[from];
            ++stats[to];
            return {state.Respec(catalog.rules, stats, level)};
        }
        if (action == "OpenCardPack") {
            const auto count = number("count", kMaxCopies / 4);
            if (number("itemServerHandleID") != 1 || !packSeed || !CanOpenPacks(state, catalog, level, count)) return {};
            const auto draws = DrawPacks(catalog.pack, catalog.rules, level, count, *packSeed);
            if (!draws) return {};
            return {state.OpenPack(catalog.rules, *draws, PackMaximumLevel(catalog.pack, level))};
        }
        if (action == "ViewedCardPack" && !state.lastPack.empty()) {
            state.lastPack.clear();
            ++state.revision;
            return {true};
        }
    } catch (const std::exception&) {
        return {};
    }
    return {};
}

template<class Credit>
bool CommitMenuAction(State& state, const GeneratedCatalog& catalog, std::uint32_t level,
    std::uint64_t generation, std::string_view action, const nlohmann::json& payload,
    std::uint32_t coinCapacity, Credit&& credit, std::optional<std::uint64_t> packSeed = std::nullopt)
{
    auto next = state;
    const auto result = ApplyMenuAction(next, catalog, level, generation, action, payload, coinCapacity, packSeed);
    if (!result.changed || (result.coins && !credit(result.coins))) return false;
    state = std::move(next);
    return true;
}

}
