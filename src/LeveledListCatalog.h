#pragma once

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cstdint>
#include <iterator>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "PluginCatalog.h"
#include "PluginCatalogRules.h"

namespace b21tfa::leveled {

inline constexpr int kSchemaVersion = 1;

// A list or entry number: the literal FO76 value plus the global and/or curve authored
// beside it. Roller::Resolve decides which part wins.
struct Value {
    float value{};
    std::string global;  // output key of a GLOB
    std::string curve;   // source key into Catalog::curves
    bool unresolved{};
};

struct Param {
    bool isForm{};
    std::optional<std::string> form;  // output key; nullopt when the source form has no output
    std::string source;
    std::uint32_t raw{};
};

enum class Op { Equal, NotEqual, Greater, GreaterOrEqual, Less, LessOrEqual };
// InstanceOwner: the player owning the subject's instanced cell (FO76 run-on 15). Players: FO76's
// ActivePlayers/PotentialPlayers (11/12), the players in the roll's quest instance.
enum class RunOn { Subject, Target, Reference, InstanceOwner, Players, Unsupported };

struct Condition {
    std::uint16_t function{};
    Op op{Op::Equal};
    bool orNext{};
    bool swap{};
    std::uint8_t unsupportedFlags{};
    float value{};
    std::string global;  // comparison global; empty compares against `value`
    std::array<std::optional<Param>, 2> params;
    RunOn runOn{RunOn::Subject};
    std::string reference;
    std::int32_t param3{-1};
    bool unresolved{};
};

struct Extra {
    std::string owner;
    std::string global;
    std::optional<std::int32_t> rank;
    float health{1.0f};
};

struct Entry {
    std::string form;
    Value level{1.0f};
    Value count{1.0f};
    Value chanceNone;  // LVOV: chance-none of a uniform pick, weight under 0x200
    std::optional<Extra> extra;
    std::vector<Condition> conditions;
};

enum class Scope { Always, SeventySix };

namespace flags {
inline constexpr std::uint16_t kAllLevels = 0x01;
inline constexpr std::uint16_t kEachInCount = 0x02;
inline constexpr std::uint16_t kUseAll = 0x04;
inline constexpr std::uint16_t kDisableIfNothing = 0x08;
inline constexpr std::uint16_t kFirstMatch = 0x40;
inline constexpr std::uint16_t kShiftUp = 0x80;
inline constexpr std::uint16_t kWeighted = 0x200;
inline constexpr std::uint16_t kKnown =
    kAllLevels | kEachInCount | kUseAll | kDisableIfNothing | kFirstMatch | kShiftUp | kWeighted;
// The roll never reads these: 0x10 marks a placed ref as a dispenser (per-player pickup),
// 0x20 is "don't show as marker" and 0x100 "workshop list".
inline constexpr std::uint16_t kIgnored = 0x10 | 0x20 | 0x100;
}

struct List {
    std::string source;
    std::string target;
    std::string editorID;
    std::string signature;
    Scope scope{Scope::SeventySix};
    std::uint16_t flags{};
    Value chanceNone;
    Value maxCount;
    std::vector<Condition> conditions;
    std::vector<Entry> entries;
    std::string quest;  // DIQO, by source key: the quest whose instance a Players run-on reads
    std::uint16_t file{};  // index into Catalog::files
};

using Point = std::pair<float, float>;
using Polygon = std::vector<Point>;

struct Region {
    std::string world;
    bool nuke{};
    std::vector<Polygon> polygons;
};

inline constexpr std::array<std::string_view, 5> kAxisNames{"main", "sub", "variant", "critter_a", "critter_b"};

struct AxisKeyword {
    std::string actorValue;
    std::string keyword;
};

using Weights = std::vector<std::pair<std::string, float>>;  // keyword key, weight

struct EssLocation {
    std::string location;
    std::array<Weights, kAxisNames.size()> weights;
};

struct Ess {
    std::array<std::vector<AxisKeyword>, kAxisNames.size()> axes;
    std::string ignoredKeyword;
    std::string allowLoadedRerollKeyword;
    float rerollSeconds{1200};
    float recheckSeconds{60};
    std::vector<EssLocation> locations;
    std::unordered_map<std::string, std::string> placedLocations;  // placed ACHR key -> location key
};

struct Catalog {
    std::string sourcePlugin;
    std::vector<List> lists;
    std::unordered_map<std::string, std::vector<Condition>> conditionForms;  // source key
    std::unordered_map<std::string, std::vector<Point>> curves;               // source key; sorted by x
    std::unordered_map<std::string, Region> regions;                          // source key
    std::unordered_map<std::string, std::string> delegates;                   // NPC key -> LVLN key
    Ess ess;
    std::unordered_map<std::string, std::size_t> byTarget;
    std::vector<std::string> files;     // plugins whose documents were applied, in load order
    std::vector<std::string> warnings;  // merge notes for the log

