#pragma once

// Address Library IDs missing from upstream commonlibf4. Kept here so the submodule stays on an
// upstream commit that fresh clones can fetch.
namespace b21tfa::ids {
    namespace HUDModeSafety {
        inline constexpr REL::VariantID OnHUDModeChanged{ 1224312, 2248859 };
        inline constexpr REL::VariantID OnHUDModesChanged{ 1202424, 2220834 };
    }
    namespace Barter {
        // ContainerMenuBase::UpdateList_Helper.
        inline constexpr REL::VariantID UpdateInventoryRows{ 980079, 2222869 };
    }
    namespace PerkDefense {
        inline constexpr REL::VariantID GetCurrentVATSAction{ 711090, 2237193 };
        inline constexpr REL::VariantID CalculateCriticalChargeReward{ 678135, 2209089 };
        inline constexpr REL::VariantID IncreaseCriticalCharge{ 211103, 2237283 };
        inline constexpr REL::VariantID VATSMeleeEventVtable{ 424761, 424761, 4826557 };
    }
    namespace PerkUtility {
        inline constexpr REL::VariantID VATSSetMode{ 602086, 2237182 };
        inline constexpr REL::VariantID FloraActivate{ 834344, 2197993 };
    }
    namespace PerkSupport {
        inline constexpr REL::VariantID StartCommandHealTarget{ 807606, 2233215 };
        inline constexpr REL::VariantID FinishCommandHealTarget{ 261636, 2233216 };
        inline constexpr REL::VariantID GetHealObjectForTarget{ 185201, 2227178 };
        inline constexpr REL::VariantID HasHealObject{ 1342013, 2227177 };
        inline constexpr REL::VariantID PlayerCanCommandHealTarget{ 398855, 2227172 };
        inline constexpr REL::VariantID PlayerCanStimpak{ 1037816, 2227168 };
        inline constexpr REL::VariantID GetCanDoFavor{ 46113, 2230148 };
        inline constexpr REL::VariantID CloseEnoughForPlayerToActivate{ 666830, 2233157 };
    }
    namespace PerkWeights {
        inline constexpr REL::VariantID SetCachedWeightDirty{ 715607, 2194182 };
    }
    namespace PerkGhoul {
        inline constexpr REL::VariantID ModifyActorValue{ 703726, 2226901 };
    }
    namespace CampBuild {
        inline constexpr REL::VariantID UpdateRequirements{ 931840, 2225003 };
        inline constexpr REL::VariantID CancelActiveEdit{ 1160715, 2195151 };
        inline constexpr REL::VariantID GetWorkshopPickRef{ 706207, 2225011 };
        inline constexpr REL::VariantID HasActiveEditItem{ 549397, 2195149 };
        inline constexpr REL::VariantID NewItemMode{ 1206052, 2195218 };
        inline constexpr REL::VariantID RequestStorePlacementItem{ 494312, 2194967, 4477212 };
        inline constexpr REL::VariantID IsPlacementItemWire{ 1285369, 2195221 };
        // While a wire is held, Workshop::Update snaps its end to hCurrentPowerConnection (the connector in view) when it
        // differs from hFirstPowerConnection (where the wire started). OG 163 58DFDB4 and 58DFDB8; AE 240 30F7690
        // and 30F7694, read in that order by AE Workshop::Update.
        inline constexpr REL::VariantID CurrentPowerConnection{ 518280, 2689950, 4797239 };
        inline constexpr REL::VariantID FirstPowerConnection{ 1418848, 2689951, 4797240 };
        inline constexpr REL::VariantID ItemNeedsRepair{ 773277, 2195056 };
        inline constexpr REL::VariantID ItemCanBeRepaired{ 1305012, 2225019 };
        inline constexpr REL::VariantID RequestRepairItem{ 974466, 2195196 };
        // BSTextureDB::Demand(const char*, NiPointer<NiTexture>&, bool, bool, uint32_t, bool, bool, bool):
        // OG 163 1C963B0; AE 240 17A3A60 is the call in TerminalMenu::SetDisplayImage, same arguments.
        inline constexpr REL::VariantID DemandTexture{ 1118864, 2274877 };
        // Workshop::ExternalPlacementStatus (byte; 1 is VALID_PLACEMENT).
        inline constexpr REL::VariantID ExternalPlacementStatus{ 365920, 2689854, 4797146 };
        // Red ghosts for what can't be built: Workshop::InternalPlacementStatus (the byte before), and
        // Workshop::IsLocationValid(TESObjectREFR*), which Update's ghost colour and PlaceCurrentReference both ask
        // (OG 163 208CC0; AE 240 394930 and 221 394610 write OUTSIDE_BUILD_AREA to that byte and look up
        // "Water").
        inline constexpr REL::VariantID InternalPlacementStatus{ 140777, 2689853, 4797145 };
        inline constexpr REL::VariantID IsLocationValid{ 978467, 2195129 };
    }
    namespace WorkshopPower {
        // Workshop::ExtraData::UpdateWirelessConnection.
        inline constexpr REL::VariantID UpdateWirelessConnection{ 811213, 2195004 };
    }
    namespace PerkVaultBoy {
        // SendHUDMessage::ShowPerkVaultBoyOnHUD(const BSFixedString&, const BGSSoundDescriptorForm*): queues
        // HUDPerkVaultBoyData for HUDPerkVaultBoyModel; same body in OG 163 (0xAE2B70) and every NG/AE runtime.
        inline constexpr REL::VariantID ShowPerkVaultBoyOnHUD{ 1356846, 2222475 };
    }
    namespace PhotoMode {
        // Actor::ChangeFaceArchetypeExpression.
        inline constexpr REL::VariantID ChangeFaceExpression{ 580944, 2230434 };
        inline constexpr REL::VariantID StopEffect{ 1471580, 2199897 };
        inline constexpr REL::VariantID CalendarGetHour{ 332207, 2228562 };
        inline constexpr REL::VariantID PerformWeatherStateOp{ 1027820, 2208834 };
        inline constexpr REL::VariantID ResetWeather{ 6511, 2208860 };
        // PlayerRegionState singleton pointer, read by UndoCameraMoveTransition (OG 163 0x58D3300, AE 240 0x30EB310).
        inline constexpr REL::VariantID PlayerRegionState{ 777304, 2689135, 4796421 };
        // BSTimer::Update(BSTimer*, uint ms): OG 163 0x1B138D0, AE 240 0x165BA10 (same body).
        inline constexpr REL::VariantID TimerUpdate{ 462873, 2267969 };
        // BSShaderManager::pTimerFunction, set to `anonymous namespace'::ShaderTimer by Main::StartUp
        // (OG 163 0x6721AC0, AE 240 0x3E5DE28; ShaderTimer bodies match).
        inline constexpr REL::VariantID ShaderTimerFunction{ 1247963, 2712455 };
    }
    namespace MenuPresentation {
        inline constexpr REL::VariantID MusicFilename{ 252365, 2701635 };
        inline constexpr REL::VariantID SetStaticString260{ 54180, 2189014 };
    }
    namespace WeaponEvents {
        // WeaponUtils' WeaponFiredEvent source registration.
        inline constexpr REL::VariantID RegisterWeaponFiredEvent{ 528622, 2198914 };
    }
    namespace ItemLocks {
        inline constexpr REL::VariantID ScrapCurrentItem{ 1016080, 2223003 };
    }
    namespace WorkbenchModes {
        // The game ctor leaves inspectMode false; CommonLib's member defaults would open inspect mode.
        inline constexpr REL::VariantID InitParamsCtor{ 477218, 2224928 };
    }

