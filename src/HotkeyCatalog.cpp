#include "pch.h"
#include "UiText.h"
#include "HotkeyCatalog.h"
#include "HotkeyRules.h"
#include "TalesSettings.h"
#include "fusionframework/Config.h"
#include "fusionframework/PluginToml.h"
#include "fusionui/Keybindings.h"

#include <map>

namespace b21tfa::hotkeys {
namespace {
constexpr auto kLabel = "Tales from Appalachia";
// Gamepad hotkey codes (fusionui::keys::FromGamepadMask order).
enum Pad : int { kUp = 266, kDown, kLeft, kRight, kStart, kView, kLS, kRS, kLB, kRB, kA, kB, kX, kY, kLT, kRT };
constexpr int kWheelUp = 264, kWheelDown = 265;

int HeldModifiers()
{
    const auto held = [](int vk) { return (::GetAsyncKeyState(vk) & 0x8000) != 0; };
    return (held(VK_SHIFT) ? 1 : 0) | (held(VK_CONTROL) ? 2 : 0) | (held(VK_MENU) ? 4 : 0);
}

struct Row {
    const char* id;
    std::string label;
    int keyboard, pad;
    const char* context;
    std::string trigger, conditions;
};

void Add(const Row& key)
{
    const auto add = [&](std::string id, std::string label, int code) {
        fusionui::keys::RegisterHandledHotkey(kProvider, kLabel, {std::move(id), std::move(label), code},
            [context = key.context, trigger = key.trigger, conditions = key.conditions](fusionui::keys::Binding& binding) {
                binding.contexts = {context};
                binding.trigger = trigger;
                binding.conditions = conditions;
            });
    };
    add(key.id, key.label, key.keyboard);
    add(std::string(key.id) + "Pad", i18n::Format("{} (controller)", key.label), key.pad);
}

// Moves a key the player set in the Tales TOML before 3.0.0 to FusionUI.toml and drops the old entry. Returns the moved
// codes: Fusion may still hold a copy of FusionUI.toml from before the write, so this start registers them as defaults.
std::map<std::string, int> MoveLegacyKeys()
{
    const auto doc = settings::Load();
    std::vector<const char*> stale;
    std::vector<std::pair<std::string, std::string>> moved;
    std::map<std::string, int> codes;
    for (const auto& key : kLegacyKeys) {
        auto value = doc.TryGetString("Controls", key.option);
        if (const auto number = doc.TryGetInt("Controls", key.option)) value = std::to_string(*number);
        if (!value) continue;
        stale.push_back(key.option);
        if (const auto hotkey = LegacyHotkey(key, *value)) {
            moved.emplace_back(std::format("{}.{}", kProvider, key.id), *hotkey);
            codes[key.id] = LegacyCode(key, *value);
        }
    }
    if (stale.empty()) return {};
    fusionframework::config::Store shared{fusionframework::config::PluginTomlPath("FusionUI"), ""};
    if (!moved.empty() && !shared.Update([&](config::Document& fusion) {
            for (const auto& [id, value] : moved)
                if (!fusion.Has("Hotkeys", id)) fusion.Set("Hotkeys", id, value);
        })) {
        spdlog::warn("hotkeys: could not move the old Tales keys to FusionUI.toml; trying again next start");
        return codes;
    }
    settings::Update([&](config::Document& tales) {
        for (const auto* option : stale) tales.Remove("Controls", option);
    });
    spdlog::info("hotkeys: moved {} changed key(s) of {} old Tales key setting(s) to FusionUI.toml", moved.size(), stale.size());
    return codes;
}
}

void Register()
{
    static bool registered{};
    if (std::exchange(registered, true)) return;
    const auto moved = MoveLegacyKeys();
    const auto legacy = [&](const char* id, int fallback) { return moved.contains(id) ? moved.at(id) : fallback; };
    const auto hold = i18n::Text("hold 0.4s"), press = i18n::Text("press"), held = i18n::Text("hold");
    const Row table[]{
        {"Camp", i18n::Text("Place C.A.M.P."), 'Z', 0, "Gameplay", hold, i18n::Text("C.A.M.P. enabled; player eligible to place a camp.")},
        {"CampPipboy", i18n::Text("Place C.A.M.P. from the Pip-Boy"), 'Z', 0, "Pip-Boy", press,
            i18n::Text("STAT page; C.A.M.P. enabled and available.")},
        {"TentPipboy", i18n::Text("Place survival tent from the Pip-Boy"), 'H', 0, "Pip-Boy", press,
            i18n::Text("STAT page; survival tent enabled and available.")},
        {"LegendaryPerks", i18n::Text("Open legendary perks"), 'L', kLS, "Pip-Boy", press,
            i18n::Text("Perk chart open. The controller button opens it when released after a 1s hold.")},
        {"Water", i18n::Text("Collect Water / Fish"), legacy("Water", 'R'), 0, "Gameplay", i18n::Text("tap: collect water; hold 0.4s: fish"),
            i18n::Text("At water, out of combat.")},
        {"PhotoMode", i18n::Text("Open Photo Mode"), legacy("PhotoMode", 0), 0, "Gameplay", press, i18n::Text("Photo Mode enabled; gameplay.")},
        {"Emote", i18n::Text("Open Emote Wheel"), legacy("Emote", 'G'), legacy("EmotePad", 0), "Gameplay",
            i18n::Text("tap: replay last emote; hold 0.4s: wheel"), i18n::Text("Emotes enabled; player standing, alive, out of combat and not swimming.")},
        {"PhotoCapture", i18n::Text("Photo Mode: take photo"), VK_SPACE, kA, "Photo Mode", press, ""},
        {"PhotoToggle", i18n::Text("Photo Mode: hide / show panel"), 'T', kX, "Photo Mode", press, ""},
        {"PhotoReset", i18n::Text("Photo Mode: reset settings"), 'R', kY, "Photo Mode", press, ""},
        {"EmoteHold", i18n::Text("Open Emote Wheel (hold only)"), 0, kDown, "Gameplay", hold,
            i18n::Text("Emotes enabled. A tap keeps the button's own action (D-pad Down: favorites).")},
        {"WorkbenchMode", i18n::Text("Switch workbench Craft / Modify"), 'Q', kView, "Workbench", press,
            i18n::Text("A workbench that has both a Craft and a Modify screen.")},
        {"TentPrevious", i18n::Text("Survival tent: previous tent"), VK_LEFT, kLeft, "Survival tent placement", press, ""},
        {"TentNext", i18n::Text("Survival tent: next tent"), VK_RIGHT, kRight, "Survival tent placement", press, ""},
        {"TentCloser", i18n::Text("Survival tent: move closer"), kWheelUp, kLB, "Survival tent placement", press, ""},
        {"TentFarther", i18n::Text("Survival tent: move farther"), kWheelDown, kRB, "Survival tent placement", press, ""},
        {"TentLower", i18n::Text("Survival tent: lower"), VK_CONTROL, kDown, "Survival tent placement", held, ""},
        {"TentRaise", i18n::Text("Survival tent: raise"), VK_MENU, kUp, "Survival tent placement", held, ""},
        {"FishLeft", i18n::Text("Fishing: pull left"), 'A', kLeft, "Fishing", held, ""},
        {"FishRight", i18n::Text("Fishing: pull right"), 'D', kRight, "Fishing", held, ""},
        {"FishSelect", i18n::Text("Fishing: cast / reel"), 'E', kA, "Fishing", press, ""},
        {"FishCamera", i18n::Text("Fishing: camera"), 'V', kRS, "Fishing", press, ""},
        {"FishInspect", i18n::Text("Fishing: inspect catch"), 'X', kView, "Fishing", press, ""},
        {"VatsPreviousPart", i18n::Text("Realtime VATS: previous body part"), kWheelUp, kUp, "V.A.T.S.", press,
            i18n::Text("Realtime VATS on, a target locked, limb targeting unlocked.")},
        {"VatsNextPart", i18n::Text("Realtime VATS: next body part"), kWheelDown, kDown, "V.A.T.S.", press,
            i18n::Text("Realtime VATS on, a target locked, limb targeting unlocked.")},
        {"PetManage", i18n::Text("Pets: manage pet"), 'E', kX, "Pip-Boy", press, i18n::Text("Pip-Boy pets list, a pet selected.")},
        {"PetAssign", i18n::Text("Pets: assign / dismiss"), 'R', kY, "Pip-Boy", press, i18n::Text("Pip-Boy pets list, a pet selected.")},
        {"PetProgression", i18n::Text("Pets: progression"), 'T', kRS, "Pip-Boy", press, i18n::Text("Pip-Boy pets list, a pet selected.")},
        {"PerkRankUp", i18n::Text("Perk cards: rank up / confirm"), 'R', kX, "Perk cards", press, ""},
        {"PerkPick", i18n::Text("Perk cards: pick a perk"), 'Q', kLS, "Perk cards", press, ""},
        {"PerkInspect", i18n::Text("Perk cards: inspect"), 'X', kRS, "Perk cards", press, ""},
        {"PerkShare", i18n::Text("Perk cards: share / filters"), 'T', kY, "Perk cards", press, ""},
        {"PerkOpenPack", i18n::Text("Perk cards: open card pack"), 'V', kView, "Perk cards", press, ""},
        {"PerkStart", i18n::Text("Perk cards: scrap / change view"), 'F', kStart, "Perk cards", press, ""},
        {"PerkLeftTrigger", i18n::Text("Perk cards: all perks / my perks"), 'M', kLT, "Perk cards", press, ""},
        {"PerkBoost", i18n::Text("Perk cards: boost SPECIAL"), 'G', kRT, "Perk cards", press, ""},
        {"PunchCardX", i18n::Text("Punch card: edit / reset SPECIAL"), 'R', kX, "Punch card", press, ""},
        {"PunchCardY", i18n::Text("Punch card: rename"), 'T', kY, "Punch card", press, ""},
        {"CasinoX", i18n::Text("Casino: undo bet"), 'R', kX, "Casino", press, ""},
    };
    for (const auto& key : table) Add(key);

    // Engine user events the player maps in the game's own controls: listed only, they rebind there.
    fusionui::keys::Register(kProvider, kLabel, [] {
        const auto config = settings::Load();
        std::vector<fusionui::keys::Binding> bindings;
        const auto mapped = [&](const char* option, const char* id, const std::string& label) {
            const auto event = config.GetString("Controls", option, "");
            const auto* controls = RE::ControlMap::GetSingleton();
            if (event.empty() || !controls) return;
            for (int device = 0; device < 3; ++device) {
                const auto raw = controls->GetMappedKey(event, static_cast<RE::INPUT_DEVICE>(device));
                if (raw == RE::ControlMap::kInvalid) continue;
                const int key = device == 2 ? fusionui::keys::FromGamepadMask(raw) : device == 1 ? 256 + static_cast<int>(raw) : static_cast<int>(raw);
                if (key) bindings.push_back({id, label, "", key, 0, false, {"Gameplay"}, i18n::Text("press"),
                    i18n::Text("Mapped game action; feature must be enabled and player eligible.")});
            }
        };
        mapped("sEmoteEvent", "emoteEvent", i18n::Text("Open emote wheel (mapped action)"));
        mapped("sPhotoModeEvent", "photoEvent", i18n::Text("Open Photo Mode (mapped action)"));
        return bindings;
    });
}

bool Is(const RE::ButtonEvent& event, std::string_view id)
{
    const auto [key, modifiers] = fusionui::keys::CurrentHotkey(kProvider, std::string(id).c_str());
    return hotkeys::Matches(key, modifiers, static_cast<int>(event.device.get()), event.idCode, HeldModifiers());
}

bool Matches(const RE::ButtonEvent& event, std::string_view id)
{
    return Is(event, id) || Is(event, std::string(id) + "Pad");
}

int Key(std::string_view id) { return fusionui::keys::CurrentHotkey(kProvider, std::string(id).c_str()).first; }

std::uint32_t ButtonCode(std::string_view id)
{
    const auto key = Key(id);
    if (key > 0 && key < 256) return static_cast<std::uint32_t>(key);
    const auto mask = PadMask(key);
    return mask ? static_cast<std::uint32_t>(RE::BS_BUTTON_CODE::kGamepad) | mask : 0U;
}

std::string Name(std::string_view id)
{
    const auto key = Key(id);
    return key ? fusionui::keys::KeyName(fusionui::keys::FromKeyCode(key)) : std::string{};
}

void SendHintKeys(Scaleform::GFx::Movie& movie, Scaleform::GFx::Value& root, std::span<const HintKey> keys)
{
    if (!root.HasMember("B21SetKeys")) return;
    Scaleform::GFx::Value map;
    movie.CreateObject(&map);
    for (const auto& key : keys) {
        const auto pc = Key(key.id) < 256 ? Name(key.id) : std::string{};
        const auto pad = PadGlyphs(Key(std::string(key.id) + "Pad"));
        Scaleform::GFx::Value buttons;
        movie.CreateArray(&buttons);
        buttons.PushBack(Scaleform::GFx::Value(pc.c_str()));
        buttons.PushBack(Scaleform::GFx::Value(pad.psn));
        buttons.PushBack(Scaleform::GFx::Value(pad.xenon));
        map.SetMember(std::format("{}|{}", key.pc, key.xenon).c_str(), buttons);
    }
    root.Invoke("B21SetKeys", nullptr, &map, 1);
}

std::string HintName(std::string_view id)
{
    const auto pad = std::string(id) + "Pad";
    const auto* input = RE::BSInputDeviceManager::GetSingleton();
    const bool controller = input && input->IsGamepadConnected();
    auto keyboard = Name(id);
    return (controller || keyboard.empty()) && Key(pad) ? Name(pad) : keyboard;
}
}
