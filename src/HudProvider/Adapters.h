#pragma once
// One adapter per Tales feature behind the provider callbacks (HudProvider/Provider.cpp). Each fills only the fields
// its feature owns, so a feature can later move into its own mod with its own provider.
#include "fusionhud/Abi.h"

#include <string_view>

namespace b21tfa::fusionhudprovider {
    // Style.cpp: [Menus] sStyle, which Fusion HUD's "auto" style follows; "hud" resolves to the shared game style.
    const char* Style();
    // The shared FusionUI.toml [Style] sColorScheme / sHighlightColor (gamestyle::Current) into the framework's
    // process-wide stores, for a client drawing in the Fallout 76 family or not (others take the HUD scheme, as in
    // Fusion HUD). Each client sets them before drawing, or draws in the last client's.
    void ApplyHudColors(bool fo76Family);
    // BountyBossHud.cpp: the bounty-boss crown (B21_Legendary draws the stars).
    void BountyBoss(const void* actor, FUSIONHUD_Actor* out);
    // SurvivalHud.cpp: hunger and thirst, the playable ghoul, quest areas.
    void SurvivalStatus(FUSIONHUD_Status* out);
    void QuestAreaMarker(uint32_t handle, int32_t iconType, FUSIONHUD_MarkerArea* out);
    // The FO76 quest areas Fusion HUD draws on the Pip-Boy maps.
    void MapAreas(FUSIONHUD_MapAreaSink* sink);
    // QuestsHud.cpp: FO76 quest categories and the B21 quest/objective timer scripts.
    void QuestInfo(const void* quest, FUSIONHUD_Quest* out);
    void ObjectiveInfo(const void* quest, uint32_t index, FUSIONHUD_Objective* out);
    // EffectsHud.cpp: FO76 effect keywords and the effect cards of Tales' perks and diseases.
    void EffectInfo(const void* effect, FUSIONHUD_Effect* out);
    void EffectCards(FUSIONHUD_EffectSink* sink);
    void EffectsInstall();
    // WeaponHud.cpp: the equipped weapon's Fusion HUD item icon (B21_CND claims its condition).
    void WeaponInfo(FUSIONHUD_Weapon* out);
    void WeaponInstall();
    // RaidsHud.cpp: raid boss bars.
    void RaidEncounters(FUSIONHUD_EncounterSink* sink);
    // ToastsHud.cpp: rewards, currency, challenges, reputation, Daily Ops, casino, real-time VATS, XP.
    void ToastsAdvance(const FUSIONHUD_Tick& tick, FUSIONHUD_Overlays* out);
    void ToastsTracker(FUSIONHUD_TrackerSink* sink);
    void ToastsDrawing(bool frame, bool extras);
    void ToastsBeforeLoad();
    // PipboyHud.cpp: FO76 quest categories, effect keyword icons, the power armor chassis, disease timers, the Pip-Boy
    // hotkey hints.
    void PipboyInstall();
    void PipboyQuest(const void* quest, FUSIONHUD_PipboyQuest* out);
    void SpellIcon(const void* spell, FUSIONHUD_SpellIcon* out);
    void EffectTimers(FUSIONHUD_EffectTimerSink* sink);
    void PipboyHotkeys(FUSIONHUD_PipboyHotkeySink* sink);
    void PipboyHotkey(const char* id);
    // Without Fusion HUD: Z / H on the STAT page still place the C.A.M.P. / Survival Tent (no hint shows).
    void PipboyHotkeysWithoutHud();
    // PipboyTabsHud.cpp: the FO76 STAT tabs (COLLECTIONS, PETS, COMPANIONS) on Fusion HUD's provider tabs.
    void PipboyTabs(FUSIONHUD_PipboyTabListSink* sink);
    void PipboyTab(const char* tab, uint32_t selected, FUSIONHUD_PipboyTabSink* sink);
    void PipboyTabAction(const char* tab, const char* action, uint32_t row);
    // InspectHud.cpp: the unique gem, set pieces and Rename on Fusion HUD's inspect card.
    void InspectItem(const FUSIONHUD_InspectSubject* subject, FUSIONHUD_InspectItem* out, FUSIONHUD_InspectEffectSink* sink);

    // TransferHud.cpp: levels, freshness, currency icons, weights and stars on Fusion HUD's item lists.
    void ItemRow(const FUSIONHUD_ItemSubject* subject, FUSIONHUD_ItemRow* out);


    // FavoritesHud.cpp: the survival tent on Fusion HUD's favorites wheel.
    int32_t FavoritesTent(int32_t place);

    // WorkshopHud.cpp: C.A.M.P. thumbnails, icons, variants, RECENT, blueprints, lock, wallpapers, Replace, placement
    // modes, the build camera and the red ghost on Fusion HUD's workshop menu.
    void WorkshopCategory(const void* node, const void* keyword, FUSIONHUD_WorkshopCategory* out);
    void WorkshopRecipe(const void* node, const void* recipe, const void* object, FUSIONHUD_WorkshopRecipe* out);
    void WorkshopCategories(const FUSIONHUD_WorkshopState* state, FUSIONHUD_WorkshopCategorySink* sink);
    void WorkshopTiles(const FUSIONHUD_WorkshopState* state, const char* category, FUSIONHUD_WorkshopTileSink* sink);
    void WorkshopCard(const FUSIONHUD_WorkshopState* state, FUSIONHUD_WorkshopCard* out, FUSIONHUD_WorkshopRowSink* rows);
    void WorkshopFrame(const FUSIONHUD_WorkshopState* state, FUSIONHUD_WorkshopFrame* out, FUSIONHUD_WorkshopHintSink* hints);
    int32_t WorkshopAction(const FUSIONHUD_WorkshopState* state, int32_t action, const char* id, uint32_t value);
    const void* WorkshopLockRecipe(int32_t level);

    // MainMenuHud.cpp: FO76's title theme (music and loop video) and title Vault Boys on Fusion HUD's main menu, and the
    // photo or FO76 background under its load screen.
    void MainMenuMedia(FUSIONHUD_MenuMedia* out, FUSIONHUD_MenuArtSink* art);
    void LoadScreen(FUSIONHUD_LoadScreen* out);
}
