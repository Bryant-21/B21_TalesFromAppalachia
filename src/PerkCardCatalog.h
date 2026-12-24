#pragma once

#include "PerkCardState.h"
#include "PerkCardPacks.h"
#include "PerkCardsDocument.h"
#include <charconv>
#include <nlohmann/json.hpp>
#include <stdexcept>

namespace b21tfa::perkcards {

struct CardText {
    std::uint32_t menuID{};
    std::string name;
    std::string art;
    std::uint8_t race{};
    std::vector<std::string> descriptions;
    std::vector<std::string> status;
};

struct GeneratedCatalog {
    Catalog rules;
    PackDefinition pack;
    std::map<std::string, CardText> text;
    std::map<std::uint32_t, std::string> menuKeys;
    // "key: reason" for each card, deck entry or pack table the reader dropped.
    std::vector<std::string> skipped;
};

inline double ReadProbability(const nlohmann::json& value)
{
    if (!value.is_number()) throw std::runtime_error("expected a probability");
    const auto number = value.get<double>();
    if (!std::isfinite(number) || number < 0.0 || number > 1.0)
        throw std::runtime_error("invalid probability");
    return number;
}

inline std::uint32_t ReadUnsigned(const nlohmann::json& value, std::uint32_t maximum)
{
    if (!value.is_number_unsigned() && !value.is_number_integer())
        throw std::runtime_error("expected an unsigned integer");
    if (value.is_number_integer() && value.get<std::int64_t>() < 0)
        throw std::runtime_error("negative unsigned integer");
    const auto number = value.get<std::uint64_t>();
    if (number > maximum) throw std::runtime_error("integer exceeds limit");
    return static_cast<std::uint32_t>(number);
}

inline std::uint32_t ReadObjectID(std::string_view text)
{
    std::uint32_t result{};
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), result, 16);
    if (text.size() != 6 || parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size() || !result)
        throw std::runtime_error("invalid local FormID");
    return result;
}

inline bool ValidPluginName(std::string_view name)
{
    return name.size() > 4 && name.size() <= 255 && name.find_first_of("/\\:") == std::string_view::npos &&
        (name.ends_with(".esm") || name.ends_with(".esp") || name.ends_with(".esl"));
}

// Unknown or repeated keys are dropped from `keys` and reported in `skipped` under `table`.
inline std::vector<std::string> KnownCards(const nlohmann::json& keys, const Catalog& rules, std::string_view table,
    std::vector<std::string>& skipped)
{
    std::vector<std::string> kept;
    if (!keys.is_array()) {
        skipped.push_back(std::string(table) + ": not a list");
        return kept;
    }
    for (const auto& key : keys) {
        if (key.is_string() && rules.cards.contains(key.get<std::string>()) &&
            std::ranges::find(kept, key.get<std::string>()) == kept.end())
            kept.push_back(key.get<std::string>());
        else
            skipped.push_back(std::string(table) + ": " + (key.is_string() ? key.get<std::string>() : key.dump()));
    }
    return kept;
}

inline void ReadCard(const nlohmann::json& entry, const std::string& key, const std::string& source,
    const std::string& output, GeneratedCatalog& result)
{
    if (key.size() < 8 || key.substr(6) != ":" + source) throw std::runtime_error("card key has wrong source plugin");
    CardText text;
    text.menuID = ReadObjectID(std::string_view(key).substr(0, 6));
    text.name = entry.at("name").get<std::string>();
    text.art = entry.at("art").get<std::string>();
    text.race = static_cast<std::uint8_t>(ReadUnsigned(entry.at("race_restriction"), 2));
    Card card;
    card.race = text.race;
    card.special = static_cast<std::uint8_t>(ReadUnsigned(entry.at("special"), 6));
    card.minLevel = static_cast<std::uint16_t>(ReadUnsigned(entry.at("min_level"), 65535));
    const auto& ranks = entry.at("ranks");
    if (text.name.empty() || text.art.empty() || !ranks.is_array() || ranks.empty() || ranks.size() > 15)
        throw std::runtime_error("missing card presentation or ranks");
    for (const auto& rank : ranks) {
        const auto cost = static_cast<std::uint8_t>(ReadUnsigned(rank.at("cost"), 15));
        std::string perk;
        if (!rank.at("perk").is_null()) {
            const auto& binding = rank.at("perk");
            const auto plugin = binding.at("plugin").get<std::string>();
            const auto id = binding.at("object_id").get<std::string>();
            ReadObjectID(id);
            if (plugin != output || binding.at("signature") != "PERK")
                throw std::runtime_error("card rank does not bind to a converted PERK");
            perk = id + ":" + plugin;
        }
        const auto status = rank.at("status").get<std::string>();
        if (status != "missing-converted-perk" && status != "effect-review-required" && status != "native-ready")
            throw std::runtime_error("unsupported card effect status");
        if (status == "native-ready" && perk.empty()) throw std::runtime_error("ready rank has no binding");
        card.ranks.push_back({cost, perk, status == "native-ready"});
        text.descriptions.push_back(rank.at("description").get<std::string>());
        text.status.push_back(status);
    }
    if (!Catalog{{{key, card}}, {}}.Valid()) throw std::runtime_error("invalid card or rank rules");
    if (result.rules.cards.contains(key) || result.menuKeys.contains(text.menuID))
        throw std::runtime_error("duplicate card identity");
    result.rules.cards.emplace(key, std::move(card));
    result.menuKeys.emplace(text.menuID, key);
    result.text.emplace(key, std::move(text));
}

