Scriptname B21:B21_TFA_PublicEventTimers Extends Quest

Struct TimedStage
    Quest EventQuest
    Float Seconds
    Int Objective = -1
    Int StartStage = -1
    Int EndStage
EndStruct

Struct FailureStage
    Quest EventQuest
    Int Stage
EndStruct

TimedStage[] Property Timers Auto Const Mandatory
FailureStage[] Property Failures Auto Const Mandatory

Bool[] Armed

; Converter-attached B21:ObjectiveTimers / B21:QuestTimer own a quest's timers
; once a regenerated SeventySix.esm carries them; this table is the fallback for
; masters that predate them. Resolved per row after each load (0 = unresolved).
Int OwnerUnresolved = 0
Int OwnerTales = 1
Int OwnerConverter = 2
Int[] Owners

; Failure stages release the rotation by stopping the event, but only after the
; event's own failure fragment had a chance to run its cleanup and stop itself.
Int FailureGraceTicks = 30
Int[] FailureTicks

Event OnQuestInit()
    RegisterForRemoteEvent(Game.GetPlayer(), "OnPlayerLoadGame")
    ReconcileTimers()
EndEvent

Event Actor.OnPlayerLoadGame(Actor akSender)
    ; A regenerated master can attach converter timer scripts between sessions.
    Owners = None
    ReconcileTimers()
EndEvent

Function ReconcileTimers()
    If Timers == None
        Return
    EndIf
    If Armed == None || Armed.Length != Timers.Length
        If Armed != None
            Int oldIndex = 0
            While oldIndex < Armed.Length
                CancelTimer(1000 + oldIndex)
                oldIndex += 1
            EndWhile
        EndIf
        Armed = new Bool[Timers.Length]
    EndIf
    If Owners == None || Owners.Length != Timers.Length
        Owners = new Int[Timers.Length]
    EndIf

    Int index = 0
    If Failures != None && (FailureTicks == None || FailureTicks.Length != Failures.Length)
        FailureTicks = new Int[Failures.Length]
    EndIf
    While Failures != None && index < Failures.Length
        FailureStage failureData = Failures[index]
        Quest eventQuest = failureData.EventQuest
        If eventQuest != None && eventQuest.IsRunning() && !eventQuest.IsStopping() && !eventQuest.IsCompleted() && eventQuest.GetStageDone(failureData.Stage)
            FailureTicks[index] = FailureTicks[index] + 1
            If FailureTicks[index] >= FailureGraceTicks
                FailureTicks[index] = 0
                Debug.Trace("[B21 PublicEvent] stopping failed event=" + eventQuest + " stage=" + failureData.Stage)
                eventQuest.Stop()
            EndIf
        Else
            FailureTicks[index] = 0
        EndIf
        index += 1
    EndWhile

    index = 0
    While index < Timers.Length
        If TimerEligible(index)
            ; A countdown armed before the converter timers existed finishes here;
            ; the converter script did not observe that run's start.
            If !Armed[index] && !ConverterOwnsTimer(index)
                Armed[index] = True
                StartTimer(Timers[index].Seconds, 1000 + index)
                Debug.Trace("[B21 PublicEvent] event timer armed quest=" + Timers[index].EventQuest + " objective=" + Timers[index].Objective + " seconds=" + Timers[index].Seconds)
            EndIf
        ElseIf Armed[index]
            CancelTimer(1000 + index)
            Armed[index] = False
        EndIf
        index += 1
    EndWhile
    StartTimer(1.0, 1)
EndFunction

Bool Function ConverterOwnsTimer(Int aiIndex)
    If Owners[aiIndex] == OwnerUnresolved
        TimedStage timerData = Timers[aiIndex]
        String converterScript = "B21:QuestTimer"
        If timerData.Objective >= 0
            converterScript = "B21:ObjectiveTimers"
        EndIf
        Owners[aiIndex] = OwnerTales
        If timerData.EventQuest != None && timerData.EventQuest.CastAs(converterScript) != None
            Owners[aiIndex] = OwnerConverter
            Debug.Trace("[B21 PublicEvent] event timer deferred to " + converterScript + " quest=" + timerData.EventQuest + " objective=" + timerData.Objective + " stage=" + timerData.EndStage)
        EndIf
    EndIf
    Return Owners[aiIndex] == OwnerConverter
EndFunction

Bool Function TimerEligible(Int aiIndex)
    TimedStage timerData = Timers[aiIndex]
    Quest eventQuest = timerData.EventQuest
    If eventQuest == None || !eventQuest.IsRunning() || eventQuest.IsCompleted() || eventQuest.GetStageDone(timerData.EndStage)
        Return False
    EndIf
    ; A scheduled event the player has not reached yet keeps its clocks held.
    B21:B21_TFA_PublicEventController controller = (Self as Quest) as B21:B21_TFA_PublicEventController
    If controller != None && !controller.IsEventProgressAllowed(eventQuest)
        Return False
    EndIf
    If timerData.Objective >= 0
        Return eventQuest.IsObjectiveDisplayed(timerData.Objective) && !eventQuest.IsObjectiveCompleted(timerData.Objective) && !eventQuest.IsObjectiveFailed(timerData.Objective)
    EndIf
    Return timerData.StartStage >= 0 && eventQuest.GetStageDone(timerData.StartStage)
EndFunction

Event OnTimer(Int aiTimerID)
    If aiTimerID == 1
        ReconcileTimers()
        Return
    EndIf
    Int index = aiTimerID - 1000
    If Timers == None || Armed == None || index < 0 || index >= Timers.Length || index >= Armed.Length
        Return
    EndIf
    If Armed[index] && TimerEligible(index)
        TimedStage timerData = Timers[index]
        Debug.Trace("[B21 PublicEvent] event timer expired quest=" + timerData.EventQuest + " objective=" + timerData.Objective + " stage=" + timerData.EndStage)
        timerData.EventQuest.SetStage(timerData.EndStage)
    EndIf
    ReconcileTimers()
EndEvent