    namespace QuestNotifications {
        inline constexpr REL::VariantID AddNonRefItem{ 991278, 2253996 };
        inline constexpr REL::VariantID OnQuestCompleted{ 431359, 2232995 };
        inline constexpr REL::VariantID DisplayCompleted{ 230534, 2222452 };
        inline constexpr REL::VariantID UpdateCompleted{ 1305825, 2221150 };
        inline constexpr REL::VariantID ExperienceReady{ 170386, 2221160 };
        inline constexpr REL::VariantID SyncExperience{ 543361, 2221157 };
    }

    namespace LeveledLists {
        inline constexpr REL::VariantID AddCalcedObject{ 1077611, 2193263 };
        inline constexpr REL::VariantID InitLeveledItems{ 69131, 2200959 };
        // bool TESObjectREFR::InitInventoryIfRequired(bool): OG 0x3fd7c0, AE 1.11.221 0x504a60.
        inline constexpr REL::VariantID InitInventoryIfRequired{ 957249, 2200961 };
        // TESObjectREFR::AddOutfitFunctor::operator(); AE 0x508290 on 1.11.221.
        inline constexpr REL::VariantID AddOutfitFunctor{ 670305, 2201013 };
        inline constexpr REL::VariantID AddLevItemToActor{ 1331946, 2230799 };
        inline constexpr REL::VariantID PlaceAtMeHelper{ 1267617, 2254270 };
        inline constexpr REL::VariantID AddKeywordChancesToInstanceFilter{ 911065, 2193256 };
        inline constexpr REL::VariantID GetSpecialGlobal{ 1550105, 2193254 };
        inline constexpr REL::VariantID RunEpicAdjustment{ 512075, 2193289 };
        inline constexpr REL::VariantID CombineCalcedObjects{ 79452, 2193264 };
        // bool TESProduceForm::HandleActivate(TESObjectREFR*, TESObjectREFR*) const: OG 1.10.163 0x1620F0;
        // AE 1.11.240 0x31C640, the tail call of TESFlora::Activate.
        inline constexpr REL::VariantID ProduceHandleActivate{ 1148213, 2193330 };
    }

