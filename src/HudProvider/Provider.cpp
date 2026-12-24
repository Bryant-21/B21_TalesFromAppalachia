#include "pch.h"
#include "UiText.h"
#include "HudProvider/Provider.h"
#include "HudProvider/Adapters.h"
#include "Fishing.h"
#include "PerkCardLoot.h"
#include "PlacementPrompts.h"
#include "ExchangeWindow.h"
#include "fusionhud/Codec.h"
#include "fusionhud/Provider.h"

#include <atomic>

namespace b21tfa::fusionhudprovider {
namespace {
constexpr const char* kProviderName = "B21_TalesFromAppalachia";
const FUSIONHUD_Api* host{};
std::atomic_bool noticeShown{};

FUSIONHUD_Provider Describe()
{
    FUSIONHUD_Provider provider{};
    provider.size = sizeof(provider);
    provider.name = kProviderName;
    provider.priority = 100;
    provider.style = [](void*) { return Style(); };
    provider.actor = [](void*, const void* actor, FUSIONHUD_Actor* out) {
        BountyBoss(actor, out);
    };
    provider.status = [](void*, FUSIONHUD_Status* out) { SurvivalStatus(out); };
    provider.encounters = [](void*, FUSIONHUD_EncounterSink* sink) { RaidEncounters(sink); };
    provider.quest = [](void*, const void* quest, FUSIONHUD_Quest* out) { QuestInfo(quest, out); };
    provider.objective = [](void*, const void* quest, uint32_t index, FUSIONHUD_Objective* out) { ObjectiveInfo(quest, index, out); };
    provider.effect = [](void*, const void* effect, FUSIONHUD_Effect* out) { EffectInfo(effect, out); };
    provider.effectCards = [](void*, FUSIONHUD_EffectSink* sink) { EffectCards(sink); };
    provider.weapon = [](void*, FUSIONHUD_Weapon* out) { WeaponInfo(out); };
    provider.markerArea = [](void*, uint32_t handle, int32_t iconType, FUSIONHUD_MarkerArea* out) { QuestAreaMarker(handle, iconType, out); };
    provider.mapAreas = [](void*, FUSIONHUD_MapAreaSink* sink) { MapAreas(sink); };
    provider.pipboyTabs = [](void*, FUSIONHUD_PipboyTabListSink* sink) { PipboyTabs(sink); };
    provider.pipboyTab = [](void*, const char* tab, uint32_t selected, FUSIONHUD_PipboyTabSink* sink) { PipboyTab(tab, selected, sink); };
    provider.pipboyTabAction = [](void*, const char* tab, const char* action, uint32_t row) { PipboyTabAction(tab, action, row); };
    provider.exchangeAction = [](void*, uint64_t revision, const char* action, uint32_t row) { trade::OnAction(revision, action, row); };
    provider.advance = [](void*, const FUSIONHUD_Tick* tick, FUSIONHUD_Overlays* out) {
        ToastsAdvance(*tick, out);
        placementhud::Claim(out);
    };
    provider.tracker = [](void*, FUSIONHUD_TrackerSink* sink) { ToastsTracker(sink); };
    provider.drawing = [](void*, int32_t frame, int32_t extras) { ToastsDrawing(frame != 0, extras != 0); };
    provider.pipboyQuest = [](void*, const void* quest, FUSIONHUD_PipboyQuest* out) { PipboyQuest(quest, out); };
    provider.spellIcon = [](void*, const void* spell, FUSIONHUD_SpellIcon* out) { SpellIcon(spell, out); };
    provider.effectTimers = [](void*, FUSIONHUD_EffectTimerSink* sink) { EffectTimers(sink); };
    provider.pipboyHotkeys = [](void*, FUSIONHUD_PipboyHotkeySink* sink) { PipboyHotkeys(sink); };
    provider.pipboyHotkey = [](void*, const char* id) { PipboyHotkey(id); };
    // No quickBoyScreen: Fusion HUD's own panel is the one its Fullscreen style and Black Background are built on.
    provider.inspectItem = [](void*, const FUSIONHUD_InspectSubject* subject, FUSIONHUD_InspectItem* out, FUSIONHUD_InspectEffectSink* effects) {
        InspectItem(subject, out, effects);
    };
    provider.itemRow = [](void*, const FUSIONHUD_ItemSubject* subject, FUSIONHUD_ItemRow* out) { ItemRow(subject, out); };
    // Looting (Fusion HUD's quick loot, transfer menu and area loot): FO76's perk cards go in first.
    provider.lootContainer = [](void*, const void* container, const void*, int32_t) {
        if (container) perkloot::ApplyToContainer(*static_cast<RE::TESObjectREFR*>(const_cast<void*>(container)));
    };
    // Fishing keeps the heal key while it is available on the same key.
    provider.healBlocked = [](void*, int32_t key) -> int32_t { return fishing::BlocksHealing(key) ? 1 : 0; };
    provider.rolloverHints = [](void*, const void*, FUSIONHUD_RolloverHintSink* sink) { fishing::RolloverHints(sink); };
    provider.favoritesTent = [](void*, int32_t place) { return FavoritesTent(place); };
    provider.workshopCategory = [](void*, const void* node, const void* keyword, FUSIONHUD_WorkshopCategory* out) {
        WorkshopCategory(node, keyword, out);
    };
    provider.workshopRecipe = [](void*, const void* node, const void* recipe, const void* object, FUSIONHUD_WorkshopRecipe* out) {
        WorkshopRecipe(node, recipe, object, out);
    };
    provider.workshopCategories = [](void*, const FUSIONHUD_WorkshopState* state, FUSIONHUD_WorkshopCategorySink* sink) {
        WorkshopCategories(state, sink);
    };
    provider.workshopTiles = [](void*, const FUSIONHUD_WorkshopState* state, const char* category, FUSIONHUD_WorkshopTileSink* sink) {
        WorkshopTiles(state, category, sink);
    };
    provider.workshopCard = [](void*, const FUSIONHUD_WorkshopState* state, FUSIONHUD_WorkshopCard* out, FUSIONHUD_WorkshopRowSink* rows) {
        WorkshopCard(state, out, rows);
    };
    provider.workshopFrame = [](void*, const FUSIONHUD_WorkshopState* state, FUSIONHUD_WorkshopFrame* out, FUSIONHUD_WorkshopHintSink* hints) {
        WorkshopFrame(state, out, hints);
    };
    provider.workshopAction = [](void*, const FUSIONHUD_WorkshopState* state, int32_t action, const char* id, uint32_t value) {
        return WorkshopAction(state, action, id, value);
    };
    provider.workshopLockRecipe = [](void*, int32_t level) { return WorkshopLockRecipe(level); };
    return provider;
}
}

void Register()
{
    EffectsInstall();
    WeaponInstall();
    PipboyInstall();
    host = fusionhud::FindHost();
    if (!host) {
        PipboyHotkeysWithoutHud();
        spdlog::error("Fusion HUD (FusionHUD.dll) is not loaded: Tales' HUD features will not show. Install Fusion HUD.");
        return;
    }
    const auto provider = Describe();
    if (host->registerProvider(&provider)) spdlog::info("Fusion HUD: Tales provider registered");
    else spdlog::error("Fusion HUD refused the Tales provider");
}

void RegisterMenus()
{
    const auto* found = fusionhud::FindHost();
    if (!found) return;  // Register() reports the missing HUD
    // Its own provider: the title menu asks for media at kPostLoad time, long before the HUD features install.
    FUSIONHUD_Provider provider{};
    provider.size = sizeof(provider);
    provider.name = "B21_TalesFromAppalachia.Menus";
    provider.priority = 100;
    provider.style = [](void*) { return Style(); };
    provider.menuMedia = [](void*, FUSIONHUD_MenuMedia* out, FUSIONHUD_MenuArtSink* art) { MainMenuMedia(out, art); };
    provider.loadScreen = [](void*, FUSIONHUD_LoadScreen* out) { LoadScreen(out); };
    if (found->registerProvider(&provider)) spdlog::info("Fusion HUD: Tales menu provider registered");
    else spdlog::error("Fusion HUD refused the Tales menu provider");
}

bool Present() { return host != nullptr; }

void OnGameLoaded()
{
    if (host || noticeShown.exchange(true)) return;
    RE::SendHUDMessage::ShowHUDMessage(i18n::Text("Tales from Appalachia needs Fusion HUD (FusionHUD) for its HUD.").c_str(), nullptr, false, true);
}

void BeforeLoad()
{
    ToastsBeforeLoad();
}

bool FrameDrawing() { return host && host->frameDrawing(); }

bool RewardsShown() { return host && FUSIONHUD_HAS(FUSIONHUD_Api, host, rewardsShown) && host->rewardsShown(); }

float RewardLife(const fusionui::screens::hud::Reward& reward)
{
    fusionhud::codec::RewardView view;
    return host ? host->rewardLife(fusionhud::codec::ToC(reward, view)) : 0.0F;
}



bool WorkshopMenuOn() { return host && FUSIONHUD_HAS(FUSIONHUD_Api, host, workshopMenu) && host->workshopMenu(); }
bool WorkshopPlacing() { return host && FUSIONHUD_HAS(FUSIONHUD_Api, host, workshopPlacing) && host->workshopPlacing(); }
bool WorkshopCamera() { return host && FUSIONHUD_HAS(FUSIONHUD_Api, host, workshopCamera) && host->workshopCamera(); }
std::string WorkshopThumbnail(const RE::TESForm* form)
{
    const char* file = form && host && FUSIONHUD_HAS(FUSIONHUD_Api, host, workshopThumbnail) ? host->workshopThumbnail(form) : nullptr;
    return file ? file : "";
}

void ExchangeShow(const FUSIONHUD_ExchangeFrame& frame)
{
    if (host && FUSIONHUD_HAS(FUSIONHUD_Api, host, exchangeShow)) host->exchangeShow(kProviderName, &frame);
    else spdlog::warn("exchange window unavailable: this Fusion HUD has no exchangeShow");
}

void ExchangeHide()
{
    if (host && FUSIONHUD_HAS(FUSIONHUD_Api, host, exchangeHide)) host->exchangeHide(kProviderName);
}

void CurrencyChange(const char* icon, std::uint32_t before, std::uint32_t after, bool separate, const void* appear,
                    const void* disappear)
{
    if (host && FUSIONHUD_HAS(FUSIONHUD_Api, host, currencyChange))
        host->currencyChange(icon, before, after, separate ? 1 : 0, appear, disappear);
}

ItemPreview::~ItemPreview()
{
    if (handle_ && host) host->previewDestroy(handle_);
}

bool ItemPreview::Show(RE::TESBoundObject* item, const RE::ExtraDataList* extra, float x, float y, const char* renderer,
                       RE::UI_DEPTH_PRIORITY depth, float screenSize, bool postAA)
{
    if (!handle_ && host && FUSIONHUD_HAS(FUSIONHUD_Api, host, previewModel)) handle_ = host->previewCreate();
    return handle_ && host->previewShow(handle_, item, extra, x, y, screenSize, renderer, static_cast<int32_t>(depth), postAA ? 1 : 0);
}

RE::NiAVObject* ItemPreview::Model(RE::TESBoundObject* item, const RE::ExtraDataList* extra, const char* renderer)
{
    if (!handle_ && host && FUSIONHUD_HAS(FUSIONHUD_Api, host, previewModel)) handle_ = host->previewCreate();
    return handle_ ? static_cast<RE::NiAVObject*>(host->previewModel(handle_, item, extra, renderer)) : nullptr;
}

void ItemPreview::Display()
{
    if (handle_) host->previewDisplay(handle_);
}

void ItemPreview::Hide()
{
    if (handle_) host->previewHide(handle_);
}

void ItemPreview::Close()
{
    if (handle_) host->previewClose(handle_);
}

std::string ItemIconKey(const RE::TESBoundObject& object, const RE::ExtraDataList* extra, bool request)
{
    if (!host || !FUSIONHUD_HAS(FUSIONHUD_Api, host, itemIconKey)) return {};
    std::vector<char> key(128);
    auto length = host->itemIconKey(&object, extra, request, key.data(), static_cast<std::uint32_t>(key.size()));
    // A weapon's key names every attachment, so a long one asks again with room for it.
    if (length >= key.size()) {
        key.resize(length + 1);
        length = host->itemIconKey(&object, extra, 0, key.data(), static_cast<std::uint32_t>(key.size()));
    }
    return {key.data(), std::min<std::size_t>(length, key.size() - 1)};
}

std::vector<std::uint32_t> NewItems()
{
    std::vector<std::uint32_t> ids(100);
    ids.resize(host ? host->newItems(ids.data(), static_cast<std::uint32_t>(ids.size())) : 0);
    return ids;
}

bool ItemLocked(const RE::TESBoundObject* object, const RE::ExtraDataList* extra)
{
    return object && host && FUSIONHUD_HAS(FUSIONHUD_Api, host, itemLocked) && host->itemLocked(object, extra);
}

void ImportItemLocks(const std::vector<std::uint32_t>& triples)
{
    if (triples.empty()) return;
    if (!host || !FUSIONHUD_HAS(FUSIONHUD_Api, host, importItemLocks)) {
        spdlog::warn("item locks: {} TFLK locks not imported, Fusion HUD is missing", triples.size() / 3);
        return;
    }
    host->importItemLocks(triples.data(), static_cast<std::uint32_t>(triples.size() / 3));
}

}
