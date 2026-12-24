#include "pch.h"
#include "HudProvider/Adapters.h"
#include "HudProvider/Provider.h"
#include "CampBuildCatalog.h"
#include "CampBuildMenu.h"
#include "CampBuildWallpaper.h"
#include "FormLookup.h"
#include "GameIDs.h"
#include "Pets.h"
#include "PlanKnowledge.h"
#include "ScaleformTranslations.h"
#include "UiText.h"
#include "fusionhud/Provider.h"

#include <RE/N/NiTexture.h>
#include <RE/W/Workshop.h>
#include <charconv>
#include <unordered_map>

// Tales' FO76 data on Fusion HUD's workshop menu: FO76 thumbnails and category icons, plan knowledge, variant groups,
// WALLPAPERS, SeventySix's lock recipes, pets and the red ghost. Fusion HUD owns the menu, Modify's Lock, Blueprint
// and Replace, RECENT, the build camera and the Snap / Collide / Free placement modes. Every callback runs on the UI thread.
namespace b21tfa {
namespace {
using namespace campbuild;

// Wallpapers open on the object in view and keep it while the view moves, as FO76 does.
std::uint32_t wallpaperTarget{};
std::size_t wallpaperChoice{};
// FO76 thumbnails in SeventySix's texture archive, by path; null when it has none.
std::unordered_map<std::string, RE::NiPointer<RE::NiTexture>> fo76Thumbnails;

std::string Text(std::string_view key, const char* english) { return translations::TranslateOr(key, english); }

std::string_view Open(const FUSIONHUD_WorkshopState& state) { return state.category ? state.category : ""; }

RE::TESObjectREFR* RefByID(std::uint32_t id) { return id ? RE::TESForm::GetFormByID<RE::TESObjectREFR>(id) : nullptr; }

RE::TESObjectREFR* InView(const FUSIONHUD_WorkshopState& state)
{
    return static_cast<RE::TESObjectREFR*>(const_cast<void*>(state.target));
}

std::optional<std::uint32_t> Number(const char* id)
{
    std::uint32_t value{};
    const std::string_view text = id ? id : "";
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    return error == std::errc{} && end == text.data() + text.size() && !text.empty() ? std::optional(value) : std::nullopt;
}

// Whether SeventySix's archive has the thumbnail. They ship in the DX10 archive, which BSResource streams cannot read;
// this is how TerminalMenu::SetDisplayImage loads one. The texture stays loaded for Fusion HUD's own load of it.
bool Fo76Thumbnail(const std::string& path)
{
    // 1024 BC7 128px thumbnails are about 22 MB; past that, tiles show the baked picture or none.
    constexpr std::size_t kMaxThumbnails = 1024;
    auto found = fo76Thumbnails.find(path);
    if (found == fo76Thumbnails.end()) {
        if (fo76Thumbnails.size() >= kMaxThumbnails) return false;
        using Demand = std::uint32_t (*)(const char*, RE::NiPointer<RE::NiTexture>&, bool, bool, std::uint32_t, bool, bool, bool);
        static REL::Relocation<Demand> demand{ids::CampBuild::DemandTexture};
        RE::NiPointer<RE::NiTexture> texture;
        if (demand(path.c_str(), texture, true, false, 0, false, false, true) != 0) texture.reset();
        found = fo76Thumbnails.emplace(path, std::move(texture)).first;
    }
    return found->second != nullptr;
}

// The FO76 thumbnail when SeventySix has one; Fusion HUD bakes a picture of everything else.
std::string Fo76ThumbOf(const FormKey& object)
{
    auto fo76 = IconTexture(object);
    return !fo76.empty() && Fo76Thumbnail(fo76) ? fo76 : std::string{};
}

bool CanWallpaper(const FUSIONHUD_WorkshopState& state)
{
    auto* ref = wallpaperTarget ? RefByID(wallpaperTarget) : state.holding ? nullptr : InView(state);
    return ref && campwallpaper::Refusal(*ref).empty();
}

// A second pet home is refused (FO76).
std::string Blocker(const FUSIONHUD_WorkshopState& state)
{
    if (state.modify || !state.recipe) return {};
    const auto* placement = RE::Workshop::GetCurrentPlacementItemData();
    if (placement && !pets::CanPlace(placement->placementItem.get().get())) return i18n::Text("This pet home is already built.");
    return {};
}

// What can't be built still shows its ghost, in red (FO76), and so does a pet home that is already built.
const RE::TESForm* Unbuildable(const FUSIONHUD_WorkshopState& state)
{
    if (fusionhudprovider::WorkshopPlacing()) return nullptr;
    if (state.unbuildable) return static_cast<const RE::TESForm*>(state.unbuildable);
    const auto* placement = RE::Workshop::GetCurrentPlacementItemData();
    if (!state.modify && state.object && placement && !pets::CanPlace(placement->placementItem.get().get()))
        return static_cast<const RE::TESForm*>(state.object);
    return nullptr;
}

bool PlacementSupported(const void* opaque)
{
    const auto* node = static_cast<const RE::Workshop::WorkshopMenuNode*>(opaque);
    const auto* object = node->form ? node->form : node->recipe ? node->recipe->GetCreatedItem() : nullptr;
    return object && object->As<RE::TESBoundObject>() && !(node->sourceFormListRecipe && !node->form);
}

void Begin()
{
    translations::Load();
    wallpaperTarget = 0;
    wallpaperChoice = 0;
}

void End()
{
    MarkUnbuildable(nullptr);
    fo76Thumbnails.clear();
}
}

namespace fusionhudprovider {
void WorkshopCategory(const void*, const void* keyword, FUSIONHUD_WorkshopCategory* out)
{
    const auto key = Identity(static_cast<const RE::TESForm*>(keyword));
    if (WallpaperFolder(key)) fusionhud::Claim(out, FUSIONHUD_WORKSHOP_CATEGORY_HIDE, &FUSIONHUD_WorkshopCategory::hide, 1);
    // Fusion HUD maps FO4's own root keywords.
    static std::string icon;
    if (const auto frame = key.plugin == "fallout4.esm" ? std::string{} : CategoryIcon(key); !frame.empty()) {
        icon = CategoryIconKey(frame);
        out->icon = icon.c_str();
        out->set |= FUSIONHUD_WORKSHOP_CATEGORY_ICON;
    }
}

void WorkshopRecipe(const void*, const void* recipe, const void* object, FUSIONHUD_WorkshopRecipe* out)
{
    const auto* constructible = static_cast<const RE::BGSConstructibleObject*>(recipe);
    if (!constructible) return;
    fusionhud::Claim(out, FUSIONHUD_WORKSHOP_RECIPE_LEARNED, &FUSIONHUD_WorkshopRecipe::learned, plans::RecipeIsKnown(*constructible) ? 1 : 0);
    static std::string thumb;
    thumb = Fo76ThumbOf(Identity(static_cast<const RE::TESForm*>(object)));
    if (!thumb.empty()) {
        out->thumbnail = thumb.c_str();
        out->set |= FUSIONHUD_WORKSHOP_RECIPE_THUMBNAIL;
    }
    const auto group = VariantGroup(*constructible);
    const auto* form = group ? forms::LookupForm<RE::TESForm>(group->object, group->plugin) : nullptr;
    if (!form) return;
    // FO76's variant group name: the group form's name (a recipe's is its object's).
    static std::string name;
    const auto* recipeGroup = form->As<RE::BGSConstructibleObject>();
    const auto* named = recipeGroup ? recipeGroup->GetCreatedItem() : form;
    name = named ? std::string(RE::TESFullName::GetFullName(*named)) : std::string{};
    out->variantGroup = form;
    out->variantGroupName = name.empty() ? nullptr : name.c_str();
    out->set |= FUSIONHUD_WORKSHOP_RECIPE_VARIANT_GROUP;
}

void WorkshopCategories(const FUSIONHUD_WorkshopState* state, FUSIONHUD_WorkshopCategorySink* sink)
{
    const auto category = state->modify ? Open(*state) : std::string_view{};
    if (category != "wallpapers") wallpaperTarget = 0;
    auto* view = state->holding ? nullptr : InView(*state);
    if (category == "wallpapers" && !wallpaperTarget && view && campwallpaper::Refusal(*view).empty()) {
        wallpaperTarget = view->GetFormID();
        wallpaperChoice = InitialWallpaper(campwallpaper::Catalog(), campwallpaper::Current(*view));
    }
    if (!state->modify) return;
    // FO76 lists WALLPAPERS right after Edit; Tales' priority puts it ahead of Fusion HUD's Lock, Blueprint and Replace.
    const auto* keyword = forms::LookupForm<RE::BGSKeyword>(kWallpaperCategory, "SeventySix.esm");
    const auto name = keyword ? RE::TESFullName::GetFullName(*keyword) : std::string_view{};
    static std::string label, icon;
    label = name.empty() ? i18n::Text("Wallpapers") : std::string(name);
    icon = CategoryIconKey(CategoryIcon({"seventysix.esm", kWallpaperCategory}));
    const FUSIONHUD_WorkshopProviderCategory wallpapers{sizeof(wallpapers), "wallpapers", label.c_str(), icon.c_str(), 1, 0,
        CanWallpaper(*state)};
    sink->add(sink->host, &wallpapers);
}

void WorkshopTiles(const FUSIONHUD_WorkshopState*, const char* category, FUSIONHUD_WorkshopTileSink* sink)
{
    auto* wall = category && std::string_view(category) == "wallpapers" ? RefByID(wallpaperTarget) : nullptr;
    if (!wall) return;
    // FO76 wallpapers cost nothing; the wall's own one is unavailable, as is Remove on a bare wall.
    const auto& catalog = campwallpaper::Catalog();
    const auto current = campwallpaper::Current(*wall);
    for (std::size_t i = 0; i < catalog.wallpapers.size(); ++i) {
        const auto id = std::to_string(campwallpaper::RowID(i));
        const auto label = campwallpaper::Label(i);
        const auto action = catalog.wallpapers[i].Remove() ? Text("$REMOVE", "Remove") : Text("$APPLY", "Apply");
        const auto& art = catalog.wallpapers[i].art;
        const auto file = fusionhudprovider::WorkshopThumbnail(forms::LookupForm<RE::TESForm>(art.object, art.plugin));
        const FUSIONHUD_WorkshopTile tile{sizeof(tile), id.c_str(), label.c_str(), nullptr, file.empty() ? nullptr : file.c_str(),
            WallpaperApplies(catalog, i, current) ? FUSIONHUD_WORKSHOP_TILE_BUILDABLE : FUSIONHUD_WORKSHOP_TILE_UNAVAILABLE, nullptr,
            nullptr, action.c_str(), i == wallpaperChoice};
        sink->add(sink->host, &tile);
    }
}

void WorkshopCard(const FUSIONHUD_WorkshopState* state, FUSIONHUD_WorkshopCard* out, FUSIONHUD_WorkshopRowSink*)
{
    static std::string name;
    if (Open(*state) != "wallpapers" || !wallpaperTarget || wallpaperChoice >= campwallpaper::Catalog().wallpapers.size()) return;
    name = campwallpaper::Label(wallpaperChoice);
    fusionhud::Claim(out, FUSIONHUD_WORKSHOP_CARD_NAME, &FUSIONHUD_WorkshopCard::name, name.c_str());
}

void WorkshopFrame(const FUSIONHUD_WorkshopState* state, FUSIONHUD_WorkshopFrame* out, FUSIONHUD_WorkshopHintSink*)
{
    static std::string text, blocker;
    text = !state->modify && state->node && !PlacementSupported(state->node) ? translations::Translate("$B21_TFA_UnsupportedBuildVariant") :
                                                                              std::string{};
    if (!text.empty()) fusionhud::Claim(out, FUSIONHUD_WORKSHOP_MESSAGE, &FUSIONHUD_WorkshopFrame::message, text.c_str());
    blocker = Blocker(*state);
    if (!blocker.empty()) fusionhud::Claim(out, FUSIONHUD_WORKSHOP_BLOCKER, &FUSIONHUD_WorkshopFrame::blocker, blocker.c_str());
    fusionhud::Claim(out, FUSIONHUD_WORKSHOP_UNBUILDABLE_GHOST, &FUSIONHUD_WorkshopFrame::unbuildableGhost, 1);
    MarkUnbuildable(Unbuildable(*state));
}

int32_t WorkshopAction(const FUSIONHUD_WorkshopState* state, int32_t action, const char* id, uint32_t)
{
    switch (action) {
    case FUSIONHUD_WORKSHOP_OPEN: Begin(); return 1;
    case FUSIONHUD_WORKSHOP_CLOSE: End(); return 1;
    case FUSIONHUD_WORKSHOP_SELECT:
    case FUSIONHUD_WORKSHOP_ACTIVATE: {
        if (Open(*state) != "wallpapers") return 0;
        const auto number = Number(id);
        const auto index = number ? campwallpaper::IndexFor(*number) : kNoWallpaper;
        if (index == kNoWallpaper || !wallpaperTarget) return 0;
        wallpaperChoice = index;
        if (std::string failure; action == FUSIONHUD_WORKSHOP_ACTIVATE && !campwallpaper::Apply(wallpaperTarget, index, failure))
            spdlog::info("CAMP build: wallpaper refused: {}", failure);
        return 1;
    }
    default: return 0;
    }
}

// FO76's lock recipes in SeventySix, by Fusion HUD lock level (-1 removes).
const void* WorkshopLockRecipe(int32_t level)
{
    static constexpr std::pair<std::int32_t, std::uint32_t> kRecipes[]{
        {-1, 0x017F84}, {0, 0x002E0C}, {1, 0x002E0D}, {2, 0x00401A}, {3, 0x00407D}};
    const auto found = std::ranges::find(kRecipes, level, &std::pair<std::int32_t, std::uint32_t>::first);
    return found != std::end(kRecipes) ? forms::LookupForm<RE::BGSConstructibleObject>(found->second, "SeventySix.esm") : nullptr;
}
}

namespace campbuildmenu {
void Install()
{
    TrackWorkshop();
    campwallpaper::Install();
    if (!InstallUnbuildableGhost()) spdlog::error("CAMP build: recipes that can't be built show no ghost on this runtime");
}
}
}