inline PackDefinition ReadPack(const nlohmann::json& pack, const std::string& source, GeneratedCatalog& catalog)
{
    PackDefinition result;
    const auto packKey = pack.at("source_key").get<std::string>();
    if (packKey.size() < 8 || packKey.substr(6) != ":" + source || pack.at("cards_per_pack") != 4)
        throw std::runtime_error("invalid source perk pack identity");
    const auto& rarities = pack.at("rarities");
    if (!rarities.is_array() || rarities.size() != result.rarityCards.size())
        throw std::runtime_error("perk pack must have three rarity tables");
    std::set<std::string> assigned;
    for (std::size_t index = 0; index < rarities.size(); ++index) {
        const auto& rarity = rarities[index];
        if (ReadUnsigned(rarity.at("index"), 2) != index)
            throw std::runtime_error("perk pack rarity tables are out of order");
        auto& cards = result.rarityCards[index] =
            KnownCards(rarity.at("eligible_cards"), catalog.rules, "pack rarity " + std::to_string(index), catalog.skipped);
        // A card listed under two rarities stays in the first.
        std::erase_if(cards, [&](const std::string& key) { return !assigned.insert(key).second; });
    }
    const auto& slots = pack.at("slots");
    if (!slots.is_array() || slots.size() != 4) throw std::runtime_error("perk pack must have four slots");
    for (std::size_t index = 0; index < slots.size(); ++index) {
        const auto& row = slots[index];
        if (ReadUnsigned(row.at("index"), 3) != index)
            throw std::runtime_error("perk pack slots are out of order");
        const auto& thresholds = row.at("rarity_thresholds");
        const auto& foil = row.at("foil_chances");
        if (!thresholds.is_array() || thresholds.size() != 3 || !foil.is_array() || foil.size() != 3)
            throw std::runtime_error("invalid perk pack slot curves");
        PackSlot slot;
        for (std::size_t rarity = 0; rarity < 3; ++rarity) {
            slot.rarityThresholds[rarity] = ReadProbability(thresholds[rarity]);
            slot.foilChances[rarity] = ReadProbability(foil[rarity]);
        }
        result.slots.push_back(slot);
    }
    const auto& offsets = pack.at("level_offsets");
    if (!offsets.is_array() || offsets.empty() || offsets.size() > 256)
        throw std::runtime_error("invalid perk pack level offsets");
    for (const auto& point : offsets)
        result.levelOffsets.emplace_back(
            static_cast<std::uint16_t>(ReadUnsigned(point.at("x"), 65535)),
            static_cast<std::uint8_t>(ReadUnsigned(point.at("y"), 64)));
    if (!result.Valid(catalog.rules)) throw std::runtime_error("invalid perk pack rules");
    return result;
}

// One unreadable card is dropped (with every deck and pack-table slot naming it) and listed in
// `skipped`; an unreadable pack leaves the cards without pack drawing. Throws only for a document
// that has no readable card at all.
inline GeneratedCatalog ReadCatalog(const nlohmann::json& input)
{
    if (input.at("schema_version") != 1) throw std::runtime_error("unsupported perk-card catalog version");
    const auto source = input.at("source_plugin").get<std::string>();
    const auto output = input.at("output_plugin").get<std::string>();
    if (!ValidPluginName(source) || !ValidPluginName(output)) throw std::runtime_error("invalid catalog plugin name");
    const auto& entries = input.at("cards");
    if (!entries.is_array() || entries.empty() || entries.size() > 4096) throw std::runtime_error("invalid card count");
    GeneratedCatalog result;
    for (const auto& entry : entries) {
        const auto found = entry.is_object() ? entry.find("key") : entry.end();
        const auto key = found != entry.end() && found->is_string() ? found->get<std::string>() : std::string("?");
        try {
            ReadCard(entry, key, source, output, result);
        } catch (const std::exception& error) {
            result.skipped.push_back(key + ": " + error.what());
        }
    }
    if (result.rules.cards.empty()) throw std::runtime_error("no readable card");
    result.rules.startingDeck =
        KnownCards(input.value("starting_deck", nlohmann::json()), result.rules, "starting deck", result.skipped);
    // Early schema-1 catalogs have card data but no pack-drawing tables.
    if (!input.contains("pack")) return result;
    try {
        result.pack = ReadPack(input.at("pack"), source, result);
    } catch (const std::exception& error) {
        result.pack = {};
        result.skipped.push_back(std::string("pack: ") + error.what());
    }
    return result;
}

