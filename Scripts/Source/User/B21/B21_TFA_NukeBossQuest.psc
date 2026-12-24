Scriptname B21:B21_TFA_NukeBossQuest Extends Quest

Bool Property MineEvent Auto Const
ObjectReference Property ImpactMarker Auto Const Mandatory
ObjectReference Property BossSpawn Auto Const Mandatory
ActorBase Property BossBase Auto Const Mandatory
ActorBase Property ReinforcementBase Auto Const Mandatory
ReferenceAlias Property BossAlias Auto Const Mandatory
RefCollectionAlias Property OwnedActors Auto Const Mandatory
RefCollectionAlias Property EventPlayers Auto Const Mandatory
Location Property EventLocation Auto Const Mandatory
GlobalVariable Property EventLength Auto Const Mandatory
GlobalVariable Property Remaining Auto Const Mandatory
GlobalVariable Property PhaseRemaining Auto Const
ReferenceAlias Property ShaftRubble Auto Const
ReferenceAlias[] Property EscapeRubble Auto Const

Actor Boss
Actor[] Adds
Int[] HandledStages
Int Phase = 0
Float ReinforcementClock = 0.0
Float ElapsedPending = 0.0
Bool Starting = False
Bool Finishing = False
Int Generation = 0
Bool Advancing = False
Bool Participated = False
ObjectReference[] ChangedRefs
Bool[] WasDisabled
Bool ShaftWasOpen
Bool[] EscapeWasOpen

Event OnQuestInit()
    RegisterForRemoteEvent(Game.GetPlayer(), "OnPlayerLoadGame")
EndEvent

Event Actor.OnPlayerLoadGame(Actor akSender)
    If Phase > 0
        Int enemyIndex = 0
        While enemyIndex < OwnedActors.GetCount()
            B21:B21_TFA_NukeCombat.Configure(OwnedActors.GetAt(enemyIndex) as Actor, !MineEvent)
            enemyIndex += 1
        EndWhile
        Int objective = 100
        If MineEvent
            objective = 4
            If Phase == 175
                objective = 10
            ElseIf Phase == 200
                objective = 15
            ElseIf Phase >= 800
                objective = 40
            ElseIf Phase >= 205
                objective = 20
            EndIf
        ElseIf Boss == None
            objective = 10
        EndIf
        If !IsObjectiveDisplayed(objective)
            SetObjectiveDisplayed(objective, True, True)
            Debug.Trace("[B21 Nuke Boss] restored missing objective=" + objective + " quest=" + Self)
        EndIf
        SetActive(True)
        UpdateClock()
        Debug.Trace("[B21 Nuke Boss] resumed quest=" + Self + " phase=" + Phase + " remaining=" + Remaining.GetValue())
    EndIf
EndEvent

Bool Function IsEncounterActive()
    Return Phase > 0 || Starting || Finishing
EndFunction

Function BeginEncounter()
    If Starting || Finishing || Phase > 0
        Debug.Trace("[B21 Nuke Boss] duplicate impact ignored quest=" + Self)
        Return
    EndIf
    If !BossBase || !BossSpawn || !ImpactMarker
        Debug.Trace("[B21 Nuke Boss] missing boss bindings quest=" + Self)
        Return
    EndIf
    Starting = True
    If !IsStopped()
        Stop()
    EndIf
    Int polls = 0
    While !IsStopped() && polls < 50
        Utility.Wait(0.1)
        polls += 1
    EndWhile
    If !IsStopped()
        Starting = False
        Return
    EndIf
    Reset()
    Int eventID = 0x3E60D9
    If MineEvent
        eventID = 0x583D15
    EndIf
    Keyword startEvent = Game.GetFormFromFile(eventID, "SeventySix.esm") as Keyword
    Bool selected = startEvent.SendStoryEventAndWait(EventLocation, ImpactMarker, Game.GetPlayer())
    polls = 0
    Int readyPolls = 0
    Bool running = False
    ; Story selection can return before alias promotion and startup stages settle.
    While readyPolls < 2 && (selected || IsStarting()) && polls < 40
        Utility.Wait(0.25)
        polls += 1
        running = IsRunning()
        If running
            readyPolls += 1
        Else
            readyPolls = 0
        EndIf
    EndWhile
    Debug.Trace("[B21 Nuke Boss] Story Manager quest=" + Self + " selected=" + selected + " running=" + running + " readyPolls=" + readyPolls + " polls=" + polls)
    If readyPolls < 2
        Debug.Trace("[B21 Nuke Boss] Story Manager did not start the encounter: " + Self)
        Starting = False
        Return
    EndIf
    HandledStages = new Int[0]
    Adds = new Actor[6]
    ChangedRefs = new ObjectReference[0]
    WasDisabled = new Bool[0]
    Boss = None
    Participated = False
    ReinforcementClock = 30.0
    ElapsedPending = 0.0
    Advancing = False
    Remaining.SetValue(EventLength.GetValue())
    EventPlayers.AddRef(Game.GetPlayer())
    If MineEvent
        ShaftWasOpen = RubbleIsOpen(ShaftRubble)
        SetRubble(ShaftRubble, True)
        EscapeWasOpen = new Bool[EscapeRubble.Length]
        Int i = 0
        While i < EscapeRubble.Length
            EscapeWasOpen[i] = RubbleIsOpen(EscapeRubble[i])
            i += 1
        EndWhile
        Phase = 100
        Progress(100)
    Else
        Phase = 10
        Progress(10)
    EndIf
    SpawnBoss()
    Starting = False
    Debug.Trace("[B21 Nuke Boss] event started quest=" + Self + " remaining=" + Remaining.GetValue())
