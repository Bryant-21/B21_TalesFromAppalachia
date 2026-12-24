#pragma once

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <functional>
#include <stdexcept>
#include <string>
#include <vector>

#include <map>
#include <optional>

#include <nlohmann/json.hpp>

#include "PluginCatalogRules.h"

// FO76's conditional leveled lists. The conversion
// keeps the lists but drops their conditions and global quantities, so Tales rolls them here.
namespace b21tfa::contextual_loot {

enum class Function : std::uint8_t { Constant, Random, Level, Double, Prior, Within, Plan, Ammo };

struct Condition {
    Function function{};
    std::uint8_t op{};
    float value{};
    bool orNext{};
    float constant{};
    std::uint32_t parameter{};
};

struct Entry {
    bool list{};
    std::uint32_t target{};
    std::uint32_t count{1};
    std::uint32_t level{1};
    float chanceNone{};
    std::vector<Condition> conditions;
};

inline constexpr std::uint8_t kAllLevels = 1;
inline constexpr std::uint8_t kEachItem = 2;
inline constexpr std::uint8_t kUseAll = 4;
inline constexpr std::uint8_t kFirstMatch = 64;

struct List {
    std::uint8_t flags{};
    std::uint32_t max{};
    std::vector<Condition> conditions;
    std::vector<Entry> entries;
};

struct FormKey {
    std::string plugin;
    std::uint32_t id{};
    bool leveled{};
};

struct RewardItem {
    std::uint32_t list{};
    std::uint32_t count{1};
    std::uint8_t row{};
};

struct RewardBlock {
    std::vector<Condition> conditions;
    std::uint32_t xp{};
    std::vector<RewardItem> items;
};

struct AmmoGroup {
    FormKey keyword;
    std::vector<std::uint32_t> ammo;
};

struct Token {
    FormKey token;
    FormKey list;
    std::uint32_t root{};
};

struct CountFix {
    FormKey list;
    FormKey root;
    std::uint16_t level{};
    std::uint16_t count{};
};

inline constexpr std::uint8_t kGeneralRow = 3;

struct Catalog {
    std::vector<FormKey> items;
    std::vector<List> lists;
    std::vector<AmmoGroup> ammoGroups;
    std::vector<RewardBlock> rewards;
    std::vector<Token> tokens;
    std::vector<CountFix> counts;
    // "what: why" for each list, entry, group, reward, token or count the reader dropped.
    std::vector<std::string> skipped;

