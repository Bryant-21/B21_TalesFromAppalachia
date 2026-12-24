#include "pch.h"
#include "PerkVaultBoy.h"
#include "FormLookup.h"
#include "GameIDs.h"
#include "PerkVaultBoyRules.h"
#include "ResourceExists.h"
#include <charconv>
#include <chrono>
#include <fstream>
#include <mutex>
#include <unordered_map>

namespace b21tfa::perkvaultboy {
namespace {
struct Resolved {
    std::string clip;
    const RE::BGSSoundDescriptorForm* sound{};
};

std::mutex mutex;
bool installed{};
Catalog catalog;
std::unordered_map<std::string, const RE::BGSSoundDescriptorForm*> clipSounds;
std::unordered_map<const RE::BGSPerk*, Resolved> perks;
std::unordered_map<std::string, Resolved> sources;
std::unordered_map<std::string, bool> present;
const RE::BGSSoundDescriptorForm* defaultSound{};
Throttle throttle;

template<class T> T* Resolve(std::string_view key)
{
    const auto colon = key.find(':');
    if (colon == std::string_view::npos || key.size() - colon != 7) return nullptr;
    unsigned id{};
    const auto parsed = std::from_chars(key.data() + colon + 1, key.data() + key.size(), id, 16);
    if (parsed.ec != std::errc{} || parsed.ptr != key.data() + key.size() || !id) return nullptr;
    return forms::LookupForm<T>(id, key.substr(0, colon));
}

const RE::BGSSoundDescriptorForm* Sound(std::string_view key)
{
    return key.empty() ? nullptr : Resolve<RE::BGSSoundDescriptorForm>(key);
}

double Now()
{
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// HUDPerkVaultBoy only listens for the load completing, so a missing movie would block every later popup.
bool Present(const std::string& path)
{
    if (const auto found = present.find(path); found != present.end()) return found->second;
    auto name = "Interface\\" + path;
    std::ranges::replace(name, '/', '\\');
    const bool exists = resource::Exists(name.c_str());
    if (!exists) spdlog::warn("perk Vault Boy: converted clip missing: {}", name);
    return present[path] = exists;
}

void Request(const std::string& clip, const RE::BGSSoundDescriptorForm* sound, double minimumCooldown)
{
    std::string path;
    {
        std::lock_guard lock(mutex);
        const auto found = catalog.clips.find(clip);
        if (found == catalog.clips.end() || !Present(found->second.path) ||
            !throttle.Allow(clip, Now(), std::max(found->second.cooldown, minimumCooldown))) return;
        path = found->second.path;
        if (!sound) sound = clipSounds[clip];
        if (!sound) sound = defaultSound;
    }
    using ShowFn = void (*)(const RE::BSFixedString&, const RE::BGSSoundDescriptorForm*);
    static REL::Relocation<ShowFn> show{ids::PerkVaultBoy::ShowPerkVaultBoyOnHUD};
    show(RE::BSFixedString(path), sound);
}
}

void Install()
{
    std::lock_guard lock(mutex);
    if (installed) return;
    installed = true;
    std::ifstream stream("Data/F4SE/Plugins/B21_TalesFromAppalachia/perk_vaultboys.json");
    if (!stream) {
        spdlog::info("perk Vault Boy: generated catalog absent; FO76 perk popups disabled");
        return;
    }
    try {
        catalog = Parse(nlohmann::json::parse(stream));
    } catch (const std::exception& error) {
        catalog = {};
        spdlog::error("perk Vault Boy: catalog rejected: {}", error.what());
        return;
    }
    for (const auto& [name, clip] : catalog.clips) clipSounds[name] = Sound(clip.sound);
    defaultSound = Sound(catalog.defaultSound);
    for (const auto& [key, perk] : catalog.perks)
        if (auto* form = Resolve<RE::BGSPerk>(key)) perks[form] = {perk.clip, Sound(perk.sound)};
    for (const auto& [key, perk] : catalog.sources) sources[key] = {perk.clip, Sound(perk.sound)};
    spdlog::info("perk Vault Boy: {} clips, {}/{} perk bindings", catalog.clips.size(), perks.size(), catalog.perks.size());
}

void BeforeLoad()
{
    std::lock_guard lock(mutex);
    throttle.Clear();
}

void Show(std::string_view clip, double minimumCooldown)
{
    Request(ClipKey(clip), nullptr, minimumCooldown);
}

void ShowPerk(const RE::BGSPerk* perk)
{
    Resolved entry;
    {
        std::lock_guard lock(mutex);
        const auto found = perks.find(perk);
        if (found == perks.end()) return;
        entry = found->second;
    }
    Request(entry.clip, entry.sound, 0);
}

void ShowSourcePerk(std::string_view source)
{
    Resolved entry;
    {
        std::lock_guard lock(mutex);
        const auto found = sources.find(std::string(source));
        if (found == sources.end()) return;
        entry = found->second;
    }
    Request(entry.clip, entry.sound, 0);
}
}
