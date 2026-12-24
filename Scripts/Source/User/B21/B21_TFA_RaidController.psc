ScriptName B21:B21_TFA_RaidController Extends Quest
{Solo substitute for the raid loop of RD01 Gleaming Depths. Converted RD01 scripts never call this; the controller
follows their stages.}

Quest Property Master Auto Const Mandatory
Keyword Property StartKeyword Auto Const Mandatory
Quest[] Property EncounterQuests Auto Const Mandatory
Location Property InstanceLocation Auto Const Mandatory
ObjectReference Property ExteriorDoor Auto Const Mandatory
ObjectReference Property ExitMarker Auto Const Mandatory
ObjectReference[] Property RaidMarkers Auto Const Mandatory
GlobalVariable[] Property XPGlobals Auto Const Mandatory
GlobalVariable[] Property CapsGlobals Auto Const Mandatory
LeveledItem[] Property RewardLists Auto Const Mandatory
Book[] Property TrophyPlans Auto Const Mandatory
GlobalVariable[] Property SoloGlobals Auto Const Mandatory
MiscObject Property Caps Auto Const Mandatory
ActorValue Property RewardPending Auto Const Mandatory
Message Property SelectionMenu Auto Const Mandatory
B21:B21_TFA_ExpeditionController Property Expeditions Auto Const Mandatory
B21:B21_TFA_DailyOps Property DailyOps Auto Const Mandatory
; One card, given if the player has none.
Key Property DrifterKeycard Auto Const

; ===== RD01 table =====
; Index 0..4 = Enc01 Guardian, Enc02 Drill, Enc04 Squad, Enc05 Lab, Enc06 Ultracite Terror.
Int[] StartStages          ; master "started EncNN for the first time"
Int[] OwnerStages          ; master owner completion stage per encounter
Int[] StartButtonAliases   ; master alias holding the start button / Enc06 self-activating trigger
Int[] PlayersAliases       ; module RefCollectionAlias "players"
Int[] RespawnAliases       ; master RefCollectionAlias RespawnMarkers_EncNN
Int[] FailStages           ; module scripted-failure stage, -1 = none
Int[] ExitDoorAliases      ; master ExitDoor_Enc01/Enc04/Enc05 (Inaccessible until opened)
String[] ModuleScripts     ; module QuestScript exposing CleanupSpawned()
Float[] SoloGlobalValues   ; parallel to SoloGlobals: Enc02 fuel/wave/regular/suicider, Enc04 eyebots/interval, Enc06 tail attack/spawn
                           ; negative = owned by RaidNative BeginRaid/EndRaid (ini [Raids]); the controller never touches it
Int ModuleCompleteStage
Int ModuleRewardStage
Int CurrentRespawnAlias
Int Enc02ExitAlias
Int Enc02ExitFXAlias
Int MaxModuleAliasID
Int LegendaryRewardRank
Int DrifterKeycardEncounter  ; Enc06 Ultracite Terror: RD01_QuestReward_Enc05 row 824D11
Float XPScale              ; fallback; Tales ini [Raids] fXPScale wins (ApplyRaidSettings)
String RewardsTitle