    // Merges the per-plugin documents (load order, version 1) into the index-linked form Parse reads:
    // lists/ammo_groups/rewards/tokens/counts replace per key (later plugin wins, "remove" deletes), and
    // every FormKey link becomes an index into the merged tables.
    static nlohmann::json Merge(const std::vector<nlohmann::json>& documents)
    {
        using nlohmann::json;
        std::map<std::string, json> lists, groups, rewards, tokens, counts;
        const auto idKey = [](const json& entry, const std::string&) -> std::optional<std::string> {
            const auto found = entry.find("id");
            if (found == entry.end() || !found->is_string()) return std::nullopt;
            const auto key = catalog::ParseFormKey(found->get_ref<const std::string&>());
            return key ? std::optional{Normalized(*key)} : std::nullopt;
        };
        const auto formField = [](const char* field) {
            return [field](const json& entry, const std::string&) -> std::optional<std::string> {
                const auto found = entry.find(field);
                if (found == entry.end() || !found->is_string()) return std::nullopt;
                const auto key = catalog::ParseFormKey(found->get_ref<const std::string&>());
                return key ? std::optional{Normalized(*key)} : std::nullopt;
            };
        };
        const auto stringId = [](const json& entry, const std::string&) -> std::optional<std::string> {
            const auto found = entry.find("id");
            if (found == entry.end() || !found->is_string()) return std::nullopt;
            return found->get<std::string>();
        };
        const auto countKey = [](const json& entry, const std::string&) -> std::optional<std::string> {
            const auto list = entry.find("list"), root = entry.find("root"), level = entry.find("level");
            if (list == entry.end() || root == entry.end() || level == entry.end() || !list->is_string() || !root->is_string() ||
                !level->is_number_integer())
                return std::nullopt;
            const auto a = catalog::ParseFormKey(list->get_ref<const std::string&>());
            const auto b = catalog::ParseFormKey(root->get_ref<const std::string&>());
            return a && b ? std::optional{Normalized(*a) + "|" + Normalized(*b) + "|" + std::to_string(level->get<int>())} : std::nullopt;
        };
        for (const auto& document : documents) {
            const auto version = document.find("version");
            if (version == document.end() || !version->is_number_integer() || version->get<int>() != 1)
                throw std::runtime_error("unsupported contextual loot catalog version");
            const auto section = [&](const char* name, std::map<std::string, json>& into, const auto& keyOf) {
                if (const auto found = document.find(name); found != document.end()) catalog::MergeSection(into, *found, keyOf);
            };
            section("lists", lists, idKey);
            section("ammo_groups", groups, formField("keyword"));
            section("rewards", rewards, stringId);
            section("tokens", tokens, formField("token"));
            section("counts", counts, countKey);
        }

        std::map<std::string, std::uint32_t> listIndex, itemIndex, groupIndex;
        std::vector<json> items;
        const auto form = [](const std::string& text) {
            const auto key = catalog::ParseFormKey(text);
            if (!key) throw std::runtime_error("invalid form key " + text);
            return json{{"plugin", key->plugin}, {"id", key->id}};
        };
        const auto keyOf = [&](const std::string& text) {
            const auto key = catalog::ParseFormKey(text);
            if (!key) throw std::runtime_error("invalid form key " + text);
            return Normalized(*key);
        };
        const auto internItem = [&](const std::string& text) {
            const auto key = keyOf(text);
            const auto [it, added] = itemIndex.try_emplace(key, static_cast<std::uint32_t>(items.size()));
            if (added) items.push_back(form(text));
            return it->second;
        };
        const auto lookup = [](const std::map<std::string, std::uint32_t>& table, const std::string& key, const char* what) {
            const auto found = table.find(key);
            if (found == table.end()) throw std::runtime_error(std::string("unknown ") + what + " " + key);
            return found->second;
        };
        for (const auto& [key, entry] : lists) listIndex.emplace(key, static_cast<std::uint32_t>(listIndex.size()));
        for (const auto& [key, entry] : groups) groupIndex.emplace(key, static_cast<std::uint32_t>(groupIndex.size()));

        const auto translateConditions = [&](const json& rows) {
            json result = json::array();
            for (auto row : rows) {
                if (row.value("f", "") == "ammo") {
                    row["group"] = lookup(groupIndex, keyOf(row.at("keyword").get<std::string>()), "ammo group");
                    row.erase("keyword");
                }
                result.push_back(std::move(row));
            }
            return result;
        };

        // Lists and ammo groups are linked by index, so an unreadable one stays as an empty placeholder; any
        // other unreadable row is dropped. Each lands in "skipped".
        json skipped = json::array();
        const auto attempt = [&](const std::string& what, auto&& read) {
            try {
                read();
                return true;
            } catch (const std::exception& error) {
                skipped.push_back(what + ": " + error.what());
                return false;
            }
        };
        json outLists = json::array(), outGroups = json::array(), outRewards = json::array(), outTokens = json::array(), outCounts = json::array();
        for (const auto& [key, entry] : lists) {
            json out;
            if (!attempt("list " + key, [&] {
                    out = {{"flags", entry.at("flags")}, {"max", entry.at("max")}, {"conditions", translateConditions(entry.at("conditions"))},
                        {"entries", json::array()}};
                    for (auto row : entry.at("entries"))
                        attempt("list " + key + " entry", [&] {
                            if (row.contains("list")) row["list"] = lookup(listIndex, keyOf(row.at("list").get<std::string>()), "list");
                            else row["item"] = internItem(row.at("item").get<std::string>());
                            row["conditions"] = translateConditions(row.at("conditions"));
                            out["entries"].push_back(std::move(row));
                        });
                }))
                out = {{"flags", 0}, {"max", 0}, {"conditions", json::array()}, {"entries", json::array()}};
            outLists.push_back(std::move(out));
        }
        for (const auto& [key, entry] : groups) {
            json out;
            if (!attempt("ammo group " + key, [&] {
                    json ammo = json::array();
                    for (const auto& item : entry.at("ammo")) ammo.push_back(internItem(item.get<std::string>()));
                    out = {{"keyword", form(entry.at("keyword").get<std::string>())}, {"ammo", std::move(ammo)}};
                }))
                out = {{"keyword", {{"plugin", ""}, {"id", 0}}}, {"ammo", json::array()}};
            outGroups.push_back(std::move(out));
        }
        for (const auto& [key, entry] : rewards)
            attempt("reward " + key, [&] {
                json out = {{"conditions", translateConditions(entry.at("conditions"))}, {"xp", entry.at("xp")}, {"items", json::array()}};
                for (auto row : entry.at("items"))
                    attempt("reward " + key + " item", [&] {
                        row["list"] = lookup(listIndex, keyOf(row.at("list").get<std::string>()), "list");
                        out["items"].push_back(std::move(row));
                    });
                outRewards.push_back(std::move(out));
            });
        for (const auto& [key, entry] : tokens)
            attempt("token " + key, [&] {
                outTokens.push_back({{"token", form(entry.at("token").get<std::string>())}, {"list", form(entry.at("list").get<std::string>())},
                    {"root", lookup(listIndex, keyOf(entry.at("root").get<std::string>()), "list")}});
            });
        for (const auto& [key, entry] : counts)
            attempt("count " + key, [&] {
                outCounts.push_back({{"list", form(entry.at("list").get<std::string>())}, {"root", form(entry.at("root").get<std::string>())},
                    {"level", entry.at("level")}, {"count", entry.at("count")}});
            });
        return {{"version", 1}, {"items", std::move(items)}, {"lists", std::move(outLists)}, {"ammo_groups", std::move(outGroups)},
            {"rewards", std::move(outRewards)}, {"tokens", std::move(outTokens)}, {"counts", std::move(outCounts)},
            {"skipped", std::move(skipped)}};
    }

