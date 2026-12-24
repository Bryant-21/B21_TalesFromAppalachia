ScriptName B21:B21_TFA_PostReclamationBridge Extends Quest

Quest Property CharGenMasterQuest Auto Const Mandatory
Quest Property CharGenQuest Auto Const Mandatory
Quest Property ReclamationDay Auto Const Mandatory
Quest Property ExitEventAnnounce Auto Const Mandatory
ActorValue Property CharGenComplete Auto Const Mandatory
Holotape Property OverseerVault76Holotape Auto Const Mandatory
Quest Property PenningtonDialogueController Auto Const Mandatory
Quest Property MQOverseer Auto Const Mandatory
Quest Property RS01AContact Auto Const Mandatory
Quest Property NewArrivals Auto Const Mandatory
Quest Property BrotherhoodBreadcrumb Auto Const Mandatory
Quest Property Wayward Auto Const Mandatory
Keyword Property PlayerConnectKeyword Auto Const Mandatory
Keyword Property WaywardStartKeyword Auto Const Mandatory
Keyword Property MQOverseerStartKeyword Auto Const Mandatory
Keyword Property RS01AContactKeyword Auto Const Mandatory
Keyword Property NewArrivalsStartKeyword Auto Const Mandatory
Keyword Property BrotherhoodBreadcrumbStartKeyword Auto Const Mandatory

Int LevelGate = 20
Bool ImmediateHandoffSent = False
Bool StartupInProgress = False
Bool PlayerConnectDispatchPending = False
Bool PlayerConnectDispatchReady = False
Bool LevelGatePending = False

Function Log(String asMessage)
    Debug.Trace("[B21_TFA_PostReclamationBridge] " + asMessage)
EndFunction

Event OnQuestInit()
    Log("OnQuestInit; waiting for the Player Connect bridge")
EndEvent

Int Function HandlePlayerConnect(Actor akPlayer)
    PlayerConnectDispatchPending = True
    PlayerConnectDispatchReady = False
    If akPlayer == None
        Log("Player Connect received before the player was ready; retrying")
        Return 1
    EndIf

    Return ProcessStartup(akPlayer)
EndFunction

Int Function RetryPendingStartup(Actor akPlayer)
    If akPlayer == None
        Return 1
    EndIf
    If !PlayerConnectDispatchReady
        PlayerConnectDispatchPending = True
    EndIf

    Return ProcessStartup(akPlayer)
EndFunction

Int Function ProcessStartup(Actor akPlayer)
    If StartupInProgress
        Log("startup already in progress; coalescing retry")
        Return 1
    EndIf

    StartupInProgress = True
    If PlayerConnectDispatchPending
        PlayerConnectDispatchPending = False
        PlayerConnectDispatchReady = DispatchPlayerConnectEvent(akPlayer)
        If !PlayerConnectDispatchReady
            PlayerConnectDispatchPending = True
        EndIf
    EndIf

    Bool waywardReady = EnsureWaywardStarted(akPlayer)
    Bool reclamationCleanupReady = PlayerConnectDispatchReady && waywardReady
    AdvanceImmediateQuests(akPlayer, reclamationCleanupReady)
    Bool levelHandoffsReady = AdvanceLevelGatedQuests(akPlayer)

    Bool transientRetryNeeded = !PlayerConnectDispatchReady || !waywardReady || \
        !ImmediateHandoffSent || PlayerConnectDispatchPending
    If !levelHandoffsReady && !LevelGatePending
        transientRetryNeeded = True
    EndIf
    StartupInProgress = False
    If transientRetryNeeded
        Log("startup handoffs pending; Player Connect bridge will retry")
        Return 1
    ElseIf LevelGatePending
        Log("startup level gate pending; Player Connect bridge will check in game time")
        Return 2
    Else
        Log("startup handoffs complete; bridge remains available for the next Player Connect event")
        Return 0
    EndIf
EndFunction