Function LoadSpecTable()
    StartStages = new Int[5]
    StartStages[0] = 175
    StartStages[1] = 250
    StartStages[2] = 350
    StartStages[3] = 550
    StartStages[4] = 650
    OwnerStages = new Int[5]
    OwnerStages[0] = 200
    OwnerStages[1] = 300
    OwnerStages[2] = 500
    OwnerStages[3] = 600
    OwnerStages[4] = 700
    StartButtonAliases = new Int[5]
    StartButtonAliases[0] = 1
    StartButtonAliases[1] = 11
    StartButtonAliases[2] = 10
    StartButtonAliases[3] = 9
    StartButtonAliases[4] = 8
    PlayersAliases = new Int[5]
    PlayersAliases[0] = 4
    PlayersAliases[1] = 2
    PlayersAliases[2] = 4
    PlayersAliases[3] = 11
    PlayersAliases[4] = 4
    RespawnAliases = new Int[5]
    RespawnAliases[0] = 13
    RespawnAliases[1] = 14
    RespawnAliases[2] = 15
    RespawnAliases[3] = 16
    RespawnAliases[4] = 17
    FailStages = new Int[5]
    FailStages[0] = -1
    FailStages[1] = 9999
    FailStages[2] = -1
    FailStages[3] = -1
    FailStages[4] = -1
    ExitDoorAliases = new Int[3]
    ExitDoorAliases[0] = 25
    ExitDoorAliases[1] = 26
    ExitDoorAliases[2] = 27
    ModuleScripts = new String[5]
    ModuleScripts[0] = "Raids:RD01:Enc01:QuestScript"
    ModuleScripts[1] = "Raids:RD01:Enc02:QuestScript"
    ModuleScripts[2] = "Raids:RD01:Enc04:QuestScript"
    ModuleScripts[3] = "Raids:RD01:Enc05:QuestScript"
    ModuleScripts[4] = "Raids:RD01:Enc06:QuestScript"
    SoloGlobalValues = new Float[8]
    SoloGlobalValues[0] = -1.0
    SoloGlobalValues[1] = -1.0
    SoloGlobalValues[2] = -1.0
    SoloGlobalValues[3] = -1.0
    SoloGlobalValues[4] = -1.0
    SoloGlobalValues[5] = -1.0
    SoloGlobalValues[6] = 15.0
    SoloGlobalValues[7] = 40.0
    ModuleCompleteStage = 9000
    ModuleRewardStage = 10000
    CurrentRespawnAlias = 18
    Enc02ExitAlias = 28
    Enc02ExitFXAlias = 37
    MaxModuleAliasID = 64
    LegendaryRewardRank = 3
    DrifterKeycardEncounter = 4
    XPScale = 0.25
    RewardsTitle = "Gleaming Depths"
    ApplyRaidSettings()
EndFunction

Function ApplyRaidSettings()
    If !B21:B21_TFA_RaidNative.IsAvailable()
        Return
    EndIf
    Float scale = B21:B21_TFA_RaidNative.GetRaidSetting("XPScale")
    If scale > 0.0
        XPScale = scale
    EndIf
EndFunction
; ===== end of the RD01 table =====

Int ActiveIndex = -1
Bool Suspended = False
Bool Exiting = False
Bool Busy = False
Bool EncounterStarting = False
Int RunId = 0
Int RunCount = 0
Float LastCompletedGameDay = 0.0
Bool[] RewardGranted
Bool SoloApplied = False
Float[] SoloOriginals
ObjectReference[] SnapshotRefs
Bool[] SnapshotDisabled
Int SnapshotIndex = -1
Int ReceiptIndex = -1
Bool ReceiptShown = True
Form[] ReceiptItems
Int[] ReceiptCounts
Int ReceiptXP = 0
Int ReceiptCaps = 0

Event OnQuestInit()
    LoadSpecTable()
    RegisterPlayerEvents()
EndEvent

Event Actor.OnPlayerLoadGame(Actor akSender)
    LoadSpecTable()
    RegisterPlayerEvents()
    ReconcileAfterLoad()
EndEvent

; ---------------------------------------------------------------- map entry

Function SelectFromMap(Int aiChoice)
    If (aiChoice != 0 && aiChoice != 1) || Busy
        Return
    EndIf
    If StartStages == None
        LoadSpecTable()
    EndIf
    Busy = True
    If aiChoice == 1
        AbandonRaid()
    ElseIf Master.IsRunning()
        If PlayerInInstance()
            Debug.Notification("You are already in the raid.")
        ElseIf CanTravel()
            ResumeRaid()
        EndIf
    Else
        LaunchRaid(False)
    EndIf
    Busy = False
EndFunction

