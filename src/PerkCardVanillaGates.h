#pragma once

#include <array>
#include <string_view>

namespace b21tfa::perkcards {
// FO4 chart chain -> FO76 cards that satisfy its conditions.
// grant: the gate is an entry point or engine default object, so the rank perks are really added.
struct VanillaGate {
    std::string_view name;
    std::array<std::string_view, 5> ranks;
    std::array<std::string_view, 3> cards;
    bool grant;
};

inline constexpr std::array<VanillaGate, 57> kVanillaGates{{
    {"ActionBoy01", {"04D869:Fallout4.esm", "065DF5:Fallout4.esm", "034E7F:DLCCoast.esm"}, {"093E84:SeventySix.esm"}, false},
    {"ActionGirl01", {"04D872:Fallout4.esm", "065DF6:Fallout4.esm", "034E80:DLCCoast.esm"}, {"093E84:SeventySix.esm"}, false},
    {"AdamantiumSkeleton01", {"04C92D:Fallout4.esm", "024AFD:Fallout4.esm", "024AFE:Fallout4.esm"}, {"35B80E:SeventySix.esm"}, false},
    {"AnimalFriend01", {"01E67F:Fallout4.esm", "04A0D9:Fallout4.esm", "1D2450:Fallout4.esm"}, {"3A4A4D:SeventySix.esm"}, false},
    {"Aquaboy01", {"0E36F9:Fallout4.esm", "1D248D:Fallout4.esm"}, {"3701A9:SeventySix.esm"}, false},
    {"Aquagirl01", {"0E9453:Fallout4.esm", "1D248E:Fallout4.esm"}, {"3701A9:SeventySix.esm"}, false},
    {"Armorer01", {"04B254:Fallout4.esm", "04B255:Fallout4.esm", "04B256:Fallout4.esm", "1797EA:Fallout4.esm"}, {"3440D9:SeventySix.esm"}, false},
    {"Awareness", {"0D2287:Fallout4.esm", "028A22:DLCNukaWorld.esm"}, {"3777F9:SeventySix.esm"}, false},
    {"Basher01", {"065DF9:Fallout4.esm", "065DFA:Fallout4.esm", "065DFB:Fallout4.esm", "065DFC:Fallout4.esm"}, {"188F1F:SeventySix.esm"}, false},
    {"BetterCriticals01", {"04D87A:Fallout4.esm", "065E03:Fallout4.esm", "065E04:Fallout4.esm"}, {"287CD5:SeventySix.esm"}, false},
    {"BigLeagues01", {"04A0B5:Fallout4.esm", "0E36FC:Fallout4.esm", "0E36FD:Fallout4.esm", "0E36FE:Fallout4.esm", "065E05:Fallout4.esm"}, {"25A233:SeventySix.esm", "520BD8:SeventySix.esm", "520BD9:SeventySix.esm"}, false},
    {"Blacksmith01", {"04B253:Fallout4.esm", "04B26A:Fallout4.esm", "0264D8:Fallout4.esm"}, {"32DA72:SeventySix.esm"}, false},
    {"BloodyMessPerk01", {"04A0BB:Fallout4.esm", "1D2453:Fallout4.esm", "1D2454:Fallout4.esm", "1F418E:Fallout4.esm"}, {"073680:SeventySix.esm"}, false},
    {"Cannibal01", {"04B259:Fallout4.esm", "1D1A62:Fallout4.esm", "1D1A63:Fallout4.esm"}, {"3701B7:SeventySix.esm"}, false},
    {"CapCollector01", {"1D2456:Fallout4.esm", "0D75E2:Fallout4.esm", "1D2457:Fallout4.esm"}, {"39CF9B:SeventySix.esm"}, false},
    {"ChemResistant01", {"04A0D5:Fallout4.esm", "065E0C:Fallout4.esm"}, {"3777F8:SeventySix.esm"}, false},
    {"Chemist01", {"0E36FF:Fallout4.esm", "0E3700:Fallout4.esm", "0E3701:Fallout4.esm", "1D2458:Fallout4.esm"}, {"3BD59C:SeventySix.esm"}, false},
    {"Commando01", {"04A0C5:Fallout4.esm", "04A0C6:Fallout4.esm", "04A0C7:Fallout4.esm", "06FA24:Fallout4.esm", "065E0D:Fallout4.esm"}, {"31AEF6:SeventySix.esm", "31AEF7:SeventySix.esm", "005272:SeventySix.esm"}, false},
    {"ConcentratedFire01", {"04D890:Fallout4.esm", "1D2459:Fallout4.esm", "1D245A:Fallout4.esm"}, {"35206C:SeventySix.esm"}, false},
    {"DemolitionExpert01", {"04C923:Fallout4.esm", "04C924:Fallout4.esm", "04C925:Fallout4.esm", "065E13:Fallout4.esm"}, {"3440B9:SeventySix.esm"}, false},
    {"FortuneFinder01", {"04C942:Fallout4.esm", "1ACF98:Fallout4.esm", "1ACF99:Fallout4.esm", "215CD4:Fallout4.esm"}, {"34527C:SeventySix.esm"}, false},
    {"FourLeafClover01", {"04D895:Fallout4.esm", "065E20:Fallout4.esm", "065E21:Fallout4.esm", "1D245B:Fallout4.esm"}, {"3701BE:SeventySix.esm"}, false},
    {"Ghoulish01", {"04D89E:Fallout4.esm", "065E22:Fallout4.esm", "065E23:Fallout4.esm", "028A25:DLCNukaWorld.esm"}, {"25A808:SeventySix.esm"}, false},
    {"GrimReaperSprint01", {"04D8A2:Fallout4.esm", "065E3E:Fallout4.esm", "065E3F:Fallout4.esm"}, {"27A870:SeventySix.esm"}, false},
    {"GunFu01", {"04D881:Fallout4.esm", "1D244F:Fallout4.esm", "1D245C:Fallout4.esm"}, {"3701BF:SeventySix.esm"}, false},
    {"GunNut01", {"04A0DA:Fallout4.esm", "04A0DB:Fallout4.esm", "04A0DC:Fallout4.esm", "16578E:Fallout4.esm"}, {"39D06B:SeventySix.esm"}, false},
    {"Gunslinger01", {"04A09F:Fallout4.esm", "04A0A9:Fallout4.esm", "04A0AA:Fallout4.esm", "06FA1E:Fallout4.esm", "065E24:Fallout4.esm"}, {"31AEF8:SeventySix.esm", "31AEF9:SeventySix.esm", "25A792:SeventySix.esm"}, false},
    {"Hacker01", {"052403:Fallout4.esm", "052404:Fallout4.esm", "052405:Fallout4.esm"}, {"287C5C:SeventySix.esm", "356A1C:SeventySix.esm", "356A1D:SeventySix.esm"}, true},
    {"HeavyGunner01", {"04A0D6:Fallout4.esm", "04A0D7:Fallout4.esm", "04A0D8:Fallout4.esm", "065E2A:Fallout4.esm", "065E2B:Fallout4.esm"}, {"31AF17:SeventySix.esm", "31AF18:SeventySix.esm", "1C9D2E:SeventySix.esm"}, false},
    {"Inspirational01", {"1D2461:Fallout4.esm", "1D2462:Fallout4.esm", "1D2463:Fallout4.esm"}, {"08D247:SeventySix.esm"}, false},
    {"IronFist01", {"01DAFE:Fallout4.esm", "01DAFF:Fallout4.esm", "01DB00:Fallout4.esm", "065E42:Fallout4.esm", "065E43:Fallout4.esm"}, {"35206D:SeventySix.esm"}, false},
    {"LifeGiver01", {"04A0CF:Fallout4.esm", "1D2465:Fallout4.esm", "1D2467:Fallout4.esm"}, {"00BB40:SeventySix.esm"}, false},
    {"LocalLeader01", {"04D88D:Fallout4.esm", "1D2468:Fallout4.esm"}, {"3E21E4:SeventySix.esm"}, true},
    {"Locksmith01", {"0523FF:Fallout4.esm", "052400:Fallout4.esm", "052401:Fallout4.esm"}, {"03C969:SeventySix.esm", "32CB33:SeventySix.esm", "32CB34:SeventySix.esm"}, true},
    {"LoneWanderer01", {"1D246B:Fallout4.esm", "1D246D:Fallout4.esm", "1D246E:Fallout4.esm", "0365F8:DLCCoast.esm"}, {"08AD53:SeventySix.esm"}, false},
    {"Medic01", {"04C926:Fallout4.esm", "06FA1C:Fallout4.esm", "06FA1D:Fallout4.esm", "065E35:Fallout4.esm"}, {"03EB3B:SeventySix.esm"}, false},
    {"MisterSandman01", {"04B258:Fallout4.esm", "1D2490:Fallout4.esm", "1D2491:Fallout4.esm"}, {"32992F:SeventySix.esm"}, false},
    {"MovingTarget01", {"04DDEE:Fallout4.esm", "1D2492:Fallout4.esm", "1E0791:Fallout4.esm"}, {"323F90:SeventySix.esm"}, false},
    {"MysteriousStranger01", {"04C929:Fallout4.esm", "1D2493:Fallout4.esm", "1D2494:Fallout4.esm", "029B26:DLCNukaWorld.esm"}, {"3408AD:SeventySix.esm"}, false},
    {"NerdRage01", {"04D886:Fallout4.esm", "065E37:Fallout4.esm", "065E38:Fallout4.esm"}, {"25A22F:SeventySix.esm"}, false},
    {"Ninja01", {"04D8A6:Fallout4.esm", "0E3704:Fallout4.esm", "0E3705:Fallout4.esm"}, {"25A7F9:SeventySix.esm"}, false},
    {"NuclearPhysicist01", {"1D246F:Fallout4.esm", "1D2470:Fallout4.esm", "1D2471:Fallout4.esm"}, {"27A876:SeventySix.esm"}, false},
    {"QuickHands01", {"0221FC:Fallout4.esm", "1D2478:Fallout4.esm", "0296BE:DLCNukaWorld.esm"}, {"3E8630:SeventySix.esm"}, false},
    {"RadResistant01", {"1D2479:Fallout4.esm", "1D247A:Fallout4.esm", "1D247B:Fallout4.esm", "0423A4:DLCCoast.esm"}, {"3701C6:SeventySix.esm"}, false},
    {"Refractor01", {"0CA99D:Fallout4.esm", "0CA99E:Fallout4.esm", "0CA99F:Fallout4.esm", "065E4B:Fallout4.esm", "065E4C:Fallout4.esm"}, {"3701C5:SeventySix.esm"}, false},
    {"Ricochet01", {"1D247C:Fallout4.esm", "1D247D:Fallout4.esm", "1D247E:Fallout4.esm"}, {"330BA9:SeventySix.esm"}, false},
    {"Rifleman01", {"04A0B6:Fallout4.esm", "04A0B7:Fallout4.esm", "04A0B8:Fallout4.esm", "06FA20:Fallout4.esm", "065E52:Fallout4.esm"}, {"0907C9:SeventySix.esm", "2EBD2B:SeventySix.esm", "2EBD31:SeventySix.esm"}, false},
    {"RoboticsExpert01", {"04D889:Fallout4.esm", "065E64:Fallout4.esm", "1ACF96:Fallout4.esm"}, {"4E84E8:SeventySix.esm"}, false},
    {"Science01", {"0264D9:Fallout4.esm", "0264DA:Fallout4.esm", "0264DB:Fallout4.esm", "16578F:Fallout4.esm"}, {"3440C4:SeventySix.esm", "3440C5:SeventySix.esm", "3440C6:SeventySix.esm"}, false},
    {"Scrapper01", {"065E65:Fallout4.esm", "1D2483:Fallout4.esm", "0423A5:DLCCoast.esm"}, {"39CFA2:SeventySix.esm"}, false},
    {"Scrounger01", {"04A0B0:Fallout4.esm", "1ACF9A:Fallout4.esm", "1ACF9B:Fallout4.esm", "1EB99C:Fallout4.esm"}, {"310D5A:SeventySix.esm"}, false},
    {"Sneak01", {"04C935:Fallout4.esm", "0B9882:Fallout4.esm", "0B9883:Fallout4.esm", "0B9884:Fallout4.esm", "0B9881:Fallout4.esm"}, {"34409F:SeventySix.esm"}, false},
    {"Sniper01", {"04C92A:Fallout4.esm", "04C92B:Fallout4.esm", "04C92C:Fallout4.esm"}, {"25A7A2:SeventySix.esm"}, false},
    {"SolarPowered01", {"04D8A7:Fallout4.esm", "1D2484:Fallout4.esm", "1D2485:Fallout4.esm"}, {"2DB86B:SeventySix.esm"}, false},
    {"StrongBack01", {"04B24E:Fallout4.esm", "065E5B:Fallout4.esm", "065E5C:Fallout4.esm", "1D2489:Fallout4.esm", "0423A3:DLCCoast.esm"}, {"0907CF:SeventySix.esm"}, false},
    {"Toughness01", {"04A0AB:Fallout4.esm", "04A0AE:Fallout4.esm", "04A0AF:Fallout4.esm", "065E5D:Fallout4.esm", "065E5E:Fallout4.esm"}, {"0907D6:SeventySix.esm"}, false},
    {"WastelandWhisperer01", {"1D248A:Fallout4.esm", "1D248B:Fallout4.esm", "1D248C:Fallout4.esm"}, {"3A4A59:SeventySix.esm"}, false},
}};
}
