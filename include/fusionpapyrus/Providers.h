#pragma once
// Providers: how a mod backs a Fusion function with its own system (B21_Stash backs Fusion:FO76.GetItemCount's
// stash flag, a mod with nuke zones backs IsInNukeZone). The mod keeps the system; FusionPapyrus calls it through a table the mod
// registers, and returns the neutral value (False, 0, None) while nobody has registered one.
//
// Consumer side: include "fusionpapyrus/Providers.h" (add_includedirs("<fusion-papyrus-fo4>/include")), fill a static table,
// and call fusionpapyrus::providers::Provide(name, &table) at F4SE kPostLoad or later (FusionPapyrus.dll must be
// loaded; earlier, or without the DLL, Provide returns false and nothing else happens). Registering a name again
// replaces the earlier table; null removes it. Tables are append-only structs whose first field is
// `std::uint32_t size` (sizeof the provider's struct); FusionPapyrus reads a field only when `size` covers it.
// Callbacks run on Papyrus VM threads unless a field says otherwise.
#include <cstddef>
#include <cstdint>
#include <type_traits>

#include <Windows.h>

namespace RE {
class Actor;
class TESForm;
class TESObjectREFR;
}

#define FUSIONPAPYRUS_PROVIDER_HAS(table, field) \
    ((table) && (table)->size >= offsetof(std::remove_cvref_t<decltype(*(table))>, field) + sizeof((table)->field))

// "Stash" (B21_Stash): the shared stash box abIncludeStash reads (GetItemCount, GetComponentCount,
// RemoveItem on the player).
struct FusionPapyrus_Stash
{
    std::uint32_t size;
    RE::TESObjectREFR* (*stash)();  // null while there is none (no save loaded)
};

// "Condition" (B21_CND): FO76 RepairEquipped*Condition. afPercent is a fraction of maximum condition (0.25 = 25%).
struct FusionPapyrus_Condition
{
    std::uint32_t size;
    bool (*repairEquippedArmor)(RE::Actor* actor, std::int32_t bipedObject, float percent);   // main thread
    bool (*repairEquippedWeapon)(RE::Actor* actor, std::int32_t equipIndex, float percent);   // main thread
    // GECK ShowRepairMenu: the player repairs gear, paying `repairer` (an NPC repair vendor) or, when null, with own
    // means (kits, workbench). Main thread.
    void (*showRepairMenu)(RE::Actor* repairer);
};

// "ItemLevels" (B21_ItemLevels): FO76 Debug.AutoTestGetCurrentWeaponLevel / GetInstanceLevelOfPlayerWeapons.
struct FusionPapyrus_ItemLevels
{
    std::uint32_t size;
    std::int32_t (*equippedWeaponLevel)(RE::Actor* actor);  // 0 without one
    // Levels of the weapons in actor's inventory, one per instance; writes up to capacity, returns how many there are.
    std::uint32_t (*weaponLevels)(RE::Actor* actor, std::int32_t* out, std::uint32_t capacity);
};

// "PowerArmor" (B21_PowerArmor): FO76 Actor.CollectPowerArmor (frame -> carried chassis item).
struct FusionPapyrus_PowerArmor
{
    std::uint32_t size;
    void (*collect)(RE::Actor* actor, RE::TESObjectREFR* frame);
};

// "Challenges" (B21_Challenges): FO76 RegisterForChallengeCompleteEvent. FusionPapyrus calls subscribe once, when
// the table is registered; the provider then calls `completed` (any thread) with the object id (FormID & 0xFFFFFF)
// of each challenge the player completes.
struct FusionPapyrus_Challenges
{
    std::uint32_t size;
    void (*subscribe)(void (*completed)(std::uint32_t challengeObjectID));
};

// "NukeZones": FO76 ObjectReference.IsInNukeZone.
struct FusionPapyrus_NukeZones
{
    std::uint32_t size;
    bool (*isInNukeZone)(RE::TESObjectREFR* ref);
};

// "Keypad": FO76 ObjectReference.GetKeypadCodeLength; 0 for a reference that takes no code.
struct FusionPapyrus_Keypad
{
    std::uint32_t size;
    std::int32_t (*codeLength)(RE::TESObjectREFR* keypad);
};

// "PhotoMode": FO76 Player.ShowSelfieMenu.
struct FusionPapyrus_PhotoMode
{
    std::uint32_t size;
    void (*open)();
};

