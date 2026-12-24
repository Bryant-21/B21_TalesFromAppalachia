#pragma once

#include "PerkCardLootRules.h"
#include "ItemRules.h"
#include "fusionframework/ConditionCatalog.h"

namespace b21tfa::perkloot {
struct Catalog {
    Cards cards;
    std::map<std::string, itemrules::ConditionTarget> targets;
    std::vector<std::string> unavailable;

    static Catalog Read(const nlohmann::json& document)
    {
        if (document.at("schema_version") != 1) throw std::runtime_error("unsupported loot catalog");
        Catalog result;
        const auto source = document.at("source_plugin").get<std::string>();
        const auto& records = document.at("effect_records");
        const auto keyFor = [&](std::uint32_t id) {
            if (id > 0xffffff || !id) throw std::runtime_error("unsupported loot source master");
            return std::format("{:06X}:{}", id, source);
        };
        const auto bind = [&](const std::string& key, std::string_view signature) {
            const auto& target = document.at("target_forms").at(key);
            if (target.is_null() || target.at("signature").get<std::string>() != signature)
                throw std::runtime_error("loot condition form was not converted");
            result.targets.emplace(key, itemrules::ConditionTarget{target.at("plugin"),
                itemrules::ParseHex(target.at("object_id").get<std::string>()), std::string(signature), {}});
        };
        for (const auto& card : document.at("cards")) {
            const auto cardKey = card.at("key").get<std::string>();
            Ranks ranks;
            bool foundLoot{};
            try {
                const auto& rows = card.at("ranks");
                for (std::size_t rank = 0; rank < rows.size(); ++rank) {
                    std::vector<Entry> entries;
                    const auto record = records.find(rows[rank].at("source_perk").get<std::string>());
                    if (record == records.end()) { ranks.emplace_back(); continue; }
                    std::optional<Entry> current;
                    unsigned point{}, tab{};
                    bool operand{};
                    for (const auto& raw : record->at("fields")) {
                        itemrules::SourceField field{raw.at("signature"), {}};
                        const auto hex = raw.at("hex").get<std::string>();
                        if (hex.size() % 2) throw std::runtime_error("odd loot field length");
                        for (std::size_t i = 0; i < hex.size(); i += 2)
                            field.bytes.push_back(static_cast<std::uint8_t>(itemrules::ParseHex(std::string_view(hex).substr(i, 2))));
                        if (field.signature == "PRKE") {
                            current.reset(); point = 0; tab = 0; operand = false;
                            if (field.Unsigned(0, 1) == 2) current.emplace();
                        } else if (!current) continue;
                        else if (field.signature == "DATA") {
                            point = field.Unsigned(0, 1);
                            if (point != 169) continue;
                            foundLoot = true;
                            const auto operation = field.Unsigned(1, 1);
                            if (operation != 2 && operation != 3) throw std::runtime_error("unsupported loot operation");
                            current->multiply = operation == 3;
                        } else if (point != 169) continue;
                        else if (field.signature == "PRKC") tab = field.Unsigned(0, 1);
                        else if (field.signature == "CTDA") {
                            const auto type = field.Unsigned(0, 1);
                            const auto function = field.Unsigned(8, 2);
                            const auto value = field.Float(4);
                            const auto parameter = field.Unsigned(12);
                            if (field.Unsigned(20) != 0 || type & 0x1e) throw std::runtime_error("unsupported loot condition context");
                            if (tab == 0 && function == 448 && type == 0 && value == 0) {
                                const auto excluded = keyFor(parameter);
                                bool higher{};
                                for (std::size_t next = rank + 1; next < rows.size(); ++next)
                                    higher |= rows[next].at("source_perk") == excluded;
                                if (!higher) throw std::runtime_error("unsupported loot perk exclusion");
                            } else if (tab == 0 && function == 77 && type == 160 && value >= 0 && value <= 100)
                                current->chance = value / 100;
                            else if (tab == 0 && function == 14 && parameter == 0x2c8 && type == 128)
                                current->luckBelow = value;
                            else if (tab == 0 && function == 14 && parameter == 0x2c8 && type == 96)
                                current->luckAtLeast = value;
                            else if (tab == 1 && value == 1 && function == 560 && type <= 1) {
                                const auto key = keyFor(parameter); bind(key, "KYWD");
                                current->items.push_back({key, true});
                            } else if (tab == 1 && value == 1 && function == 72 && type == 0) {
                                const auto key = keyFor(parameter);
                                const auto& target = document.at("target_forms").at(key);
                                bind(key, target.at("signature").get<std::string>());
                                current->items.push_back({key, false});
                            } else if (tab == 2 && value == 1 && function == 560 && type == 0) {
                                const auto key = keyFor(parameter); bind(key, "KYWD");
                                current->actors.push_back(key);
                            } else throw std::runtime_error("unsupported loot condition");
                        } else if (field.signature == "EPFD") {
                            current->value = field.Float(); operand = true;
                        } else if (field.signature == "EPF2" || field.signature == "EPF3") {
                            const auto& curve = records.at(keyFor(field.Unsigned()));
                            if (curve.at("signature") != "CURV") throw std::runtime_error("loot operand is not a curve");
                            for (const auto& sample : curve.at("curve").at("curve"))
                                current->curve.push_back({sample.at("x"), sample.at("y")});
                            if (!itemrules::SampleCurve(current->curve, 1)) throw std::runtime_error("invalid loot curve");
                            operand = true;
                        } else if (field.signature == "EPF4" && field.Unsigned() != 0x2c8)
                            throw std::runtime_error("loot curve input is not Luck");
                        else if (field.signature == "PRKF") {
                            if (!operand || current->items.empty()) throw std::runtime_error("loot entry has no quantity or item condition");
                            entries.push_back(std::move(*current)); current.reset();
                        }
                    }
                    ranks.push_back(std::move(entries));
                }
                if (foundLoot) {
                    if (std::ranges::any_of(ranks, [](const auto& rank) { return rank.empty(); }))
                        throw std::runtime_error("missing loot rank");
                    result.cards.emplace(cardKey, std::move(ranks));
                }
            } catch (const std::exception& error) {
                if (foundLoot) result.unavailable.push_back(cardKey + ": " + error.what());
            }
        }
        return result;
    }
};
}
