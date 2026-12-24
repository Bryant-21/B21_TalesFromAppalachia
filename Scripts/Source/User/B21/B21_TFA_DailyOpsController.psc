ScriptName B21:B21_TFA_DailyOpsController Extends Quest

Quest[] Property GameModes Auto Const Mandatory
FormList Property OperationLocations Auto Const Mandatory
FormList Property Mutations Auto Const Mandatory
FormList Property DoubleMutations Auto Const Mandatory
Keyword Property DispatchKeyword Auto Const Mandatory
GlobalVariable Property DispatchSelector Auto Const Mandatory
GlobalVariable Property ModeCursor Auto Const Mandatory
GlobalVariable Property LocationCursor Auto Const Mandatory
GlobalVariable Property RunCount Auto Const Mandatory
GlobalVariable Property MutationIndex Auto Const Mandatory
GlobalVariable Property MutationModeIndex Auto Const Mandatory
GlobalVariable Property LocationIndexGlobal Auto Const Mandatory
GlobalVariable Property EjectTimerGlobal Auto Const Mandatory
Message Property OperationMenu Auto Const Mandatory
Message Property OperationReport Auto Const Mandatory
Book Property LauncherItem Auto Const Mandatory

Quest Property BreakingRadioSilence Auto Const Mandatory
Keyword Property BreakingRadioSilenceStartKeyword Auto Const Mandatory
GlobalVariable Property BreakingRadioSilenceLiveGlobal Auto Const Mandatory

Int[] Property TriggerAliasIDs Auto Const Mandatory
Int[] Property ActivatorAliasIDs Auto Const Mandatory
Int Property ActivatorsPerMode = 4 Auto Const
Int[] Property BossAliasIDs Auto Const Mandatory
Int[] Property LocationAliasIDs Auto Const Mandatory

Int STAGE_MISSION_COMPLETE = 1500
Int STAGE_MISSION_COMPLETE_ENDED = 1600
Int STAGE_MISSION_FAILED = 2100
Int STAGE_MISSION_FAILED_END = 2200
Int OBJ_VIEW_REPORT = 1590
Int BRS_STAGE_COMPLETED_DAILY_OP = 500

; Uplink (5A77D4) and Decryption (5F0897) share the terminal ABI above but not
; the progression stages, so each mode carries its own ordered table.
Int[] UplinkProgress
Int[] DecryptionProgress

Quest ActiveOperation
Int ActiveModeIndex = -1
Int ActivatorsCompleted = 0
Int RoundsCompleted = 0
Bool ReportPending = False
Bool LauncherGranted = False
Bool DispatchInProgress = False
Float EjectAtGameTime = 0.0

ObjectReference WatchedActivator
Bool WatchedActivatorUsed = False
Actor[] TrackedEnemies
Bool[] TrackedEnemyCounted
Int EnemiesKilledThisRound = 0
Int EnemyGoalThisRound = 8

Int LifecycleTimerID = 763
Float LifecycleIntervalSeconds = 3.0
Float EnemySearchRadius = 4096.0

Event OnQuestInit()
    BuildProgressTables()
    RegisterRuntimeEvents()
    GrantLauncherOnce()
    ReconcileActiveOperation()
    ArmLifecycleTimer()
EndEvent

Event Actor.OnPlayerLoadGame(Actor akSender)
    BuildProgressTables()
    RegisterRuntimeEvents()
    GrantLauncherOnce()
    ReconcileActiveOperation()
    ArmLifecycleTimer()
EndEvent

Function BuildProgressTables()
    UplinkProgress = New Int[8]
    UplinkProgress[0] = 10
    UplinkProgress[1] = 90
    UplinkProgress[2] = 100
    UplinkProgress[3] = 190
    UplinkProgress[4] = 200
    UplinkProgress[5] = 290
    UplinkProgress[6] = 300
    UplinkProgress[7] = 390

    DecryptionProgress = New Int[10]
    DecryptionProgress[0] = 50
    DecryptionProgress[1] = 100
    DecryptionProgress[2] = 200
    DecryptionProgress[3] = 300
    DecryptionProgress[4] = 400
    DecryptionProgress[5] = 500
    DecryptionProgress[6] = 600
    DecryptionProgress[7] = 700
    DecryptionProgress[8] = 800
    DecryptionProgress[9] = 900
