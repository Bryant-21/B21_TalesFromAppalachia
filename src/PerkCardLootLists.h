#pragma once

#include "ItemRules.h"
#include "fusionframework/ConditionCatalog.h"
#include <algorithm>
#include <array>
#include <map>
#include <set>

namespace b21tfa::perkloot {
struct ListEntry {
    std::string form;
    float count{1}, level{1}, chanceNone{};
    std::string countGlobal;  // LVIG: the count is this GLOB's value, resolved when loot perks install
    std::vector<itemrules::PerkCondition> conditions;
};
struct List {
    unsigned flags{};
    float chanceNone{};
    std::vector<ListEntry> entries;
};
struct Lists {
    std::map<std::string, List> lists;
    std::map<std::string, std::vector<std::pair<std::string, std::uint32_t>>> containers;
    // Lists, entries and container bindings left out, with why. FO76 patches change source data under a
    // fixed Tales build, so one unreadable or unconverted piece costs only itself (and what needs it).
    std::vector<std::string> skipped;

    static Lists Read(const nlohmann::json& document)
    {
        Lists result;
        if (!document.contains("loot_catalog")) return result;
        const auto source = document.at("source_plugin").get<std::string>();
        const auto keyFor = [&](std::uint32_t id) {
            if (!id || id > 0xffffff) throw std::runtime_error("unsupported loot list source master");
            return std::format("{:06X}:{}", id, source);
        };
        for (const auto& [key, bindings] : document.at("loot_catalog").at("containers").items())
            for (const auto& row : bindings)
                result.containers[key].emplace_back(row.at("list").get<std::string>(), row.at("count").get<std::uint32_t>());
        for (const auto& [key, record] : document.at("loot_catalog").at("lists").items()) try {
            List list;
            for (const auto& raw : record.at("fields")) {
                itemrules::SourceField field{raw.at("signature"), {}};
                const auto hex = raw.at("hex").get<std::string>();
                if (hex.size() % 2) throw std::runtime_error("odd loot list field");
                for (std::size_t i = 0; i < hex.size(); i += 2)
                    field.bytes.push_back(static_cast<std::uint8_t>(itemrules::ParseHex(std::string_view(hex).substr(i, 2))));
                if (field.signature == "LVLF") list.flags = field.Unsigned(0, field.bytes.size());
                else if (field.signature == "LVLD" && !field.bytes.empty()) list.chanceNone = static_cast<float>(field.Unsigned(0, 1));
                else if (field.signature == "LVLO") {
                    ListEntry entry;
                    if (field.bytes.size() == 4) entry.form = keyFor(field.Unsigned());
                    else if (field.bytes.size() == 12) {
                        entry.form = keyFor(field.Unsigned(4));
                        entry.level = static_cast<float>(field.Unsigned(0, 2));
                        entry.count = static_cast<float>(field.Unsigned(8, 2));
                    } else throw std::runtime_error("unsupported loot list entry layout");
                    list.entries.push_back(std::move(entry));
                } else if (field.signature == "LVIV" || field.signature == "LVLV" || field.signature == "LVOV") {
                    if (list.entries.empty()) throw std::runtime_error("loot list operand without entry");
                    auto& entry = list.entries.back();
                    if (field.signature == "LVIV") entry.count = field.Float();
                    if (field.signature == "LVLV") entry.level = field.Float();
                    if (field.signature == "LVOV") entry.chanceNone = field.Float();
                } else if (field.signature == "CTDA") {
                    if (list.entries.empty()) throw std::runtime_error("loot list condition without entry");
                    itemrules::PerkCondition test{static_cast<std::uint8_t>(field.Unsigned(0, 1)), 0,
                        static_cast<std::uint16_t>(field.Unsigned(8, 2)), field.Unsigned(4), field.Unsigned(12),
                        field.Unsigned(16), field.Unsigned(20), field.Unsigned(24)};
                    if (test.runOn == 1) test.runOn = 0;
                    constexpr std::array supported{14, 74, 77, 448, 682, 5002, 5006};
                    if (test.runOn || std::ranges::find(supported, test.function) == supported.end())
                        throw std::runtime_error("unsupported loot list condition");
                    list.entries.back().conditions.push_back(test);
                } else if (field.signature == "LVIG") {
                    if (list.entries.empty()) throw std::runtime_error("loot list operand without entry");
                    list.entries.back().countGlobal = keyFor(field.Unsigned());
                } else if (field.signature == "LVOG" || field.signature == "LVLG")
                    throw std::runtime_error("loot list curve operand requires adapter");
            }
            if ((list.flags & ~0x47U) || list.chanceNone < 0 || list.chanceNone > 100 || list.entries.empty())
                throw std::runtime_error("invalid loot list");
            for (const auto& entry : list.entries)
                if (entry.count < 0 || entry.count > 100000 || entry.level < 0 || entry.level > 65535 ||
                    entry.chanceNone < 0 || entry.chanceNone > 100)
                    throw std::runtime_error("invalid loot list entry");
            result.lists.emplace(key, std::move(list));
        } catch (const std::exception& error) {
            result.skipped.push_back(std::format("list {}: {}", key, error.what()));
        }
        return result;
    }

