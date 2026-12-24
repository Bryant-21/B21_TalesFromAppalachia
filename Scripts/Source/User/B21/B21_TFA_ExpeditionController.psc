ScriptName B21:B21_TFA_ExpeditionController Extends Quest

Quest[] Property Missions Auto Const Mandatory
ObjectReference[] Property MissionStartAnchors Auto Const Mandatory
Location[] Property MissionLocations Auto Const Mandatory
Quest[] Property HubRandomEncounters Auto Const Mandatory
Quest[] Property StoryQuests Auto Const Mandatory
Keyword[] Property StoryStartKeywords Auto Const Mandatory
Quest Property ACMQ02StageQuest Auto Const Mandatory
Location Property HubLocation Auto Const Mandatory
ObjectReference Property HubEntryTrigger Auto Const Mandatory
ObjectReference Property HubReturnAnchor Auto Const Mandatory
Message Property MissionMenu Auto Const Mandatory
Book Property LauncherItem Auto Const Mandatory

Quest ActiveMission
Int ActiveMissionIndex = -1
Bool ReturnPending = False
Quest ActiveHubEncounter
Int ActiveHubEncounterIndex = -1
Int NextHubEncounterIndex = 0
Float HubReadyAtGameDay = 0.0
Bool LauncherGranted = False
Bool ConflictDetected = False
Quest CompletionMission
Bool CompletionResultsPending = False
Bool CompletionResultsShown = False

Int LifecycleTimerID = 761
Int HubCooldownTimerID = 762
Float LifecycleIntervalSeconds = 2.0
Float HubCooldownGameDays = 1.0

Event OnQuestInit()
    RegisterRuntimeEvents()
    GiveLauncherOnce()
    ReconcileActiveState()
    ArmLifecycleTimer()
    ArmHubCooldown()
EndEvent

Event Actor.OnPlayerLoadGame(Actor akSender)
    If akSender == Game.GetPlayer()
        RegisterRuntimeEvents()
        GiveLauncherOnce()
        ReconcileActiveState()
        ArmLifecycleTimer()
        ArmHubCooldown()
    EndIf
EndEvent

Event Actor.OnLocationChange(Actor akSender, Location akOldLoc, Location akNewLoc)
    If akSender == Game.GetPlayer() && IsHubLocation(akNewLoc)
        TryStartHubEncounter()
    EndIf
EndEvent

Event ObjectReference.OnTriggerEnter(ObjectReference akSender, ObjectReference akActionRef)
    If akSender == HubEntryTrigger && akActionRef == Game.GetPlayer()
        TryStartHubEncounter()
    EndIf
EndEvent

Event OnTimer(Int aiTimerID)
    If aiTimerID != LifecycleTimerID
        Return
    EndIf

    ReconcileActiveState()
    If !ConflictDetected
        ShowCompletionResults()
        If ActiveMission != None && ReturnPending && !ActiveMission.IsRunning()
            CompleteMissionReturn()
        EndIf
        If ActiveHubEncounter != None && !ActiveHubEncounter.IsRunning()
            CompleteHubEncounter()
        EndIf
    EndIf
    ArmLifecycleTimer()
EndEvent

Event OnTimerGameTime(Int aiTimerID)
    If aiTimerID == HubCooldownTimerID
        TryStartHubEncounter()
    EndIf
EndEvent

Function OpenMissionMenu()
    ReconcileActiveState()
    If ConflictDetected
        Debug.Notification("Expedition control is unavailable while multiple expedition quests are active.")
        Return
    EndIf
    If CountRunningRosterQuests() > 0
        Debug.Notification("Finish the active expedition assignment before starting another.")
        Return
    EndIf
    If Missions == None || Missions.Length != 5 || MissionStartAnchors == None || MissionStartAnchors.Length != 5 || MissionMenu == None
        Debug.Notification("Expedition control bindings are incomplete.")
        Return
    EndIf

    If !B21:B21_TFA_MissionTravel.Prepare()
        Return
    EndIf
    Int selectedMission = MissionMenu.Show()
    SelectFromMap(selectedMission)