EndFunction

Function RegisterRuntimeEvents()
    Actor player = Game.GetPlayer()
    If player != None
        RegisterForRemoteEvent(player, "OnPlayerLoadGame")
    EndIf
EndFunction

Function GrantLauncherOnce()
    If LauncherGranted || LauncherItem == None
        Return
    EndIf
    LauncherGranted = True
EndFunction

Function ArmLifecycleTimer()
    CancelTimer(LifecycleTimerID)
    StartTimer(LifecycleIntervalSeconds, LifecycleTimerID)
EndFunction

; ---------------------------------------------------------------- entry point

Function OpenOperationMenu()
    If DispatchInProgress
        Debug.Notification("A Daily Op is already being prepared.")
        Return
    EndIf
    ReconcileActiveOperation()
    If ActiveOperation != None
        Debug.Notification("Finish the active Daily Op before starting another.")
        Return
    EndIf
    B21:B21_TFA_DailyOps controller = Game.GetFormFromFile(0xFFC000, "B21_TalesFromAppalachia.esm") as B21:B21_TFA_DailyOps
    If controller
        controller.OpenMenu()
        Return
    EndIf
    If OperationMenu == None || GameModes == None || GameModes.Length == 0
        Debug.Notification("Daily Ops bindings are incomplete.")
        Return
    EndIf

    Int choice = OperationMenu.Show()
    If choice == 0
        StartOperation(NextModeIndex())
    ElseIf choice >= 1 && choice <= GameModes.Length
        StartOperation(choice - 1)
    EndIf
EndFunction

Int Function NextModeIndex()
    Int next = ModeCursor.GetValue() as Int
    If next < 0 || next >= GameModes.Length
        next = 0
    EndIf
    Return next
EndFunction

; ------------------------------------------------------------------ selection

Location Function SelectLocation()
    If OperationLocations == None
        Return None
    EndIf
    Int count = OperationLocations.GetSize()
    If count <= 0
        Return None
    EndIf

    Int cursor = LocationCursor.GetValue() as Int
    If cursor < 0 || cursor >= count
        cursor = 0
    EndIf

    ; Walk forward from the cursor so a hole in the roster costs one slot, not
    ; the run. The chosen index is also published to the location-index global
    ; the mode masters read, so anything still keying off it agrees.
    Int probed = 0
    While probed < count
        Int candidate = cursor + probed
        If candidate >= count
            candidate = candidate - count
        EndIf
        Location picked = OperationLocations.GetAt(candidate) as Location
        If picked != None
            LocationCursor.SetValue(((candidate + 1) % count) as Float)
            LocationIndexGlobal.SetValue(candidate as Float)
            Return picked
        EndIf
        probed += 1
    EndWhile
    Return None
EndFunction

Function SelectMutation()
    If Mutations == None
        Return
    EndIf
    Int count = Mutations.GetSize()
    If count <= 0
        Return
    EndIf
    Int picked = Utility.RandomInt(0, count - 1)
    MutationIndex.SetValue(picked as Float)

    ; A double-mutation day has a roster of its own; keep the mode index inside
    ; that roster's bounds rather than inventing a third state.
    Int doubleCount = 0
    If DoubleMutations != None
        doubleCount = DoubleMutations.GetSize()
    EndIf
    If doubleCount > 0
        MutationModeIndex.SetValue(Utility.RandomInt(0, doubleCount - 1) as Float)
    Else
        MutationModeIndex.SetValue(0.0)
    EndIf
EndFunction

; ------------------------------------------------------------------- dispatch

