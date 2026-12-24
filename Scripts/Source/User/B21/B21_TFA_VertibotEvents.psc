ScriptName B21:B21_TFA_VertibotEvents Extends Quest

; Keeps a launch-card vertibot patrol in the air and sends hostile vertibots and supply drops.
; The public-event controller's pacing pulse calls Pulse every
; minute while the player is in Appalachia; B21_TFA_VertibotNative owns the schedule and reads the
; [World] settings. The patrol and the air drop themselves are BACUP's repaired SeventySix scripts,
; reached by name so an older master without them only logs.

ReferenceAlias Property PatrolVertibot Auto Const Mandatory
Quest Property LaunchCardPatrol Auto Const Mandatory
Quest Property GovernmentAirDrop Auto Const Mandatory

Float[] PulseState
Float PatrolSecondsLeft = 0.0

Function Pulse(Actor akPlayer, Float afSeconds)
    If akPlayer == None
        Return
    EndIf
    UpdatePatrol(afSeconds)
    Bool convoyBusy = LaunchCardPatrol.IsRunning()
    Bool patrolBusy = PatrolVertibot.GetReference() != None || convoyBusy
    ; Unset until the first pulse; the native reads all-zero clocks as a fresh schedule.
    If PulseState == None
        PulseState = new Float[4]
    EndIf
    Float[] nextState = B21:B21_TFA_VertibotNative.Pulse(PulseState, afSeconds, patrolBusy, convoyBusy, GovernmentAirDrop.IsRunning())
    If nextState == None || nextState.Length < 4
        Return
    EndIf
    PulseState = nextState
    Int nextAction = nextState[3] as Int
    If nextAction == 1
        StartPatrol(akPlayer)
    ElseIf nextAction == 2
        RequestLaunchCardPatrol()
    ElseIf nextAction == 3
        RequestAirDrop(akPlayer)
    EndIf
EndFunction

Function RequestLaunchCardPatrol()
    ScriptObject patrol = LaunchCardPatrol.CastAs("Nuke_LaunchCardPatrolScript")
    Var started
    If patrol != None
        started = patrol.CallFunction("RequestLocalPatrol", new Var[0])
    EndIf
    Debug.Trace("[B21 Vertibots] launch-card patrol requested; started=" + started, 0)
EndFunction

Function RequestAirDrop(Actor akPlayer)
    ScriptObject drop = GovernmentAirDrop.CastAs("GQ_DropGovtScript")
    Var started
    If drop != None
        Var[] args = new Var[1]
        args[0] = akPlayer.GetCurrentLocation()
        started = drop.CallFunction("RequestLocalAirDrop", args)
    EndIf
    Debug.Trace("[B21 Vertibots] air drop requested; started=" + started, 0)
EndFunction

Function StartPatrol(Actor akPlayer)
    If PatrolVertibot.GetReference() != None || akPlayer.IsInInterior()
        Return
    EndIf
    ; The convoy quest owns the three escorts, cargo release and keycard cleanup.
    RequestLaunchCardPatrol()
EndFunction

; A visible vertibot is never removed. Once it is out of sight it leaves when its time is up; a
; wreck keeps its loot until the cell resets.
Function UpdatePatrol(Float afSeconds)
    Actor vertibot = PatrolVertibot.GetActorReference()
    If vertibot == None
        Return
    EndIf
    PatrolSecondsLeft -= afSeconds
    If vertibot.Is3DLoaded()
        Return
    EndIf
    If vertibot.IsDead()
        PatrolVertibot.Clear()
    ElseIf PatrolSecondsLeft <= 0.0
        PatrolVertibot.Clear()
        vertibot.Delete()
    EndIf
EndFunction