    namespace NpcStats {
        // Actor::GetUnarmedWeapon(BGSObjectInstanceT<TESObjectWEAP>* result): visuals race's, else the default.
        inline constexpr REL::VariantID GetUnarmedWeapon{ 40229, 2231094 };
    }

    namespace ExperiencePresentation {
        inline constexpr REL::VariantID GetRequiredExperiencePoints{ 242078, 2209075 };
    }

    namespace NukeEvents {
        inline constexpr REL::VariantID DisplayQuestStarted{ 1121562, 2222450 };
    }
    namespace Quest {
        // TESQuest::LoadAllChildData.
        inline constexpr REL::VariantID LoadAllChildData{ 109323, 2207830 };
    }
    namespace ViewCaster {
        // The instance and ViewCasterBase::QActivatePickRef that ActivateHandler::HandleEvent reads first.
        inline constexpr REL::VariantID Singleton{ 1261078, 2690449, 4797738 };
        inline constexpr REL::VariantID QActivatePickRef{ 345895, 2219544 };
    }
    namespace Purveyor {
        inline constexpr REL::VariantID AddReferenceItem{ 1264370, 2200917 };
        inline constexpr REL::VariantID MarkAsPickedUp{ 1349337, 2201155 };
    }
    namespace QuestAreas {
        inline constexpr REL::VariantID SetFloatingMarkerData{ 1411639, 2220478 };
        inline constexpr REL::VariantID SetCompassMarkerData{ 756668, 2220221 };
    }
    namespace Compass {
        // CalculateCompassMarkersFunctor::UpdateEnemyMarkers / ::CalculateCompassAngle, HUDMarkerUtils::
        // GetHostileEnemyMaxDistance and Actor::GetFactionFightReaction(Actor*).
        inline constexpr REL::VariantID UpdateEnemyMarkers{ 1005363, 2220618 };
        inline constexpr REL::VariantID CalculateCompassAngle{ 915287, 2220615 };
        inline constexpr REL::VariantID HostileEnemyMaxDistance{ 1475119, 2220612 };
        inline constexpr REL::VariantID FactionFightReaction{ 1417088, 2230089 };
    }
    namespace Actor {
        inline constexpr REL::VariantID CombatHit{ 401356, 2231181 };
    }

    namespace TaskQueueInterface {
        inline constexpr REL::VariantID QueueActorSetFlyState{ 1502499, 2229261 };
    }

    namespace AIProcess {
        inline constexpr REL::VariantID ClearFurniture{ 1358018, 2232291 };
        inline constexpr REL::VariantID GetPackageThatIsRunning{ 1464667, 2231587 };
        inline constexpr REL::VariantID GetRunOncePackage{ 859968, 2232343 };
        inline constexpr REL::VariantID ClearRunOncePackage{ 500728, 2232345 };
        // CommonLib 98f464a moves both AE ids one slot on (its SetupSpecialIdle calls StopCurrentIdle, its
        // StopCurrentIdle calls SetPickNewIdle). OG 0xE35510 /
        // 0xE358C0, AE 1.11.240 0xCFB0D0 / 0xCFB470. Called through src/Idles.h.
        inline constexpr REL::VariantID SetupSpecialIdle{ 1446774, 2231704 };
        inline constexpr REL::VariantID StopCurrentIdle{ 434460, 2231705 };
    }

