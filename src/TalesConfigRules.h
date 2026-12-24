#pragma once

#include "core/ConfigDocument.h"

#include <array>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace b21tfa::config {

// Color rows store 0-255 channels in `<key>R`, `<key>G` and `<key>B`; their fallback is RRGGBB hex.
// Key rows are Tales hotkeys on Fusion's Keybindings page: `key` is the hotkey id, saved in FusionUI.toml, not here.
enum class Kind { Toggle, Choice, Int, Float, Key, Text, Action, Color };
enum class Applies { Live, NextUse, Restart };

struct Choice {
    std::string_view value;
    std::string_view label;
};

// One row of the Tales Config menu, backed by `key` in table `[section]` of B21_TalesFromAppalachia.toml.
// `fallback` is the plugin's own default, used when the key is missing and by "Reset".
// Action rows run `key` as a command instead of editing the config.
struct Setting {
    std::string_view section;
    std::string_view key;
    std::string_view label;
    std::string_view help;
    Kind kind{};
    std::string_view fallback;
    double min{};
    double max{};
    double step{};
    std::span<const Choice> choices{};
    Applies applies{Applies::Live};
    // "key=value" in the same section, written whenever this row changes (a picker choosing its own mode).
    std::string_view selects{};
};

struct Group {
    std::string_view title;
    std::span<const Setting> settings;
    std::string_view needs{};
};

struct Page {
    std::string_view title;
    std::string_view icon;  // Font Awesome 6 Solid, UTF-8
    std::span<const Group> groups;
    std::string_view summary{};
};

std::span<const Page> Pages();

// A group's `needs` names a toggle on its page. While that is off the group shows only the toggle itself, or nothing
// when the toggle sits elsewhere (an untitled group: the page's master switches, drawn first).
bool Shown(const Document& doc, const Page& page, const Group& group, const Setting& setting);

// Every word of `query` appears, ignoring case, in the row's label, help, config key, a choice label, or its
// page or group title. The table name is left out: [World] holds rows that now live on other pages.
bool MatchesSearch(const Page& page, const Group& group, const Setting& setting, std::string_view query);

class SearchResults {
public:
    struct GroupRows {
        std::string heading;
        std::vector<std::reference_wrapper<const Setting>> rows;
    };
    const std::vector<GroupRows>& Get(std::string_view query);

private:
    std::string query_;
    bool ready_{};
    std::vector<GroupRows> groups_;
};

// Free-form tables: Tales Config never edits them and BACUP carries them over whole, so rows a player
// removed stay removed.
inline constexpr std::array<std::string_view, 1> kTables{"CompanionCards"};

// The TOML type of a value comes from its key's Hungarian prefix: b bool, i int, f float, anything else
// string. Values cross this API as text, bools as "1"/"0" (the Toggle fallbacks and choice values).
// Text that does not parse as the key's number type is not written.
void WriteValue(Document& doc, std::string_view section, std::string_view key, std::string_view text);
void Write(Document& doc, const Setting& setting, std::string_view value);

std::string FormatNumber(double value, double step);

// The fallback when the key is missing or holds the wrong type.
std::string Read(const Document& doc, const Setting& setting);
bool ReadToggle(const Document& doc, const Setting& setting);
double ReadNumber(const Document& doc, const Setting& setting);

// 0xRRGGBB; malformed hex reads as 0.
std::uint32_t ParseColor(std::string_view hex);
std::string FormatColor(std::uint32_t rgb);
// Each missing or unreadable channel takes the fallback's channel; values clamp to 0-255.
std::uint32_t ReadColor(const Document& doc, const Setting& setting);
void WriteColor(Document& doc, const Setting& setting, std::uint32_t rgb);

}
