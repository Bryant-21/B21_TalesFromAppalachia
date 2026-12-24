#pragma once

struct FUSIONHUD_RolloverHintSink;

namespace b21tfa::fishing {

void Install();
void OnGameLoaded();
void BeforeLoad();
void BeforeSave();
bool BlocksHealing(int key);
// Fusion HUD's rollover hints at water: R) COLLECT, and HOLD R) FISH filling while the key is held. UI thread.
void RolloverHints(FUSIONHUD_RolloverHintSink* sink);
// Whether the weather carries the FO76 keyword (SeventySix object id): FO4 WTHR records have no
// keywords, so fishing's catalog keeps FO76's. nullopt until fishing has loaded. Any thread.
std::optional<bool> WeatherHasKeyword(RE::TESWeather* weather, std::uint32_t keyword);

}
