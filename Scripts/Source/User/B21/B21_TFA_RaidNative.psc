Scriptname B21:B21_TFA_RaidNative Hidden Native

; Only B21_TFA_RaidController calls these. Converted RD01 scripts never bind Tales; they expose
; state through stages, keywords and actor values that the native side reads.

Bool Function IsAvailable() Global Native

Bool Function TeleportToDoorArrival(ObjectReference akDoor) Global Native

Function BeginRaid(Quest akMaster, Location akInstance, ObjectReference akExitMarker) Global Native
Function EndRaid() Global Native

; Tales scans the module's aliases and applies its catalog entry (bars, scaling, damage gate,
; health-threshold stages, stand-in actors) until the module stops.
Bool Function ActivateEncounter(Quest akModule, ObjectReference akCheckpoint) Global Native
Function DeactivateEncounter(Quest akModule) Global Native
Function SetCheckpoint(ObjectReference akCheckpoint) Global Native

; Resolves the list aiCount times into the player's inventory and returns what was added, one
; entry per distinct form (duplicate rolls are merged).
Form[] Function GrantLeveledRewards(LeveledItem akList, Int aiCount) Global Native
; Counts parallel to the last GrantLeveledRewards result.
Int[] Function LastGrantCounts() Global Native

; Tales ini [Raids] value; the key may omit its b/f prefix ("XPScale" = "fXPScale"). Booleans
; return 1.0/0.0; unknown keys return 0.0; missing ini keys return the built-in default.
Float Function GetRaidSetting(String asKey) Global Native

; True when the player already knows the recipe this FO76 plan teaches.
Bool Function IsPlanKnown(Form akPlan) Global Native

; Closing the menu calls OnRaidRewardsClosed() on the controller; a player death inside an active
; encounter calls OnRaidWipe(Quest akModule) after recovery at the checkpoint.
Bool Function ShowRewards(String asTitle, Form[] akItems, Int[] aiItemCounts, Int aiXP, Int aiCaps, Int aiScrip) Global Native