Bool Function CanTravel()
    If !B21:B21_TFA_RaidNative.IsAvailable()
        Debug.Notification("Raids require the Tales from Appalachia F4SE plugin.")
        Return False
    EndIf
    If B21:B21_TFA_RaidNative.GetRaidSetting("Enabled") == 0.0
        Debug.Notification("Raids are disabled in the Tales settings.")
        Return False
    EndIf
    If Game.GetPlayer().IsInCombat()
        Debug.Notification("You cannot enter the raid while in combat.")
        Return False
    EndIf
    If Expeditions != None && Expeditions.CountRunningRosterQuests() > 0
        Debug.Notification("Finish the active expedition before starting a raid.")
        Return False
    EndIf
    If DailyOps != None && DailyOps.IsActive()
        Debug.Notification("Finish the active Daily Op before starting a raid.")
        Return False
    EndIf
    Return B21:B21_TFA_MissionTravel.Prepare()
EndFunction

Function AbandonRaid()
    If !Master.IsRunning()
        Debug.Notification("No raid is in progress.")
        Return
    EndIf
    If PlayerInInstance()
        If !B21:B21_TFA_MissionTravel.Prepare()
            Return
        EndIf
        ExitRaid()
    Else
        FinishRun(False)
    EndIf
    Debug.Notification("Raid abandoned.")
EndFunction

Function LaunchRaid(Bool abAlreadyInside)
    If !CanTravel()
        If abAlreadyInside
            LeaveInstance()
        EndIf
        Return
    EndIf
    If Master.IsCompleted() || Master.IsStopped() || Master.GetStage() > 0
        ResetAllQuests()
    EndIf
    ApplySoloGlobals()
    StartKeyword.SendStoryEventAndWait()
    WaitStarted(Master)
    If !Master.IsRunning()
        Debug.Trace("[B21 Raids] RD01 master did not start (starting=" + Master.IsStarting() + "); aliases filled: " + DescribeAliases(Master, 38), 2)
        RestoreSoloGlobals()
        Debug.Notification("The raid could not be started.")
        If abAlreadyInside
            LeaveInstance()
        EndIf
        Return
    EndIf
    RunId += 1
    RewardGranted = new Bool[5]
    ActiveIndex = -1
    ReceiptIndex = -1
    ReceiptShown = True
    Suspended = False
    RegisterRaidEvents()
    B21:B21_TFA_RaidNative.BeginRaid(Master, InstanceLocation, ExitMarker)
    If !abAlreadyInside
        EnterInstance()
    EndIf
EndFunction

Function ResumeRaid()
    Suspended = False
    RegisterRaidEvents()
    B21:B21_TFA_RaidNative.BeginRaid(Master, InstanceLocation, ExitMarker)
    EnterInstance()
EndFunction

Function EnterInstance()
    Actor player = Game.GetPlayer()
    If B21:B21_TFA_RaidNative.TeleportToDoorArrival(ExteriorDoor)
        Return
    EndIf
    ; Never MoveTo the interior AutoloadDoor 79906D: it bounces the player straight back out.
    B21:B21_TFA_TeamNative.ExpectArrival()
    player.MoveTo(ExitMarker)
    ExteriorDoor.Activate(player)
EndFunction

Function LeaveInstance()
    B21:B21_TFA_TeamNative.ExpectArrival()
    Game.GetPlayer().MoveTo(ExitMarker)
EndFunction

; ---------------------------------------------------------------- events

Event Actor.OnLocationChange(Actor akSender, Location akOldLoc, Location akNewLoc)
    If akSender != Game.GetPlayer() || Exiting
        Return
    EndIf
    Bool wasInside = IsInstance(akOldLoc)
    Bool nowInside = IsInstance(akNewLoc)
    If nowInside && !wasInside
        If !Master.IsRunning()
            ; Walked through the fissure door with no raid running.
            If !Busy
                Busy = True
                LaunchRaid(True)
                Busy = False
            EndIf
        ElseIf Suspended
            Suspended = False
            RegisterRaidEvents()
            B21:B21_TFA_RaidNative.BeginRaid(Master, InstanceLocation, ExitMarker)
        EndIf
    ElseIf wasInside && !nowInside && Master.IsRunning()
        SuspendRaid()
    EndIf
