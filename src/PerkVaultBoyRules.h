#pragma once

#include <algorithm>
#include <cctype>
#include <cmath>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <nlohmann/json.hpp>

namespace b21tfa::perkvaultboy {
struct Clip {
    std::string path;
    std::string sound;
    double cooldown{};
};

struct Perk {
    std::string clip;
    std::string sound;
};

struct Catalog {
    std::unordered_map<std::string, Clip> clips;
    std::unordered_map<std::string, Perk> perks;
    // FO76 source perk ("04A0B0:SeventySix.esm"), the key Tales' perk-card catalogs use.
    std::unordered_map<std::string, Perk> sources;
    std::string defaultSound;
};

// Native procs repeat (every kill, tick or roll); FO4's HUD queues every request, so an unthrottled
// clip would back the queue up for minutes. 3 s unless a popup sets more.
inline constexpr double kDefaultCooldown = 3.0;

// A popup is named by its icon's file stem with spaces removed.
inline std::string ClipKey(std::string_view name)
{
    std::string key;
    for (const char c : name)
        if (c != ' ') key.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    return key;
}

// FO4's HUD never recovers from a path it cannot load, so only accept the converter's own folder.
inline bool SafePath(std::string_view path)
{
    constexpr std::string_view prefix = "Components/VaultBoys/Perks/";
    const auto lower = ClipKey(path);
    return path.size() > prefix.size() + 4 && path.starts_with(prefix) && lower.ends_with(".swf") &&
        path.find("..") == std::string_view::npos && path.find_first_of(":\\") == std::string_view::npos;
}

inline Catalog Parse(const nlohmann::json& json)
{
    if (json.at("schema_version").get<int>() != 1) throw std::runtime_error("unsupported perk Vault Boy catalog");
    const auto text = [](const nlohmann::json& value) { return value.is_string() ? value.get<std::string>() : std::string{}; };
    Catalog catalog;
    catalog.defaultSound = text(json.value("default_sound", nlohmann::json{}));
    for (const auto& [name, entry] : json.at("clips").items()) {
        const auto path = entry.at("path").get<std::string>();
        if (!SafePath(path)) continue;
        const auto cooldown = entry.value("cooldown", nlohmann::json{});
        const auto seconds = cooldown.is_number() ? cooldown.get<double>() : kDefaultCooldown;
        catalog.clips[ClipKey(name)] = {path, text(entry.value("sound", nlohmann::json{})),
                                        std::isfinite(seconds) && seconds > 0 ? seconds : kDefaultCooldown};
    }
    for (const auto& entry : json.at("perks")) {
        const auto clip = ClipKey(entry.at("clip").get<std::string>());
        if (!catalog.clips.contains(clip)) continue;
        const Perk perk{clip, text(entry.value("sound", nlohmann::json{}))};
        if (const auto key = text(entry.value("perk", nlohmann::json{})); !key.empty()) catalog.perks[key] = perk;
        if (const auto key = text(entry.value("source_perk", nlohmann::json{})); !key.empty()) catalog.sources[key] = perk;
    }
    return catalog;
}

class Throttle {
public:
    bool Allow(const std::string& clip, double now, double cooldown)
    {
        const auto found = last.find(clip);
        if (found != last.end() && now - found->second < cooldown) return false;
        last[clip] = now;
        return true;
    }

    void Clear() { last.clear(); }

private:
    std::unordered_map<std::string, double> last;
};
}
