ScriptName B21:B21_TFA_NukeLauncher Extends Quest

Quest Property NukeMaster Auto Const Mandatory
Quest Property DeathFromAbove Auto Const Mandatory
WorldSpace Property Appalachia Auto Const Mandatory
GlobalVariable Property BlastRadius Auto Const Mandatory
Form Property TargetMarkerBase Auto Const Mandatory

Bool Selecting = False
ObjectReference TargetMarker
Int SelectionPolls = 0
WorldSpace SelectionWorld

Event OnQuestInit()
    RegisterForRemoteEvent(Game.GetPlayer(), "OnPlayerLoadGame")
EndEvent

Event Actor.OnPlayerLoadGame(Actor akSender)
    If Selecting
        FinishSelection()
    EndIf
EndEvent

Bool Function MapInstalled()
    Var[] args = new Var[1]
    args[0] = "FusionMap"
    Return (Utility.CallGlobalFunction("F4SE", "GetPluginVersion", args) as Int) >= 0
EndFunction

Function SelectTarget()
    If Selecting
        Return
    EndIf
    Actor player = Game.GetPlayer()
    If player.IsInInterior() || player.GetWorldSpace() == None
        Debug.Notification("Launch controls are available outdoors.")
        Return
    EndIf
    If !MapInstalled()
        Debug.Notification("Enable Fusion Map to select a nuclear target.")
        Return
    EndIf
    If DeathFromAbove.IsRunning() && !DeathFromAbove.IsStageDone(100)
        ScriptObject blastScript = DeathFromAbove.CastAs("EN07_FleeBlastQuestScript")
        If blastScript == None || !(blastScript.CallFunction("RecoverUnarmedLocalBlast", new Var[0]) as Bool)
            Debug.Notification("A nuclear strike is already inbound.")
            Return
        EndIf
    EndIf
    If BlastRadius.GetValue() <= 0.0
        Debug.Notification("Nuclear launch data is unavailable.")
        Return
    EndIf

    Selecting = True
    SelectionWorld = player.GetWorldSpace()
    SelectionPolls = 0
    Var[] args = new Var[1]
    args[0] = BlastRadius.GetValue()
    Bool opened = Utility.CallGlobalFunction("FusionMap", "BeginNukeTargetSelection", args) as Bool
    Debug.Trace("[B21 Nuke] BeginNukeTargetSelection=" + opened)
    If !opened
        Selecting = False
        Debug.Notification("Fusion Map could not open nuclear targeting.")
        Return
    EndIf
    StartTimer(0.25, 1)
EndFunction

Event OnTimer(Int aiTimerID)
    If aiTimerID != 1 || !Selecting
        Return
    EndIf
    Int selectionState = Utility.CallGlobalFunction("FusionMap", "GetNukeTargetSelectionState", new Var[0]) as Int
    If selectionState == 2
        LaunchSelectedTarget()
        FinishSelection()
    ElseIf selectionState != 1 || SelectionPolls >= 240
        FinishSelection()
    Else
        SelectionPolls += 1
        StartTimer(0.25, 1)
    EndIf
EndEvent

Function LaunchSelectedTarget()
    Actor player = Game.GetPlayer()
    If player.IsInInterior() || SelectionWorld == None || player.GetWorldSpace() != SelectionWorld
        Debug.Notification("Nuclear targeting canceled: you left the selected worldspace.")
        Return
    EndIf
    If !NukeMaster.IsRunning() && !NukeMaster.Start()
        Debug.Notification("Nuclear launch quest could not start.")
        Return
    EndIf
    ScriptObject launchScript = NukeMaster.CastAs("EN07_NukeMasterScript")
    If launchScript == None
        Debug.Notification("Nuclear launch script is unavailable.")
        Return
    EndIf
    ScriptObject runtime = (Self as Quest).CastAs("B21:B21_TFA_NukeRuntime")
    If runtime == None
        Debug.Notification("Nuclear countdown controller is unavailable.")
        Return
    EndIf
    Int launchID = launchScript.CallFunction("GetAvailableLocalLaunchID", new Var[0]) as Int
    If launchID == -1
        Debug.Notification("All three silos are busy or cooling down.")
        Return
    ElseIf launchID == -2
        Debug.Notification("Nuclear silo data is incomplete.")
        Return
    ElseIf launchID < 3 || launchID > 5
        Debug.Notification("Update the EN07 nuclear launch scripts before testing.")
        Return
    EndIf
    Int siloID = launchID - 3
    Debug.Trace("[B21 Nuke] Selected silo=" + siloID + " launchID=" + launchID)
    Float targetX = Utility.CallGlobalFunction("FusionMap", "GetNukeTargetWorldX", new Var[0]) as Float
    Float targetY = Utility.CallGlobalFunction("FusionMap", "GetNukeTargetWorldY", new Var[0]) as Float
    Int targetWorldID = Utility.CallGlobalFunction("FusionMap", "GetNukeTargetWorldID", new Var[0]) as Int
    WorldSpace targetWorld = Game.GetForm(targetWorldID) as WorldSpace
    If targetWorld == None
        Debug.Notification("Nuclear target region is unavailable. Update Fusion Map.")
        Return
    EndIf
    TargetMarker = player.PlaceAtMe(TargetMarkerBase, 1, True, True)
    If TargetMarker == None
        Debug.Notification("Could not create the nuclear target.")
        Return
    EndIf
    If !B21_NukeZones.MoveTarget(TargetMarker, targetWorld, targetX, targetY, player.GetPositionZ())
        Debug.Notification("Could not place the nuclear target in the selected region.")
        Return
    EndIf

    Var[] args = new Var[4]
    args[0] = siloID
    args[1] = launchID
    args[2] = player
    args[3] = TargetMarker
    If !(runtime.CallFunction("PrepareCountdown", new Var[0]) as Bool)
        Return
    EndIf
    Bool launched = launchScript.CallFunction("BeginLocalLaunch", args) as Bool
    Debug.Trace("[B21 Nuke] target=" + targetX + "," + targetY + " launch=" + launched + " event=" + DeathFromAbove.IsRunning())
    If !launched
        Debug.Notification("Launch aborted. See the Papyrus log for the cause.")
    Else
        Var[] trackingArgs = new Var[3]
        trackingArgs[0] = siloID
        trackingArgs[1] = TargetMarker
        trackingArgs[2] = targetWorld
        runtime.CallFunction("TrackLaunch", trackingArgs)
        TargetMarker = None
    EndIf
EndFunction

Function FinishSelection()
    CancelTimer(1)
    If MapInstalled()
        Utility.CallGlobalFunction("FusionMap", "ResetNukeTargetSelection", new Var[0])
    EndIf
    If TargetMarker != None
        TargetMarker.Delete()
        TargetMarker = None
    EndIf
    Selecting = False
    SelectionWorld = None
EndFunction
