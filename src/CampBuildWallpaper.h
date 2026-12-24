#pragma once

#include "CampBuildWallpaperRules.h"

// Modify's Wallpapers: a wallpaper swaps a wall to its `_wallpaper` mesh and paints it with a material swap.
// The reference carries both swaps itself; BACUP's CampWallpapers/<Plugin>.json lists them.
namespace b21tfa::campbuild::campwallpaper {
// Loads the catalog and starts putting wallpapers back on walls as they load.
void Install();
const WallpaperCatalog& Catalog();
// Empty when this wall can take wallpaper.
std::string Refusal(RE::TESObjectREFR& ref);
// The wall's wallpaper, or kNoWallpaper.
std::size_t Current(const RE::TESObjectREFR& ref);
std::string Label(std::size_t index);
// A list row's id: the wallpaper OMOD's FormID.
std::uint32_t RowID(std::size_t index);
// The wallpaper a row id names, or kNoWallpaper.
std::size_t IndexFor(std::uint32_t rowID);
// Applies or removes the wallpaper and reloads the wall; on refusal returns false and the reason.
bool Apply(std::uint32_t target, std::size_t index, std::string& failure);
void Save(const F4SE::SerializationInterface* serial);
bool LoadRecord(const F4SE::SerializationInterface* serial, std::uint32_t type, std::uint32_t version, std::uint32_t length);
void Revert();
}
