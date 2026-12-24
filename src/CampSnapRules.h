#pragma once

#include "PluginCatalog.h"
#include "PluginCatalogRules.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

// JSON-driven FO76 snapping. Pure logic: no RE:: types.
// Matrices here are the usual column-vector rotations (world = R * local). FO4 stores NiMatrix3
// transposed from that (its NiQuaternion::ToRotation and matrix product agree), so the engine side
// writes Transposed(R).
namespace b21tfa::campsnap {

inline constexpr int kVersion = 1;
inline constexpr std::string_view kFeature = "CampSnap";
inline constexpr std::string_view kInjectedPrefix = "B21-76-";

using Vec3 = std::array<float, 3>;
using Mat3 = std::array<std::array<float, 3>, 3>;

struct Quat {
    float w{1.0f}, x{}, y{}, z{};
};

struct Node {
    std::uint32_t id{};
    std::string type;
    Vec3 pos{};
    Vec3 rotDegrees{};
};

struct NodeType {
    bool selfSnap{};
    std::vector<std::string> adjacent;
};

struct FormEntry {
    catalog::FormKey form;
    std::string templateKey;
};

struct Catalog {
    std::unordered_map<std::string, NodeType> nodeTypes;
    std::unordered_map<std::string, std::vector<Node>> templates;
    std::vector<FormEntry> forms;
    std::unordered_map<std::string, std::vector<std::string>> aliases;  // keyed by AliasBase
};

// Template and node-type keys are identifiers only: FormKeys compare by plugin + id, anything else
// case-insensitively.
inline std::string NormalizeKey(std::string_view text)
{
    if (const auto key = catalog::ParseFormKey(text)) return key->plugin + ":" + std::to_string(key->id);
    return catalog::LowerAscii(text);
}

// FO4's ConnectPointNamesMatch treats "X", "X-Dif" and "X-Dif2" as one name.
inline std::string AliasBase(std::string_view name)
{
    auto lower = catalog::LowerAscii(name);
    for (const std::string_view suffix : {std::string_view("-dif2"), std::string_view("-dif")})
        if (lower.size() > suffix.size() && lower.ends_with(suffix)) {
            lower.resize(lower.size() - suffix.size());
            break;
        }
    return lower;
}

inline std::optional<Vec3> ReadVec3(const nlohmann::json& value)
{
    if (!value.is_array() || value.size() != 3) return std::nullopt;
    Vec3 out{};
    for (std::size_t i = 0; i < 3; ++i) {
        if (!value[i].is_number()) return std::nullopt;
        out[i] = value[i].get<float>();
        if (!std::isfinite(out[i])) return std::nullopt;
    }
    return out;
}

inline std::optional<Node> ReadNode(const nlohmann::json& row)
{
    if (!row.is_object()) return std::nullopt;
    const auto id = row.find("id");
    const auto type = row.find("type");
    if (id == row.end() || !id->is_number_unsigned() || type == row.end() || !type->is_string()) return std::nullopt;
    const auto pos = ReadVec3(row.value("pos", nlohmann::json{}));
    const auto rot = ReadVec3(row.value("rot", nlohmann::json::array({0, 0, 0})));
    if (!pos || !rot) return std::nullopt;
    return Node{id->get<std::uint32_t>(), NormalizeKey(type->get_ref<const std::string&>()), *pos, *rot};
}

// Merges the documents (load order, later entry replaces earlier, "remove" erases) and parses them.
// Malformed entries are dropped; `skipped` counts them.
inline Catalog BuildCatalog(const std::vector<catalog::CatalogDocument>& documents, std::size_t* skipped = nullptr)
{
    using Section = std::map<std::string, nlohmann::json>;
    Section nodeTypes, templates, forms, aliases;
    const auto byKey = [](const nlohmann::json&, const std::string& mapKey) { return std::optional{NormalizeKey(mapKey)}; };
    const auto byForm = [](const nlohmann::json&, const std::string& mapKey) -> std::optional<std::string> {
        const auto key = catalog::ParseFormKey(mapKey);
        if (!key) return std::nullopt;
        return key->plugin + ":" + std::to_string(key->id);
    };
    const auto byName = [](const nlohmann::json&, const std::string& mapKey) { return std::optional{std::string(mapKey)}; };
    for (const auto& document : documents) {
        if (catalog::ValueOr(document.json, "version", 0) != kVersion) continue;
        const auto merge = [&](Section& into, const char* name, auto&& keyOf) {
            if (const auto found = document.json.find(name); found != document.json.end() && found->is_object())
                catalog::MergeSection(into, *found, keyOf);
        };
        merge(nodeTypes, "node_types", byKey);
        merge(templates, "templates", byKey);
        merge(forms, "forms", byForm);
        merge(aliases, "fo4_aliases", byName);
    }

    std::size_t bad = 0;
    Catalog out;
    for (const auto& [key, entry] : nodeTypes) {
        if (!entry.is_object()) { ++bad; continue; }
        NodeType type{catalog::ValueOr(entry, "self_snap", false), {}};
        if (const auto adjacent = entry.find("adjacent"); adjacent != entry.end() && adjacent->is_array())
            for (const auto& other : *adjacent)
                if (other.is_string()) type.adjacent.push_back(NormalizeKey(other.get_ref<const std::string&>()));
        out.nodeTypes.emplace(key, std::move(type));
    }
    for (const auto& [key, entry] : templates) {
        const auto rows = entry.is_object() ? entry.find("nodes") : entry.end();
        if (rows == entry.end() || !rows->is_array()) { ++bad; continue; }
        std::vector<Node> nodes;
        for (const auto& row : *rows) {
            if (auto node = ReadNode(row)) nodes.push_back(std::move(*node));
            else ++bad;
        }
        if (!nodes.empty()) out.templates.emplace(key, std::move(nodes));
    }
    for (const auto& [key, entry] : forms) {
        if (!entry.is_string()) { ++bad; continue; }
        const auto templateKey = NormalizeKey(entry.get_ref<const std::string&>());
        if (!out.templates.contains(templateKey)) { ++bad; continue; }
        // byForm keyed this as "<lowercase plugin>:<decimal id>".
        const auto colon = key.rfind(':');
        std::uint32_t id{};
        std::from_chars(key.data() + colon + 1, key.data() + key.size(), id);
        out.forms.push_back({catalog::FormKey{key.substr(0, colon), id}, templateKey});
    }
    for (const auto& [name, entry] : aliases) {
        if (!entry.is_array()) { ++bad; continue; }
        auto& types = out.aliases[AliasBase(name)];
        for (const auto& type : entry)
            if (type.is_string()) types.push_back(NormalizeKey(type.get_ref<const std::string&>()));
    }
    if (skipped) *skipped = bad;
    return out;
}

// A node type snaps to itself only when flagged; otherwise either side's adjacency list may
// name the other.
inline bool CanSnap(const Catalog& catalog, const std::string& a, const std::string& b)
{
    const auto lists = [&](const std::string& from, const std::string& to) {
        const auto found = catalog.nodeTypes.find(from);
        return found != catalog.nodeTypes.end() && std::ranges::find(found->second.adjacent, to) != found->second.adjacent.end();
    };
    if (a == b) {
        const auto found = catalog.nodeTypes.find(a);
        if (found != catalog.nodeTypes.end() && found->second.selfSnap) return true;
    }
    return lists(a, b) || lists(b, a);
}

// Node types an FO4 connect point name stands for, or nullptr.
inline const std::vector<std::string>* AliasTypes(const Catalog& catalog, std::string_view connectPointName)
{
    const auto found = catalog.aliases.find(AliasBase(connectPointName));
    return found == catalog.aliases.end() ? nullptr : &found->second;
}

// True when any of `left` can snap to any of `right`.
inline bool AnyCanSnap(const Catalog& catalog, const std::vector<std::string>& left, const std::vector<std::string>& right)
{
    for (const auto& a : left)
        for (const auto& b : right)
            if (CanSnap(catalog, a, b)) return true;
    return false;
}

inline std::string InjectedName(std::uint32_t nodeId) { return std::string(kInjectedPrefix) + std::to_string(nodeId); }

inline std::optional<std::uint32_t> ParseInjectedName(std::string_view name)
{
    if (!name.starts_with(kInjectedPrefix)) return std::nullopt;
    const auto digits = name.substr(kInjectedPrefix.size());
    std::uint32_t id{};
    const auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), id);
    if (error != std::errc{} || end != digits.data() + digits.size() || digits.empty()) return std::nullopt;
    return id;
}

