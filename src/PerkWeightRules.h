#pragma once

#include "ItemRules.h"
#include "PluginCatalogRules.h"
#include "fusionframework/ConditionCatalog.h"
#include <format>
#include <map>

namespace b21tfa::perkweights {
using CardRanks = std::map<std::string, std::uint8_t>;

struct Entry {
    std::string card;
    std::uint8_t rank{}, priority{};
    itemrules::Operation operation{};
    float operand{};
    std::vector<itemrules::PerkCondition> conditions;
};

struct ItemCategories {
    itemrules::ConditionTarget target;
    std::vector<std::uint32_t> keywords;
};

struct Catalog {
    std::vector<Entry> entries;
    std::map<std::uint32_t, itemrules::ConditionTarget> keywords;
    std::vector<ItemCategories> items;
    bool itemCategoriesReady{};

    // A card or weight item whose source data is not the expected shape is left out (and named in `skipped`);
    // the other cards and items still load.
    static Catalog Read(const nlohmann::json& document, std::vector<std::string>* skipped = nullptr)
    {
        if (document.at("schema_version") != 1) throw std::runtime_error("unsupported weight catalog");
        Catalog result;
        const auto source = document.at("source_plugin").get<std::string>();
        const auto& records = document.at("effect_records");
        for (const auto& card : document.at("cards")) {
            auto keywords = result.keywords;
            std::vector<Entry> entries;
            try {
                std::uint8_t rank{};
                for (const auto& row : card.at("ranks")) {
                    ++rank;
                    const auto& record = records.at(row.at("source_perk").get<std::string>());
                    std::optional<Entry> current;
                    unsigned entryPoint{}, tab{};
                    for (const auto& raw : record.at("fields")) {
                        itemrules::SourceField field{raw.at("signature").get<std::string>(), {}};
                        const auto hex = raw.at("hex").get<std::string>();
                        if (hex.size() % 2) throw std::runtime_error("invalid weight field length");
                        for (std::size_t offset = 0; offset < hex.size(); offset += 2)
                            field.bytes.push_back(static_cast<std::uint8_t>(itemrules::ParseHex(std::string_view(hex).substr(offset, 2))));
                        if (field.signature == "PRKE") {
                            current.reset(); entryPoint = 0; tab = 0;
                            if (field.Unsigned(0, 1) == 2)
                                current = Entry{card.at("key"), rank, static_cast<std::uint8_t>(field.bytes.size() > 2 ? field.bytes[2] : 0)};
                        } else if (!current) continue;
                        else if (field.signature == "DATA") {
                            entryPoint = field.Unsigned(0, 1);
                            current->operation = static_cast<itemrules::Operation>(field.Unsigned(1, 1));
                        } else if (field.signature == "PRKC") tab = field.Unsigned(0, 1);
                        else if (field.signature == "CTDA" && entryPoint == 158) {
                            current->conditions.push_back({static_cast<std::uint8_t>(field.Unsigned(0, 1)),
                                static_cast<std::uint8_t>(tab), static_cast<std::uint16_t>(field.Unsigned(8, 2)),
                                field.Unsigned(4), field.Unsigned(12), field.Unsigned(16), field.Unsigned(20), field.Unsigned(24)});
                        } else if (field.signature == "EPFD" && entryPoint == 158) current->operand = field.Float();
                        else if (field.signature == "PRKF") {
                            if (entryPoint == 158) {
                                if (current->operation != itemrules::Operation::Add)
                                    throw std::runtime_error("unsupported weight operation");
                                for (const auto& test : current->conditions) {
                                    if (test.tab != 1 || test.runOn != 0 || (test.function != 560 && test.function != 864 &&
                                        (test.function != 432 || test.parameter1 != 12)))
                                        throw std::runtime_error("unsupported weight condition");
                                    if (test.function != 560 || keywords.contains(test.parameter1)) continue;
                                    const auto key = std::format("{:06X}:{}", test.parameter1, source);
                                    const auto& targets = document.at("target_forms");
                                    const auto found = targets.find(key);
                                    if (found == targets.end() || !found->is_object() || found->at("signature") != "KYWD")
                                        throw std::runtime_error("weight keyword not converted");
                                    const auto& mapped = *found;
                                    keywords.emplace(test.parameter1, itemrules::ConditionTarget{
                                        mapped.at("plugin"), itemrules::ParseHex(mapped.at("object_id").get<std::string>()),
                                        "KYWD", records.at(key).at("editor_id")});
                                }
                                entries.push_back(std::move(*current));
                            }
                            current.reset();
                        }
                    }
                }
                result.keywords = std::move(keywords);
                result.entries.insert(result.entries.end(), entries.begin(), entries.end());
            } catch (const std::exception& error) {
                if (skipped) skipped->push_back(catalog::ValueOr(card, "key", "?") + ": " + error.what());
            }
        }
        std::stable_sort(result.entries.begin(), result.entries.end(), [](const Entry& left, const Entry& right) {
            return left.priority < right.priority;
        });
        if (catalog::ValueOr(document, "weight_item_schema", 0) == 1) {
            for (const auto& row : document.at("weight_items")) {
                std::vector<ItemCategories> items;
                try {
                    const auto signature = row.at("signature").get<std::string>();
                    if (signature != "AMMO" && signature != "ALCH" && signature != "WEAP")
                        throw std::runtime_error("unsupported weight item type");
                    std::vector<std::uint32_t> categories;
                    for (const auto& keyword : row.at("keywords")) {
                        const auto key = keyword.get<std::string>();
                        if (key.size() < 8 || key.substr(6) != ":" + source)
                            throw std::runtime_error("invalid weight item category");
                        const auto id = itemrules::ParseHex(std::string_view(key).substr(0, 6));
                        if (!result.keywords.contains(id)) throw std::runtime_error("unused weight item category");
                        categories.push_back(id);
                    }
                    for (const auto& target : row.at("targets")) {
                        if (target.at("signature") != signature) throw std::runtime_error("weight item type mismatch");
                        items.push_back({{target.at("plugin"),
                            itemrules::ParseHex(target.at("object_id").get<std::string>()), signature,
                            row.at("editor_id")}, categories});
                    }
                    result.items.insert(result.items.end(), items.begin(), items.end());
                } catch (const std::exception& error) {
                    if (skipped) skipped->push_back("weight item " + catalog::ValueOr(row, "editor_id", "?") + ": " + error.what());
                }
            }
            result.itemCategoriesReady = true;
        }
        return result;
    }
};

inline float Multiplier(std::span<const Entry> entries, const CardRanks& ranks,
    const itemrules::ConditionValue& evaluate, float minimum = .1F)
{
    float result = 1;
    for (const auto& entry : entries) {
        const auto found = ranks.find(entry.card);
        if (found == ranks.end() || found->second < entry.rank ||
            itemrules::ConditionsMatch(entry.conditions, evaluate, {}) != std::optional(true)) continue;
        result += entry.operand;
    }
    return std::max(minimum, result);
}

inline float Adjust(float weight, float multiplier)
{
    return std::isfinite(weight) && weight > 0 && std::isfinite(multiplier) && multiplier >= 0 ? weight * multiplier : weight;
}

inline float AdjustStack(float original, float base, unsigned count, bool& wholeStack, float multiplier)
{
    if (multiplier == 1 || !std::isfinite(multiplier) || multiplier < 0 ||
        !std::isfinite(original) || original < 0 || !std::isfinite(base) || base < 0)
        return original;
    const auto weight = !wholeStack && count > 1 ? (base * (count - 1) + original) / count : original;
    const auto adjusted = Adjust(weight, multiplier);
    if (adjusted != weight) wholeStack = true;
    return adjusted;
}
}