EndFunction

Function Progress(Int aiStage)
    Debug.Trace("[B21 Nuke Boss] progress quest=" + Self + " stage=" + aiStage + " phase=" + Phase + " handled=" + HandledStages.Length)
    SetStage(aiStage)
    HandleStage(aiStage)
EndFunction

Function HandleStage(Int aiStage)
    If Phase == 0 || HandledStages.Find(aiStage) >= 0
        Return
    EndIf
    If MineEvent && aiStage == 700 && (Boss == None || !Boss.IsDead())
        Return
    EndIf
    HandledStages.Add(aiStage)
    Debug.Trace("[B21 Nuke Boss] stage quest=" + Self + " stage=" + aiStage)
    If !MineEvent
        If aiStage == 10
            B21_NukeZones.AnnounceQuestStart(Self as Quest)
            SetObjectiveDisplayed(10, True, True)
            SetActive(True)
            Debug.Trace("[B21 Nuke Boss] announced quest=" + Self + " objective10=" + IsObjectiveDisplayed(10))
        ElseIf aiStage == 100
            Phase = 100
            SetObjectiveCompleted(10)
            SetObjectiveDisplayed(100, True, True)
        ElseIf aiStage == 950
            SetObjectiveCompleted(100)
            Finish(Participated)
        ElseIf aiStage == 900 || aiStage == 901
            Finish(False)
        ElseIf aiStage == 1000
            Finish(IsCompleted())
        EndIf
        Return
    EndIf
    If aiStage == 100
        PhaseRemaining.SetValue((Game.GetFormFromFile(0x583D1E, "SeventySix.esm") as GlobalVariable).GetValue())
        ChangeRef(Ref(54), False)
        ChangeRef(Ref(69), False)
        ChangeRef(Ref(70), True)
        ChangeRef(Ref(83), True)
        ChangeRef(Ref(24), True)
        ChangeRef(Game.GetFormFromFile(0x5A52AC, "SeventySix.esm") as ObjectReference, True)
        ChangeRef(Game.GetFormFromFile(0x59F729, "SeventySix.esm") as ObjectReference, True)
        B21_NukeZones.AnnounceQuestStart(Self as Quest)
        SetObjectiveDisplayed(4, True, True)
        SetActive(True)
        Debug.Trace("[B21 Nuke Boss] announced quest=" + Self + " objective4=" + IsObjectiveDisplayed(4))
    ElseIf aiStage == 175
        Phase = 175
        SetRubble(ShaftRubble, False)
        SetObjectiveCompleted(4)
        SetObjectiveDisplayed(10, True, True)
    ElseIf aiStage == 200 && Phase < 200
        Phase = 200
        SetObjectiveCompleted(10)
        SetObjectiveDisplayed(15, True, True)
    ElseIf aiStage == 202 || aiStage == 205
        If Boss != None
            Phase = 205
            Boss.RemoveKeyword(Game.GetFormFromFile(0x5B6DBB, "SeventySix.esm") as Keyword)
            Boss.EvaluatePackage()
            Boss.StartCombat(Game.GetPlayer())
            SetObjectiveCompleted(15)
            SetObjectiveDisplayed(20, True, True)
        EndIf
    ElseIf aiStage == 300 || aiStage == 350 || aiStage == 400
        SpawnAdds(4)
    ElseIf aiStage == 700
        If Boss != None && Boss.IsDead()
            SetObjectiveCompleted(20)
            Phase = 800
            PhaseRemaining.SetValue((Game.GetFormFromFile(0x583D1D, "SeventySix.esm") as GlobalVariable).GetValue())
            ChangeRef(Ref(70), False)
            Int i = 0
            While i < EscapeRubble.Length
                SetRubble(EscapeRubble[i], !EscapeWasOpen[i])
                i += 1
            EndWhile
            ChangeRef(Game.GetFormFromFile(0x5B596C, "SeventySix.esm") as ObjectReference, True)
            ChangeRef(Ref(54), True)
            (Game.GetFormFromFile(0x5A52E6, "SeventySix.esm") as Message).Show()
            Progress(800)
        EndIf
    ElseIf aiStage == 800
        SetObjectiveDisplayed(40, True, True)
    ElseIf aiStage == 900
        Finish(True)
    ElseIf aiStage == 9990 || aiStage == 9991
        Finish(False)
    ElseIf aiStage == 10000
        Finish(IsCompleted())
    EndIf