// Bethesda Euler degrees (clockwise; FO4 negates all three) to the quaternion FO4 connect points
// store. Same formula as the converter's baked points.
inline Quat EulerDegreesToQuat(const Vec3& degrees)
{
    constexpr float kHalfRadians = 3.14159265358979f / 360.0f;
    const float hx = -degrees[0] * kHalfRadians, hy = -degrees[1] * kHalfRadians, hz = -degrees[2] * kHalfRadians;
    const float sx = std::sin(hx), cx = std::cos(hx), sy = std::sin(hy), cy = std::cos(hy), sz = std::sin(hz), cz = std::cos(hz);
    return {cx * cy * cz + sx * sy * sz, sx * cy * cz - cx * sy * sz, cx * sy * cz + sx * cy * sz, cx * cy * sz - sx * sy * cz};
}

inline Mat3 QuatToMatrix(const Quat& q)
{
    const float xx = q.x * q.x * 2, yy = q.y * q.y * 2, zz = q.z * q.z * 2;
    const float xy = q.x * q.y * 2, xz = q.x * q.z * 2, yz = q.y * q.z * 2;
    const float wx = q.w * q.x * 2, wy = q.w * q.y * 2, wz = q.w * q.z * 2;
    return {{{1 - yy - zz, xy - wz, xz + wy}, {xy + wz, 1 - xx - zz, yz - wx}, {xz - wy, yz + wx, 1 - xx - yy}}};
}

