#include "TalesConfigRules.h"

#include <algorithm>
#include <cctype>
#include <array>
#include <charconv>
#include <cmath>
#include <format>
#include <optional>
#include <vector>

namespace b21tfa::config {
namespace {

constexpr Setting Toggle(std::string_view section, std::string_view key, std::string_view label, std::string_view help,
    bool on, Applies applies = Applies::Live)
{
    return {section, key, label, help, Kind::Toggle, on ? "1" : "0", 0, 1, 1, {}, applies};
}

constexpr Setting Int(std::string_view section, std::string_view key, std::string_view label, std::string_view help,
    std::string_view fallback, double min, double max, Applies applies = Applies::Live, double step = 1)
{
    return {section, key, label, help, Kind::Int, fallback, min, max, step, {}, applies};
}

constexpr Setting Float(std::string_view section, std::string_view key, std::string_view label, std::string_view help,
    std::string_view fallback, double min, double max, double step, Applies applies = Applies::Live)
{
    return {section, key, label, help, Kind::Float, fallback, min, max, step, {}, applies};
}

constexpr Setting Pick(std::string_view section, std::string_view key, std::string_view label, std::string_view help,
    std::string_view fallback, std::span<const Choice> choices, Applies applies = Applies::Live)
{
    return {section, key, label, help, Kind::Choice, fallback, 0, 0, 0, choices, applies};
}

constexpr Setting Bind(std::string_view hotkey, std::string_view label, std::string_view help)
{
    return {"Controls", hotkey, label, help, Kind::Key};
}

constexpr Setting Text(std::string_view section, std::string_view key, std::string_view label, std::string_view help,
    std::string_view fallback, Applies applies = Applies::Restart)
{
    return {section, key, label, help, Kind::Text, fallback, 0, 0, 0, {}, applies};
}

constexpr Setting Color(std::string_view section, std::string_view key, std::string_view label, std::string_view help,
    std::string_view fallback, std::string_view selects, Applies applies = Applies::Live)
{
    return {section, key, label, help, Kind::Color, fallback, 0, 255, 1, {}, applies, selects};
}

constexpr Setting Action(std::string_view id, std::string_view label, std::string_view help)
{
    return {"", id, label, help, Kind::Action};
}

constexpr auto Restart = Applies::Restart;
constexpr auto NextUse = Applies::NextUse;

constexpr std::array logLevels{Choice{"trace", "Trace"}, Choice{"debug", "Debug"}, Choice{"info", "Info"},
    Choice{"warn", "Warnings"}, Choice{"error", "Errors"}, Choice{"off", "Off"}};
// Values are BACUP's media pair ids: FO76's Music/Special/*main*.xwm file stems, lowercased.
constexpr std::array menuMusic{Choice{"random", "Random"},
    Choice{"mus_76_special_mainmenu_atlantic_city", "Atlantic City"},
    Choice{"mus_special_bos_maintheme", "Brotherhood of Steel"},
    Choice{"mus_special_burningsprings_mainmenu", "Burning Springs"},
    Choice{"mus_special_mainmenu_player_ghoul", "Ghoul Within"},
    Choice{"mus_76_special_mainmenu_gleaming", "Gleaming Depths"},
    Choice{"mus_76_special_mainmenu_invaders", "Invaders from Beyond"},
    Choice{"mus_maintheme", "Main Theme"},
    Choice{"mus_76_special_maintheme_nuka", "Nuka-World on Tour"},
    Choice{"mus_76_special_maintheme_bluemoon", "Once in a Blue Moon"},
    Choice{"mus_special_maintheme", "Special Main Theme"},
    Choice{"mus_special_steeldawn_maintheme", "Steel Dawn"},
    Choice{"mus_76_special_mainmenu_storm", "Storm"},
    Choice{"mus_special_mainmenu_takeovers", "Takeovers"},
    Choice{"mus_76_special_mainmenu_thepitt", "The Pitt"},
    Choice{"mus_special_51_maintheme", "Vault 51"},
    Choice{"mus_special_wastelanders_maintheme", "Wastelanders"},
    Choice{"mus_76_special_mainmenu_zetan", "Zetans"}};

constexpr std::array general{
    Pick("General", "sLogLevel", "Log Level",
        "Detail written to the Tales log in Documents/My Games/Fallout4/F4SE.", "info", logLevels, Restart),
    Toggle("LeveledLists", "bTrace", "Leveled List Trace",
        "Log every Fallout 76 leveled-list roll: list, subject, passing entries and the pick. Large logs; for diagnosis only.",
        false, Restart),
    Toggle("Debug", "bQuestTrace", "Quest Trace",
        "Log every quest start and stop with the references its aliases hold, to find which quest spawned an actor. "
        "For diagnosis only.",
        false, Restart),
};

constexpr std::array uiStyles{Choice{"hud", "Same as Fusion HUD"}, Choice{"fo76", "Fallout 76"}, Choice{"fo4", "Fallout 4"},
    Choice{"fnv", "Fallout 3 / New Vegas"},
    Choice{"skyrim", "Skyrim"}, Choice{"starfield", "Starfield"}};
constexpr std::array appearance{
    Pick("Menus", "sStyle", "Style", "Game layout, fonts and frames for Tales UI. Same as Fusion HUD uses the HUD's style "
        "(Fallout 76 without Fusion HUD or when the HUD is on Automatic). Unfinished screens use Fallout 76. Follows HUD Color.",
        "hud", uiStyles),
};

constexpr std::array companionSwitch{
    Toggle("Companions", "bCompanionProgression", "Companion Progression",
        "Nearby travelling companions earn XP with you. Levels grant health, damage, automatic perks and stronger "
        "shared perk cards. View progress in Pip-Boy STAT > COMPANIONS. Off removes bonuses and keeps earned XP.", false),
};
constexpr std::array companionTeam{
    Int("Companions", "iCompanionXPPercent", "Companion XP Rate (%)",
        "Percentage of your earned XP given to each nearby travelling companion, including modded teammates. "
        "50 is half your XP; 100 is equal; 0 pauses XP. Requires Companion Progression.", "50", 0, 100),
};
constexpr std::array hudRewards{
    Toggle("HUD", "bQuestBanner", "Quest Announcements",
        "Fallout 76 banners for quest and event completions, failures and rewards.", true),
    Toggle("HUD", "bQuestStartBanner", "Quest Start Announcements",
        "Fallout 76 \"Quest Started\" banner with the quest's Vault Boy when a quest or event begins.", true),
    Toggle("HUD", "bLocationBanner", "Location Discovery Announcements",
        "Fallout 76 \"Discovered\" banner when you find a new location.", true),
};
constexpr std::array menus{
    Toggle("Menus", "bDynamicWeaponIcons", "Dynamic Weapon Icons",
        "Fusion HUD's condition bar draws the equipped weapon's own icon, attachments included. A weapon's first "
        "appearance shows no icon while Fusion HUD generates it.",
        true, NextUse),
};
constexpr std::array economy{
    Toggle("Vendors", "bSpecialtyVendorsOnly", "Special Stock at Weapon Dealers Only",
        "Restrict random legendary weapons and legendary mod boxes to weapon dealers. Off allows "
        "all caps vendors.",
        true, NextUse),
    Float("Vendors", "fLegendaryWeaponChance", "Legendary Weapon Chance",
        "Percent chance per fresh vendor weapon to gain a legendary effect. Rolled once per restock.", "8", 0, 100, 1,
        NextUse),
    Float("Vendors", "fLegendaryModChance", "Legendary Mod Box Chance",
        "Percent chance of one usable 1-3-star legendary mod box per vendor restock.", "7.5", 0, 100, 0.5, NextUse),
    Float("Vendors", "fScrapToStashChance", "Scrap to Stash Chance",
        "Percent chance of one Scrap to Stash per vendor restock, at any vendor.", "2", 0, 100, 0.5, NextUse),
    Float("Vendors", "fMerchantStopHours", "Grahm's Stop Length (Game Hours)",
        "How long Grahm and Chally stay at each workshop, settlement or C.A.M.P. before walking to the next. "
        "Applies from the next stop after a load.",
        "1", 0.25, 72, 0.25, NextUse),
    Toggle("Vendors", "bTravelingVendorsOnMap", "Traveling Vendors on the Map",
        "Minerva and Grahm appear on Fusion Map's full-screen map, and follow them as they travel.", false),
};

constexpr std::array legendaryPerks{
    Toggle("LegendaryPerks", "bUnequipCost", "Unequip Cost",
        "Charge one Perk Coin to unequip a legendary perk card. Off makes unequipping free.", false, NextUse),
};
constexpr std::string_view kReturnHelp =
    "Chance that a legendary effect of this star, replaced or removed at a workbench, comes back as its item.";
constexpr std::array legendaryReturns{
    Int("Legendary", "iReturnChance1", "1st Star", kReturnHelp, "100", 0, 100, Restart),
    Int("Legendary", "iReturnChance2", "2nd Star", kReturnHelp, "25", 0, 100, Restart),
    Int("Legendary", "iReturnChance3", "3rd Star", kReturnHelp, "25", 0, 100, Restart),
    Int("Legendary", "iReturnChance4", "4th Star", kReturnHelp, "25", 0, 100, Restart),
    Int("Legendary", "iReturnChance5", "5th Star", kReturnHelp, "25", 0, 100, Restart),
};
constexpr std::string_view kWeaponScrip = "Scrip paid for a legendary weapon with this many stars.",
                           kArmorScrip = "Scrip paid for a legendary armor piece with this many stars.",
                           kPowerArmorScrip = "Scrip paid for a legendary power armor piece with this many stars.";
constexpr std::array exchange{
    Int("Scrip", "iWeapon1", "Weapon 1-Star", kWeaponScrip, "5", 0, 1000, Restart),
    Int("Scrip", "iWeapon2", "Weapon 2-Star", kWeaponScrip, "15", 0, 1000, Restart),
    Int("Scrip", "iWeapon3", "Weapon 3-Star", kWeaponScrip, "40", 0, 1000, Restart),
    Int("Scrip", "iWeapon4", "Weapon 4-Star", kWeaponScrip, "52", 0, 1000, Restart),
    Int("Scrip", "iWeapon5", "Weapon 5-Star", kWeaponScrip, "58", 0, 1000, Restart),
    Int("Scrip", "iArmor1", "Armor 1-Star", kArmorScrip, "3", 0, 1000, Restart),
    Int("Scrip", "iArmor2", "Armor 2-Star", kArmorScrip, "9", 0, 1000, Restart),
    Int("Scrip", "iArmor3", "Armor 3-Star", kArmorScrip, "24", 0, 1000, Restart),
    Int("Scrip", "iArmor4", "Armor 4-Star", kArmorScrip, "31", 0, 1000, Restart),
    Int("Scrip", "iArmor5", "Armor 5-Star", kArmorScrip, "34", 0, 1000, Restart),
    Int("Scrip", "iPowerArmor1", "Power Armor 1-Star", kPowerArmorScrip, "10", 0, 1000, Restart),
    Int("Scrip", "iPowerArmor2", "Power Armor 2-Star", kPowerArmorScrip, "20", 0, 1000, Restart),
    Int("Scrip", "iPowerArmor3", "Power Armor 3-Star", kPowerArmorScrip, "45", 0, 1000, Restart),
    Int("Scrip", "iPowerArmor4", "Power Armor 4-Star", kPowerArmorScrip, "57", 0, 1000, Restart),
    Int("Scrip", "iPowerArmor5", "Power Armor 5-Star", kPowerArmorScrip, "63", 0, 1000, Restart),
};

constexpr std::array infestations{
    Toggle("World", "bInfestations", "Fallout 76 Infestations",
        "Rotating Infestations in Appalachia regions with a fog search area, a replacement faction and an elite "
        "four-star boss. Off stops new sites; active sites still finish.",
        true, Restart),
    Int("World", "iMaxInfestations", "Simultaneous Infestations", "At most one per region.", "2", 1, 6, Restart),
    Float("World", "fInfestationHours", "Game Hours Between Infestations",
        "How long to wait before trying to start another Infestation.", "12", 1, 168, 1, Restart),
};
constexpr std::array nukeCodes{
    Toggle("World", "bNukeOfficerFallback", "Code Officer Fallback",
        "If the nuke-code officer quest will not start, or an officer never appears, Tales starts it and places the "
        "Scorched officers at random Appalachia locations. Off leaves it to the quest alone.",
        true),
    Int("World", "iNukeOfficerFallbackChecks", "Minutes Before Fallback",
        "How many one-minute checks the quest gets on its own first. 0 steps in at the first check.", "3", 0, 30),
};
constexpr std::array ghoulSwitch{
    Toggle("World", "bPlayableGhoul", "Playable Ghoul", "Requires BACUP's player_ghoul.json catalog.", true, Restart),
};
constexpr std::array ghoul{
    Action("ghoul.weathered", "Weathered Appearance",
        "Apply the converted ghoul face and skin after leaving menus, combat and power armor."),
    Action("ghoul.smooth", "Smooth Appearance",
        "Apply the smooth ghoul face and skin after leaving menus, combat and power armor."),
    Action("ghoul.eyes", "Next Eye Color", "Switch to the next ghoul eye color after leaving menus, combat and power armor."),
    Action("ghoul.original", "Original Appearance",
        "Restore the face and skin saved before ghoul customization. Ghoul gameplay remains active."),
    Action("ghoul.reverse", "Return to Human",
        "Return to human after closing menus, leaving combat and exiting power armor."),
};
constexpr std::array launchCard{
    Toggle("World", "bLaunchCardPatrol", "Launch Card Vertibot",
        "Keep Fallout 76's launch-card vertibot patrol in the air: an escorted vertibot drops the nuke launch card at a "
        "random location. The surveillance terminal tracks it. Off leaves only the terminal's own launch-card crate.",
        true),
    Float("World", "fLaunchCardPatrolMinutes", "Minutes Between Launch Card Patrols",
        "Wait after a patrol ends before the next one starts.", "10", 1, 240, 1),
};
constexpr std::array vertibotPatrols{
    Toggle("World", "bVertibotPatrols", "Vertibot Patrols",
        "Hostile vertibots now and then circle a clearing near you, out of sight at first.", true),
    Float("World", "fVertibotPatrolMinutes", "Minutes Between Vertibot Patrols",
        "How often a patrol may appear; one at a time.", "20", 5, 240, 1),
    Int("World", "iVertibotPatrolChance", "Vertibot Patrol Chance (%)", "Chance that a patrol appears when one is due.",
        "50", 0, 100, Applies::Live, 5),
};
constexpr std::array airDrops{
    Toggle("World", "bRandomAirDrops", "Random Air Drops",
        "Now and then a government vertibot drops a supply crate at an air-drop marker some distance away, as when you "
        "use an air drop holotape at a radio station.",
        true),
    Float("World", "fRandomAirDropMinutes", "Minutes Between Air Drops",
        "How often a random drop may come; never while another air drop is running.", "45", 5, 480, 5),
    Int("World", "iRandomAirDropChance", "Air Drop Chance (%)", "Chance that a drop comes when one is due.", "40", 0, 100,
        Applies::Live, 5),
};
constexpr std::array roaming{
    Toggle("World", "bRoamingEncounters", "Roaming Encounters",
        "Fallout 76's wandering bosses, creature hordes and swarms now and then appear near you in Appalachia. "
        "One at a time, never indoors, in combat or during a public event.",
        true),
    Float("World", "fRoamingPulseSeconds", "Seconds Between Chances",
        "How often an encounter may appear. Fallout 76 used 600.", "600", 60, 7200, 60),
    Int("World", "iRoamingChance", "Encounter Chance (%)", "Chance that an encounter appears when one is due.", "33", 0,
        100, Applies::Live, 1),
    Int("World", "iRoamingMinLevel", "Minimum Level", "No roaming encounters before this character level.", "5", 1, 500),
    Toggle("World", "bRoamingHordes", "Hordes", "A legendary alpha with an entourage and a horde of its kind.", true),
    Toggle("World", "bRoamingSwarms", "Swarms", "Waves of one creature kind, sometimes ending with a legendary boss.",
        true),
    Toggle("World", "bRoamingBosses", "Wandering Bosses", "A lone legendary creature patrolling the area.", true),
};
constexpr std::array roamingAdvanced{
    Float("World", "fRoamingSpawnDistance", "Spawn Distance", "How far from you an encounter starts, in game units.",
        "3000", 1000, 6000, 250),
    Float("World", "fRoamingAbandonDistance", "Abandon Distance",
        "Leave an encounter this far behind for five minutes and it ends, removing its creatures.", "12000", 6000, 40000,
        1000),
    Int("World", "iRoamingSwarmWavesMin", "Fewest Swarm Waves", "The fewest waves a swarm sends.", "2", 1, 5),
    Int("World", "iRoamingSwarmWavesMax", "Most Swarm Waves", "The most waves a swarm sends.", "4", 1, 5),
};
constexpr std::array raidSwitch{
    Toggle("Raids", "bEnabled", "Raids", "Gleaming Depths can be started from the Fissure Site marker on the map.", true,
        NextUse),
};
constexpr std::array raids{
    Toggle("Raids", "bWipeRecovery", "Recover at Checkpoint",
        "Dying inside a raid encounter returns you to its checkpoint and resets the encounter.", true, NextUse),
    Float("Raids", "fXPScale", "XP Scale", "Fraction of Fallout 76's raid XP granted per encounter.", "0.25", 0, 10,
        0.05, NextUse),
};
constexpr std::string_view kRaidHealth = "Multiplies this enemy's Fallout 76 health. 1 keeps the Fallout 76 value.";
constexpr std::array raidHealth{
    Float("Raids", "fGuardianHealthMult", "Guardian Health", kRaidHealth, "0.25", 0.01, 10, 0.05, NextUse),
    Float("Raids", "fGuardianShieldDamageMult", "Guardian Shield Damage",
        "Multiplies the damage the Guardian's shield takes. 1 keeps the Fallout 76 value.", "1", 0.01, 10, 0.05, NextUse),
    Float("Raids", "fCircuitHealthMult", "Circuit Health", kRaidHealth, "0.35", 0.01, 10, 0.05, NextUse),
    Float("Raids", "fDrillHealthMult", "Drill Health", kRaidHealth, "1", 0.01, 10, 0.05, NextUse),
    Float("Raids", "fSquadHealthMult", "Squad Epsilon Health", kRaidHealth, "0.10", 0.01, 10, 0.05, NextUse),
    Float("Raids", "fGeneratorHealthMult", "Generator Health", kRaidHealth, "1", 0.01, 10, 0.05, NextUse),
    Float("Raids", "fTerrorHealthMult", "Ultracite Terror Health", kRaidHealth, "0.10", 0.01, 10, 0.05, NextUse),
};
constexpr std::array raidDrill{
    Int("Raids", "iDrillFuelNeeded", "Drill Fuel Needed", "Fallout 76 needs 15; 0 keeps its value.", "8", 0, 50, NextUse),
    Int("Raids", "iDrillMaxRegular", "Drill Wave Size", "Solo default; 0 keeps the Fallout 76 value.", "6", 0, 30, NextUse),
    Int("Raids", "iDrillMaxSuicider", "Drill Suicider Cap", "Solo default; 0 keeps the Fallout 76 value.", "2", 0, 20, NextUse),
    Float("Raids", "fDrillWaveTime", "Drill Wave Interval (seconds)", "Solo default; 0 keeps the Fallout 76 value.", "20", 0, 120, 1,
        NextUse),
    Toggle("Raids", "bCapStalkerDamage", "Cap Stalker Damage",
        "The drill's stalker no longer kills in one hit.", true, NextUse),
    Float("Raids", "fStalkerDamageCap", "Stalker Damage Cap", "Largest fraction of your health one stalker hit can take.",
        "0.6", 0.05, 1, 0.05, NextUse),
};
constexpr std::array raidSquad{
    Int("Raids", "iSquadMaxEyebots", "Squad Epsilon Eyebots", "Solo default; 0 keeps the Fallout 76 value.", "2", 0, 10, NextUse),
    Float("Raids", "fSquadEyebotInterval", "Eyebot Spawn Interval (seconds)", "Solo default; 0 keeps the Fallout 76 value.", "30", 0,
        300, 1, NextUse),
};
constexpr std::array hungerThirst{
    Toggle("Gameplay", "bSustenance", "Fallout 76 Hunger and Thirst",
        "Outside Survival, eating and drinking give Fallout 76's fed and hydrated buffs; empty needs cost nothing. "
        "Survival is unchanged.",
        true),
};

constexpr std::array progression{
    Toggle("World", "bRealtimeVATS", "Realtime VATS",
        "Experimental FO76 VATS without slow motion. Tap VATS to lock on; hold for VANS. Guns and bows.", false, NextUse),
};

constexpr std::array hotkeys{
    Bind("Water", "Collect Water / Fish", "At water: tap to collect water, hold to fish."),
    Bind("WaterPad", "Collect Water / Fish (controller)", "At water: tap to collect water, hold to fish."),
    Bind("PhotoMode", "Open Photo Mode", "Opens Photo Mode in gameplay."),
    Bind("PhotoModePad", "Open Photo Mode (controller)", "Opens Photo Mode in gameplay."),
    Bind("Emote", "Open Emote Wheel", "Tap to replay your last emote; hold to open the emote wheel."),
    Bind("EmotePad", "Open Emote Wheel (controller)", "Tap to replay your last emote; hold to open the emote wheel."),
    Bind("EmoteHold", "Hold for Emote Wheel", "Hold to open the emote wheel; a tap keeps the key's own action."),
    Bind("EmoteHoldPad", "Hold for Emote Wheel (controller)", "Hold to open the emote wheel; a tap keeps the button's own action."),
};
constexpr std::array controlsAdvanced{
    Text("Controls", "sPhotoModeEvent", "Photo Mode Mapped Action",
        "Optional engine user event (a mapped gameplay action) that opens Photo Mode.", "", Applies::Live),
    Text("Controls", "sEmoteEvent", "Emote Wheel Mapped Action",
        "Optional engine user event (a mapped gameplay action) that opens the emote wheel.", "", Applies::Live),
};

constexpr std::array photoMode{
    Toggle("PhotoMode", "bEnabled", "Photo Mode", "Adds PHOTO MODE to the pause menu.", true, NextUse),
    Toggle("PhotoMode", "bFreezeTime", "Freeze Time", "Pause the world while Photo Mode is open.", true, NextUse),
    Text("PhotoMode", "sPhotoDirectory", "Photo Folder",
        "Where confirmed photos are moved. Blank uses Fallout 4's screenshot folder; relative paths start there.", "",
        NextUse),
};
constexpr std::array mainMenu{
    Pick("Menus", "sMenuMusic", "Main Menu Music",
        "Random plays a different Fallout 76 theme on each main-menu visit. A track your conversion lacks plays a "
        "random one.", "mus_maintheme", menuMusic, NextUse),
    Toggle("Menus", "bPhotoLoadingScreens", "Photo Loading Screens",
        "Show your ProSnap or Photo Mode photos during loading.", false, NextUse),
    Toggle("Menus", "bFO76LoadingScreens", "Fallout 76 Loading Screens",
        "Show BACUP-converted Fallout 76 loading art behind Fallout 4's loading text. Photos take priority when enabled.", true, NextUse),
    Float("Menus", "fMenuMusicVolume", "Menu Music Volume", "Zero mutes it.", "1.0", 0, 1, 0.05, NextUse),
    Toggle("Menus", "bMuteMenuMusic", "Mute Menu Music", "Mute without changing the volume.", false, NextUse),
    Int("Menus", "iMenuMusicFadeMs", "Music Fade (ms)", "How long the main-menu music takes to fade in and out.", "1500", 0,
        5000, NextUse, 100),
};

// Pages follow what the player is doing, not the table a row is stored in. Advanced and diagnostic groups go last.
constexpr std::array interfaceGroups{Group{"Appearance", appearance}, Group{"HUD Rewards", hudRewards}};
constexpr std::array menuGroups{Group{"Menus", menus}, Group{"Main Menu", mainMenu},
    Group{"Photo Mode", photoMode, "bEnabled"}};
constexpr std::array characterGroups{Group{"", ghoulSwitch}, Group{"Appearance", ghoul, "bPlayableGhoul"}};
constexpr std::array companionGroups{Group{"", companionSwitch}, Group{"Progression", companionTeam, "bCompanionProgression"}};
constexpr std::array legendaryGroups{Group{"Perk Cards", legendaryPerks},
    Group{"Workbench Return Chance (%)", legendaryReturns}};
constexpr std::array tradingGroups{Group{"Vendors", economy}, Group{"Scrip Exchange", exchange}};
constexpr std::array diseases{
    Toggle("Gameplay", "bDiseases", "Fallout 76 Diseases",
        "Outside Survival you can catch Fallout 76's diseases from raw food, dirty water, toxic air, traps, dirty beds and "
        "Diseased creatures, from level 4 (level 15 near Vault 76). Disease Cure, Herbal Remedy and Antibiotics cure them.", true),
    Float("Gameplay", "fDiseaseChanceMult", "Disease Chance",
        "Multiplies every chance to catch a disease, after Endurance, resistance and perks.", "1.0", 0, 5, 0.1),
    Toggle("Gameplay", "bDiseasedCreatures", "Diseased Creatures",
        "Some creatures appear as Diseased and can infect you when they hit you, as in Fallout 76.", true),
    Toggle("Gameplay", "bDiseaseMessages", "Disease Messages",
        "Shows when you catch a disease, what gave it to you, and when you recover, with Fallout 76's sounds.", true),
    Toggle("Gameplay", "bDiseaseSymptomMessages", "Symptom Reminders",
        "Repeats \"You are suffering from...\" every 45 or 90 seconds while you are sick. The symptoms still apply when off.", true),
    Toggle("Gameplay", "bDiseaseRiskWarnings", "Disease Risk Warnings",
        "Warns you in toxic air, dirty water and dirty beds, says when your gear protects you, and shows the disease icon "
        "on the HUD while you are at risk.", true),
    Toggle("Gameplay", "bDiseasePipboyTimers", "Disease Timers",
        "Shows how long each disease has left on the Pip-Boy's Effects tab.", true),
};
constexpr std::array survivalGroups{Group{"Hunger and Thirst", hungerThirst}, Group{"Diseases", diseases, "bDiseases"}};
constexpr std::array worldGroups{Group{"Infestations", infestations, "bInfestations"},
    Group{"Nuke Codes", nukeCodes, "bNukeOfficerFallback"}, Group{"Launch Card Vertibot", launchCard, "bLaunchCardPatrol"},
    Group{"Vertibot Patrols", vertibotPatrols, "bVertibotPatrols"}, Group{"Random Air Drops", airDrops, "bRandomAirDrops"},
    Group{"Roaming Encounters", roaming, "bRoamingEncounters"}, Group{"Advanced", roamingAdvanced, "bRoamingEncounters"}};
constexpr std::array raidGroups{Group{"", raidSwitch}, Group{"General", raids, "bEnabled"},
    Group{"Enemy Health", raidHealth, "bEnabled"}, Group{"Drill", raidDrill, "bEnabled"},
    Group{"Squad Epsilon", raidSquad, "bEnabled"}};
constexpr std::array progressionGroups{Group{"", progression}};
constexpr std::array controlsGroups{Group{"Key Bindings", hotkeys}, Group{"Advanced", controlsAdvanced}};
constexpr std::array generalGroups{Group{"Logging", general}};

constexpr std::array pages{
    Page{"Interface", "\xEF\x97\xBD", interfaceGroups, "Tales screen style and quest banners"},              // layer-group
    Page{"Menus", "\xEF\x80\xBA", menuGroups, "Weapon icons, main menu, loading screens and Photo Mode"},     // list
    Page{"Character", "\xEF\x80\x87", characterGroups, "Play as a ghoul"},                                   // user
    Page{"Companions", "\xEF\x83\x80", companionGroups, "Companions level up with you"},                     // users
    Page{"Legendary", "\xEF\x80\x85", legendaryGroups, "Perk card unequip cost and workbench returns"},      // star
    Page{"Trading", "\xEF\x94\x9E", tradingGroups, "Vendor stock and Scrip prices"},                         // coins
    Page{"Survival", "\xEF\x88\x9E", survivalGroups, "Hunger, thirst and diseases"},                         // heart-pulse
    Page{"World", "\xEF\x95\xBD", worldGroups, "Infestations, vertibots, air drops and roaming encounters"}, // earth-americas
    Page{"Raids", "\xEF\x9B\x99", raidGroups, "Gleaming Depths, scaled for one player"},                     // dungeon
    Page{"Progression", "\xEF\x9C\x8E", progressionGroups, "Realtime VATS"},                                 // scroll
    Page{"Controls", "\xEF\x89\x9A", controlsGroups, "Water, Photo Mode and emote keys"},                    // hand-pointer
    Page{"General", "\xEF\x80\x93", generalGroups, "Logging for bug reports"},                              // gear
};

std::string_view Trim(std::string_view s)
{
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.remove_suffix(1);
    return s;
}

char TypeOf(std::string_view key)
{
    return key.size() > 1 && std::isupper(static_cast<unsigned char>(key[1])) ? key[0] : 's';
}

template <class T>
std::optional<T> Number(std::string_view text)
{
    text = Trim(text);
    T value{};
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (text.empty() || error != std::errc{} || end != text.data() + text.size()) return std::nullopt;
    return value;
}

}

std::span<const Page> Pages() { return pages; }

bool Shown(const Document& doc, const Page& page, const Group& group, const Setting& setting)
{
    if (group.needs.empty() || setting.key == group.needs) return true;
    for (const auto& other : page.groups)
        for (const auto& master : other.settings)
            if (master.key == group.needs) return ReadToggle(doc, master);
    return true;
}

bool MatchesSearch(const Page& page, const Group& group, const Setting& setting, std::string_view query)
{
    const auto contains = [](std::string_view text, std::string_view word) {
        const auto lower = [](char c) { return std::tolower(static_cast<unsigned char>(c)); };
        return !std::ranges::search(text, word, {}, lower, lower).empty();
    };
    const auto found = [&](std::string_view word) {
        return contains(setting.label, word) || contains(setting.help, word) || contains(setting.key, word) ||
               contains(page.title, word) || contains(group.title, word) ||
               std::ranges::any_of(setting.choices, [&](const Choice& c) { return contains(c.label, word); });
    };
    constexpr std::string_view space = " \t";
    for (auto start = query.find_first_not_of(space); start != std::string_view::npos;
         start = query.find_first_not_of(space, start)) {
        const auto end = std::min(query.find_first_of(space, start), query.size());
        if (!found(query.substr(start, end - start))) return false;
        start = end;
    }
    return true;
}

const std::vector<SearchResults::GroupRows>& SearchResults::Get(std::string_view query)
{
    if (ready_ && query_ == query) return groups_;
    groups_.clear();
    for (const auto& page : Pages())
        for (const auto& group : page.groups) {
            GroupRows result;
            for (const auto& setting : group.settings)
                if (MatchesSearch(page, group, setting, query)) result.rows.emplace_back(setting);
            if (result.rows.empty()) continue;
            result.heading = std::string(page.title);
            if (!group.title.empty()) result.heading += " \xE2\x80\xBA " + std::string(group.title);
            groups_.push_back(std::move(result));
        }
    query_ = query;
    ready_ = true;
    return groups_;
}

void WriteValue(Document& doc, std::string_view section, std::string_view key, std::string_view text)
{
    switch (TypeOf(key)) {
    case 'b': doc.Set(section, key, Trim(text) == "1" || Trim(text) == "true"); break;
    case 'i': if (const auto value = Number<std::int64_t>(text)) doc.Set(section, key, *value); break;
    case 'f': if (const auto value = Number<double>(text)) doc.Set(section, key, *value); break;
    default: doc.Set(section, key, std::string{text}); break;
    }
}

void Write(Document& doc, const Setting& setting, std::string_view value)
{
    WriteValue(doc, setting.section, setting.key, value);
}

std::string FormatNumber(double value, double step)
{
    int decimals = 0;
    for (double scaled = step; decimals < 4 && std::abs(scaled - std::round(scaled)) > 1e-6; scaled *= 10) ++decimals;
    if (decimals == 0) {
        if (step >= 1) return std::format("{}", static_cast<long long>(std::llround(value)));
    }
    auto text = std::format("{:.{}f}", value, std::max(decimals, 1));
    while (text.size() > 1 && text.back() == '0' && text[text.size() - 2] != '.') text.pop_back();
    return text;
}

std::string Read(const Document& doc, const Setting& setting)
{
    const auto* value = doc.Find(setting.section, setting.key);
    if (!value) return std::string{setting.fallback};
    switch (TypeOf(setting.key)) {
    case 'b': return value->is_boolean() ? (value->as_boolean() ? "1" : "0") : std::string{setting.fallback};
    case 'i': return value->is_integer() ? std::to_string(value->as_integer()) : std::string{setting.fallback};
    case 'f':
        if (value->is_floating()) return std::format("{}", value->as_floating());
        return value->is_integer() ? std::to_string(value->as_integer()) : std::string{setting.fallback};
    }
    if (!value->is_string()) return std::string{setting.fallback};
    const auto& text = value->as_string();
    if (setting.section == "Menus" && setting.key == "sStyle" && text == "fo3") return "fnv";
    if (setting.kind != Kind::Text && Trim(text).empty()) return std::string{setting.fallback};
    return text;
}

bool ReadToggle(const Document& doc, const Setting& setting)
{
    return doc.GetBool(setting.section, setting.key, setting.fallback == "1");
}

double ReadNumber(const Document& doc, const Setting& setting)
{
    const auto fallback = std::stod(std::string{setting.fallback});
    const double value = setting.kind == Kind::Int
        ? static_cast<double>(doc.GetInt(setting.section, setting.key, std::llround(fallback)))
        : doc.GetFloat(setting.section, setting.key, fallback);
    return std::clamp(value, setting.min, setting.max);
}

std::uint32_t ParseColor(std::string_view hex)
{
    hex = Trim(hex);
    if (hex.starts_with('#')) hex.remove_prefix(1);
    std::uint32_t rgb{};
    const auto [end, error] = std::from_chars(hex.data(), hex.data() + hex.size(), rgb, 16);
    return hex.size() == 6 && error == std::errc{} && end == hex.data() + hex.size() ? rgb : 0;
}

std::string FormatColor(std::uint32_t rgb) { return std::format("{:06X}", rgb & 0xFFFFFF); }

namespace {
constexpr std::array<char, 3> kChannels{'R', 'G', 'B'};
std::string ChannelKey(const Setting& setting, std::size_t channel) { return std::string{setting.key} + kChannels[channel]; }
}

std::uint32_t ReadColor(const Document& doc, const Setting& setting)
{
    const auto fallback = ParseColor(setting.fallback);
    std::uint32_t rgb{};
    for (std::size_t i = 0; i < kChannels.size(); ++i) {
        const int shift = 16 - 8 * static_cast<int>(i);
        const auto channel = doc.GetInt(setting.section, ChannelKey(setting, i), fallback >> shift & 0xFF);
        rgb |= static_cast<std::uint32_t>(std::clamp<std::int64_t>(channel, 0, 255)) << shift;
    }
    return rgb;
}

void WriteColor(Document& doc, const Setting& setting, std::uint32_t rgb)
{
    for (std::size_t i = 0; i < kChannels.size(); ++i)
        doc.Set(setting.section, ChannelKey(setting, i), static_cast<std::int64_t>(rgb >> (16 - 8 * i) & 0xFF));
}

}
