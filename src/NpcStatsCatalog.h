#pragma once

#include <algorithm>
#include <map>
#include <charconv>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "PluginCatalogRules.h"

// BACUP's NpcStats catalog: the FO76 curve tables behind converted enemies' health,
// resistances, kill XP and damage.
namespace b21tfa::npcstats {

inline constexpr int kSchemaVersion = 1;

using Point = std::pair<float, float>;

// Curve-table evaluation.
// Points are read in authored order, at most 64, each x clamped to the previous one; the
// first segment holds the first y from x = 0; x is clamped to [0, last x]; a segment whose
// y changes is linear, otherwise constant.
inline std::optional<float> CurveAt(const std::vector<Point>& authored, float x)
{
    if (authored.empty()) return std::nullopt;
    const auto count = std::min<std::size_t>(authored.size(), 64);
    auto [previousX, previousY] = authored.front();
    float end = previousX;
    std::vector<Point> points{authored.front()};
    for (std::size_t i = 1; i < count; ++i) {
        previousX = std::max(authored[i].first, previousX);
        points.emplace_back(previousX, authored[i].second);
    }
    const float last = points.back().first;
    x = x <= last ? std::max(x, 0.0f) : last;
    if (x <= end) return points.front().second;
    for (std::size_t i = 1; i < points.size(); ++i) {
        const float start = end;
        end += points[i].first - points[i - 1].first;
        if (end < x) continue;
        const float y0 = points[i - 1].second;
        const float y1 = points[i].second;
        if (y0 == y1) return y0;
        const float t = (x - start) * (1.0f / (points[i].first - points[i - 1].first));
        return (1.0f - t) * y0 + t * y1;
    }
    return points.back().second;
}

struct Property {
    float value{};
    std::string curve;  // source CURV key; empty when the row has none
};

using Properties = std::unordered_map<std::string, Property>;  // output AVIF key -> row

struct Npc {
    std::string source;
    std::string editorId;
    bool autoCalc{};
    std::string healthCurve;  // CVT0
    std::string xpCurve;      // CVT2
    std::string race;         // source key of the NPC's own FO76 race
    Properties properties;
};

struct Unarmed {
    std::string damage;                                    // source CURV key
    std::unordered_map<std::string, std::string> types;    // output DMGT key -> source CURV key
};

struct Race {
    std::string output;
    std::string editorId;
    int xp{};
    Properties properties;
    std::optional<Unarmed> unarmed;
};

struct Scaled {
    std::string curve;
    float baked{};  // the number BACUP wrote into the converted record
};

struct Weapon {
    std::string editorId;
    std::optional<Scaled> damage;
    std::unordered_map<std::string, Scaled> types;  // output DMGT key
};

struct Armor {
    std::string editorId;
    std::unordered_map<std::string, Scaled> types;  // output DMGT key
};

struct Catalog {
    std::string sourcePlugin;
    std::string marker;  // output key of the AVIF whose PRPS value names the stats NPC
    std::unordered_map<std::string, std::vector<Point>> curves;
    std::unordered_map<std::uint32_t, Npc> npcs;  // local id of the marker's own-plugin NPC
    std::unordered_map<std::string, Race> races;   // source key
    std::unordered_map<std::string, std::vector<std::string>> racesByOutput;
    std::unordered_map<std::string, Weapon> weapons;
    std::unordered_map<std::string, Scaled> explosions;
    std::unordered_map<std::string, Armor> armors;
    std::vector<std::string> skipped;  // "section key: why" for each entry the parser dropped
};

inline std::optional<std::pair<std::string, std::uint32_t>> SplitKey(std::string_view key)
{
    const auto colon = key.rfind(':');
    if (colon == std::string_view::npos) return std::nullopt;
    std::uint32_t id{};
    const auto digits = key.substr(colon + 1);
    const auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), id, 16);
    if (error != std::errc{} || end != digits.data() + digits.size()) return std::nullopt;
    return std::pair{std::string(key.substr(0, colon)), id};
}

namespace detail {

inline std::string Text(const nlohmann::json& node, const char* name)
{
    const auto found = node.find(name);
    return found != node.end() && found->is_string() ? found->get<std::string>() : std::string{};
}

inline const nlohmann::json& Object(const nlohmann::json& node, const char* name)
{
    static const nlohmann::json empty = nlohmann::json::object();
    const auto found = node.find(name);
    return found != node.end() && found->is_object() ? *found : empty;
}

inline Properties ParseProperties(const nlohmann::json& node)
{
    Properties out;
    for (const auto& [key, row] : Object(node, "properties").items())
        out.emplace(key, Property{catalog::ValueOr(row, "value", 0.0f), Text(row, "curve")});
    return out;
}

inline Scaled ParseScaled(const nlohmann::json& node) { return {Text(node, "curve"), catalog::ValueOr(node, "baked", 0.0f)}; }

inline std::unordered_map<std::string, Scaled> ParseTypes(const nlohmann::json& node)
{
    std::unordered_map<std::string, Scaled> out;
    for (const auto& [key, row] : Object(node, "types").items()) out.emplace(key, ParseScaled(row));
    return out;
}

}  // namespace detail