    namespace ExtraDataList {
        inline constexpr REL::VariantID AddExtraCopy{ 38043, 2190093 };
    }

    // CommonLib's NG/AE ids for Mod::SetLooseMod (2197558) and GetAllLooseMods (2661611) name other
    // functions; these are the ones the loose-mod loader (Mod::InitItemImpl) uses.
    namespace LooseMods {
        inline constexpr REL::VariantID SetLooseMod{ 123132, 2197515 };      // (Mod*, TESObjectMISC*)
        inline constexpr REL::VariantID SetDefaultMod{ 1376431, 2198796 };   // (TESObjectMISC*, Mod*)
    }

    namespace Explosion {
        inline constexpr REL::VariantID SpawnExplosion{ 1013178, 2236642 };
    }

    namespace TESWorldSpace {
        inline constexpr REL::VariantID AddToSky{ 1023611, 2202922 };
    }

    namespace HitData {
        inline constexpr REL::VariantID InitializeProjectileHit{ 1327603, 2236846 };
        inline constexpr REL::VariantID CalculateStagger{ 271587, 2236854 };
    }

    namespace PipboyInventoryMenu {
        inline constexpr REL::VariantID ReadItem{ 1273528, 2224168 };
    }

    namespace PipboyInventoryUtils {
        inline constexpr REL::VariantID GetComparisonDiff{ 1322834, 2225238 };
    }

    namespace PipboyMenu {
        // s_CurrentTab[5]; on OG it is s_CurrentPage+8.
        inline constexpr REL::VariantID CurrentTabPerPage{ 1506721, 2696945, 4804317 };
        // PipboyMenu::Call (VTABLE::PipboyMenu[0] slot 1).
        inline constexpr REL::VariantID Call{ 160867, 2224186, 4483005 };
        // s_StoredSelections int[7].
        inline constexpr REL::VariantID StoredSelections{ 1126732, 2663704 };
        // s_SortModePerTab uint32[7], which SetItemSortingForTab writes.
        inline constexpr REL::VariantID SortModePerTab{ 782753, 2696895, 4804267 };
        // s_CurrentInvTab: OnNewTab writes it with the raw tab arg, and ExamineCurrentItem,
        // UpdateSelectionData, ToggleNextValidSort and SetItemSortingForTab
        // read it back as the index into StoredSelections and SortModePerTab.
        inline constexpr REL::VariantID CurrentInvTab{ 759437, 2696896, 4804268 };
    }

    namespace TESObjectREFR_Events {
        inline constexpr REL::VariantID SendBookRead{ 503178, 2201567 };
    }

    namespace PipboyInventoryData {
        inline constexpr REL::VariantID RepopulateItem{ 1262242, 2225280 };
        inline constexpr REL::VariantID GetItemIconID{ 1423768, 2225248 };
    }

    namespace PlayerCamera {
        inline constexpr REL::VariantID ForceFirstPerson{ 110083, 2248340 };
        inline constexpr REL::VariantID ForceThirdPerson{ 162201, 2248348 };
        // PlayerCamera::SetCameraOverride(bool): the CameraOverrideStart/Stop annotation handlers' setter.
        inline constexpr REL::VariantID SetCameraOverride{ 1418633, 2248407 };
    }

    namespace BSConnectPoint {
        inline constexpr REL::VariantID FindOrCreateNode{ 629285, 2277627 };
    }

    // CampSnap. AE GetSnappedReference is the callee of the AE addHit lambda
    // (2195479) taking the stock 4.0 radius.
    namespace CampSnap {
        // TESObjectREFR* TESHavokUtilities::FindBodyIdRef(hknpBSWorld&, hknpBodyId)
        inline constexpr REL::VariantID FindBodyIdRef{ 881781, 2208693 };
        // TESObjectREFR* GetSnappedReference(const TESObjectREFR*, NiPoint3*, const bhkWorld*, SnappedReferencePointStatus*, float)
        inline constexpr REL::VariantID GetSnappedReference{ 1069718, 2195571 };
        // bool GetSpecialSnapPoint(const TESObjectREFR&, const BSFixedString&, BSTSmartPointer<BSConnectPoint::Parent>&):
        // OG 163 1FE3E0; AE 240 3BEA50.
        inline constexpr REL::VariantID GetSpecialSnapPoint{ 1193676, 2195573 };
    }