EndEvent

Event Quest.OnStageSet(Quest akSender, Int auiStageID, Int auiItemID)
    If akSender == Master
        Int started = StartStages.Find(auiStageID)
        If started >= 0
            RequestEncounter(started)
        EndIf
        Return
    EndIf
    Int index = EncounterQuests.Find(akSender)
    If index < 0 || index != ActiveIndex
        Return
    EndIf
    If auiStageID == ModuleCompleteStage
        CompleteEncounter(index)
    ElseIf auiStageID == FailStages[index]
        ResetEncounter(index)
        ObjectReference checkpoint = Checkpoint(index)
        If checkpoint != None
            B21:B21_TFA_TeamNative.ExpectArrival()
            Game.GetPlayer().MoveTo(checkpoint)
        EndIf
        Debug.Notification("Encounter failed. Use the start button to try again.")
    EndIf
EndEvent

Event ObjectReference.OnActivate(ObjectReference akSender, ObjectReference akActionRef)
    If akActionRef != Game.GetPlayer() && akActionRef != akSender
        Return
    EndIf
    Int index = 0
    While index < StartButtonAliases.Length
        If ButtonRef(index) == akSender
            RequestEncounter(index)
            Return
        EndIf
        index += 1
    EndWhile
EndEvent

; Native: player death inside an active encounter, after recovery at the checkpoint.
Function OnRaidWipe(Quest akModule)
    Int index = EncounterQuests.Find(akModule)
    If index >= 0 && index == ActiveIndex
        ResetEncounter(index)
        Debug.Notification("Encounter failed. Use the start button to try again.")
    EndIf
EndFunction

; Native: the RAID REWARDS menu closed.
Function OnRaidRewardsClosed()
    ReceiptShown = True
    If ReceiptIndex == EncounterQuests.Length - 1 || Master.IsStageDone(OwnerStages[OwnerStages.Length - 1])
        ExitRaid()
    EndIf
EndFunction

; ---------------------------------------------------------------- encounters

Function RequestEncounter(Int aiIndex)
    ; The button's remote event and the master's stage event can arrive during the same latent Start().
    If EncounterStarting
        Return
    EndIf
    EncounterStarting = True
    StartRequestedEncounter(aiIndex)
    EncounterStarting = False
EndFunction

Function StartRequestedEncounter(Int aiIndex)
    If aiIndex < 0 || aiIndex >= EncounterQuests.Length || !Master.IsRunning() || Suspended
        Return
    EndIf
    If ActiveIndex >= 0 && ActiveIndex != aiIndex
        Return
    EndIf
    If Master.IsStageDone(OwnerStages[aiIndex]) || aiIndex > FirstOpenEncounter()
        Return
    EndIf
    Quest module = EncounterQuests[aiIndex]
    If module.IsRunning() || module.IsStarting()
        Return
    EndIf
    If module.GetStage() > 0 || module.IsStopped() || module.IsCompleted()
        ResetEncounter(aiIndex)
    EndIf
    If !Master.IsStageDone(StartStages[aiIndex])
        Master.SetStage(StartStages[aiIndex])
    EndIf
    If !module.Start()
        Debug.Trace("[B21 Raids] module " + aiIndex + " did not start; aliases filled: " + DescribeAliases(module, MaxModuleAliasID), 2)
        Debug.Notification("The encounter could not be started.")
        Return
    EndIf
    If !module.IsRunning()
        Debug.Trace("[B21 Raids] module " + aiIndex + " stopped during startup", 2)
        Return
    EndIf
    RefCollectionAlias players = module.GetAlias(PlayersAliases[aiIndex]) as RefCollectionAlias
    If players != None && players.Find(Game.GetPlayer()) < 0
        players.AddRef(Game.GetPlayer())
    EndIf
    ActiveIndex = aiIndex
    TakeSnapshot(aiIndex)
    RegisterForRemoteEvent(module, "OnStageSet")
    ObjectReference checkpoint = Checkpoint(aiIndex)
    B21:B21_TFA_RaidNative.ActivateEncounter(module, checkpoint)
    B21:B21_TFA_RaidNative.SetCheckpoint(checkpoint)
    Debug.Trace("[B21 Raids] module " + aiIndex + " started; aliases filled: " + DescribeAliases(module, MaxModuleAliasID))