EndFunction

Function SelectFromMap(Int selectedMission)
    If Missions == None
        Return
    EndIf
    If selectedMission >= 0 && selectedMission < Missions.Length
        LaunchMission(selectedMission)
    ElseIf selectedMission >= Missions.Length && selectedMission < Missions.Length + 5
        LaunchStoryQuest(selectedMission - Missions.Length)
    EndIf
EndFunction

Function LaunchMission(Int aiMissionIndex)
    ReconcileActiveState()
    If ConflictDetected || CountRunningRosterQuests() > 0
        Debug.Notification("Finish the active expedition assignment before starting another.")
        Return
    EndIf
    If aiMissionIndex < 0 || Missions == None || aiMissionIndex >= Missions.Length || MissionStartAnchors == None || aiMissionIndex >= MissionStartAnchors.Length
        Return
    EndIf
    ShowCompletionResults()

    Quest selectedMission = Missions[aiMissionIndex]
    ObjectReference startAnchor = MissionStartAnchors[aiMissionIndex]
    Actor player = Game.GetPlayer()
    If selectedMission == None || startAnchor == None || player == None
        Debug.Notification("The selected expedition is unavailable.")
        Return
    EndIf

    If !B21:B21_TFA_MissionTravel.Prepare()
        Return
    EndIf
    If selectedMission.IsStopped() || selectedMission.IsCompleted() || selectedMission.GetStage() > 0
        selectedMission.Reset()
    EndIf

    Bool startedMission = selectedMission.Start()
    If startedMission && selectedMission.IsRunning()
        ActiveMission = selectedMission
        ActiveMissionIndex = aiMissionIndex
        ReturnPending = True
        CompletionMission = selectedMission
        CompletionResultsPending = True
        CompletionResultsShown = False
        player.MoveTo(startAnchor)
    Else
        Debug.Notification("The selected expedition could not be started.")
    EndIf
EndFunction

Function LaunchStoryQuest(Int aiStoryIndex)
    ReconcileActiveState()
    If ConflictDetected || CountRunningRosterQuests() > 0
        Debug.Notification("Finish the active expedition assignment before starting a story quest.")
        Return
    EndIf
    If aiStoryIndex < 0 || StoryQuests == None || StoryStartKeywords == None || aiStoryIndex >= StoryQuests.Length || aiStoryIndex >= StoryStartKeywords.Length
        Debug.Notification("The selected story quest binding is incomplete.")
        Return
    EndIf

    Quest selectedStoryQuest = StoryQuests[aiStoryIndex]
    Keyword startKeyword = StoryStartKeywords[aiStoryIndex]
    If selectedStoryQuest == None || startKeyword == None
        Debug.Notification("The selected story quest is unavailable.")
        Return
    EndIf
    If selectedStoryQuest.IsRunning()
        Debug.Notification("That story quest is already active.")
        Return
    EndIf
    If selectedStoryQuest.IsCompleted()
        Debug.Notification("That story quest is already complete.")
        Return
    EndIf
    If (aiStoryIndex == 3 || aiStoryIndex == 4) && (ACMQ02StageQuest == None || !ACMQ02StageQuest.IsCompleted())
        Debug.Notification("Complete All the World's a Stage before starting that story quest.")
        Return
    EndIf

    Actor player = Game.GetPlayer()
    If player == None
        Return
    EndIf
    Location storyLocation = player.GetCurrentLocation()
    If storyLocation == None
        storyLocation = HubLocation
    EndIf
    If storyLocation == None
        Debug.Notification("No valid story event location is available.")
        Return
    EndIf

    Bool dispatchedStory = startKeyword.SendStoryEventAndWait(storyLocation, player)
    If !dispatchedStory || !selectedStoryQuest.IsRunning()
        Debug.Notification("The selected story quest could not be started.")
    EndIf
EndFunction

