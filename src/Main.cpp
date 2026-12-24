#include "pch.h"
#include "FusionPapyrusProviders.h"
#include "fusionpapyrus/Providers.h"

#include "MunitionsCompat.h"
#include "CndBridge.h"
#include "VendorExtras.h"
#include "BowBehavior.h"
#include "SingleActionRevolver.h"
#include "CampHotkey.h"
#include "HotkeyCatalog.h"
#include "CampMapMarker.h"
#include "CampPapyrus.h"
#include "CampNative.h"
#include "CampSession.h"
#include "CampBuildMenu.h"
#include "WorkshopPower.h"
#include "Casino.h"
#include "Challenges.h"
#include "PhotoGallery.h"
#include "CombatPerkStacks.h"
#include "CreatureConeHitCompat.h"
#include "CurrencyNotifications.h"
#include "ContextualLoot.h"
#include "DailyOps.h"
#include "EnemyMutations.h"
#include "MusicGates.h"
#include "ExperiencePresentation.h"
#include "ExpeditionResults.h"
#include "Raid.h"
#include "Vertibots.h"
#include "RaidRewards.h"
#include "Fishing.h"
#include "MovieRoute.h"
#include "Emotes.h"
#include "Lunchboxes.h"
#include "HudProvider/Provider.h"
#include "RewardPresentation.h"

#include "GoldBullion.h"
#include "LegendaryExchange.h"
#include "LegendaryPerks.h"
#include "PerkCards.h"
#include "PerkVaultBoy.h"
#include "PerkWeight.h"
#include "PerkCardPassives.h"
#include "PerkCardCombat.h"
#include "PerkCardCrafting.h"
#include "PerkCardLoot.h"
#include "PerkCardUtility.h"
#include "PerkCardSupport.h"
#include "PerkCardGhoul.h"
#include "PerkCardProcs.h"
#include "PerkCardDefense.h"
#include "PerkCardSavior.h"
#include "PerkCardExtras.h"
#include "ItemEffects.h"
#include "LegendaryApi.h"
#include "LegendaryCreatures.h"
#include "PipboyItemHooks.h"
#include "ScaleformTranslations.h"
#include "UiText.h"
#include "Keypad.h"
#include "Logger.h"
#include "LeveledLists.h"
#include "NpcStats.h"
#include "EncounterSpawns.h"
#include "RoamingEvents.h"
#include "NukeZones.h"
#include "NukeOfficers.h"
#include "PlanKnowledge.h"
#include "TalesSettings.h"
#include "PlayerFearEffect.h"
#include "PlayerMutations.h"
#include "PlayerGhoul.h"
#include "Teams.h"
#include "CompanionProgression.h"
#include "TeamPerkPassives.h"
#include "TeamPerkSupport.h"
#include "Sustenance.h"
#include "HardcoreSurvival.h"
#include "Diseases.h"
#include "AlternateStart.h"
#include "ProSnapCamera.h"
#include "PhotoMode.h"
#include "MenuPresentation.h"
#include "TalesConfig.h"
#include "TalesConfigMenu.h"
#include "fusionui/FusionUI.h"
#include "fusionframework/Health.h"
#include "fusionframework/Require.h"
#include "fusionui/Common.h"
#include "fusionui/screens/Style.h"
#include "QuestObjectiveAreas.h"
#include "ReputationPresentation.h"
#include "RespawnHooks.h"
#include "Infestations.h"
#include "QuestTrace.h"
#include "Pets.h"
#include "RealtimeVATS.h"
#include "ScorchbeastGroundMode.h"
#include "ScoutBadges.h"
#include "ScrapToStash.h"
#include "ConsumeEvents.h"
#include "DataAppends.h"
#include "FurnitureBuffs.h"
#include "SurvivalTent.h"
#include "TravellingMerchant.h"
#include "QuickTrade.h"
#include "WorkbenchModes.h"
#include "CampDispensers.h"
#include "CampSnap.h"
#include "CampScrap.h"