EndFunction

Int Function FirstOpenEncounter()
    Int index = 0
    While index < OwnerStages.Length
        If !Master.IsStageDone(OwnerStages[index])
            Return index
        EndIf
        index += 1
    EndWhile
    Return OwnerStages.Length
EndFunction

Function CompleteEncounter(Int aiIndex)
    Quest module = EncounterQuests[aiIndex]
    B21:B21_TFA_RaidNative.DeactivateEncounter(module)
    ActiveIndex = -1
    If !Master.IsStageDone(OwnerStages[aiIndex])
        Master.SetStage(OwnerStages[aiIndex])
    EndIf
    If RewardGranted == None || RewardGranted[aiIndex]
        Return
    EndIf
    RewardGranted[aiIndex] = True
    ; B21:QuestRewards grants the one-plan trophy list at this stage; skip it once the recipe is known.
    Book trophy = TrophyPlans[aiIndex]
    Bool grantTrophy = trophy == None || !B21:B21_TFA_RaidNative.IsPlanKnown(trophy)
    If grantTrophy
        module.SetStage(ModuleRewardStage)
    EndIf
    GrantEncounterRewards(aiIndex)
    If grantTrophy && trophy != None
        ReceiptItems.Add(trophy)
        ReceiptCounts.Add(1)
    EndIf
    Actor player = Game.GetPlayer()
    If aiIndex == DrifterKeycardEncounter && DrifterKeycard != None && player.GetItemCount(DrifterKeycard) == 0
        player.AddItem(DrifterKeycard, 1, True)
        ReceiptItems.Add(DrifterKeycard)
        ReceiptCounts.Add(1)
    EndIf
    ShowReceipt()
EndFunction

Function GrantEncounterRewards(Int aiIndex)
    Actor player = Game.GetPlayer()
    ApplyRaidSettings()
    Form[] items = B21:B21_TFA_RaidNative.GrantLeveledRewards(RewardLists[aiIndex], 1)
    Int[] counts = B21:B21_TFA_RaidNative.LastGrantCounts()
    If items == None
        items = new Form[0]
    EndIf
    If counts == None || counts.Length != items.Length
        counts = new Int[0]
        Int i = 0
        While i < items.Length
            counts.Add(1)
            i += 1
        EndWhile
    EndIf
    Int xp = (XPGlobals[aiIndex].GetValue() * XPScale) as Int
    Int capsCount = CapsGlobals[aiIndex].GetValueInt()
    If xp > 0
        Game.RewardPlayerXP(xp)
    EndIf
    If capsCount > 0
        player.AddItem(Caps, capsCount, True)
    EndIf
    If player.GetValue(RewardPending) == 0
        player.SetValue(RewardPending, LegendaryRewardRank)
    EndIf
    B21_TFA_LegendaryStarsNative.RequestQuestReward(RewardPending)
    ReceiptIndex = aiIndex
    ReceiptItems = items
    ReceiptCounts = counts
    ReceiptXP = xp
    ReceiptCaps = capsCount
    ReceiptShown = False
EndFunction