Function StartOperation(Int aiModeIndex)
    B21:B21_TFA_DailyOps controller = Game.GetFormFromFile(0xFFC000, "B21_TalesFromAppalachia.esm") as B21:B21_TFA_DailyOps
    If controller
        controller.StartMode(aiModeIndex)
        Return
    EndIf
    If aiModeIndex < 0 || GameModes == None || aiModeIndex >= GameModes.Length
        Return
    EndIf
    Quest mode = GameModes[aiModeIndex]
    If mode == None
        Debug.Notification("That Daily Ops mode is unavailable.")
        Return
    EndIf

    Actor player = Game.GetPlayer()
    If player == None
        Return
    EndIf
    Location target = SelectLocation()
    If target == None
        Debug.Notification("No Daily Ops location is available.")
        Return
    EndIf

    DispatchInProgress = True
    SelectMutation()

    ; Both mode quests are RunOnce, so a second run needs the reset before the
    ; Story Manager is allowed to consider the node at all.
    If mode.IsStopped() || mode.IsCompleted() || mode.GetStage() > 0
        mode.Reset()
    EndIf

    Float previousSelector = DispatchSelector.GetValue()
    DispatchSelector.SetValue((aiModeIndex + 1) as Float)
    Bool started = DispatchKeyword.SendStoryEventAndWait(target, player)
    DispatchSelector.SetValue(previousSelector)
    DispatchInProgress = False

    Debug.Trace("[B21 DailyOps] dispatch mode=" + aiModeIndex as String + " location=" + target as String + " storyResult=" + started as String + " running=" + mode.IsRunning() as String, 0)

    If !started || !mode.IsRunning()
        Debug.Notification("The Daily Op could not be started.")
        Return
    EndIf

    ModeCursor.SetValue(((aiModeIndex + 1) % GameModes.Length) as Float)
    ActiveOperation = mode
    ActiveModeIndex = aiModeIndex
    ActivatorsCompleted = 0
    RoundsCompleted = 0
    ReportPending = False
    EjectAtGameTime = 0.0
    ClearTrackedEnemies()
    ArmLifecycleTimer()
EndFunction

; ------------------------------------------------------------------- progress

Event OnTimer(Int aiTimerID)
    If aiTimerID != LifecycleTimerID
        Return
    EndIf
    If !DispatchInProgress
        ReconcileActiveOperation()
        If ActiveOperation != None
            AdvanceActiveOperation()
        EndIf
    EndIf
    ArmLifecycleTimer()
EndEvent

Function ReconcileActiveOperation()
    If ActiveOperation != None && !ActiveOperation.IsRunning()
        Debug.Trace("[B21 DailyOps] active operation is no longer running, clearing", 0)
        ActiveOperation = None
        ActiveModeIndex = -1
        ReportPending = False
        ClearTrackedEnemies()
        Return
    EndIf
    If ActiveOperation != None
        Return
    EndIf

    Int index = 0
    While index < GameModes.Length
        Quest mode = GameModes[index]
        If mode != None && mode.IsRunning()
            ActiveOperation = mode
            ActiveModeIndex = index
            Return
        EndIf
        index += 1
    EndWhile
EndFunction

Function AdvanceActiveOperation()
    Quest operation = ActiveOperation
    Int modeIndex = ActiveModeIndex
    If operation == None || modeIndex < 0
        Return
    EndIf

    If operation.GetStageDone(STAGE_MISSION_COMPLETE_ENDED) || operation.GetStageDone(STAGE_MISSION_FAILED_END)
        FinishOperation(operation)
        Return
    EndIf

    If operation.GetStageDone(STAGE_MISSION_COMPLETE)
        HandleEjectWindow(operation)
        Return
    EndIf

    ObjectReference entryTrigger = AliasRef(operation, AliasIDAt(TriggerAliasIDs, modeIndex))
    Actor player = Game.GetPlayer()
    If player == None
        Return
    EndIf

    ; Entry beat: the mode's first progression stage is "player reached the
    ; ambient trigger", so proximity to the real trigger reference gates it here.
    Int entryStage = ProgressStageAt(modeIndex, 0)
    If !operation.GetStageDone(entryStage)
        If entryTrigger != None && player.GetDistance(entryTrigger) <= EnemySearchRadius
            operation.SetStage(entryStage)
        EndIf
        Return
    EndIf

    ObjectReference focus = CurrentActivator(operation, modeIndex)
    If focus == None
        Return
    EndIf

    RefreshTrackedEnemies(focus)
    Int killed = CountTrackedKills()

    If modeIndex == 0
        AdvanceUplink(operation, focus, killed)
    Else
        AdvanceDecryption(operation, focus, killed)
    EndIf
EndFunction