EndFunction

Function Advance(Float afSeconds)
    If Phase == 0 || afSeconds <= 0.0
        Return
    EndIf
    ElapsedPending += afSeconds
    If Advancing || Starting
        Return
    EndIf
    Advancing = True
    Float seconds = ElapsedPending
    ElapsedPending = 0.0
    If !IsRunning()
        Finish(False)
        Advancing = False
        Return
    EndIf
    Actor player = Game.GetPlayer()
    Bool nearby = player.GetParentCell() == BossSpawn.GetParentCell()
    If !MineEvent
        nearby = !player.IsInInterior() && player.GetWorldSpace() == ImpactMarker.GetWorldSpace() && player.GetDistance(ImpactMarker) < 22000.0
    EndIf
    If nearby
        Participated = True
        If Boss == None && Phase < 700
            SpawnBoss()
        EndIf
    EndIf
    If Phase == 800
        PhaseRemaining.SetValue(PhaseRemaining.GetValue() - seconds)
        If PhaseRemaining.GetValue() <= 0.0 || (Participated && !nearby)
            Progress(900)
        EndIf
    Else
        Remaining.SetValue(Remaining.GetValue() - seconds)
        If Boss != None && Boss.IsDead()
            If MineEvent
                Progress(700)
            Else
                Progress(950)
            EndIf
        ElseIf Remaining.GetValue() <= 0.0
            If MineEvent
                Progress(9990)
            Else
                Progress(900)
            EndIf
        ElseIf MineEvent && Phase == 100
            PhaseRemaining.SetValue(PhaseRemaining.GetValue() - seconds)
            If PhaseRemaining.GetValue() <= 0.0
                Progress(175)
            EndIf
        ElseIf MineEvent && nearby && Phase == 175 && player.GetPositionZ() < Ref(5).GetPositionZ() + 600.0
            Progress(200)
        ElseIf MineEvent && nearby && Phase == 200 && Boss != None && player.GetDistance(Boss) < 2500.0
            Progress(205)
        ElseIf nearby && Boss != None && (Phase == 205 || (!MineEvent && Phase == 100))
            Boss.StartCombat(player)
            ReinforcementClock -= seconds
            If ReinforcementClock <= 0.0
                ReinforcementClock = 30.0
                SpawnAdds(2)
            EndIf
            If MineEvent
                Float health = Boss.GetValuePercentage(Game.GetHealthAV())
                If health <= 0.75 && !GetStageDone(300)
                    Progress(300)
                EndIf
                If health <= 0.5 && !GetStageDone(350)
                    Progress(350)
                EndIf
                If health <= 0.25 && !GetStageDone(400)
                    Progress(400)
                EndIf
            EndIf
        EndIf
    EndIf
    UpdateClock()
    Advancing = False
EndFunction

Function SpawnBoss()
    Int epoch = Generation
    Actor enemy = BossSpawn.PlaceAtMe(BossBase, 1, True, True, False) as Actor
    If enemy == None
        Debug.Trace("[B21 Nuke Boss] placement failed quest=" + Self + " marker=" + BossSpawn)
        Return
    EndIf
    If Phase == 0 || Generation != epoch
        enemy.Delete()
        Return
    EndIf
    Boss = enemy
    BossAlias.ForceRefTo(Boss)
    OwnedActors.AddRef(Boss)
    B21:B21_TFA_NukeCombat.Configure(Boss, !MineEvent)
    ; None without B21_Legendary; the boss then has no stars.
    ActorValue stars = B21_TFA_LegendaryStarsNative.GetRankValue()
    If stars != None
        Boss.SetValue(stars, 3)
    EndIf
    Boss.EnableNoWait()
    If !MineEvent
        (GetAlias(34) as RefCollectionAlias).AddRef(Boss)
        Progress(20)
        Progress(100)
    EndIf
    Debug.Trace("[B21 Nuke Boss] boss placed quest=" + Self + " actor=" + Boss + " stars=" + (stars != None))
EndFunction