Function ShowReceipt()
    If ReceiptIndex < 0 || ReceiptShown
        Return
    EndIf
    String title = RewardsTitle + ": " + Fusion:Form.GetName(EncounterQuests[ReceiptIndex])
    ; The native can't take a None array, and an empty receipt may come back from a save as one.
    Form[] items = ReceiptItems
    If !items
        items = new Form[0]
    EndIf
    Int[] counts = ReceiptCounts
    If !counts
        counts = new Int[0]
    EndIf
    If !B21:B21_TFA_RaidNative.ShowRewards(title, items, counts, ReceiptXP, ReceiptCaps, 0)
        Debug.Notification("Raid rewards: " + ReceiptXP + " XP, " + ReceiptCaps + " caps, " + ReceiptItems.Length + " items.")
        OnRaidRewardsClosed()
    EndIf
EndFunction

; Retry within a run.
Function ResetEncounter(Int aiIndex)
    Quest module = EncounterQuests[aiIndex]
    B21:B21_TFA_RaidNative.DeactivateEncounter(module)
    UnregisterForRemoteEvent(module, "OnStageSet")
    If module.IsRunning()
        ScriptObject encounter = module.CastAs(ModuleScripts[aiIndex])
        If encounter != None
            encounter.CallFunction("CleanupSpawned", new Var[0])
        EndIf
        ScriptObject doors = module.CastAs("Raids:EncounterDoor")
        If doors != None
            doors.CallFunction("Unseal", new Var[0])
        EndIf
    EndIf
    Actor[] actors = ModuleActors(module)
    module.Stop()
    WaitStopped(module)
    Int i = 0
    While i < actors.Length
        actors[i].Reset()
        i += 1
    EndWhile
    If SnapshotIndex == aiIndex
        RestoreSnapshot()
    EndIf
    module.Reset()
    If ActiveIndex == aiIndex
        ActiveIndex = -1
    EndIf
EndFunction

Actor[] Function ModuleActors(Quest akModule)
    Actor[] actors = new Actor[0]
    Int aliasID = 0
    While aliasID < MaxModuleAliasID
        Alias found = akModule.GetAlias(aliasID)
        ReferenceAlias single = found as ReferenceAlias
        RefCollectionAlias many = found as RefCollectionAlias
        If single != None
            AddActor(actors, single.GetActorReference())
        ElseIf many != None
            Int i = 0
            While i < many.GetCount()
                AddActor(actors, many.GetAt(i) as Actor)
                i += 1
            EndWhile
        EndIf
        aliasID += 1
    EndWhile
    Return actors
EndFunction

Function AddActor(Actor[] akActors, Actor akActor)
    If akActor != None && akActor != Game.GetPlayer() && akActors.Length < 128 && akActors.Find(akActor) < 0
        akActors.Add(akActor)
    EndIf
EndFunction

Function TakeSnapshot(Int aiIndex)
    SnapshotIndex = aiIndex
    SnapshotRefs = new ObjectReference[0]
    SnapshotDisabled = new Bool[0]
    Quest module = EncounterQuests[aiIndex]
    Int aliasID = 0
    While aliasID < MaxModuleAliasID
        Alias found = module.GetAlias(aliasID)
        ReferenceAlias single = found as ReferenceAlias
        RefCollectionAlias many = found as RefCollectionAlias
        If single != None
            SnapshotRef(single.GetReference())
        ElseIf many != None
            Int i = 0
            While i < many.GetCount()
                SnapshotRef(many.GetAt(i))
                i += 1
            EndWhile
        EndIf
        aliasID += 1
    EndWhile
EndFunction

Function SnapshotRef(ObjectReference akRef)
    If akRef == None || akRef as Actor != None || SnapshotRefs.Length >= 128 || SnapshotRefs.Find(akRef) >= 0
        Return
    EndIf
    SnapshotRefs.Add(akRef)
    SnapshotDisabled.Add(akRef.IsDisabled())
EndFunction

Function RestoreSnapshot()
    Int i = 0
    While SnapshotRefs != None && i < SnapshotRefs.Length
        ObjectReference ref = SnapshotRefs[i]
        If ref != None && ref.IsDisabled() != SnapshotDisabled[i]
            If SnapshotDisabled[i]
                ref.Disable()
            Else
                ref.Enable()
            EndIf
        EndIf
        i += 1
    EndWhile
    SnapshotIndex = -1