inline Catalog ParseMerged(const nlohmann::json& root)
{
    using namespace detail;
    Catalog out;
    out.sourcePlugin = Text(root, "source_plugin");
    out.marker = Text(root, "marker");
    const auto own = SplitKey(out.marker);
    if (!own) throw std::runtime_error("npc stats catalog has no marker");

    // One unreadable entry costs only that entry.
    const auto each = [&](const char* section, auto&& read) {
        for (const auto& [key, node] : Object(root, section).items()) {
            try {
                read(key, node);
            } catch (const std::exception& error) {
                out.skipped.push_back(std::string(section) + " " + key + ": " + error.what());
            }
        }
    };
    each("curves", [&](const std::string& key, const nlohmann::json& curve) {
        std::vector<Point> points;
        for (const auto& point : curve.at("points")) points.emplace_back(point.at(0).get<float>(), point.at(1).get<float>());
        out.curves[key] = std::move(points);
    });
    each("npcs", [&](const std::string& key, const nlohmann::json& node) {
        const auto split = SplitKey(key);
        if (!split || split->first != own->first) return;
        out.npcs.emplace(split->second, Npc{Text(node, "source"), Text(node, "editor_id"), catalog::ValueOr(node, "auto_calc", false),
                                            Text(node, "health_curve"), Text(node, "xp_curve"), Text(node, "race"),
                                            ParseProperties(node)});
    });
    each("races", [&](const std::string& key, const nlohmann::json& node) {
        Race race{Text(node, "output"), Text(node, "editor_id"), catalog::ValueOr(node, "xp", 0), ParseProperties(node), std::nullopt};
        if (const auto unarmed = node.find("unarmed"); unarmed != node.end() && unarmed->is_object()) {
            Unarmed parsed{Text(*unarmed, "damage"), {}};
            for (const auto& [type, curve] : Object(*unarmed, "types").items()) parsed.types.emplace(type, curve.get<std::string>());
            race.unarmed = std::move(parsed);
        }
        if (!race.output.empty()) out.racesByOutput[race.output].push_back(key);
        out.races.emplace(key, std::move(race));
    });
    each("weapons", [&](const std::string& key, const nlohmann::json& node) {
        Weapon weapon{Text(node, "editor_id"), std::nullopt, ParseTypes(node)};
        if (const auto damage = node.find("damage"); damage != node.end() && damage->is_object())
            weapon.damage = ParseScaled(*damage);
        out.weapons.emplace(key, std::move(weapon));
    });
    each("explosions", [&](const std::string& key, const nlohmann::json& node) { out.explosions.emplace(key, ParseScaled(node)); });
    each("armors", [&](const std::string& key, const nlohmann::json& node) {
        out.armors.emplace(key, Armor{Text(node, "editor_id"), ParseTypes(node)});
    });
    return out;
}

// Documents arrive in load order; per section a later plugin's entry replaces the earlier one with the same
// key. Settings (source_plugin, marker) merge per field, so the last document's marker names the stats NPC.
inline Catalog ParseCatalog(const std::vector<nlohmann::json>& documents)
{
    nlohmann::json merged = nlohmann::json::object();
    nlohmann::json settings = nlohmann::json::object();
    std::size_t accepted{};
    for (const auto section : {"curves", "npcs", "races", "weapons", "explosions", "armors"}) {
        std::map<std::string, nlohmann::json> rows;
        for (const auto& document : documents) {
            if (document.value("version", 0) != kSchemaVersion) continue;
            if (const auto found = document.find(section); found != document.end())
                catalog::MergeSection(rows, *found, [](const nlohmann::json&, const std::string& key) { return std::optional<std::string>(key); });
        }
        auto& object = merged[section] = nlohmann::json::object();
        for (auto& [key, row] : rows) object[key] = std::move(row);
    }
    for (const auto& document : documents) {
        if (document.value("version", 0) != kSchemaVersion) continue;
        ++accepted;
        if (const auto found = document.find("settings"); found != document.end()) catalog::MergeSettings(settings, *found);
    }
    if (!accepted) throw std::runtime_error("unsupported npc stats catalog version");
    merged["source_plugin"] = settings.value("source_plugin", std::string{});
    merged["marker"] = settings.value("marker", std::string{});
    return ParseMerged(merged);
}

inline Catalog ParseCatalog(const nlohmann::json& document) { return ParseCatalog(std::vector<nlohmann::json>{document}); }

}  // namespace b21tfa::npcstats
