#pragma once
// Tales feeds Fusion HUD (FusionHUD.dll), which owns the native HUD, through its provider ABI
// (fusionhud/Abi.h). Tales requires it: without it the HUD shows none of Tales' additions.
#include "fusionhud/Abi.h"
#include "fusionhud/HudExtras.h"

#include <cstdint>
#include <string>
#include <vector>

#include <RE/U/UI_DEPTH_PRIORITY.h>

namespace RE { class TESBoundObject; class ExtraDataList; class NiAVObject; }

namespace b21tfa::fusionhudprovider {
    // F4SE kPostLoad: find Fusion HUD and register; logs and queues a one-time notice when it is missing.
    void Register();
    // F4SE kPostLoad: the title menu's music, video and art (HudProvider/MainMenuHud.cpp) for Fusion HUD's main menu.
    void RegisterMenus();
    // kPostLoadGame / kNewGame: the missing-HUD notice, once per session.
    void OnGameLoaded();
    void BeforeLoad();
    // Fusion HUD was found and Tales registered with it.
    bool Present();
    // The native HUD drew its frame recently (its stock meters are hidden).
    bool FrameDrawing();
    // Fusion HUD shows Tales' rewards now (kept while a menu covers it); false hands them to FO4's own popups.
    bool RewardsShown();
    // How long the HUD shows a reward banner in its current style; 0 without Fusion HUD, so queues drain.
    float RewardLife(const fusionui::screens::hud::Reward& reward);
    // The Pip-Boy NEW list, most recent first; empty without Fusion HUD or with its tabs off.
    std::vector<std::uint32_t> NewItems();
    // Fusion HUD's workshop menu stands in for WorkshopMenu now; Tales' C.A.M.P. data shows there.
    bool WorkshopMenuOn();
    // Fusion HUD's Replace or blueprint placement drives the workshop ghost now (CampSnap's modes step aside).
    bool WorkshopPlacing();
    // Fusion HUD's build camera owns the view.
    bool WorkshopCamera();
    // Fusion HUD's baked picture of a form for a workshop tile; empty until baked (asking bakes it).
    std::string WorkshopThumbnail(const RE::TESForm* form);
    // Fusion HUD's item icon of a stack (FUSIONHUD_Api::itemIconKey): empty without one. `request` queues its render.
    std::string ItemIconKey(const RE::TESBoundObject& object, const RE::ExtraDataList* extra, bool request = true);
    // Fusion HUD's item locks (FUSIONHUD_Api::itemLocked); false without Fusion HUD.
    bool ItemLocked(const RE::TESBoundObject* object, const RE::ExtraDataList* extra);
    // Hands a save's older TFLK locks to Fusion HUD: (owner, object, unique ID) triples, form IDs resolved.
    void ImportItemLocks(const std::vector<std::uint32_t>& triples);
    // Fusion HUD's exchange window (FUSIONHUD_Api::exchangeShow / exchangeHide); nothing without Fusion HUD.
    void ExchangeShow(const FUSIONHUD_ExchangeFrame& frame);
    void ExchangeHide();
    // Fusion HUD's currency popup (FUSIONHUD_Api::currencyChange): the player's balance of `icon` moved; the sounds are
    // BGSSoundDescriptorForm* or null. Nothing without Fusion HUD. Any thread.
    void CurrencyChange(const char* icon, std::uint32_t before, std::uint32_t after, bool separate, const void* appear,
                        const void* disappear);

    // Fusion HUD's item preview (FUSIONHUD_Api::preview*): a model over the screen in FO76's reward-fanfare pose, or
    // loaded for an icon render. Without Fusion HUD nothing shows. Main thread.
    class ItemPreview {
    public:
        ItemPreview() = default;
        ItemPreview(const ItemPreview&) = delete;
        ItemPreview& operator=(const ItemPreview&) = delete;
        ~ItemPreview();
        bool Show(RE::TESBoundObject* item, const RE::ExtraDataList* extra, float x, float y, const char* renderer,
                  RE::UI_DEPTH_PRIORITY depth = RE::UI_DEPTH_PRIORITY::kStandard3DModel, float screenSize = 0.30F, bool postAA = false);
        // The item's loaded model for an icon render, never drawn; null until it has loaded.
        RE::NiAVObject* Model(RE::TESBoundObject* item, const RE::ExtraDataList* extra, const char* renderer);
        void Display();
        void Hide();
        void Close();

    private:
        void* handle_{};
    };
}
