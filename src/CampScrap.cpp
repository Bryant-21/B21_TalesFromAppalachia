#include "pch.h"
#include "CampScrap.h"
#include "CampScrapRules.h"
#include "FormLookup.h"
#include "GameIDs.h"
#include "PluginCatalog.h"

#include "fusionframework/Hooks.h"

#include <vector>

namespace b21tfa::campscrap {
namespace {

// Workshop::WorkshopCanScrapRef needs Workshop::HasRecipe (this in-game flag, which BGSConstructibleObject::InitItemImpl
// sets on everything a recipe creates); the scrap yield comes from the recipe the ScrappableItemsMap entry names.
constexpr std::uint16_t kHasRecipe = 1;
constexpr std::uintptr_t kCapacityOffset = 0x0C;

using RecipeMap = RE::BSTHashMap<RE::TESFormID, RE::TESFormID>;
static_assert(sizeof(RecipeMap) == 0x30);

struct Registration {
    RE::TESFormID object;
    RE::TESFormID recipe;
};

std::vector<Registration> registrations;

using InitMapsFn = void (*)();
InitMapsFn originalInitMaps{};

RecipeMap& ScrappableItems()
{
    static REL::Relocation<std::uintptr_t> capacity{ids::CampScrap::ScrappableItemsMapCapacity};
    return *reinterpret_cast<RecipeMap*>(capacity.address() - kCapacityOffset);
}

void Register()
{
    auto& map = ScrappableItems();
    for (const auto& [object, recipe] : registrations) map.insert({object, recipe});
}

void InitItemRecipeMaps()
{
    originalInitMaps();
    Register();
}

bool Hook()
{
    return fusionframework::hooks::Install(
        {ids::CampScrap::InitItemRecipeMaps, reinterpret_cast<void*>(&InitItemRecipeMaps), reinterpret_cast<void**>(&originalInitMaps)},
        "CampScrap");
}

}  // namespace

bool Install()
{
    static bool installed{};
    if (installed) return true;
    std::size_t skipped{};
    const auto entries = BuildCatalog(catalog::LoadDocuments(kFeature), &skipped);
    if (entries.empty()) {
        spdlog::info("CampScrap: no catalog; FO76 world objects stay unscrappable");
        return false;
    }
    std::size_t missingObjects{}, missingRecipes{}, ownRecipe{};
    for (const auto& entry : entries) {
        auto* object = forms::LookupForm(entry.object.id, entry.object.plugin);
        auto* recipe = forms::LookupForm<RE::BGSConstructibleObject>(entry.recipe.id, entry.recipe.plugin);
        if (!object) {
            ++missingObjects;
        } else if (!recipe) {
            ++missingRecipes;
        } else if (object->inGameFormFlags & kHasRecipe) {
            // Buildable, or scrappable through a vanilla list: an entry here would also stop it being moved.
            ++ownRecipe;
        } else {
            registrations.push_back({object->GetFormID(), recipe->GetFormID()});
        }
    }
    if (registrations.empty() || !Hook()) {
        spdlog::warn("CampScrap: nothing registered ({} entries, {} missing objects, {} missing recipes, {} with their own recipe)",
                     entries.size(), missingObjects, missingRecipes, ownRecipe);
        return false;
    }
    // Set directly: TESForm::SetInGameFormFlags also marks the form changed, which would put every base in the save.
    for (const auto& registration : registrations)
        RE::TESForm::GetFormByID(registration.object)->inGameFormFlags |= kHasRecipe;
    // The maps may already be built (MainStatus InitialLoad); the hook covers every later rebuild.
    Register();
    installed = true;
    spdlog::info("CampScrap: {} objects scrappable ({} missing objects, {} missing recipes, {} with their own recipe, {} bad rows)",
                 registrations.size(), missingObjects, missingRecipes, ownRecipe, skipped);
    return true;
}

}  // namespace b21tfa::campscrap