    // Drops entries that name neither a kept list nor a usable item, then lists left empty, until nothing
    // changes; then container bindings to dropped lists and containers left with none.
    template<class Usable>
    void Prune(Usable&& usable)
    {
        for (bool changed = true; changed;) {
            changed = false;
            for (auto it = lists.begin(); it != lists.end();) {
                auto& entries = it->second.entries;
                const auto before = entries.size();
                std::erase_if(entries, [&](const ListEntry& entry) {
                    const bool keep = lists.contains(entry.form) ? entry.countGlobal.empty() : usable(entry);
                    if (!keep) skipped.push_back(std::format("entry {} in list {}", entry.form, it->first));
                    return !keep;
                });
                changed |= entries.size() != before;
                if (entries.empty()) {
                    skipped.push_back(std::format("list {}: no usable entries", it->first));
                    it = lists.erase(it);
                    changed = true;
                } else ++it;
            }
        }
        for (auto it = containers.begin(); it != containers.end();) {
            std::erase_if(it->second, [&](const auto& binding) {
                const bool drop = !binding.second || binding.second > 100000 || !lists.contains(binding.first);
                if (drop) skipped.push_back(std::format("container {} list {}", it->first, binding.first));
                return drop;
            });
            it = it->second.empty() ? containers.erase(it) : std::next(it);
        }
    }

    template<class Roll, class Grant>
    bool Draw(const std::string& key, unsigned count, unsigned level,
        const itemrules::ConditionValue& evaluate, Roll&& roll, Grant&& grant, unsigned depth = 0) const
    {
        if (!count || count > 100000 || depth > 32) return false;
        const auto found = lists.find(key);
        if (found == lists.end()) { grant(key, count); return true; }
        const auto& list = found->second;
        const auto repetitions = (list.flags & 2) ? count : 1U;
        for (unsigned attempt = 0; attempt < repetitions; ++attempt) {
            if (list.chanceNone && roll() * 100 < list.chanceNone) continue;
            std::vector<const ListEntry*> eligible;
            float highest{};
            for (const auto& entry : list.entries) {
                if (entry.level > level || itemrules::ConditionsMatch(entry.conditions, evaluate, {}) != std::optional(true)) continue;
                if (!(list.flags & 1) && !(list.flags & 4) && entry.level > highest) { eligible.clear(); highest = entry.level; }
                if ((list.flags & 1) || (list.flags & 4) || entry.level >= highest) eligible.push_back(&entry);
            }
            if (eligible.empty()) continue;
            if (!(list.flags & 4)) {
                // 0x40 (FO76 first match) takes the first eligible entry in record order.
                const auto index = (list.flags & 0x40) ? 0 : std::min(static_cast<std::size_t>(roll() * eligible.size()), eligible.size() - 1);
                eligible = {eligible[index]};
            }
            for (const auto* entry : eligible) {
                if (entry->chanceNone && roll() * 100 < entry->chanceNone) continue;
                const auto quantity = static_cast<std::uint64_t>(entry->count) * ((list.flags & 2) ? 1U : count);
                if (quantity > 100000) return false;
                if (quantity && !Draw(entry->form, static_cast<unsigned>(quantity), level, evaluate, roll, grant, depth + 1)) return false;
            }
        }
        return true;
    }
};
}