Function RegisterRuntimeEvents()
    Actor player = Game.GetPlayer()
    If player != None
        RegisterForRemoteEvent(player, "OnPlayerLoadGame")
        RegisterForRemoteEvent(player, "OnLocationChange")
    EndIf
    If HubEntryTrigger != None
        RegisterForRemoteEvent(HubEntryTrigger, "OnTriggerEnter")
    EndIf
EndFunction

Function GiveLauncherOnce()
    If LauncherGranted || LauncherItem == None
        Return
    EndIf
    LauncherGranted = True
EndFunction

Function ReconcileActiveState()
    Int runningCount = 0
    Int runningMissionIndex = -1
    Int runningHubIndex = -1

    Int index = 0
    If Missions != None
        While index < Missions.Length
            Quest mission = Missions[index]
            If mission != None && mission.IsRunning()
                runningCount += 1
                runningMissionIndex = index
            EndIf
            index += 1
        EndWhile
    EndIf

    index = 0
    If HubRandomEncounters != None
        While index < HubRandomEncounters.Length
            Quest hubEncounter = HubRandomEncounters[index]
            If hubEncounter != None && hubEncounter.IsRunning()
                runningCount += 1
                runningHubIndex = index
            EndIf
            index += 1
        EndWhile
    EndIf

    ConflictDetected = runningCount > 1
    If ConflictDetected
        Debug.Trace("[B21 Expeditions] conflicting active roster quests count=" + runningCount as String, 2)
        Return
    EndIf

    If runningMissionIndex >= 0
        ActiveMissionIndex = runningMissionIndex
        ActiveMission = Missions[runningMissionIndex]
        ReturnPending = True
        If CompletionMission != ActiveMission
            CompletionMission = ActiveMission
            CompletionResultsPending = True
        ElseIf !ActiveMission.IsStageDone(9000)
            CompletionResultsPending = True
        EndIf
    ElseIf runningHubIndex >= 0
        ActiveHubEncounterIndex = runningHubIndex
        ActiveHubEncounter = HubRandomEncounters[runningHubIndex]
    EndIf
EndFunction

Int Function CountRunningRosterQuests()
    Int runningCount = 0
    Int index = 0
    If Missions != None
        While index < Missions.Length
            Quest mission = Missions[index]
            If mission != None && mission.IsRunning()
                runningCount += 1
            EndIf
            index += 1
        EndWhile
    EndIf

    index = 0
    If HubRandomEncounters != None
        While index < HubRandomEncounters.Length
            Quest hubEncounter = HubRandomEncounters[index]
            If hubEncounter != None && hubEncounter.IsRunning()
                runningCount += 1
            EndIf
            index += 1
        EndWhile
    EndIf
    Return runningCount
EndFunction

Function CompleteMissionReturn()
    Actor player = Game.GetPlayer()
    If player == None
        Return
    EndIf

    Location currentLocation = player.GetCurrentLocation()
    If currentLocation == None
        Return
    EndIf

    Bool shouldReturn = IsMissionLocation(currentLocation)
    If shouldReturn && HubReturnAnchor != None && !B21:B21_TFA_MissionTravel.Prepare()
        Return
    EndIf
    ReturnPending = False
    ActiveMission = None
    ActiveMissionIndex = -1
    If shouldReturn && HubReturnAnchor != None
        player.MoveTo(HubReturnAnchor, 0.0, 128.0, 0.0, False)
    EndIf
EndFunction

Function ShowCompletionResults()
    If !CompletionResultsPending || CompletionMission == None || !CompletionMission.IsStageDone(9000)
        Return
    EndIf
    B21:ExpeditionMissionRewards reward = CompletionMission as B21:ExpeditionMissionRewards
    If reward == None || !reward.HasDeliveredCompletionReward()
        Return
    EndIf
    Int xp = reward.CompletionXP()
    Int stamps = reward.CompletionStamps()
    Int[] states = reward.CompletionOptionalStates()
    If xp <= 0 || stamps <= 0 || states == None || states.Length != 3
        Debug.Trace("[B21 Expeditions] Completion receipt unavailable", 2)
        Return
    EndIf
    CompletionResultsPending = False
    If CompletionResultsShown
        Return
    EndIf
    CompletionResultsShown = True
    B21:B21_TFA_ExpeditionResultsNative.ShowResults(B21:B21_TFA_StampRewards.Title(CompletionMission), B21:B21_TFA_StampRewards.OptionalLabels(CompletionMission), states, xp, stamps)