    static Catalog Parse(const std::vector<nlohmann::json>& documents) { return Parse(Merge(documents)); }

    static Catalog Parse(const nlohmann::json& json)
    {
        if (json.at("version").get<int>() != 1) throw std::runtime_error("unsupported contextual loot catalog version");
        Catalog catalog;
        if (const auto found = json.find("skipped"); found != json.end() && found->is_array())
            for (const auto& row : *found) catalog.skipped.push_back(row.is_string() ? row.get<std::string>() : row.dump());
        // Same rule as Merge: an unreadable list or ammo group becomes an empty placeholder, any other row is dropped.
        const auto attempt = [&](const std::string& what, auto&& read) {
            try {
                read();
                return true;
            } catch (const std::exception& error) {
                catalog.skipped.push_back(what + ": " + error.what());
                return false;
            }
        };
        for (const auto& row : json.at("items")) catalog.items.push_back(Form(row));
        catalog.lists.resize(json.at("lists").size());
        const auto& groups = json.at("ammo_groups");
        for (std::size_t i = 0; i < catalog.lists.size(); ++i) {
            const auto& row = json.at("lists")[i];
            auto& list = catalog.lists[i];
            if (!attempt("list " + std::to_string(i), [&] {
                    const auto flags = row.at("flags").get<std::uint32_t>();
                    if (flags & ~std::uint32_t{kAllLevels | kEachItem | kUseAll | kFirstMatch}) throw std::runtime_error("unsupported list flags");
                    list.flags = static_cast<std::uint8_t>(flags);
                    list.max = row.at("max").get<std::uint32_t>();
                    list.conditions = Conditions(row.at("conditions"), groups.size(), false);
                })) {
                list = {};
                continue;
            }
            for (const auto& value : row.at("entries"))
                attempt("list " + std::to_string(i) + " entry", [&] {
                    Entry entry;
                    entry.list = value.contains("list");
                    entry.target = value.at(entry.list ? "list" : "item").get<std::uint32_t>();
                    if (entry.target >= (entry.list ? catalog.lists.size() : catalog.items.size()))
                        throw std::runtime_error("entry target out of range");
                    entry.count = value.at("count").get<std::uint32_t>();
                    entry.level = value.at("level").get<std::uint32_t>();
                    entry.chanceNone = value.at("chance_none").get<float>();
                    if (!entry.count || !std::isfinite(entry.chanceNone) || entry.chanceNone < 0 || entry.chanceNone > 100)
                        throw std::runtime_error("invalid entry quantity or chance");
                    entry.conditions = Conditions(value.at("conditions"), groups.size(), !entry.list);
                    list.entries.push_back(std::move(entry));
                });
        }
        for (const auto& row : groups) {
            AmmoGroup group;
            if (!attempt("ammo group " + std::to_string(catalog.ammoGroups.size()), [&] {
                    group = {Form(row.at("keyword")), row.at("ammo").get<std::vector<std::uint32_t>>()};
                    for (const auto item : group.ammo)
                        if (item >= catalog.items.size()) throw std::runtime_error("ammo item out of range");
                }))
                group = {};
            catalog.ammoGroups.push_back(std::move(group));
        }
        for (const auto& row : json.at("rewards"))
            attempt("reward " + std::to_string(catalog.rewards.size()), [&] {
                RewardBlock block{Conditions(row.at("conditions"), groups.size(), false), row.at("xp").get<std::uint32_t>(), {}};
                for (const auto& value : row.at("items"))
                    attempt("reward item", [&] {
                        RewardItem item{value.at("list").get<std::uint32_t>(), value.at("count").get<std::uint32_t>(), value.at("row").get<std::uint8_t>()};
                        if (item.list >= catalog.lists.size() || item.row > kGeneralRow) throw std::runtime_error("invalid reward item");
                        block.items.push_back(item);
                    });
                catalog.rewards.push_back(std::move(block));
            });
        for (const auto& row : json.at("tokens"))
            attempt("token", [&] {
                Token token{Form(row.at("token")), Form(row.at("list")), row.at("root").get<std::uint32_t>()};
                if (token.root >= catalog.lists.size()) throw std::runtime_error("token root out of range");
                catalog.tokens.push_back(std::move(token));
            });
        for (const auto& row : json.at("counts"))
            attempt("count", [&] {
                catalog.counts.push_back({Form(row.at("list")), Form(row.at("root")), row.at("level").get<std::uint16_t>(), row.at("count").get<std::uint16_t>()});
            });
        std::vector<std::uint8_t> state(catalog.lists.size());
        for (std::uint32_t i = 0; i < catalog.lists.size(); ++i) catalog.CheckAcyclic(i, state);
        return catalog;
    }

private:
    static std::string Normalized(const catalog::FormKey& key)
    {
        char id[9];
        std::snprintf(id, sizeof id, "%08X", key.id);
        return key.plugin + ":" + id;
    }