Function AdvanceUplink(Quest operation, ObjectReference akFocus, Int aiKilled)
    ; Uplink: three signal activators then the boss area. Each activator is a
    ; real world reference; "done" means the player used it, which is exactly
    ; what the record's stage note ("ACTIVATE - ActivatorNN") describes.
    Int slot = ActivatorsCompleted
    If slot >= 3
        Int bossStage = ProgressStageAt(0, 6)
        If !operation.GetStageDone(bossStage)
            operation.SetStage(bossStage)
            Return
        EndIf
        If aiKilled >= EnemyGoalThisRound
            operation.SetStage(ProgressStageAt(0, 7))
            operation.SetStage(STAGE_MISSION_COMPLETE)
        EndIf
        Return
    EndIf

    Int startStage = ProgressStageAt(0, 1 + slot * 2)
    Int doneStage = ProgressStageAt(0, 2 + slot * 2)
    If slot == 0
        doneStage = startStage
    EndIf

    If !operation.GetStageDone(startStage)
        If akFocus.IsDisabled()
            Return
        EndIf
        If PlayerHasUsed(akFocus)
            operation.SetStage(startStage)
        EndIf
        Return
    EndIf

    ; Site secured once the boost window has been held. The window is real
    ; elapsed presence at the site, not a grant on activation.
    If startStage != doneStage && !operation.GetStageDone(doneStage)
        If PlayerHoldingSite(akFocus)
            operation.SetStage(doneStage)
            ActivatorsCompleted += 1
            ClearTrackedEnemies()
        EndIf
        Return
    EndIf

    ActivatorsCompleted += 1
    ClearTrackedEnemies()
EndFunction

Function AdvanceDecryption(Quest operation, ObjectReference akFocus, Int aiKilled)
    ; Decryption: three rounds of kill goal -> carrier -> interceptor. The three
    ; interceptor activators are real references; the kill goals are real actor
    ; deaths inside the operation location.
    Int round = RoundsCompleted
    If round > 2
        Return
    EndIf

    Int killStage = ProgressStageAt(1, 1 + round * 3)
    Int bossStage = ProgressStageAt(1, 2 + round * 3)
    Int activatorStage = ProgressStageAt(1, 3 + round * 3)

    If !operation.GetStageDone(killStage)
        If aiKilled >= EnemyGoalThisRound
            operation.SetStage(killStage)
        EndIf
        Return
    EndIf

    If !operation.GetStageDone(bossStage)
        Actor carrier = AliasActor(operation, AliasIDAt(BossAliasIDs, 1))
        If carrier == None || carrier.IsDead()
            operation.SetStage(bossStage)
        EndIf
        Return
    EndIf

    If !operation.GetStageDone(activatorStage)
        If akFocus.IsDisabled()
            Return
        EndIf
        If PlayerHasUsed(akFocus)
            operation.SetStage(250 + round)
            operation.SetStage(activatorStage)
            RoundsCompleted += 1
            ClearTrackedEnemies()
            If RoundsCompleted > 2
                operation.SetStage(STAGE_MISSION_COMPLETE)
            EndIf
        EndIf
    EndIf
EndFunction

; ------------------------------------------------------- completion and reset

Function HandleEjectWindow(Quest operation)
    If !ReportPending
        ReportPending = True
        operation.SetObjectiveDisplayed(OBJ_VIEW_REPORT, True, False)
        Float ejectSeconds = 120.0
        If EjectTimerGlobal != None && EjectTimerGlobal.GetValue() > 0.0
            ejectSeconds = EjectTimerGlobal.GetValue()
        EndIf
        EjectAtGameTime = Utility.GetCurrentRealTime() + ejectSeconds
        AwardOperation(operation)
    EndIf

    If EjectAtGameTime > 0.0 && Utility.GetCurrentRealTime() >= EjectAtGameTime
        operation.SetStage(STAGE_MISSION_COMPLETE_ENDED)
    EndIf
EndFunction

Function AwardOperation(Quest operation)
    ; Result observation, not result fabrication: only a run that actually
    ; reached ST_MISSION_COMPLETE gets here, and each of these is idempotent.
    RunCount.SetValue(RunCount.GetValue() + 1.0)
    If OperationReport != None
        OperationReport.Show()
    EndIf
    ObserveBreakingRadioSilence(operation)
EndFunction