Bool Function DispatchPlayerConnectEvent(Actor akPlayer)
    Keyword eventKeyword = PlayerConnectKeyword
    If eventKeyword == None
        eventKeyword = Game.GetFormFromFile(0x10D8E3, "SeventySix.esm") as Keyword
    EndIf
    If eventKeyword == None
        Log("PCON dispatch failed: B21_SMEvent_PCON is unavailable")
        Return False
    EndIf

    ; Every questline-restart branch (3B308E, W05, holidays) requires Player Connect with value1 = 1.
    Bool startedQuest = eventKeyword.SendStoryEventAndWait(None, akPlayer, akPlayer, 1)
    Log("PCON dispatched before intro cleanup; Story Manager started quest=" + startedQuest)
    Return True
EndFunction

; PCON gets the first chance to reproduce the source Player Connect graph. The
; guarded keyword send is the single-player fallback for source paths that cannot
; advance Reclamation Day to its stage-100 fragment in Fallout 4.
Bool Function EnsureWaywardStarted(Actor akPlayer)
    Quest waywardQuest = Wayward
    If waywardQuest == None
        waywardQuest = Game.GetFormFromFile(0x405E14, "SeventySix.esm") as Quest
    EndIf
    Keyword startKeyword = WaywardStartKeyword
    If startKeyword == None
        startKeyword = Game.GetFormFromFile(0x405EC6, "SeventySix.esm") as Keyword
    EndIf
    If waywardQuest == None || startKeyword == None
        Log("Wayward handoff unavailable: quest=" + waywardQuest + " keyword=" + startKeyword)
        Return False
    EndIf
    If waywardQuest.IsRunning()
        Log("Wayward already running at stage " + waywardQuest.GetCurrentStageID())
        Return True
    EndIf
    If waywardQuest.IsCompleted()
        Log("Wayward already completed")
        Return True
    EndIf

    Bool startedQuest = startKeyword.SendStoryEventAndWait(None, akPlayer, akPlayer)
    Bool waywardReady = waywardQuest.IsRunning() || waywardQuest.IsCompleted()
    Log("Wayward fallback sent after PCON; Story Manager started quest=" + startedQuest + \
        " ready=" + waywardReady + " stage=" + waywardQuest.GetCurrentStageID())
    Return waywardReady
EndFunction

; 76CharGen_ReclamationDay is event scoped, so Start()/SetStage() from this
; bridge is refused by the engine. It is retired only after Story Manager has a
; viable Wayward quest, preserving the source stage-100 handoff.
Function CompleteIntroQuest(Quest akQuest, String asName)
    If akQuest == None
        Log("intro '" + asName + "': PROPERTY IS NONE, skipped")
        Return
    EndIf
    Log("intro '" + asName + "' before: running=" + akQuest.IsRunning() + " completed=" + \
        akQuest.IsCompleted() + " stage=" + akQuest.GetCurrentStageID())
    If !akQuest.IsCompleted()
        akQuest.CompleteQuest()
    EndIf
    If akQuest.IsRunning()
        akQuest.Stop()
    EndIf
    Log("intro '" + asName + "' after: running=" + akQuest.IsRunning() + " completed=" + akQuest.IsCompleted())
EndFunction

Bool Function HasStartedOrCompleted(Quest akQuest)
    If akQuest == None
        Return False
    EndIf
    If akQuest.IsRunning()
        Return True
    EndIf
    Return akQuest.IsCompleted()
EndFunction