    static FormKey Form(const nlohmann::json& row)
    {
        return {row.at("plugin").get<std::string>(), row.at("id").get<std::uint32_t>(), catalog::ValueOr(row, "leveled", false)};
    }

    static std::vector<Condition> Conditions(const nlohmann::json& rows, std::size_t groups, bool itemEntry)
    {
        static const std::vector<std::pair<std::string, Function>> names{{"constant", Function::Constant},
            {"random", Function::Random}, {"level", Function::Level}, {"double", Function::Double},
            {"prior", Function::Prior}, {"within", Function::Within}, {"plan", Function::Plan}, {"ammo", Function::Ammo}};
        std::vector<Condition> result;
        for (const auto& row : rows) {
            Condition condition;
            const auto name = row.at("f").get<std::string>();
            const auto found = std::ranges::find(names, name, &std::pair<std::string, Function>::first);
            if (found == names.end()) throw std::runtime_error("unknown condition function " + name);
            condition.function = found->second;
            condition.op = row.at("op").get<std::uint8_t>();
            condition.value = row.at("value").get<float>();
            condition.orNext = row.at("or").get<bool>();
            if (condition.op > 5) throw std::runtime_error("unknown condition operator");
            if (condition.function == Function::Constant) condition.constant = row.at("x").get<float>();
            if (condition.function == Function::Prior || condition.function == Function::Within) {
                condition.parameter = row.at("tier").get<std::uint32_t>();
                if (condition.parameter > 2) throw std::runtime_error("reward tier out of range");
            }
            if (condition.function == Function::Ammo) {
                condition.parameter = row.at("group").get<std::uint32_t>();
                if (condition.parameter >= groups) throw std::runtime_error("ammo group out of range");
            }
            if (condition.function == Function::Plan && !itemEntry) throw std::runtime_error("plan condition outside an item entry");
            result.push_back(condition);
        }
        return result;
    }

