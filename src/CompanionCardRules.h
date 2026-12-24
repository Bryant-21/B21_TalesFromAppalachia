#pragma once

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cstdint>
#include <format>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace b21tfa::companioncards {

struct NpcKey {
    std::string plugin;
    std::uint32_t id{};
    auto operator<=>(const NpcKey&) const = default;
};

enum class Kind { Card, None, Random };

struct Choice {
    Kind kind{Kind::Random};
    std::string card;
    bool operator==(const Choice&) const = default;
};

// Catalog keys by compact card name and by lowercase key, so the INI can name a card either way, in any case.
struct CardIndex {
    std::map<std::string, std::string> byName;
    std::map<std::string, std::string> byKey;
};

inline std::string Lower(std::string_view text)
{
    std::string out{text};
    std::ranges::transform(out, out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

// "Chem Fiend", "chem-fiend" and "CHEMFIEND" name the same card.
inline std::string Compact(std::string_view text)
{
    std::string out;
    for (const unsigned char c : text)
        if (std::isalnum(c)) out.push_back(static_cast<char>(std::tolower(c)));
    return out;
}

inline std::string_view Trim(std::string_view text)
{
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front()))) text.remove_prefix(1);
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back()))) text.remove_suffix(1);
    return text;
}

// "ObjectID:Plugin", as in B21_CND's [ConditionFactions].
inline std::optional<NpcKey> ParseFormKey(std::string_view text)
{
    text = Trim(text);
    const auto colon = text.find(':');
    if (colon == std::string_view::npos) return std::nullopt;
    const auto id = Trim(text.substr(0, colon));
    const auto plugin = Trim(text.substr(colon + 1));
    std::uint32_t value{};
    const auto [end, error] = std::from_chars(id.data(), id.data() + id.size(), value, 16);
    if (id.empty() || plugin.empty() || error != std::errc{} || end != id.data() + id.size() || value > 0xFFFFFF)
        return std::nullopt;
    return NpcKey{Lower(plugin), value};
}

inline void AddCard(CardIndex& index, std::string_view key, std::string_view name)
{
    index.byKey.emplace(Lower(key), std::string{key});
    if (auto compact = Compact(name); !compact.empty()) index.byName.emplace(std::move(compact), std::string{key});
}

inline std::optional<Choice> ParseChoice(std::string_view value, const CardIndex& index)
{
    const auto text = Lower(Trim(value));
    if (text == "none") return Choice{Kind::None, {}};
    if (text == "random") return Choice{Kind::Random, {}};
    if (const auto key = ParseFormKey(text)) {
        const auto found = index.byKey.find(std::format("{:06x}:{}", key->id, key->plugin));
        if (found == index.byKey.end()) return std::nullopt;
        return Choice{Kind::Card, found->second};
    }
    const auto name = Compact(text);
    const auto found = name.empty() ? index.byName.end() : index.byName.find(name);
    if (found == index.byName.end()) return std::nullopt;
    return Choice{Kind::Card, found->second};
}

struct BuiltIn {
    std::uint32_t npc;
    std::string_view plugin;
    std::string_view card;
};

// Only cards whose rank one Tales implements.
inline constexpr std::array kBuiltIn{
    BuiltIn{0x027683, "fallout4.esm", "320167:SeventySix.esm"},      // Danse: Stabilized
    BuiltIn{0x027686, "fallout4.esm", "0907E9:SeventySix.esm"},      // Curie: Pharmacist
    BuiltIn{0x1647C6, "fallout4.esm", "0907E9:SeventySix.esm"},      // Curie (synth body)
    BuiltIn{0x1846CB, "fallout4.esm", "0907E9:SeventySix.esm"},      // Curie (robot)
    BuiltIn{0x079249, "fallout4.esm", "25A6B0:SeventySix.esm"},      // Cait: Chem Fiend
    BuiltIn{0x0179FF, "fallout4.esm", "39CFA2:SeventySix.esm"},      // Codsworth: Scrapper
    BuiltIn{0x01D15C, "fallout4.esm", "3DE58E:SeventySix.esm"},      // Dogmeat: Incisor
    BuiltIn{0x002F1E, "fallout4.esm", "08D247:SeventySix.esm"},      // Piper: Inspirational
    BuiltIn{0x002F24, "fallout4.esm", "287C5C:SeventySix.esm"},      // Nick Valentine: Hacker
    BuiltIn{0x02740E, "fallout4.esm", "35206C:SeventySix.esm"},      // MacCready: Concentrated Fire
    BuiltIn{0x045AC9, "fallout4.esm", "2EBD26:SeventySix.esm"},      // Deacon: Covert Operative
    BuiltIn{0x019FD9, "fallout4.esm", "3E21E4:SeventySix.esm"},      // Preston: Contractor
    BuiltIn{0x0BBEE6, "fallout4.esm", "3701C5:SeventySix.esm"},      // X6-88: Refractor
    BuiltIn{0x027682, "fallout4.esm", "25A233:SeventySix.esm"},      // Strong: Slugger
    BuiltIn{0x022613, "fallout4.esm", "797E0E:SeventySix.esm"},      // Hancock: Glowing Criticals (ghoul card)
    BuiltIn{0x006E5B, "dlccoast.esm", "32DA6E:SeventySix.esm"},      // Old Longfellow: Exterminator
    BuiltIn{0x00FD5A, "dlcrobot.esm", "0907D6:SeventySix.esm"},      // Ada: Ironclad
    BuiltIn{0x00881D, "dlcnukaworld.esm", "073680:SeventySix.esm"},  // Gage: Bloody Mess
};

struct Table {
    std::map<NpcKey, Choice> rows;
    std::vector<std::string> errors;
};

/// [CompanionCards] rows override or add to the built-in table; a bad line is reported and skipped.
inline Table Build(const std::map<std::string, std::string>* section, const CardIndex& index)
{
    Table table;
    for (const auto& row : kBuiltIn)
        table.rows[NpcKey{std::string{row.plugin}, row.npc}] = Choice{Kind::Card, std::string{row.card}};
    if (!section) return table;
    for (const auto& [key, value] : *section) {
        const auto npc = ParseFormKey(key);
        const auto choice = ParseChoice(value, index);
        if (npc && choice) table.rows[*npc] = *choice;
        else table.errors.push_back(std::format("{}={}", key, value));
    }
    return table;
}

enum class Lend { Card, Nothing, Random };

// A configured card lends only while the player can use it, so Hancock's ghoul card follows the player's race.
inline Lend Resolve(const std::optional<Choice>& configured, bool usable)
{
    if (!configured || configured->kind == Kind::Random) return Lend::Random;
    if (configured->kind == Kind::None) return Lend::Nothing;
    return usable ? Lend::Card : Lend::Nothing;
}

// A lead swap drops the old lead from the roster until the team script re-slots them. Without the grace their card
// was taken and given straight back, and taking it mid-dialogue failed the player transaction.
class LenderGrace {
public:
    static constexpr double kSeconds = 5.0;

    std::vector<std::uint32_t> Lenders(const std::vector<std::uint32_t>& members, double now)
    {
        for (const auto actor : members) seen[actor] = now;
        std::erase_if(seen, [&](const auto& row) { return now - row.second > kSeconds; });
        std::vector<std::uint32_t> lenders;
        for (const auto& [actor, last] : seen) lenders.push_back(actor);
        return lenders;
    }

    void Clear() { seen.clear(); }

private:
    std::map<std::uint32_t, double> seen;
};

}