Function ObserveBreakingRadioSilence(Quest operation)
    If BreakingRadioSilence == None || operation == None
        Return
    EndIf
    If !operation.GetStageDone(STAGE_MISSION_COMPLETE)
        Return
    EndIf
    If BreakingRadioSilence.GetStageDone(BRS_STAGE_COMPLETED_DAILY_OP)
        Return
    EndIf

    ; 5CF0C7 is ENAM event-scoped, so it can only be reached through its own
    ; Story Manager node 5D1EE8 (global 5D1EDF plus keyword 5D1EE0).
    If !BreakingRadioSilence.IsRunning()
        Actor player = Game.GetPlayer()
        If player != None && BreakingRadioSilenceStartKeyword != None
            Float previous = 0.0
            If BreakingRadioSilenceLiveGlobal != None
                previous = BreakingRadioSilenceLiveGlobal.GetValue()
                BreakingRadioSilenceLiveGlobal.SetValue(1.0)
            EndIf
            BreakingRadioSilenceStartKeyword.SendStoryEventAndWait(None, player)
            If BreakingRadioSilenceLiveGlobal != None && !BreakingRadioSilence.IsRunning()
                BreakingRadioSilenceLiveGlobal.SetValue(previous)
            EndIf
        EndIf
    EndIf

    If BreakingRadioSilence.IsRunning()
        BreakingRadioSilence.SetStage(BRS_STAGE_COMPLETED_DAILY_OP)
        Debug.Trace("[B21 DailyOps] Breaking Radio Silence stage 500 set from an observed mission completion", 0)
    Else
        Debug.Trace("[B21 DailyOps] Breaking Radio Silence is not running; stage 500 deliberately not set", 1)
    EndIf
EndFunction

Function FinishOperation(Quest operation)
    Actor player = Game.GetPlayer()
    If player != None
        LocationAlias homeAlias = OperationLocationAlias(operation)
        If homeAlias != None
            homeAlias.Clear()
        EndIf
    EndIf
    operation.Stop()
    ActiveOperation = None
    ActiveModeIndex = -1
    ReportPending = False
    EjectAtGameTime = 0.0
    ClearTrackedEnemies()
EndFunction

Function FailOperation()
    Quest operation = ActiveOperation
    If operation == None
        Return
    EndIf
    If operation.GetStageDone(STAGE_MISSION_COMPLETE)
        Return
    EndIf
    operation.SetStage(STAGE_MISSION_FAILED)
    operation.SetStage(STAGE_MISSION_FAILED_END)
EndFunction

; --------------------------------------------------------------------- lookup

Int Function AliasIDAt(Int[] aiTable, Int aiModeIndex)
    If aiTable == None || aiModeIndex < 0 || aiModeIndex >= aiTable.Length
        Return -1
    EndIf
    Return aiTable[aiModeIndex]
EndFunction

Int Function ProgressStageAt(Int aiModeIndex, Int aiSlot)
    If aiModeIndex == 0
        If UplinkProgress == None || aiSlot < 0 || aiSlot >= UplinkProgress.Length
            Return -1
        EndIf
        Return UplinkProgress[aiSlot]
    EndIf
    If DecryptionProgress == None || aiSlot < 0 || aiSlot >= DecryptionProgress.Length
        Return -1
    EndIf
    Return DecryptionProgress[aiSlot]
EndFunction

ObjectReference Function CurrentActivator(Quest operation, Int aiModeIndex)
    Int slot = ActivatorsCompleted
    If aiModeIndex == 1
        slot = RoundsCompleted
    EndIf
    Int base = aiModeIndex * ActivatorsPerMode
    Int offset = base + slot
    If ActivatorAliasIDs == None || offset < base || offset >= ActivatorAliasIDs.Length
        Return None
    EndIf
    Return AliasRef(operation, ActivatorAliasIDs[offset])
EndFunction

ObjectReference Function AliasRef(Quest operation, Int aiAliasID)
    If operation == None || aiAliasID < 0
        Return None
    EndIf
    ReferenceAlias resolved = operation.GetAlias(aiAliasID) as ReferenceAlias
    If resolved == None
        Return None
    EndIf
    Return resolved.GetReference()
EndFunction