Function SpawnAdds(Int aiCount)
    Int epoch = Generation
    ActorValue stars = B21_TFA_LegendaryStarsNative.GetRankValue()
    If Boss == None || Boss.IsDead()
        Return
    EndIf
    ObjectReference spawn = BossSpawn
    If !MineEvent
        spawn = Ref(45)
    EndIf
    If spawn == None
        Debug.Trace("[B21 Nuke Boss] reinforcement marker unavailable quest=" + Self)
        Return
    EndIf
    Int i = 0
    While i < Adds.Length && aiCount > 0
        If Adds[i] == None || Adds[i].IsDead()
            If Adds[i] != None
                OwnedActors.RemoveRef(Adds[i])
                Adds[i].Delete()
            EndIf
            Actor enemy = spawn.PlaceAtMe(ReinforcementBase, 1, True, True, False) as Actor
            If Phase == 0 || Generation != epoch
                If enemy != None
                    enemy.Delete()
                EndIf
                Return
            EndIf
            Adds[i] = enemy
            If enemy != None
                OwnedActors.AddRef(enemy)
                B21:B21_TFA_NukeCombat.Configure(enemy, !MineEvent)
                If stars != None
                    enemy.SetValue(stars, -1)
                EndIf
                enemy.EnableNoWait()
                enemy.StartCombat(Game.GetPlayer())
                aiCount -= 1
            EndIf
        EndIf
        i += 1
    EndWhile
EndFunction

Function Finish(Bool abSuccess)
    If Phase == 0
        Return
    EndIf
    Finishing = True
    Generation += 1
    Phase = 0
    Actor player = Game.GetPlayer()
    If MineEvent && player.GetParentCell() == BossSpawn.GetParentCell()
        player.MoveTo(ImpactMarker)
    EndIf
    If MineEvent
        SetRubble(ShaftRubble, ShaftWasOpen)
        Int rubble = 0
        While rubble < EscapeRubble.Length
            SetRubble(EscapeRubble[rubble], EscapeWasOpen[rubble])
            rubble += 1
        EndWhile
    EndIf
    If abSuccess
        CompleteAllObjectives()
        If MineEvent
            SetStage(9000)
        Else
            SetStage(999)
        EndIf
    Else
        FailAllObjectives()
        If MineEvent
            SetStage(9990)
        Else
            SetStage(900)
        EndIf
    EndIf
    Int i = 0
    While ChangedRefs != None && i < ChangedRefs.Length
        If ChangedRefs[i] != None
            If WasDisabled[i]
                ChangedRefs[i].DisableNoWait()
            Else
                ChangedRefs[i].EnableNoWait()
            EndIf
        EndIf
        i += 1
    EndWhile
    i = 0
    While i < OwnedActors.GetCount()
        Actor enemy = OwnedActors.GetAt(i) as Actor
        If enemy != None
            If !enemy.IsDead()
                enemy.DisableNoWait()
            EndIf
            enemy.Delete()
        EndIf
        i += 1
    EndWhile
    OwnedActors.RemoveAll()
    Boss = None
    Remaining.SetValue(0.0)
    If PhaseRemaining != None
        PhaseRemaining.SetValue(0.0)
    EndIf
    Debug.Trace("[B21 Nuke Boss] event finished quest=" + Self + " success=" + abSuccess)
    Stop()
    Finishing = False
EndFunction

ObjectReference Function Ref(Int aiAlias)
    Return (GetAlias(aiAlias) as ReferenceAlias).GetReference()
EndFunction

Function ChangeRef(ObjectReference akRef, Bool abDisabled)
    If akRef == None
        Return
    EndIf
    If ChangedRefs.Find(akRef) < 0
        ChangedRefs.Add(akRef)
        WasDisabled.Add(akRef.IsDisabled())
    EndIf
    If abDisabled
        akRef.DisableNoWait()
    Else
        akRef.EnableNoWait()
    EndIf
EndFunction

Function UpdateClock()
    UpdateCurrentInstanceGlobal(Remaining)
    If PhaseRemaining != None
        UpdateCurrentInstanceGlobal(PhaseRemaining)
    EndIf
EndFunction

Bool Function RubbleIsOpen(ReferenceAlias akAlias)
    Default2StateActivator rubble = akAlias.GetReference() as Default2StateActivator
    Return rubble != None && rubble.isOpen
EndFunction

Function SetRubble(ReferenceAlias akAlias, Bool abOpen)
    Default2StateActivator akRubble = akAlias.GetReference() as Default2StateActivator
    If akRubble == None
        Debug.Trace("[B21 Nuke Boss] rubble script unavailable alias=" + akAlias)
        Return
    EndIf
    akRubble.AllowInterrupt = True
    If akRubble.Is3DLoaded()
        akRubble.SetOpenNoWait(abOpen)
    Else
        akRubble.isOpen = abOpen
    EndIf
EndFunction