EndFunction

; ---------------------------------------------------------------- run lifecycle

Function SuspendRaid()
    If ActiveIndex >= 0
        ResetEncounter(ActiveIndex)
    EndIf
    Suspended = True
    B21:B21_TFA_RaidNative.EndRaid()
EndFunction

Function ExitRaid()
    Exiting = True
    Actor player = Game.GetPlayer()
    B21:B21_TFA_TeamNative.ExpectArrival()
    player.MoveTo(ExitMarker)
    FinishRun(Master.IsStageDone(OwnerStages[OwnerStages.Length - 1]))
    Exiting = False
EndFunction

Function FinishRun(Bool abCompleted)
    If ActiveIndex >= 0
        ResetEncounter(ActiveIndex)
    EndIf
    UnregisterRaidEvents()
    ResetAllQuests()
    RestoreSoloGlobals()
    B21:B21_TFA_RaidNative.EndRaid()
    RunCount += 1
    If abCompleted
        LastCompletedGameDay = Utility.GetCurrentGameTime()
    EndIf
    ActiveIndex = -1
    Suspended = False
    ReceiptIndex = -1
    ReceiptShown = True
    ReceiptItems = None
    ReceiptCounts = None
EndFunction

; Full reset of all six quests for replay.
Function ResetAllQuests()
    If Master.IsRunning()
        Int doorIndex = 0
        While doorIndex < ExitDoorAliases.Length
            ObjectReference exitDoor = AliasRef(Master, ExitDoorAliases[doorIndex])
            If exitDoor != None
                exitDoor.SetOpen(False)
                exitDoor.Lock(True)
                exitDoor.SetLockLevel(254)
            EndIf
            doorIndex += 1
        EndWhile
        SetCollectionEnabled(Master.GetAlias(Enc02ExitAlias) as RefCollectionAlias, False)
        SetCollectionEnabled(Master.GetAlias(Enc02ExitFXAlias) as RefCollectionAlias, True)
    EndIf
    Int index = 0
    While index < EncounterQuests.Length
        ResetEncounter(index)
        index += 1
    EndWhile
    Master.Stop()
    WaitStopped(Master)
    Master.Reset()
EndFunction

Function SetCollectionEnabled(RefCollectionAlias akRefs, Bool abEnabled)
    If akRefs == None
        Return
    EndIf
    Int i = 0
    While i < akRefs.GetCount()
        ObjectReference ref = akRefs.GetAt(i)
        If ref != None && abEnabled
            ref.Enable()
        ElseIf ref != None
            ref.Disable()
        EndIf
        i += 1
    EndWhile
EndFunction

Function ApplySoloGlobals()
    If SoloApplied
        Return
    EndIf
    SoloOriginals = new Float[0]
    Int i = 0
    While i < SoloGlobals.Length
        Float original = 0.0
        If SoloGlobals[i] != None
            original = SoloGlobals[i].GetValue()
            If i < SoloGlobalValues.Length && SoloGlobalValues[i] >= 0.0
                SoloGlobals[i].SetValue(SoloGlobalValues[i])
            EndIf
        EndIf
        SoloOriginals.Add(original)
        i += 1
    EndWhile
    SoloApplied = True
EndFunction

Function RestoreSoloGlobals()
    If !SoloApplied
        Return
    EndIf
    Int i = 0
    While i < SoloGlobals.Length && i < SoloOriginals.Length
        If SoloGlobals[i] != None && i < SoloGlobalValues.Length && SoloGlobalValues[i] >= 0.0
            SoloGlobals[i].SetValue(SoloOriginals[i])
        EndIf
        i += 1
    EndWhile
    SoloApplied = False
EndFunction