EndFunction

Function CompleteHubEncounter()
    ActiveHubEncounter = None
    ActiveHubEncounterIndex = -1
    HubReadyAtGameDay = Utility.GetCurrentGameTime() + HubCooldownGameDays
    ArmHubCooldown()
EndFunction

Function TryStartHubEncounter()
    ReconcileActiveState()
    If ConflictDetected || CountRunningRosterQuests() > 0 || !IsPlayerInHub()
        Return
    EndIf
    If HubRandomEncounters == None || HubRandomEncounters.Length == 0
        Return
    EndIf

    Float currentGameDay = Utility.GetCurrentGameTime()
    If currentGameDay < HubReadyAtGameDay
        ArmHubCooldown()
        Return
    EndIf

    If NextHubEncounterIndex < 0 || NextHubEncounterIndex >= HubRandomEncounters.Length
        NextHubEncounterIndex = 0
    EndIf
    Quest selectedEncounter = HubRandomEncounters[NextHubEncounterIndex]
    If selectedEncounter == None
        ConflictDetected = True
        Debug.Trace("[B21 Expeditions] HubRE binding is None index=" + NextHubEncounterIndex as String, 2)
        Return
    EndIf

    If selectedEncounter.IsStopped() || selectedEncounter.IsCompleted() || selectedEncounter.GetStage() > 0
        selectedEncounter.Reset()
    EndIf

    Bool startedEncounter = selectedEncounter.Start()
    If startedEncounter && selectedEncounter.IsRunning()
        ActiveHubEncounter = selectedEncounter
        ActiveHubEncounterIndex = NextHubEncounterIndex
        NextHubEncounterIndex += 1
        If NextHubEncounterIndex >= HubRandomEncounters.Length
            NextHubEncounterIndex = 0
        EndIf
    Else
        HubReadyAtGameDay = currentGameDay + HubCooldownGameDays
        ArmHubCooldown()
        Debug.Trace("[B21 Expeditions] HubRE failed to start index=" + NextHubEncounterIndex as String, 2)
    EndIf
EndFunction

Bool Function IsPlayerInHub()
    Actor player = Game.GetPlayer()
    If player == None
        Return False
    EndIf
    Return IsHubLocation(player.GetCurrentLocation())
EndFunction

Bool Function IsHubLocation(Location akLocation)
    If HubLocation == None || akLocation == None
        Return False
    EndIf
    Return akLocation == HubLocation || HubLocation.IsChild(akLocation)
EndFunction

Bool Function IsMissionLocation(Location akLocation)
    If MissionLocations == None || akLocation == None
        Return False
    EndIf

    Int index = 0
    While index < MissionLocations.Length
        Location missionLocation = MissionLocations[index]
        If missionLocation != None && (missionLocation == akLocation || missionLocation.IsChild(akLocation))
            Return True
        EndIf
        index += 1
    EndWhile
    Return False
EndFunction

Function ArmLifecycleTimer()
    CancelTimer(LifecycleTimerID)
    StartTimer(LifecycleIntervalSeconds, LifecycleTimerID)
EndFunction

Function ArmHubCooldown()
    CancelTimerGameTime(HubCooldownTimerID)
    If ConflictDetected || ActiveHubEncounter != None || !IsPlayerInHub()
        Return
    EndIf

    Float remainingDays = HubReadyAtGameDay - Utility.GetCurrentGameTime()
    If remainingDays <= 0.0
        TryStartHubEncounter()
    Else
        StartTimerGameTime(remainingDays * 24.0, HubCooldownTimerID)
    EndIf
EndFunction