namespace {

// F4SE keeps one all-senders listener per plugin and silently drops later ones, so every
// plugin-to-plugin query Tales answers goes through this single listener.
void on_plugin_message(F4SE::MessagingInterface::Message* a_msg)
{
    b21tfa::photo_gallery::OnPluginMessage(a_msg);
    if (a_msg && a_msg->type == fusionui::kOpenWindowMessage) b21tfa::talesconfig::OpenMenu();
}

void on_message(F4SE::MessagingInterface::Message* a_msg)
{
    if (!a_msg) return;

    b21tfa::legendaryapi::OnMessage(a_msg->type, a_msg->data);

    switch (a_msg->type) {
    case F4SE::MessagingInterface::kPostLoad:
        // The first title menu loads its movie before kGameDataReady.
        b21tfa::fusionhudprovider::RegisterMenus();
        b21tfa::fusionpapyrusproviders::Register();
        break;
    case F4SE::MessagingInterface::kGameDataReady:
        b21tfa::questtrace::Install();
        b21tfa::munitions::Install();
        b21tfa::dataappends::Install();
        if (!b21tfa::combatperks::Install())
            spdlog::warn("combat perk stacks unavailable; check generated catalog and HUD");
        // Before legendary ranks, which read the base health it supplies.
        if (!b21tfa::npcstats::Install())
            spdlog::warn("npc stats: FO76 curve stats unavailable; converted enemies keep their baked stats");
        // FusionFramework's auto-calc health fix leaves raid-scaled and curve-stat actors to Tales.
        fusionframework::health::AddHealthOwner(0, [](RE::Actor& a_actor) {
            if (const auto scaled = b21tfa::raid::HealthOverride(&a_actor)) {
                if (const auto* values = RE::ActorValue::GetSingleton(); values && values->health)
                    a_actor.SetBaseActorValue(*values->health, *scaled);
                return true;
            }
            const auto* npc = a_actor.GetNPC();
            return npc && b21tfa::npcstats::Covers(npc);
        });
        b21tfa::translations::Load();
        b21tfa::pipboyitemhooks::Install();
        b21tfa::legendaryapi::Install();
        // Legendary mod prices and vendor extras ride along with B21_CND's condition stock.
        b21tfa::vendorextras::Install();
        b21tfa::mapmarker::InstallTravelingVendors();
        b21tfa::nukes::Install();
        b21tfa::nukeofficers::Install();
        b21tfa::legendarycreatures::Install();
        if (!b21tfa::leveled::Install())
            spdlog::warn("leveled lists: FO76 roll unavailable; lists roll through Fallout 4");
        b21tfa::encounters::Install();
        b21tfa::keypad::Install();
        b21tfa::dailyops::Install();
        if (!b21tfa::contextual_loot::Install())
            spdlog::warn("contextual loot unavailable; converted reward and kill-drop lists stay flattened");
        b21tfa::currency::Install();
        b21tfa::mutations::Install("B21_TalesFromAppalachia.esm", 0xFFC410);
        b21tfa::legendary::Install();
        b21tfa::ghoul::Install();
        b21tfa::playermutations::Install();
        b21tfa::sustenance::Install();
        b21tfa::hardcore::Install();
        b21tfa::diseases::Install();
        b21tfa::perkweights::Install();
        b21tfa::perkpassives::Install();
        b21tfa::perkcombat::Install();
        b21tfa::perkghoul::Install();
        b21tfa::perkprocs::Install();
        b21tfa::perkdefense::Install();
        b21tfa::perkcrafting::Install();
        b21tfa::perkloot::Install();
        b21tfa::perkutility::Install();
        b21tfa::perksavior::Install();
        b21tfa::perkextras::Install();
        b21tfa::itemeffects::Install();
        b21tfa::teamperks::Install();
        b21tfa::teamsupport::Install();
        b21tfa::perksupport::Install();
        b21tfa::perkcards::Install();
        b21tfa::perkvaultboy::Install();
        // After perk cards, legendary stars and combat perks: their providers and listeners go to B21_CND.
        b21tfa::cnd::Register();
        b21tfa::teams::Install();
        b21tfa::challenges::Install();
        b21tfa::expeditionresults::Install();
        b21tfa::raid_rewards::Install();
        b21tfa::raid::Install();
        b21tfa::vertibots::Install();
        if (!b21tfa::reputation::Install()) {
            spdlog::warn("reputation presentation unavailable; update Fusion Framework");
        }
        b21tfa::respawnhooks::Install();
        b21tfa::pets::Install();
        if (!b21tfa::infestations::Install())
            spdlog::warn("infestations unavailable; check the converted infestation catalog");
        b21tfa::roaming::Install();
        if (!b21tfa::experience::Install()) {
            spdlog::warn("FO76 experience presentation unavailable; Fallout 4 fallback remains active");
        }
        if (!b21tfa::casino::Install()) {
            spdlog::warn("casino support unavailable; check converted machine records");
        }
        b21tfa::fishing::Install();
        b21tfa::menupresentation::Install();
        b21tfa::alternatestart::Install();
        b21tfa::emotes::Install();
        b21tfa::rewards::Install();
        b21tfa::fusionhudprovider::Register();
        b21tfa::realtimevats::Install();
        if (!b21tfa::bullion::Install()) spdlog::error("gold bullion support unavailable");
        b21tfa::quicktrade::Install();
        b21tfa::areas::Install();

        b21tfa::photomode::Install();
        if (!b21tfa::prosnap::Install()) {
            spdlog::error("ProSnap camera support unavailable");
        }
        if (!b21tfa::exchange::Install()) {
            spdlog::error("legendary exchange unavailable; check SeventySix currency and machine records");
        }
        b21tfa::conecompat::Install();
        b21tfa::musicgates::Install();
        b21tfa::playerfear::Install();
        if (!b21tfa::plans::Install()) {
            spdlog::error("plan knowledge Pip-Boy support unavailable on this runtime");
        }
        if (!b21tfa::survivaltent::Install()) {
            spdlog::error("survival tent placement unavailable; check converted SeventySix templates");
        }
        b21tfa::talesconfig::Install();
        b21tfa::hotkeys::Register();
        if (!b21tfa::session::Install([](b21tfa::session::Placement p) {
                b21tfa::papyrus::DispatchPlacement(p);
            })) {
            spdlog::error("camp placement session unavailable on this runtime");
        }
        if (!b21tfa::hotkey::Install([]() { b21tfa::session::Open(); })) {
            spdlog::error("camp Z hold-detection unavailable on this runtime");
        }
        b21tfa::campbuildmenu::Install();
        if (!b21tfa::workbenchmodes::Install()) {
            spdlog::error("workbench Craft/Modify switching unavailable on this runtime");
        }
        b21tfa::scraptostash::Install();
        b21tfa::consumeevents::Install();
        b21tfa::furniturebuffs::Install();
        b21tfa::campdispensers::Install();
        b21tfa::campsnap::Install();
        b21tfa::campscrap::Install();
        b21tfa::workshoppower::Install();
        break;
    case F4SE::MessagingInterface::kPreLoadGame:
        b21tfa::munitions::BeforeLoad();
        b21tfa::furniturebuffs::BeforeLoad();
        b21tfa::workshoppower::BeforeLoad();
        b21tfa::singleaction::BeforeLoad();
        b21tfa::alternatestart::BeforeLoad();
        b21tfa::fusionhudprovider::BeforeLoad();
        b21tfa::combatperks::BeforeLoad();
        b21tfa::currency::BeforeLoad();
        b21tfa::keypad::BeforeLoad();
        b21tfa::scouts::BeforeLoad();
        b21tfa::survivaltent::BeforeLoad();
        b21tfa::nukes::BeforeLoad();
        b21tfa::nukeofficers::BeforeLoad();
        b21tfa::dailyops::BeforeLoad();
        b21tfa::mutations::BeforeLoad();
        b21tfa::fishing::BeforeLoad();
        b21tfa::realtimevats::BeforeLoad();
        b21tfa::emotes::BeforeLoad();
        b21tfa::lunchboxes::BeforeLoad();
        b21tfa::areas::BeforeLoad();
        b21tfa::legendary::BeforeLoad();
        b21tfa::perkweights::BeforeLoad();
        b21tfa::perkpassives::BeforeLoad();
        b21tfa::perkcombat::BeforeLoad();
        b21tfa::perkcrafting::BeforeLoad();
        b21tfa::perkloot::BeforeLoad();
        b21tfa::perkutility::BeforeLoad();
        b21tfa::perksupport::BeforeLoad();
        b21tfa::perkghoul::BeforeLoad();
        b21tfa::perkvaultboy::BeforeLoad();
        b21tfa::perkprocs::BeforeLoad();
        b21tfa::perkdefense::BeforeLoad();
        b21tfa::perksavior::BeforeLoad();
        b21tfa::perkextras::BeforeLoad();
        b21tfa::itemeffects::BeforeLoad();
        b21tfa::perkcards::BeforeLoad();
        b21tfa::playermutations::BeforeLoad();
        b21tfa::teamperks::BeforeLoad();
        b21tfa::teamsupport::BeforeLoad();
        b21tfa::teams::BeforeLoad();
        b21tfa::companionprogression::BeforeLoad();
        b21tfa::ghoul::BeforeLoad();
        b21tfa::sustenance::BeforeLoad();
        b21tfa::hardcore::BeforeLoad();
        b21tfa::diseases::BeforeLoad();
        b21tfa::expeditionresults::BeforeLoad();
        b21tfa::raid_rewards::BeforeLoad();
        b21tfa::raid::BeforeLoad();
        b21tfa::reputation::BeforeLoad();
        b21tfa::infestations::BeforeLoad();
        b21tfa::pets::BeforeLoad();
        b21tfa::experience::BeforeLoad();
        b21tfa::casino::Close();
        b21tfa::photomode::Reset();
        b21tfa::prosnap::Reset();
        b21tfa::exchange::Close();
        b21tfa::bullion::Close();
        b21tfa::playerfear::BeforeLoad();
        break;
    case F4SE::MessagingInterface::kPreSaveGame:
        b21tfa::survivaltent::BeforeSave();
        b21tfa::bullion::Close();
        b21tfa::fishing::BeforeSave();
        b21tfa::emotes::BeforeLoad();
        b21tfa::photomode::Reset();
        b21tfa::prosnap::Reset();
        b21tfa::playerfear::BeforeSave();
        break;
    case F4SE::MessagingInterface::kPostSaveGame:
        b21tfa::emotes::AfterLoad();
        b21tfa::playerfear::AfterSave();
        break;
    case F4SE::MessagingInterface::kPostLoadGame:
    case F4SE::MessagingInterface::kNewGame:
        if (a_msg->type == F4SE::MessagingInterface::kNewGame || a_msg->data) b21tfa::munitions::OnGameLoaded();
        b21tfa::mapmarker::ResetTravelingVendors();
        if (a_msg->type == F4SE::MessagingInterface::kNewGame || a_msg->data) b21tfa::dataappends::OnGameLoaded();
        if (a_msg->type == F4SE::MessagingInterface::kNewGame || a_msg->data)
            b21tfa::workshoppower::OnGameLoaded();
        if (a_msg->type == F4SE::MessagingInterface::kNewGame || a_msg->data) b21tfa::encounters::OnGameLoaded();
        if (a_msg->type == F4SE::MessagingInterface::kNewGame || a_msg->data) b21tfa::emotes::AfterLoad();
        if (a_msg->type == F4SE::MessagingInterface::kNewGame || a_msg->data) b21tfa::alternatestart::AfterLoad();
        if (a_msg->type == F4SE::MessagingInterface::kNewGame) b21tfa::combatperks::Revert();
        if (a_msg->type == F4SE::MessagingInterface::kNewGame || a_msg->data) b21tfa::fusionhudprovider::OnGameLoaded();
        if (a_msg->type == F4SE::MessagingInterface::kNewGame || a_msg->data)
            b21tfa::combatperks::OnGameLoaded();
        b21tfa::keypad::BeforeLoad();
        if (a_msg->type == F4SE::MessagingInterface::kNewGame || a_msg->data)
            b21tfa::scouts::OnGameLoaded();
        if (a_msg->type == F4SE::MessagingInterface::kNewGame)
            b21tfa::survivaltent::Revert();
        if (a_msg->type == F4SE::MessagingInterface::kNewGame || a_msg->data)
            b21tfa::survivaltent::OnGameLoaded();
        if (a_msg->type == F4SE::MessagingInterface::kNewGame || a_msg->data)
            b21tfa::nukes::OnGameLoaded();
        if (a_msg->type == F4SE::MessagingInterface::kNewGame || a_msg->data)
            b21tfa::nukeofficers::OnGameLoaded();
        if (a_msg->type == F4SE::MessagingInterface::kNewGame || a_msg->data)
            b21tfa::legendary::OnGameLoaded();
        if (a_msg->type == F4SE::MessagingInterface::kNewGame || a_msg->data) {
            b21tfa::teams::OnGameLoaded();
            if (a_msg->type == F4SE::MessagingInterface::kNewGame) b21tfa::companionprogression::Revert();
            b21tfa::companionprogression::OnGameLoaded();
            b21tfa::teamperks::OnGameLoaded();
            b21tfa::teamsupport::OnGameLoaded();
        }
        if (a_msg->type == F4SE::MessagingInterface::kNewGame || a_msg->data)
            b21tfa::playermutations::OnGameLoaded();
        if (a_msg->type == F4SE::MessagingInterface::kNewGame || a_msg->data)
            b21tfa::sustenance::OnGameLoaded();
        if (a_msg->type == F4SE::MessagingInterface::kNewGame || a_msg->data)
            b21tfa::hardcore::OnGameLoaded();
        if (a_msg->type == F4SE::MessagingInterface::kNewGame) b21tfa::diseases::Revert();
        if (a_msg->type == F4SE::MessagingInterface::kNewGame || a_msg->data)
            b21tfa::diseases::OnGameLoaded();
        if (a_msg->type == F4SE::MessagingInterface::kNewGame) b21tfa::ghoul::Revert();
        if (a_msg->type == F4SE::MessagingInterface::kNewGame || a_msg->data)
            b21tfa::ghoul::OnGameLoaded();
        if (a_msg->type == F4SE::MessagingInterface::kNewGame) b21tfa::perkcards::Revert();
        if (a_msg->type == F4SE::MessagingInterface::kNewGame || a_msg->data)
            b21tfa::perkcards::OnGameLoaded();
        if (a_msg->type == F4SE::MessagingInterface::kNewGame) b21tfa::perkpassives::Revert();
        if (a_msg->type == F4SE::MessagingInterface::kNewGame) b21tfa::perkloot::Revert();
        if (a_msg->type == F4SE::MessagingInterface::kNewGame) b21tfa::perkutility::Revert();
        if (a_msg->type == F4SE::MessagingInterface::kNewGame) b21tfa::perksupport::Revert();
        if (a_msg->type == F4SE::MessagingInterface::kNewGame) b21tfa::perkghoul::Revert();
        if (a_msg->type == F4SE::MessagingInterface::kNewGame) b21tfa::perkprocs::Revert();
        if (a_msg->type == F4SE::MessagingInterface::kNewGame) b21tfa::perksavior::Revert();
        if (a_msg->type == F4SE::MessagingInterface::kNewGame) b21tfa::perkextras::Revert();
        if (a_msg->type == F4SE::MessagingInterface::kNewGame) b21tfa::itemeffects::Revert();
        if (a_msg->type == F4SE::MessagingInterface::kNewGame || a_msg->data) {
            b21tfa::perkweights::OnGameLoaded();
            b21tfa::perkpassives::OnGameLoaded();
            b21tfa::perkcombat::OnGameLoaded();
            b21tfa::perkcrafting::Refresh();
            b21tfa::perkloot::OnGameLoaded();
            b21tfa::perkutility::OnGameLoaded();
            b21tfa::perksupport::OnGameLoaded();
            b21tfa::perkghoul::OnGameLoaded();
            b21tfa::perkprocs::OnGameLoaded();
            b21tfa::perkdefense::OnGameLoaded();
            b21tfa::perksavior::OnGameLoaded();
            b21tfa::perkextras::OnGameLoaded();
            b21tfa::itemeffects::OnGameLoaded();
        }
        if (a_msg->type == F4SE::MessagingInterface::kNewGame || a_msg->data)
            b21tfa::reputation::OnGameLoaded();
        if (a_msg->type == F4SE::MessagingInterface::kNewGame) { b21tfa::infestations::Revert(); b21tfa::pets::Revert(); }
        if (a_msg->type == F4SE::MessagingInterface::kNewGame || a_msg->data)
            b21tfa::pets::OnGameLoaded();
        if (a_msg->type == F4SE::MessagingInterface::kNewGame || a_msg->data)
            b21tfa::infestations::OnGameLoaded();
        if (a_msg->type == F4SE::MessagingInterface::kNewGame) b21tfa::roaming::Revert();
        if (a_msg->type == F4SE::MessagingInterface::kNewGame || a_msg->data)
            b21tfa::experience::OnGameLoaded();
        b21tfa::casino::Close();
        b21tfa::photomode::Reset();
        b21tfa::prosnap::Reset();
        b21tfa::exchange::Close();
        b21tfa::bullion::Close();
        b21tfa::playerfear::AfterLoad();
        b21tfa::bow::OnGameLoaded();
        if (a_msg->type == F4SE::MessagingInterface::kNewGame || a_msg->data)
            b21tfa::singleaction::OnGameLoaded();
        if (a_msg->type == F4SE::MessagingInterface::kNewGame || a_msg->data)
            b21tfa::fishing::OnGameLoaded();
        if (a_msg->type == F4SE::MessagingInterface::kNewGame || a_msg->data)
        if (a_msg->type == F4SE::MessagingInterface::kNewGame || a_msg->data)
            b21tfa::lunchboxes::OnGameLoaded();
        b21tfa::plans::OnGameLoaded();
        if (a_msg->type == F4SE::MessagingInterface::kNewGame || a_msg->data)
            b21tfa::areas::OnGameLoaded();
        if (a_msg->type == F4SE::MessagingInterface::kNewGame || a_msg->data)
            b21tfa::currency::OnGameLoaded();
        if (a_msg->type == F4SE::MessagingInterface::kNewGame || a_msg->data)
            b21tfa::merchant::OnGameLoaded();
        break;
    default:
        break;
    }
}

} // namespace