Function ReconcileAfterLoad()
    If !Master.IsRunning()
        Return
    EndIf
    RegisterRaidEvents()
    If !PlayerInInstance()
        Suspended = True
        Return
    EndIf
    Suspended = False
    B21:B21_TFA_RaidNative.BeginRaid(Master, InstanceLocation, ExitMarker)
    If ActiveIndex >= 0
        Quest module = EncounterQuests[ActiveIndex]
        If module.IsRunning() && Master.IsStageDone(StartStages[ActiveIndex])
            ObjectReference checkpoint = Checkpoint(ActiveIndex)
            B21:B21_TFA_RaidNative.ActivateEncounter(module, checkpoint)
            B21:B21_TFA_RaidNative.SetCheckpoint(checkpoint)
        Else
            ResetEncounter(ActiveIndex)
        EndIf
    EndIf
    ShowReceipt()
EndFunction

; ---------------------------------------------------------------- helpers

Function RegisterPlayerEvents()
    Actor player = Game.GetPlayer()
    RegisterForRemoteEvent(player, "OnPlayerLoadGame")
    RegisterForRemoteEvent(player, "OnLocationChange")
EndFunction

Function RegisterRaidEvents()
    RegisterForRemoteEvent(Master, "OnStageSet")
    Int index = 0
    While index < StartButtonAliases.Length
        ObjectReference button = ButtonRef(index)
        If button != None
            RegisterForRemoteEvent(button, "OnActivate")
        EndIf
        If index == ActiveIndex
            RegisterForRemoteEvent(EncounterQuests[index], "OnStageSet")
        EndIf
        index += 1
    EndWhile
EndFunction

Function UnregisterRaidEvents()
    UnregisterForAllRemoteEvents()
    RegisterPlayerEvents()
EndFunction

ObjectReference Function ButtonRef(Int aiIndex)
    Return AliasRef(Master, StartButtonAliases[aiIndex])
EndFunction

ObjectReference Function Checkpoint(Int aiIndex)
    ObjectReference current = AliasRef(Master, CurrentRespawnAlias)
    If current != None
        Return current
    EndIf
    RefCollectionAlias markers = Master.GetAlias(RespawnAliases[aiIndex]) as RefCollectionAlias
    If markers != None && markers.GetCount() > 0
        Return markers.GetAt(0)
    EndIf
    Return None
EndFunction

ObjectReference Function AliasRef(Quest akQuest, Int aiAliasID)
    ReferenceAlias found = akQuest.GetAlias(aiAliasID) as ReferenceAlias
    If found == None
        Return None
    EndIf
    Return found.GetReference()
EndFunction

; SendStoryEventAndWait returns once the aliases fill, but the instance's temporary refs are
; promoted asynchronously and the quest reports IsRunning() False until that finishes.
Function WaitStarted(Quest akQuest)
    Int attempts = 0
    While akQuest.IsStarting() && attempts < 100
        Utility.WaitMenuMode(0.1)
        attempts += 1
    EndWhile
EndFunction

Function WaitStopped(Quest akQuest)
    Int attempts = 0
    While (akQuest.IsRunning() || akQuest.IsStopping()) && attempts < 50
        Utility.WaitMenuMode(0.1)
        attempts += 1
    EndWhile
EndFunction

Bool Function PlayerInInstance()
    Return IsInstance(Game.GetPlayer().GetCurrentLocation())
EndFunction

Bool Function IsInstance(Location akLocation)
    Return akLocation != None && (akLocation == InstanceLocation || InstanceLocation.IsChild(akLocation))
EndFunction

String Function DescribeAliases(Quest akQuest, Int aiCount)
    String text = ""
    Int aliasID = 0
    While aliasID < aiCount
        Alias found = akQuest.GetAlias(aliasID)
        ReferenceAlias single = found as ReferenceAlias
        RefCollectionAlias many = found as RefCollectionAlias
        If single != None && single.GetReference() == None
            text += " " + aliasID + ":empty"
        ElseIf many != None && many.GetCount() == 0
            text += " " + aliasID + ":empty"
        EndIf
        aliasID += 1
    EndWhile
    Return text
EndFunction