    namespace CampScrap {
        // void Workshop::InitItemRecipeMaps(): clears and refills ScrappableItemsMap and BuildableItemsMap from every
        // COBJ; Workshop::InitSDM and MainStatus InitialLoad call it. OG 163 2126E0; AE 240 39E350.
        inline constexpr REL::VariantID InitItemRecipeMaps{ 1115139, 2195188 };
        // Workshop::ScrappableItemsMap (BSTHashMap<TESFormID, TESFormID>, base -> scrap COBJ). Address Library has no
        // id for the table itself, only for its capacity at +0x0C: OG 163 36DBD84, AE 221 2ED4224, AE 240 2EDF224.
        inline constexpr REL::VariantID ScrappableItemsMapCapacity{ 899539, 2661522 };
    }

    namespace MultiCellVisibility {
        inline constexpr REL::VariantID RegisterDynamicObject{ 272586, 2317373 };
        inline constexpr REL::VariantID UnregisterDynamicObject{ 697930, 2317374 };
    }

    namespace FishingInspection {
        inline constexpr REL::VariantID ShowInspectMenu{ 453340, 2223010 };
        inline constexpr REL::VariantID ConstructHandle{ 948534, 2194008 };
        inline constexpr REL::VariantID ReleaseHandle{ 1214840, 2194007 };
    }

    namespace CompanionPortraits {
        inline constexpr REL::VariantID CreateEmpty{ 1255534, 2270138 };
        inline constexpr REL::VariantID CreateTexture{ 270276, 2277286 };
        inline constexpr REL::VariantID LoadTextureData{ 415185, 2277289 };
        inline constexpr REL::VariantID SetTexture{ 119731, 2287494 };
        inline constexpr REL::VariantID ReleaseTexture{ 651971, 2287493 };
        // Interface3D::Renderer::DrawPostFX: OG 1.10.163 0xAE8C10, AE 1.11.240 0xA3D920
        // (1.11.221 0xA3D610).
        inline constexpr REL::VariantID DrawPostFX{ 878870, 2222569 };
    }

    namespace Bow {
        // Crosshair-mode lambda inside HUDRolloverModel::DoUpdateActivatePrompt.
        // Returns 5/6 (hidden in first person) while sighted.
        inline constexpr REL::VariantID CrosshairMode{ 47802, 2222150 };
    }
    namespace RealtimeVATS {
        inline constexpr REL::VariantID GetVATSChanceToHit{ 984570, 2209034 };       // CombatFormulas::, weapon by value
        inline constexpr REL::VariantID GetNumVATSRoundsToFire{ 1076921, 2224734 };  // VATSMenuPrivate::, weapon by value
        inline constexpr REL::VariantID AdjustActionPoints{ 604271, 2209662 };       // ActionPoints::
        inline constexpr REL::VariantID GetAimAnglesFromVector{ 1306269, 2240698 };  // CombatUtilities::
        inline constexpr REL::VariantID FindAngleOfProjectile{ 938925, 2240603 };    // CombatUtilities::, NiPoint3 overload
        inline constexpr REL::VariantID SpendCriticalCharge{ 702171, 2237304 };      // anonymous namespace, void()
    }
    namespace DataAppends {
        inline constexpr REL::VariantID RemoveAllScriptAddedLeveledObjects{ 1500052, 2193268 };  // TESLeveledList::
        // TESReactionForm::, (TESForm*, int): finds or appends the GROUP_REACTION and marks no change, unlike
        // TESFaction::SetFactionFightReaction (Faction.SetEnemy/SetAlly), which also adds change flag 4.
        inline constexpr REL::VariantID SetFightReaction{ 339716, 2193378 };
        inline constexpr REL::VariantID ClearCachedFactionFightReactions{ 1182099, 2234112 };  // ProcessLists::
    }
    namespace FurnitureBuffs {
        // MagicCaster vfunc 2; ActorMagicCaster inherits it. Spell.Cast calls it on the instant caster.
        inline constexpr REL::VariantID CastSpellImmediate{ 152390, 2226290 };
    }
}
