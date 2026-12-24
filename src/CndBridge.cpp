#include "pch.h"
#include "CndBridge.h"
#include "CombatPerkStacks.h"
#include "FormLookup.h"
#include "ItemRules.h"
#include "PerkCardProcs.h"
#include "PerkCards.h"
#include "PerkVaultBoy.h"
#include "PluginCatalog.h"
#include "VendorExtras.h"
#include "fusionframework/Api.h"
#include "fusionframework/ConditionCatalog.h"
#include "fusionframework/RepairKits.h"
#include "fusionframework/contracts/B21CND.h"

#include <array>
#include <map>
#include <mutex>
#include <string>

namespace b21tfa::cnd {
namespace {
// Card markers: the source perk of each card rank, so a card at that rank counts as holding the perk.
std::map<RE::TESFormID, std::pair<std::string, unsigned>> cardMarkers;

const B21CND_Api* Api()
{
    static const auto* api = fusionframework::api::Find<B21CND_Api>(kB21CNDApi);
    return api;
}

void LoadCardMarkers()
{
    try {
        const auto& source = perkcards::CatalogJson();
        if (source.is_null()) return;
        const auto& targets = source.at("target_forms");
        for (const auto& card : source.at("cards")) {
            try {
                unsigned rank{};
                for (const auto& marker : card.at("ranks")) {
                    ++rank;
                    const auto target = targets.find(catalog::ValueOr(marker, "source_perk", ""));
                    if (target != targets.end() && target->is_object())
                        if (auto* perk = forms::LookupForm<RE::BGSPerk>(itemrules::ParseHex(target->at("object_id").get<std::string>()), target->at("plugin").get<std::string>()))
                            cardMarkers[perk->GetFormID()] = {card.at("key").get<std::string>(), rank};
                }
            } catch (const std::exception& error) {
                spdlog::warn("condition: card {} rank predicates skipped: {}", catalog::ValueOr(card, "key", "?"), error.what());
            }
        }
    } catch (const std::exception& error) {
        spdlog::warn("condition: card rank predicates unavailable: {}", error.what());
    }
}

bool PlayerHasCardPerk(RE::BGSPerk* perk)
{
    const auto marker = perk ? cardMarkers.find(perk->GetFormID()) : cardMarkers.end();
    if (marker == cardMarkers.end()) return false;
    const auto cards = perkcards::EffectiveCardRanks();
    const auto rank = cards.find(marker->second.first);
    return rank != cards.end() && rank->second >= marker->second.second;
}

// The FO76 kits (SeventySix 41ADEB basic, 41ADEC improved) through the converted Condition catalog's mapping, into
// FusionFramework's shared list, so any condition mod counts them.
void AddFo76RepairKits()
{
    const std::array keys{catalog::FormKey{"seventysix.esm", 0x41ADEB}, catalog::FormKey{"seventysix.esm", 0x41ADEC}};
    for (const auto& document : ConditionDocuments()) {
        try {
            for (const auto& [text, mapped] : document.at("target_forms").items()) {
                const auto source = catalog::ParseFormKey(text);
                const auto target = itemrules::ParseTarget(mapped);
                if (!source || !target) continue;
                for (std::size_t i = 0; i < keys.size(); ++i)
                    if (*source == keys[i])
                        if (auto* kit = forms::LookupForm<RE::TESObjectMISC>(target->objectID, target->plugin))
                            fusionframework::condition::AddRepairKit(kit, i == 1 ? 1.5F : 1.0F);
            }
        } catch (const std::exception& error) {
            spdlog::error("condition: cannot read the FO76 repair kit mapping: {}", error.what());
        }
    }
}

const B21CND_Modifiers modifiers{
    .size = sizeof(B21CND_Modifiers),
    .playerHasPerk = PlayerHasCardPerk,
    .perkProcced = [](RE::BGSPerk* perk) { perkvaultboy::ShowPerk(perk); },
};
const B21CND_VendorStock vendorStock{
    .size = sizeof(B21CND_VendorStock),
    .legendaryEffect = vendorextras::LegendaryVendorEffect,
};
const B21CND_Listeners listeners{
    .size = sizeof(B21CND_Listeners),
    .weaponFired = [](std::uint64_t token, const B21CND_Projectiles& projectiles) { combatperks::OnPlayerWeaponFired(token, projectiles); },
    .directHit = [](std::uint64_t token) { combatperks::OnPlayerDirectHit(token); },
    .actorReset = [](RE::Actor* actor) { perkprocs::OnActorReset(actor); },
};
}

void Register()
{
    AddFo76RepairKits();
    const auto* api = Api();
    if (!api) {
        spdlog::warn("condition: B21_CND is not loaded; equipment condition, repairs and the combat perks that track attacks are off");
        return;
    }
    LoadCardMarkers();
    if ((FUSIONFRAMEWORK_API_HAS(api, setModifiers) && api->setModifiers)) api->setModifiers(&modifiers);
    if ((FUSIONFRAMEWORK_API_HAS(api, setVendorStock) && api->setVendorStock)) api->setVendorStock(&vendorStock);
    if ((FUSIONFRAMEWORK_API_HAS(api, addListeners) && api->addListeners)) api->addListeners(&listeners);
    spdlog::info("condition: B21_CND providers registered; {} perk card rank markers", cardMarkers.size());
}

bool Enabled()
{
    const auto* api = Api();
    return (FUSIONFRAMEWORK_API_HAS(api, enabled) && api->enabled) && api->enabled();
}

bool EventsReady()
{
    const auto* api = Api();
    return (FUSIONFRAMEWORK_API_HAS(api, eventsReady) && api->eventsReady) && api->eventsReady();
}

bool SupportsPerkEntry(const RE::BGSPerk& perk, unsigned point, unsigned count)
{
    const auto* api = Api();
    return (FUSIONFRAMEWORK_API_HAS(api, supportsPerkEntry) && api->supportsPerkEntry) && api->supportsPerkEntry(&perk, point, count);
}

std::optional<float> CraftedMaximum(RE::TESBoundObject* object, const RE::ExtraDataList* extra)
{
    const auto* api = Api();
    float maximum{};
    if ((FUSIONFRAMEWORK_API_HAS(api, craftedMaximum) && api->craftedMaximum) && api->craftedMaximum(object, extra, &maximum)) return maximum;
    return std::nullopt;
}

bool SpecialtyVendor(std::span<RE::TESFaction* const> factions)
{
    const auto* api = Api();
    return (FUSIONFRAMEWORK_API_HAS(api, specialtyVendor) && api->specialtyVendor) &&
        api->specialtyVendor(factions.data(), static_cast<std::uint32_t>(factions.size()));
}

const std::vector<nlohmann::json>& ConditionDocuments()
{
    static const auto documents = [] {
        std::vector<nlohmann::json> result;
        for (auto& document : fusionframework::catalog::LoadDocuments("B21_CND", "Condition")) {
            if (document.json.value("version", 0) != 1) continue;
            const auto settings = document.json.find("settings");
            if (settings == document.json.end() || !settings->value("mapping_available", false)) continue;
            result.push_back(std::move(document.json));
        }
        return result;
    }();
    return documents;
}

}