inline void AppendGhoulCatalog(GeneratedCatalog& catalog, const nlohmann::json& input)
{
    if (input.at("schema_version") != 1) throw std::runtime_error("unsupported ghoul catalog");
    auto next = catalog;
    constexpr std::array names{"Strength", "Perception", "Endurance", "Charisma", "Intelligence", "Agility", "Luck"};
    for (const auto& entry : input.at("cards")) {
        const auto found = entry.is_object() ? entry.find("source") : entry.end();
        const auto label = found != entry.end() && found->is_string() ? found->get<std::string>() : std::string("?");
        try {
            if (entry.at("editor_id").get<std::string>().starts_with("GHL_LGN_")) continue;
            // PlayerGhoul documents spell the card as Plugin.esm:HEX; the engine's card keys are HEX:Plugin.esm.
            const auto source = entry.at("source").get<std::string>();
            const auto key = document::LegacyKey(source).value_or(source);
            if (key.size() < 8 || key[6] != ':' || !ValidPluginName(std::string_view(key).substr(7)))
                throw std::runtime_error("invalid ghoul card identity");
            Card card;
            CardText text;
            card.race = text.race = 2;
            text.menuID = ReadObjectID(std::string_view(key).substr(0, 6));
            text.art = entry.at("art").get<std::string>();
            card.minLevel = static_cast<std::uint16_t>(ReadUnsigned(entry.at("min_level"), 65535));
            const auto special = std::ranges::find(names, entry.at("special").get<std::string>());
            if (special == names.end()) throw std::runtime_error("invalid ghoul SPECIAL");
            card.special = static_cast<std::uint8_t>(special - names.begin());
            const auto& ranks = entry.at("ranks");
            if (ranks.empty() || ranks.size() != entry.at("costs").size()) throw std::runtime_error("invalid ghoul ranks");
            for (std::size_t i = 0; i < ranks.size(); ++i) {
                const auto& rank = ranks[i];
                const auto eid = rank.at("editor_id").get<std::string>();
                const std::uint8_t adapter = eid.starts_with("GHL_ChemDiet") ? 1 : eid == "GHL_MoralSupport01" ? 2 :
                    eid.starts_with("GHL_HyperReflexes") ? 3 : eid.starts_with("GHL_UnitedOrdeal") ? 4 : 0;
                std::string binding;
                if (rank.at("form").is_string()) {
                    const auto form = rank.at("form").get<std::string>();
                    const auto separator = form.find(':');
                    if (separator == std::string::npos || !ValidPluginName(form.substr(0, separator)))
                        throw std::runtime_error("invalid ghoul perk binding");
                    const auto id = form.substr(separator + 1);
                    ReadObjectID(id);
                    binding = id + ":" + form.substr(0, separator);
                }
                const auto engineReady = rank.value("status", "") == "engine-ready" && !binding.empty() && input.value("available", false);
                card.ranks.push_back({static_cast<std::uint8_t>(ReadUnsigned(entry.at("costs")[i], 15)), binding, adapter != 0 || engineReady, adapter});
                text.name = rank.at("name").get<std::string>();
                text.descriptions.push_back(rank.at("description").get<std::string>());
                text.status.push_back(adapter ? "native-ready" : engineReady ? "engine-ready" : "effect-review-required");
            }
            if (!Catalog{{{key, card}}, {}}.Valid()) throw std::runtime_error("invalid ghoul card or rank rules");
            next.rules.cards.insert_or_assign(key, std::move(card));
            next.text.insert_or_assign(key, std::move(text));
            next.menuKeys.insert_or_assign(ReadObjectID(std::string_view(key).substr(0, 6)), key);
        } catch (const std::exception& error) {
            next.skipped.push_back(label + ": " + error.what());
        }
    }
    if (!next.rules.Valid()) throw std::runtime_error("invalid extended ghoul catalog");
    catalog = std::move(next);
}

}
