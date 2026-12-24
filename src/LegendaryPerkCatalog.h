#pragma once

#include <array>
#include <cstdint>
#include <string_view>

namespace b21tfa::legendary {

// FO76's playerRaceRestriction values.
enum class Race : std::uint8_t { Any, Human, Ghoul };

struct Card {
    const char* key;
    const char* clip;
    Race race;
};

inline constexpr std::array<Card, 28> kCards{{
    {"AmmoFactory", "LGNAmmoFactory", Race::Any},
    {"BloodSacrifice", "LGNBloodSacrifice", Race::Any},
    {"BrawlingChemist", "LGNBrawlingChemist", Race::Any},
    {"CollateralDamage", "LGNCollateralDamage", Race::Any},
    {"DetonationContagion", "LGNDetonationContagion", Race::Any},
    {"ElectricAbsorption", "LGNElectricAbsorption", Race::Any},
    {"ExplodingPalm", "LGNExplodingPalm", Race::Any},
    {"FarFlungFireworks", "LGNDistanceDetonator", Race::Any},
    {"FollowThrough", "LGNFollowThrough", Race::Any},
    {"FunkyDuds", "LGNFunkyDuds", Race::Any},
    {"HackAndSlash", "LGNHackAndSlash", Race::Any},
    {"LegendaryAgility", "LGNExtraAgility", Race::Any},
    {"LegendaryCharisma", "LGNExtraCharisma", Race::Any},
    {"LegendaryEndurance", "LGNExtraEndurance", Race::Any},
    {"LegendaryIntelligence", "LGNExtraIntelligence", Race::Any},
    {"LegendaryLuck", "LGNExtraLuck", Race::Any},
    {"LegendaryPerception", "LGNExtraPerception", Race::Any},
    {"LegendaryStrength", "LGNExtraStrength", Race::Any},
    {"MasterInfiltrator", "LGNMasterInfiltrator", Race::Any},
    {"PowerArmorReboot", "LGNPowerArmorReboot", Race::Any},
    {"PowerSprinter", "LGNPowerSprinter", Race::Any},
    {"Retribution", "LGNRetribution", Race::Any},
    {"SizzlingStyle", "LGNSizzlingStyle", Race::Any},
    {"SurvivalShortcut", "LGNSurvivalShortcut", Race::Any},
    {"TakingOneForTheTeam", "LGNTakingOneForTheTeam", Race::Any},
    {"WhatRads", "LGNRadicalRadiation", Race::Human},
    {"ActionDiet", "LGNActionDiet", Race::Ghoul},
    {"FeralRage", "LGNFeralRage", Race::Ghoul},
}};

inline constexpr std::size_t kMasterInfiltrator = 18;
static_assert(std::string_view(kCards[kMasterInfiltrator].key) == "MasterInfiltrator");

}