extern "C" F4SE::PluginVersionData F4SEPlugin_Version;

// Old-gen (1.10.163) loader path. PluginVersionData (F4SEPlugin_Version) is read only by
// NG/AE F4SE; the pre-NG F4SE on 1.10.163 never sees the plugin without this classic Query
// export. NG/AE F4SE prefer the version data and ignore Query. Mirrors FusionMap.
F4SE_EXPORT bool F4SEAPI F4SEPlugin_Query(const F4SE::QueryInterface* a_f4se, F4SE::PluginInfo* a_info)
{
    if (!a_f4se || !a_info || a_f4se->IsEditor()) return false;
    if (a_f4se->RuntimeVersion() != F4SE::RUNTIME_1_10_163) return false;
    a_info->infoVersion = F4SE::PluginInfo::kVersion;
    a_info->name = "B21_TalesFromAppalachia";
    a_info->version = F4SEPlugin_Version.pluginVersion;
    return true;
}

F4SE_PLUGIN_LOAD(const F4SE::LoadInterface* a_f4se)
{
    F4SE::InitInfo info{};
    info.log = false;
    F4SE::Init(a_f4se, info);
    b21tfa::logger::init();
    if (!fusionframework::require::Check("Tales from Appalachia", {fusionframework::require::kFramework,
            {"FusionPapyrus.dll", fusionpapyrus::providers::kVersionExport, "Fusion Papyrus", fusionpapyrus::providers::kVersion}}).empty())
        return true;
    b21tfa::i18n::textSource = [](std::string_view english) { return fusionframework::translations::Text(english); };
    fusionui::screens::SetFallbackLogger([](std::string_view screen, std::string_view style) {
        spdlog::warn("fusionui: {} has no {} renderer; using fo76", screen, style);
    });
    fusionui::common::SetCursorIcon("cursor");  // the FO76-style pointer (fusionui's built-in pack)
    if (!b21tfa::movieroute::Install())
        spdlog::warn("menu presentation: early Scaleform movie route unavailable");
    if (!b21tfa::menupresentation::InstallEarly())
        spdlog::warn("menu presentation: Bink media route unavailable; stock video remains active");
    spdlog::info("B21_TalesFromAppalachia loaded (runtime {:08X})", a_f4se->RuntimeVersion().pack());
    // Only the retired LegendaryStars DLL; B21_Legendary.dll is the supported legendary runtime.
    if (GetModuleHandleW(L"B21_LegendaryStars.dll")) {
        spdlog::critical("Remove the retired B21_LegendaryStars DLL before loading Tales; duplicate legendary runtimes are unsupported");
        return false;
    }
    if (!b21tfa::legendaryapi::Register()) return false;
    if (!b21tfa::legendary::Register()) {
        spdlog::error("legendary perk serialization unavailable");
    }

    // Registered at load, not on kGameDataReady: the Papyrus interface only queues the
    // callback, and F4SE runs it once the VM exists.
    if (!b21tfa::groundmode::Install()) {
        spdlog::error("no PapyrusInterface; scorchbeast ground mode disabled");
    }
    if (!b21tfa::dailyops::RegisterPapyrus()) {
        spdlog::error("Daily Ops Papyrus registration failed");
    }
    if (!b21tfa::nukes::RegisterPapyrus()) spdlog::error("nuke zone Papyrus registration failed");
    if (!b21tfa::nukeofficers::RegisterPapyrus()) spdlog::error("nuke officer Papyrus registration failed");
    if (!b21tfa::keypad::RegisterPapyrus()) spdlog::error("keypad Papyrus registration failed");
    if (!b21tfa::playermutations::RegisterPapyrus()) spdlog::error("player mutation Papyrus registration failed");
    if (!b21tfa::ghoul::RegisterPapyrus()) spdlog::error("player ghoul Papyrus registration failed");
    if (!b21tfa::sustenance::RegisterPapyrus()) spdlog::error("sustenance Papyrus registration failed");
    if (!b21tfa::alternatestart::RegisterPapyrus()) spdlog::error("alternate start Papyrus registration failed");
    if (!b21tfa::expeditionresults::RegisterPapyrus()) spdlog::error("Expedition results Papyrus registration failed");
    if (!b21tfa::raid::RegisterPapyrus()) spdlog::error("raid Papyrus registration failed");
    if (!b21tfa::vertibots::RegisterPapyrus()) spdlog::error("vertibot Papyrus registration failed");
    if (!b21tfa::teams::RegisterPapyrus()) spdlog::error("companion team Papyrus registration failed");
    if (!b21tfa::campnative::RegisterPapyrus()) {
        spdlog::error("camp: Papyrus native registration failed");
    }
    if (!b21tfa::exchange::RegisterPapyrus()) {
        spdlog::error("legendary exchange Papyrus API unavailable");
    }
    if (!b21tfa::playerfear::RegisterPapyrus()) {
        spdlog::error("player fear explosion delivery unavailable on this runtime");
    }
    if (!b21tfa::roaming::RegisterPapyrus()) spdlog::error("roaming encounter Papyrus registration failed");

    if (auto* msg = F4SE::GetMessagingInterface()) {
        if (!msg->RegisterListener(on_message)) {
            spdlog::error("RegisterListener failed; game-data hooks disabled");
        }
        if (!msg->RegisterListener(on_plugin_message, std::string_view{}))
            spdlog::error("plugin message listener failed; map photo queries unavailable");
    } else {
        spdlog::error("no MessagingInterface; auto-calc health fix disabled");
    }
    return true;
}