    void CheckAcyclic(std::uint32_t index, std::vector<std::uint8_t>& state) const
    {
        if (state[index] == 2) return;
        if (state[index] == 1) throw std::runtime_error("cyclic contextual loot list");
        state[index] = 1;
        for (const auto& entry : lists[index].entries)
            if (entry.list) CheckAcyclic(entry.target, state);
        state[index] = 2;
    }
};

struct Context {
    std::uint32_t level{1};
    std::uint8_t prior{};
    std::uint8_t rank{};
    bool doubleMutation{};
    std::function<bool(std::uint32_t item)> planKnown;
    std::function<bool(std::uint32_t group)> ammo;
    // Uniform in [0, bound).
    std::function<std::uint32_t(std::uint32_t bound)> random;
};

struct Grant {
    std::uint32_t item{};
    std::uint32_t count{};
    std::uint8_t row{kGeneralRow};

    bool operator==(const Grant&) const = default;
};

struct Rewards {
    std::vector<Grant> grants;
    std::uint32_t xp{};
};

class Roller {
public:
    Roller(const Catalog& catalog, const Context& context) : catalog_(catalog), context_(context) {}

    std::vector<Grant> Roll(std::uint32_t list, std::uint32_t count = 1, std::uint8_t row = kGeneralRow)
    {
        std::vector<Grant> grants;
        for (std::uint32_t i = 0; i < count; ++i) Evaluate(list, 1, grants);
        for (auto& grant : grants) grant.row = row;
        return Merge(std::move(grants));
    }

    Rewards RollRewards()
    {
        Rewards result;
        std::vector<Grant> grants;
        for (const auto& block : catalog_.rewards) {
            if (!Passes(block.conditions, nullptr)) continue;
            result.xp += block.xp;
            for (const auto& item : block.items)
                for (auto& grant : Roll(item.list, item.count, item.row)) grants.push_back(grant);
        }
        result.grants = Merge(std::move(grants));
        return result;
    }

private:
    static std::vector<Grant> Merge(std::vector<Grant> grants)
    {
        std::vector<Grant> merged;
        for (const auto& grant : grants) {
            auto found = std::ranges::find_if(merged, [&](const Grant& g) { return g.item == grant.item && g.row == grant.row; });
            if (found == merged.end()) merged.push_back(grant);
            else found->count += grant.count;
        }
        return merged;
    }

