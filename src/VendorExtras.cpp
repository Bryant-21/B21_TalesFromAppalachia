#include "pch.h"
#include "VendorExtras.h"
#include "VendorExtrasRules.h"
#include "CndBridge.h"
#include "ItemRules.h"
#include "TalesSettings.h"
#include "LegendaryApi.h"
#include "ScrapToStash.h"
#include "fusionframework/Items.h"
#include "fusionframework/Vendors.h"
#include <mutex>
#include <random>

// Tales' vendor stock next to B21_CND's condition stock: legendary weapons, legendary mod boxes and Scrap to Stash.
namespace b21tfa::vendorextras {
namespace {
using Mod = RE::BGSMod::Attachment::Mod;
bool installed{};
std::mutex modCatalogMutex;
bool modCatalogReady{};
std::unordered_map<RE::TESBoundObject*, int> modTiers;
std::vector<RE::TESObjectMISC*> modBoxes;

float Roll()
{
    static thread_local std::mt19937 random{std::random_device{}()};
    return std::uniform_real_distribution<float>{0, 1}(random);
}

// Matches B21_Legendary's own placeholder-effect filter.
bool IsPlaceholderName(std::string_view label)
{
    std::string lower(label);
    std::ranges::transform(lower, lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return lower.starts_with("template_") || lower.starts_with("aaa_") || lower.starts_with("del_") ||
           lower.find("<prefix>") != std::string::npos || lower.find("<description of") != std::string::npos;
}

void CollectLegendaryMods()
{
    modTiers.clear();
    modBoxes.clear();
    const auto* api = legendaryapi::Api();
    if (FUSIONFRAMEWORK_API_HAS(api, forEachEffect) && api->forEachEffect)
        api->forEachEffect([](Mod* mod, int slot, void*) {
            auto* item = mod->GetLooseMod();
            if (!item || item->IsDeleted() || !item->IsLooseMod()) return;
            const auto* name = item->GetFullName();
            if (!name || !*name || IsPlaceholderName(name)) return;
            const auto [entry, inserted] = modTiers.emplace(item, slot);
            if (inserted) modBoxes.push_back(item);
            else entry->second = std::max(entry->second, slot);
        }, nullptr);
    std::erase_if(modBoxes, [](auto* item) { return modTiers.at(item) > 3; });
    modCatalogReady = true;
}

int LegendaryModTier(RE::TESBoundObject* object)
{
    if (!object || !object->As<RE::TESObjectMISC>()) return 0;
    std::lock_guard lock(modCatalogMutex);
    if (!modCatalogReady) CollectLegendaryMods();
    const auto found = modTiers.find(object);
    return found == modTiers.end() ? 0 : found->second;
}

bool AddLegendaryModStock(RE::TESObjectREFR& chest, float chance, bool specialtyOnly, bool specialty)
{
    if (!itemrules::StockRoll(Roll(), chance, specialtyOnly, specialty)) return false;
    RE::TESObjectMISC* item{};
    int tier{};
    {
        std::lock_guard lock(modCatalogMutex);
        CollectLegendaryMods();
        if (modBoxes.empty()) return false;
        item = modBoxes[static_cast<std::size_t>(Roll() * modBoxes.size())];
        tier = modTiers.at(item);
    }
    chest.AddObjectToContainer(item, {}, 1, nullptr, RE::ITEM_REMOVE_REASON::kNone);
    spdlog::info("vendor extras: vendor {:08X} stocked legendary mod {:08X} (tier {}, minimum base value {})",
        chest.formID, item->formID, tier, LegendaryModValue(0, tier));
    return true;
}

// After B21_CND's condition price (order 0); legendary mod boxes carry no condition.
std::int32_t LegendaryModPrice(RE::TESBoundObject* object, const RE::ExtraDataList*, std::int32_t value,
    fusionframework::items::BaseValue)
{
    const auto tier = LegendaryModTier(object);
    return tier > 0 ? LegendaryModValue(value, tier) : value;
}

Mod* ChooseEffect(RE::TESBoundObject& object)
{
    const auto* api = legendaryapi::Api();
    return FUSIONFRAMEWORK_API_HAS(api, rollEffect) && api->rollEffect ? api->rollEffect(&object) : nullptr;
}

// After B21_CND's condition stock (order 0).
bool Restock(const fusionframework::vendors::Update& update)
{
    if (!update.chest || !update.newStock) return false;
    const auto settings = settings::Load();
    const bool only = settings.GetBool("Vendors", "bSpecialtyVendorsOnly", true);
    const bool specialty = cnd::SpecialtyVendor(update.factions);
    const bool modAdded = AddLegendaryModStock(*update.chest,
        static_cast<float>(settings.GetFloat("Vendors", "fLegendaryModChance", 7.5F)), only, specialty);
    bool scrapAdded{};
    if (auto* scrap = scraptostash::Item(); scrap && itemrules::StockRoll(Roll(),
        static_cast<float>(settings.GetFloat("Vendors", "fScrapToStashChance", 2)), false, specialty)) {
        update.chest->AddObjectToContainer(scrap, {}, 1, nullptr, RE::ITEM_REMOVE_REASON::kNone);
        scrapAdded = true;
    }
    if (modAdded || scrapAdded)
        spdlog::info("vendor extras: vendor {:08X} refresh {}, specialty={}, legendary mod={}, scrap to stash={}",
            update.chest->formID, update.reset, specialty, modAdded, scrapAdded);
    return modAdded || scrapAdded;
}
}

RE::BGSMod::Attachment::Mod* LegendaryVendorEffect(RE::TESBoundObject& weapon, bool specialty)
{
    const auto settings = settings::Load();
    return itemrules::StockRoll(Roll(), static_cast<float>(settings.GetFloat("Vendors", "fLegendaryWeaponChance", 8)),
        settings.GetBool("Vendors", "bSpecialtyVendorsOnly", true), specialty) ? ChooseEffect(weapon) : nullptr;
}

bool Install()
{
    if (installed) return true;
    // These stocked only alongside condition before the split; they still follow it.
    if (!cnd::Enabled()) return false;
    if (!fusionframework::items::AddValueModifier(50, LegendaryModPrice) ||
        !fusionframework::vendors::AddListener(50, Restock)) return false;
    installed = true;
    spdlog::info("vendor extras: legendary mod prices and vendor extras installed");
    return true;
}

void Revert()
{
    std::lock_guard lock(modCatalogMutex);
    modCatalogReady = false;
    modTiers.clear();
    modBoxes.clear();
}

// The condition restock ledger moved to FusionFramework's co-save long ago; drop its old record.
bool LoadRecord(const F4SE::SerializationInterface*, std::uint32_t type, std::uint32_t, std::uint32_t)
{
    return type == kRetiredRestockTag;
}
}