inline Mat3 Multiply(const Mat3& a, const Mat3& b)
{
    Mat3 out{};
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) out[r][c] = a[r][0] * b[0][c] + a[r][1] * b[1][c] + a[r][2] * b[2][c];
    return out;
}

inline Mat3 Transposed(const Mat3& m)
{
    return {{{m[0][0], m[1][0], m[2][0]}, {m[0][1], m[1][1], m[2][1]}, {m[0][2], m[1][2], m[2][2]}}};
}

inline Vec3 Apply(const Mat3& r, float scale, const Vec3& translate, const Vec3& local)
{
    Vec3 out{};
    for (int i = 0; i < 3; ++i) out[i] = scale * (r[i][0] * local[0] + r[i][1] * local[1] + r[i][2] * local[2]) + translate[i];
    return out;
}

inline float DistanceSquared(const Vec3& a, const Vec3& b)
{
    const float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
    return dx * dx + dy * dy + dz * dz;
}

// Workshop::GetGroundInfo casts DropProxyA[DropProxyIndex] without a null check, and CreateDropProxy leaves a
// slot null when none of its probe spheres hit the item's own collision (FO76 ceiling lamps whose compound
// became a compressed mesh). Keeps the chosen proxy when it was built, else the first one that
// was; nullopt means none was, and the caller empties the array so GetGroundInfo returns early.
inline std::optional<std::uint32_t> UsableDropProxy(const std::vector<const void*>& proxies, std::uint32_t selected)
{
    if (selected < proxies.size() && proxies[selected]) return selected;
    for (std::uint32_t i = 0; i < proxies.size(); ++i)
        if (proxies[i]) return i;
    return std::nullopt;
}

}  // namespace b21tfa::campsnap