    float Value(const Condition& condition, const Entry* entry) const
    {
        switch (condition.function) {
        case Function::Constant: return condition.constant;
        case Function::Random: return static_cast<float>(context_.random(100));
        case Function::Level: return static_cast<float>(context_.level);
        case Function::Double: return context_.doubleMutation ? 1.0f : 0.0f;
        case Function::Prior: return (context_.prior >> condition.parameter) & 1U ? 1.0f : 0.0f;
        case Function::Within: return context_.rank > condition.parameter ? 1.0f : 0.0f;
        case Function::Plan: return entry && context_.planKnown && context_.planKnown(entry->target) ? 1.0f : 0.0f;
        case Function::Ammo: return context_.ammo && context_.ammo(condition.parameter) ? 1.0f : 0.0f;
        }
        return 0.0f;
    }

    bool Passes(const std::vector<Condition>& conditions, const Entry* entry) const
    {
        bool result = true, group = false;
        for (const auto& condition : conditions) {
            const auto value = Value(condition, entry);
            const auto target = condition.value;
            const bool pass = condition.op == 0 ? value == target : condition.op == 1 ? value != target :
                condition.op == 2 ? value > target : condition.op == 3 ? value >= target :
                condition.op == 4 ? value < target : value <= target;
            group |= pass;
            if (!condition.orNext) {
                result &= group;
                group = false;
            }
        }
        return result && (conditions.empty() || !conditions.back().orNext || group);
    }

    std::vector<const Entry*> Candidates(const List& list) const
    {
        std::uint32_t highest = 0;
        for (const auto& entry : list.entries)
            if (entry.level <= context_.level) highest = std::max(highest, entry.level);
        std::vector<const Entry*> result;
        for (const auto& entry : list.entries)
            if (entry.level <= context_.level && ((list.flags & kAllLevels) || entry.level == highest)) result.push_back(&entry);
        return result;
    }

    // Returns false when no entry was eligible, which lets a first-match parent try its next entry.
    bool Evaluate(std::uint32_t index, std::uint32_t multiplier, std::vector<Grant>& out, unsigned depth = 0)
    {
        if (depth > 32) throw std::runtime_error("contextual loot list nesting too deep");
        const auto& list = catalog_.lists[index];
        if (!Passes(list.conditions, nullptr)) return false;
        std::vector<Grant> grants;
        bool eligible = false;
        const auto candidates = Candidates(list);
        if (list.flags & kUseAll) {
            for (const auto* entry : candidates)
                if (Passes(entry->conditions, entry)) eligible |= Apply(*entry, list.flags, grants, depth);
        } else if (list.flags & kFirstMatch) {
            for (const auto* entry : candidates)
                if (Passes(entry->conditions, entry) && Apply(*entry, list.flags, grants, depth)) {
                    eligible = true;
                    break;
                }
        } else {
            std::vector<const Entry*> passing;
            for (const auto* entry : candidates)
                if (Passes(entry->conditions, entry)) passing.push_back(entry);
            if (!passing.empty())
                eligible = Apply(*passing[context_.random(static_cast<std::uint32_t>(passing.size()))], list.flags, grants, depth);
        }
        if (list.max) {
            std::uint32_t left = list.max;
            for (auto& grant : grants) {
                grant.count = std::min(grant.count, left);
                left -= grant.count;
            }
            std::erase_if(grants, [](const Grant& grant) { return grant.count == 0; });
        }
        for (auto& grant : grants) {
            grant.count *= multiplier;
            out.push_back(grant);
        }
        return eligible;
    }

    bool Apply(const Entry& entry, std::uint8_t flags, std::vector<Grant>& out, unsigned depth)
    {
        if (entry.chanceNone > 0 && context_.random(10000) < static_cast<std::uint32_t>(std::lround(entry.chanceNone * 100.0f))) return true;
        if (!entry.list) {
            out.push_back({entry.target, entry.count});
            return true;
        }
        if (!(flags & kEachItem)) return Evaluate(entry.target, entry.count, out, depth + 1);
        bool eligible = false;
        for (std::uint32_t i = 0; i < entry.count; ++i) eligible |= Evaluate(entry.target, 1, out, depth + 1);
        return eligible;
    }

    const Catalog& catalog_;
    const Context& context_;
};

}