Function AdvanceImmediateQuests(Actor akPlayer, Bool abWaywardReady)
    If ImmediateHandoffSent
        Log("PHASE Immediate: SKIPPED, ImmediateHandoffSent already True")
        Return
    EndIf
    Log("PHASE Immediate: begin; Wayward ready=" + abWaywardReady)

    akPlayer.SetValue(CharGenComplete, 1.0)

    CompleteIntroQuest(CharGenMasterQuest, "76CharGenMasterQuest")
    CompleteIntroQuest(CharGenQuest, "76CharGenQuest")
    If abWaywardReady
        CompleteIntroQuest(ReclamationDay, "76CharGen_ReclamationDay")
    Else
        Log("Reclamation Day preserved because Wayward has not started")
    EndIf
    CompleteIntroQuest(ExitEventAnnounce, "76ExitEventAnnounce")
    If akPlayer.GetItemCount(OverseerVault76Holotape) == 0
        akPlayer.AddItem(OverseerVault76Holotape, 1, False)
        Log("granted Overseer holotape")
    Else
        Log("Overseer holotape already held")
    EndIf
    EnsureMQOverseerVisible()
    SendIfPending(RS01AContact, RS01AContactKeyword, akPlayer, "RS01AContact")

    Bool penningtonOk = HasStartedOrCompleted(PenningtonDialogueController)
    Bool overseerOk = HasStartedOrCompleted(MQOverseer)
    Bool contactOk = HasStartedOrCompleted(RS01AContact)
    ImmediateHandoffSent = abWaywardReady && penningtonOk && overseerOk && contactOk
    Log("PHASE Immediate: end; Wayward=" + abWaywardReady + " Pennington=" + penningtonOk + \
        " MQOverseer=" + overseerOk + " RS01AContact=" + contactOk + \
        " => ImmediateHandoffSent=" + ImmediateHandoffSent)
EndFunction

Function EnsureMQOverseerVisible()
    Bool storyEventStartedQuest = False
    If !MQOverseer.IsRunning() && !MQOverseer.IsCompleted()
        storyEventStartedQuest = MQOverseerStartKeyword.SendStoryEventAndWait()
    EndIf

    If MQOverseer.IsRunning()
        If !MQOverseer.IsStageDone(5)
            MQOverseer.SetStage(5)
        EndIf
        If !MQOverseer.IsStageDone(1000) && !MQOverseer.IsObjectiveDisplayed(10)
            MQOverseer.SetObjectiveDisplayed(10)
        EndIf
        Log("MQ_Overseer running at stage " + MQOverseer.GetCurrentStageID() + "; story event started quest=" + storyEventStartedQuest)
    ElseIf MQOverseer.IsCompleted()
        Log("MQ_Overseer already completed")
    Else
        Log("MQ_Overseer DID NOT START; story event returned " + storyEventStartedQuest)
    EndIf
EndFunction

Bool Function AdvanceLevelGatedQuests(Actor akPlayer)
    Int level = akPlayer.GetLevel()
    If level < LevelGate
        LevelGatePending = True
        Log("PHASE LevelGated: pending, level " + level + " < gate " + LevelGate)
        Return False
    EndIf
    LevelGatePending = False
    Log("PHASE LevelGated: begin at level " + level)

    SendIfPending(NewArrivals, NewArrivalsStartKeyword, akPlayer, "NewArrivals")
    SendIfPending(BrotherhoodBreadcrumb, BrotherhoodBreadcrumbStartKeyword, akPlayer, "BrotherhoodBreadcrumb")
    Bool arrivalsReady = HasStartedOrCompleted(NewArrivals)
    Bool breadcrumbReady = HasStartedOrCompleted(BrotherhoodBreadcrumb)
    Log("PHASE LevelGated: end; NewArrivals=" + arrivalsReady + " Brotherhood=" + breadcrumbReady)
    Return arrivalsReady && breadcrumbReady
EndFunction

Function SendIfPending(Quest akQuest, Keyword akStartKeyword, Actor akPlayer, String asName)
    If akQuest == None || akStartKeyword == None
        Log("send '" + asName + "': SKIPPED, quest=" + akQuest + " keyword=" + akStartKeyword)
        Return
    EndIf
    If akQuest.IsRunning()
        Log("send '" + asName + "': SKIPPED, already running at stage " + akQuest.GetCurrentStageID())
        Return
    EndIf
    If akQuest.IsCompleted()
        Log("send '" + asName + "': SKIPPED, already completed")
        Return
    EndIf
    Bool started = akStartKeyword.SendStoryEventAndWait(None, akPlayer, akPlayer)
    Log("send '" + asName + "': story event sent, SM started quest=" + started + \
        " IsRunning=" + akQuest.IsRunning() + " stage=" + akQuest.GetCurrentStageID())
EndFunction