// "MenuXml" (FusionHUD): Fallout: New Vegas menu XML for scripts ported from New Vegas. Tile paths are FNV's
// ("HUDMainMenu\TFSSTimer\visible", '/' or '\'); FusionHUD loads the XML a mod ships (InjectUIXML, UIO prefabs, a book's
// [Path=] menu, JIP's text-input menu) and draws it. Any thread; FusionHUD copies what it keeps.
struct FusionPapyrus_MenuXml
{
    std::uint32_t size;
    void (*setFloat)(const char* path, float value);
    void (*setString)(const char* path, const char* value);
    float (*getFloat)(const char* path);  // 0 for an unknown path
    bool (*inject)(const char* menu, const char* file);  // file Data-relative; a leading "data\" is dropped
    bool (*isLoaded)(const char* path);
    // `text`: the book's description, "[Path=menu.xml]" first when it names its own menu (BookMenuRestored).
    bool (*showBook)(const char* text);
    // Calls done(udf, text) on the main thread when the player confirms; nothing when the menu is closed with Escape.
    bool (*showTextInput)(const char* title, float width, float height, const char* udf, void (*done)(const char* udf, const char* text));
    bool (*setFontFile)(std::int32_t font, const char* file);
    // Opens the FNV level-up menu (skill points, then perks) when a level-up is pending.
    bool (*showLevelUp)(std::int32_t skillPoints);
    // JIP ClickMenuTile: FNV scroll bars move by their arrow and page tiles; false when nothing answers the click.
    bool (*clickTile)(const char* path);
    // JIP UnloadUIComponent: removes the tile and its children.
    bool (*unloadTile)(const char* path);
    // JIP AddTileFromTemplate: a copy of `templ` (a <template> in the menu's injected XML) under `parent`, renamed to
    // `name` unless it is empty.
    bool (*addTileFromTemplate)(const char* parent, const char* templ, const char* name);
    // An FNV string game setting a menu shows (sInventoryCaps, sNotEnoughCaps, sMerchantNoGold), set by a script's
    // con_SetGameSetting: Fusion HUD's barter window shows it instead of its own text.
    void (*setMenuSetting)(const char* setting, const char* value);
    // The scale Fusion HUD applies to the engine's barter price for this barter session: what a script's fBarterBuyBase
    // (sell == false) / fBarterSellBase assignment means. 1 outside a barter and after it closes.
    void (*setBarterScale)(bool sell, float scale);
    float (*getBarterScale)(bool sell);
};

namespace fusionpapyrus::providers {
// FusionPapyrus_Release4() packs major << 20 | minor << 10 | patch (FUSION_PACK_VERSION). Keep equal to xmake.lua.
inline constexpr std::uint32_t kVersion = (4U << 20) | (0U << 10) | 0U;
// For fusionframework::require::Check: {"FusionPapyrus.dll", kVersionExport, "Fusion Papyrus", kVersion}.
inline constexpr auto kVersionExport = "FusionPapyrus_Release4";

inline constexpr auto kStash = "Stash";
inline constexpr auto kCondition = "Condition";
inline constexpr auto kItemLevels = "ItemLevels";
inline constexpr auto kPowerArmor = "PowerArmor";
inline constexpr auto kChallenges = "Challenges";
inline constexpr auto kNukeZones = "NukeZones";
inline constexpr auto kKeypad = "Keypad";
inline constexpr auto kPhotoMode = "PhotoMode";
inline constexpr auto kMenuXml = "MenuXml";

// Exported by FusionPapyrus.dll as FusionPapyrus_Provide.
using ProvideFn = bool (*)(const char* name, const void* table);

// `table` must outlive the process (a static).
inline bool Provide(const char* name, const void* table)
{
    auto* module = ::GetModuleHandleW(L"FusionPapyrus.dll");
    auto* provide = module ? reinterpret_cast<ProvideFn>(::GetProcAddress(module, "FusionPapyrus_Provide")) : nullptr;
    return provide && provide(name, table);
}

#ifdef FUSIONPAPYRUS_VERSION
// Library side (FusionPapyrus.dll): the registered table, or null.
const void* Find(const char* name);
template <class Table>
const Table* Find(const char* name)
{
    return static_cast<const Table*>(Find(name));
}
#endif
}
