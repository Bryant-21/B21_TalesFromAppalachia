#pragma once

// FO76 world objects the workshop can scrap through borrowed FO4 scrap recipes.
namespace b21tfa::campscrap {
// Loads CampScrap/<plugin>.json, adds its objects to the workshop's scrap table and puts them back whenever the
// game rebuilds it. Without a catalog nothing is hooked. Call at kGameDataReady.
bool Install();
}