    const List* FindList(const std::string& target) const
    {
        const auto found = byTarget.find(target);
        return found == byTarget.end() ? nullptr : &lists[found->second];
    }
};

inline std::optional<std::pair<std::string, std::uint32_t>> SplitKey(std::string_view key)
{
    const auto colon = key.rfind(':');
    if (colon == std::string_view::npos || colon == 0 || key.size() - colon - 1 != 6) return std::nullopt;
    std::uint32_t id{};
    const auto* first = key.data() + colon + 1;
    const auto* last = key.data() + key.size();
    const auto [end, error] = std::from_chars(first, last, id, 16);
    if (error != std::errc{} || end != last) return std::nullopt;
    return std::pair{std::string(key.substr(0, colon)), id};
}

// Flat outside the authored range, linear between points: the converter's rule without its rounding.
inline float CurveAt(const std::vector<Point>& points, float x)
{
    if (points.empty()) return 0.0f;
    if (x <= points.front().first) return points.front().second;
    if (x >= points.back().first) return points.back().second;
    const auto upper = std::upper_bound(points.begin(), points.end(), x,
        [](float value, const Point& point) { return value < point.first; });
    const auto& [x1, y1] = *upper;
    const auto& [x0, y0] = *std::prev(upper);
    return x1 == x0 ? y1 : y0 + (y1 - y0) * (x - x0) / (x1 - x0);
}

namespace detail {
inline const nlohmann::json& Member(const nlohmann::json& node, const std::string& name)
{
    static const nlohmann::json empty = nlohmann::json::object();
    if (!node.is_object()) return empty;
    const auto found = node.find(name);
    return found == node.end() || found->is_null() ? empty : *found;
}

inline std::string Text(const nlohmann::json& node, const std::string& name)
{
    if (!node.is_object()) return {};
    const auto found = node.find(name);
    return found == node.end() || !found->is_string() ? std::string{} : found->get<std::string>();
}

inline Value ParseValue(const nlohmann::json& node, float fallback)
{
    Value out{fallback};
    out.value = catalog::ValueOr(node, "value", fallback);
    out.global = Text(node, "global");
    out.curve = Text(node, "curve");
    out.unresolved = catalog::ValueOr(node, "unresolved", false);
    return out;
}

inline std::optional<Op> ParseOp(std::string_view text)
{
    constexpr std::array<std::pair<std::string_view, Op>, 6> ops{{{"==", Op::Equal}, {"!=", Op::NotEqual},
        {">", Op::Greater}, {">=", Op::GreaterOrEqual}, {"<", Op::Less}, {"<=", Op::LessOrEqual}}};
    for (const auto& [name, op] : ops)
        if (name == text) return op;
    return std::nullopt;
}

inline std::optional<Param> ParseParam(const nlohmann::json& node)
{
    if (!node.is_object()) return std::nullopt;
    Param out;
    if (node.contains("raw")) {
        out.raw = node.at("raw").get<std::uint32_t>();
        return out;
    }
    out.isForm = true;
    out.source = Text(node, "source");
    if (auto form = Text(node, "form"); !form.empty()) out.form = std::move(form);
    return out;
}

inline Condition ParseCondition(const nlohmann::json& node)
{
    Condition out;
    out.function = node.at("function").get<std::uint16_t>();
    const auto op = ParseOp(Text(node, "op"));
    out.op = op.value_or(Op::Equal);
    out.orNext = catalog::ValueOr(node, "or", false);
    out.swap = catalog::ValueOr(node, "swap", false);
    out.unsupportedFlags = catalog::ValueOr(node, "unsupported_flags", std::uint8_t{0});
    out.value = catalog::ValueOr(node, "value", 0.0f);
    out.global = Text(node, "global");
    const auto& params = Member(node, "params");
    if (params.is_array())
        for (std::size_t i = 0; i < out.params.size() && i < params.size(); ++i) out.params[i] = ParseParam(params[i]);
    const auto runOn = Text(node, "run_on");
    out.runOn = runOn == "subject" ? RunOn::Subject
              : runOn == "target" ? RunOn::Target
              : runOn == "reference" ? RunOn::Reference
              : runOn == "instance_owner" ? RunOn::InstanceOwner
              : runOn == "active_players" || runOn == "potential_players" ? RunOn::Players
              : RunOn::Unsupported;
    out.reference = Text(node, "reference");
    out.param3 = catalog::ValueOr(node, "param3", -1);
    out.unresolved = catalog::ValueOr(node, "unresolved", false) || !op;
    return out;
}

// A condition row that cannot be read stays as an unresolved condition, so its list rolls through FO4 rather
// than losing the condition.
inline std::vector<Condition> ParseConditions(const nlohmann::json& node, std::vector<std::string>* skipped = nullptr)
{
    std::vector<Condition> out;
    if (node.is_array())
        for (const auto& row : node) {
            try {
                out.push_back(ParseCondition(row));
            } catch (const std::exception& error) {
                out.push_back({});
                out.back().unresolved = true;
                if (skipped) skipped->push_back("condition " + row.dump().substr(0, 80) + ": " + error.what());
            }
        }
    return out;
}

inline Entry ParseEntry(const nlohmann::json& node, std::vector<std::string>* skipped)
{
    Entry out;
    out.form = node.at("form").get<std::string>();
    out.level = ParseValue(Member(node, "level"), 1.0f);
    out.count = ParseValue(Member(node, "count"), 1.0f);
    out.chanceNone = ParseValue(Member(node, "chance_none"), 0.0f);
    out.conditions = ParseConditions(Member(node, "conditions"), skipped);
    if (const auto& extra = Member(node, "extra"); !extra.empty()) {
        Extra parsed;
        parsed.owner = Text(extra, "owner");
        parsed.global = Text(extra, "global");
        if (const auto rank = extra.find("rank"); rank != extra.end() && rank->is_number_integer()) parsed.rank = rank->get<std::int32_t>();
        parsed.health = catalog::ValueOr(extra, "health", 1.0f);
        out.extra = std::move(parsed);
    }
    return out;
}

inline List ParseList(const nlohmann::json& node, std::vector<std::string>* skipped = nullptr)
{
    List out;
    out.source = Text(node, "source");
    out.target = node.at("target").get<std::string>();
    out.editorID = Text(node, "editor_id");
    out.signature = Text(node, "signature");
    out.scope = Text(node, "scope") == "always" ? Scope::Always : Scope::SeventySix;
    out.flags = catalog::ValueOr(node, "flags", std::uint16_t{0});
    out.chanceNone = ParseValue(Member(node, "chance_none"), 0.0f);
    out.maxCount = ParseValue(Member(node, "max_count"), 0.0f);
    out.conditions = ParseConditions(Member(node, "conditions"), skipped);
    out.quest = Text(node, "quest");
    out.file = catalog::ValueOr(node, "file", std::uint16_t{0});
    const auto& entries = Member(node, "entries");
    if (entries.is_array())
        for (const auto& row : entries) {
            try {
                out.entries.push_back(ParseEntry(row, skipped));
            } catch (const std::exception& error) {
                if (skipped) skipped->push_back(out.target + " entry " + row.dump().substr(0, 80) + ": " + error.what());
            }
        }
    return out;
}

inline Point ParsePoint(const nlohmann::json& node) { return {node.at(0).get<float>(), node.at(1).get<float>()}; }

inline void ParseEss(const nlohmann::json& node, Ess& out)
{
    const auto& axes = Member(node, "axes");
    for (std::size_t axis = 0; axis < kAxisNames.size(); ++axis) {
        const auto& rows = Member(axes, std::string(kAxisNames[axis]));
        if (!rows.is_array()) continue;
        for (const auto& row : rows) out.axes[axis].push_back({Text(row, "actor_value"), Text(row, "keyword")});
    }
    out.ignoredKeyword = Text(node, "ignored_keyword");
    out.allowLoadedRerollKeyword = Text(node, "allow_loaded_reroll_keyword");
    out.rerollSeconds = catalog::ValueOr(node, "reroll_seconds", 1200.0f);
    out.recheckSeconds = catalog::ValueOr(node, "recheck_seconds", 60.0f);
    const auto& locations = Member(node, "locations");
    if (locations.is_array()) {
        for (const auto& row : locations) {
            EssLocation location{Text(row, "location")};
            const auto& weights = Member(row, "weights");
            for (std::size_t axis = 0; axis < kAxisNames.size(); ++axis) {
                const auto& pairs = Member(weights, std::string(kAxisNames[axis]));
                if (!pairs.is_array()) continue;
                for (const auto& pair : pairs)
                    if (pair.is_array() && pair.size() == 2 && pair[0].is_string() && pair[1].is_number())
                        location.weights[axis].emplace_back(pair[0].get<std::string>(), pair[1].get<float>());
            }
            out.locations.push_back(std::move(location));
        }
    }
    for (const auto& [ref, location] : Member(node, "placed_locations").items())
        if (location.is_string()) out.placedLocations.emplace(ref, location.get<std::string>());
}
}

inline Catalog ParseMerged(const nlohmann::json& root)
{
    using namespace detail;
    Catalog out;
    out.sourcePlugin = Text(root, "source_plugin");
    const auto& lists = Member(root, "lists");
    if (lists.is_array()) {
        for (const auto& row : lists) {
            try {
                auto list = ParseList(row, &out.warnings);
                if (out.byTarget.emplace(list.target, out.lists.size()).second) out.lists.push_back(std::move(list));
            } catch (const std::exception& error) {
                out.warnings.push_back("skipped list " + Text(row, "target") + ": " + error.what());
            }
        }
    }
    for (const auto& [key, rows] : Member(root, "condition_forms").items())
        out.conditionForms.emplace(key, ParseConditions(rows, &out.warnings));
    const auto point = [&](const nlohmann::json& row, std::vector<Point>& into, const std::string& owner) {
        if (row.is_array() && row.size() == 2 && row[0].is_number() && row[1].is_number()) into.push_back(ParsePoint(row));
        else out.warnings.push_back("skipped point " + row.dump().substr(0, 40) + " of " + owner);
    };
    for (const auto& [key, curve] : Member(root, "curves").items()) {
        std::vector<Point> points;
        const auto& rows = Member(curve, "points");
        if (rows.is_array())
            for (const auto& row : rows) point(row, points, key);
        std::ranges::stable_sort(points, {}, &Point::first);
        out.curves.emplace(key, std::move(points));
    }
    for (const auto& [key, row] : Member(root, "regions").items()) {
        Region region{Text(row, "world"), catalog::ValueOr(row, "nuke", false)};
        const auto& polygons = Member(row, "polygons");
        if (polygons.is_array()) {
            for (const auto& polygon : polygons) {
                Polygon points;
                for (const auto& row : polygon.is_array() ? polygon : nlohmann::json::array()) point(row, points, key);
                region.polygons.push_back(std::move(points));
            }
        }
        out.regions.emplace(key, std::move(region));
    }
    for (const auto& [npc, list] : Member(root, "delegates").items())
        if (list.is_string()) out.delegates.emplace(npc, list.get<std::string>());
    ParseEss(Member(root, "ess"), out.ess);
    return out;
}

namespace detail {
inline std::string Lower(std::string_view text)
{
    std::string out(text);
    for (auto& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}
}

// Applies the plugins' documents in load order: per section and key a
// later plugin replaces the whole earlier entry, `remove` deletes it. `ess` is FO76's world, so only the
// SeventySix.esm document supplies it. A document with another version is skipped with a warning.
inline Catalog ParseCatalog(const std::vector<catalog::CatalogDocument>& documents)
{
    using Rows = std::map<std::string, nlohmann::json>;
    const auto byMapKey = [](const nlohmann::json&, const std::string& key) { return std::optional<std::string>(key); };
    Rows lists, conditionForms, curves, regions, delegates;
    nlohmann::json settings = nlohmann::json::object();
    const nlohmann::json* ess = nullptr;
    std::vector<std::string> files, warnings;
    for (const auto& document : documents) {
        const auto& json = document.json;
        const auto version = catalog::ValueOr(json, "version", 0);
        if (version != kSchemaVersion) {
            warnings.push_back(document.plugin + " has catalog version " + std::to_string(version) + ", not " +
                               std::to_string(kSchemaVersion) + "; skipped");
            continue;
        }
        const auto file = static_cast<std::uint16_t>(files.size());
        files.push_back(document.plugin);
        if (const auto found = json.find("settings"); found != json.end()) catalog::MergeSettings(settings, *found);
        if (const auto found = json.find("lists"); found != json.end() && found->is_array()) {
            auto rows = *found;
            for (auto& row : rows)
                if (row.is_object()) row["file"] = file;
            catalog::MergeSection(lists, rows, [](const nlohmann::json& entry, const std::string&) -> std::optional<std::string> {
                const auto target = entry.find("target");
                if (target == entry.end() || !target->is_string()) return std::nullopt;
                return target->get<std::string>();
            });
        }
        const auto merge = [&](Rows& into, const char* section) {
            if (const auto found = json.find(section); found != json.end()) catalog::MergeSection(into, *found, byMapKey);
        };
        merge(conditionForms, "condition_forms");
        merge(curves, "curves");
        merge(regions, "regions");
        merge(delegates, "delegates");
        if (const auto found = json.find("ess"); found != json.end()) {
            if (detail::Lower(document.plugin) == "seventysix.esm") ess = &*found;
            else warnings.push_back(document.plugin + " carries ESS data; only SeventySix.esm supplies it, so it is ignored");
        }
    }
    if (files.empty()) throw std::runtime_error("no leveled-list catalog document has version " + std::to_string(kSchemaVersion));

    nlohmann::json root = nlohmann::json::object();
    root["source_plugin"] = catalog::ValueOr(settings, "source_plugin", std::string{});
    root["lists"] = nlohmann::json::array();
    for (auto& [key, row] : lists) root["lists"].push_back(std::move(row));
    const auto object = [&](const char* name, Rows& rows) {
        auto& node = root[name] = nlohmann::json::object();
        for (auto& [key, row] : rows) node[key] = std::move(row);
    };
    object("condition_forms", conditionForms);
    object("curves", curves);
    object("regions", regions);
    object("delegates", delegates);
    if (ess) root["ess"] = *ess;
    auto out = ParseMerged(root);
    out.files = std::move(files);
    warnings.insert(warnings.end(), out.warnings.begin(), out.warnings.end());
    out.warnings = std::move(warnings);
    return out;
}

// One document standing for SeventySix.esm.
inline Catalog ParseCatalog(const nlohmann::json& document)
{
    return ParseCatalog(std::vector<catalog::CatalogDocument>{{"SeventySix.esm", document}});
}

// True when a value or condition of the list can't be evaluated as FO76 authored it.
// Such a list rolls through FO4, whole.
inline bool HasUnresolvedValues(const List& list, const Catalog& catalog)
{
    const auto value = [&](const Value& v) { return v.unresolved || (!v.curve.empty() && !catalog.curves.contains(v.curve)); };
    const auto conditions = [](const std::vector<Condition>& rows) { return std::ranges::any_of(rows, &Condition::unresolved); };
    if (value(list.chanceNone) || value(list.maxCount) || conditions(list.conditions)) return true;
    return std::ranges::any_of(list.entries, [&](const Entry& entry) {
        return value(entry.level) || value(entry.count) || value(entry.chanceNone) || conditions(entry.conditions);
    });
}

}