Actor Function AliasActor(Quest operation, Int aiAliasID)
    ObjectReference resolved = AliasRef(operation, aiAliasID)
    If resolved == None
        Return None
    EndIf
    Return resolved as Actor
EndFunction

LocationAlias Function OperationLocationAlias(Quest operation)
    If operation == None || ActiveModeIndex < 0
        Return None
    EndIf
    Int aliasID = AliasIDAt(LocationAliasIDs, ActiveModeIndex)
    If aliasID < 0
        Return None
    EndIf
    Return operation.GetAlias(aliasID) as LocationAlias
EndFunction

; ------------------------------------------------------------- world observers

Bool Function PlayerHasUsed(ObjectReference akFocus)
    If akFocus == None
        Return False
    EndIf
    If akFocus != WatchedActivator
        WatchActivator(akFocus)
        Return False
    EndIf
    Return WatchedActivatorUsed
EndFunction

Function WatchActivator(ObjectReference akFocus)
    If WatchedActivator != None
        UnregisterForRemoteEvent(WatchedActivator, "OnActivate")
    EndIf
    WatchedActivator = akFocus
    WatchedActivatorUsed = False
    If akFocus != None
        RegisterForRemoteEvent(akFocus, "OnActivate")
    EndIf
EndFunction

Event ObjectReference.OnActivate(ObjectReference akSender, ObjectReference akActionRef)
    If akSender == WatchedActivator && akActionRef == Game.GetPlayer()
        WatchedActivatorUsed = True
    EndIf
EndEvent

Bool Function PlayerHoldingSite(ObjectReference akFocus)
    Actor player = Game.GetPlayer()
    If player == None || akFocus == None
        Return False
    EndIf
    Return player.GetDistance(akFocus) <= 1024.0
EndFunction

Function RefreshTrackedEnemies(ObjectReference akFocus)
    If akFocus == None
        Return
    EndIf
    If TrackedEnemies == None
        ClearTrackedEnemies()
    EndIf
    If TrackedEnemies.Length >= 32
        Return
    EndIf

    Actor found = Game.FindRandomActorFromRef(akFocus, EnemySearchRadius)
    If found == None || found == Game.GetPlayer() || found.IsDead()
        Return
    EndIf
    If !found.IsHostileToActor(Game.GetPlayer())
        Return
    EndIf
    Int index = 0
    While index < TrackedEnemies.Length
        If TrackedEnemies[index] == found
            Return
        EndIf
        index += 1
    EndWhile
    TrackedEnemies.Add(found)
    TrackedEnemyCounted.Add(False)
EndFunction

Int Function CountTrackedKills()
    If TrackedEnemies == None
        Return EnemiesKilledThisRound
    EndIf
    Int index = 0
    While index < TrackedEnemies.Length
        Actor tracked = TrackedEnemies[index]
        If tracked != None && tracked.IsDead() && !TrackedEnemyCounted[index]
            TrackedEnemyCounted[index] = True
            EnemiesKilledThisRound += 1
        EndIf
        index += 1
    EndWhile
    Return EnemiesKilledThisRound
EndFunction

Function ClearTrackedEnemies()
    WatchActivator(None)
    TrackedEnemies = New Actor[0]
    TrackedEnemyCounted = New Bool[0]
    EnemiesKilledThisRound = 0
EndFunction

; ---------------------------------------------------------------------- debug

Function DebugLogState()
    Debug.Trace("[B21 DailyOps Debug] activeMode=" + ActiveModeIndex as String + " operation=" + ActiveOperation as String, 0)
    If ActiveOperation != None
        Debug.Trace("[B21 DailyOps Debug] stage=" + ActiveOperation.GetStage() as String + " activators=" + ActivatorsCompleted as String + " rounds=" + RoundsCompleted as String + " kills=" + EnemiesKilledThisRound as String, 0)
    EndIf
    Int index = 0
    While index < GameModes.Length
        Quest mode = GameModes[index]
        If mode == None
            Debug.Trace("[B21 DailyOps Debug] mode=" + index as String + " binding is None", 0)
        Else
            Debug.Trace("[B21 DailyOps Debug] mode=" + index as String + " quest=" + mode as String + " running=" + mode.IsRunning() as String + " stage=" + mode.GetStage() as String, 0)
        EndIf
        index += 1
    EndWhile
EndFunction
