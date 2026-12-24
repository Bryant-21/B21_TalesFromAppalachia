ScriptName B21:B21_TFA_PlayerConnectBridge Extends Quest

Function ReverseGhoul()
    B21:B21_TFA_PlayerGhoulNative.Reverse()
EndFunction

HeadPart[] B21_GhoulOriginalParts
HeadPart[] B21_GhoulAppliedParts
Armor B21_GhoulOriginalSkin
Bool B21_GhoulAppearanceBusy = False

Function WeatheredGhoulAppearance()
    B21:B21_TFA_PlayerGhoulNative.SelectAppearance(1)
EndFunction

Function SmoothGhoulAppearance()
    B21:B21_TFA_PlayerGhoulNative.SelectAppearance(2)
EndFunction

Function OriginalGhoulAppearance()
    B21:B21_TFA_PlayerGhoulNative.SelectAppearance(0)
EndFunction

Function NextGhoulEyes()
    B21:B21_TFA_PlayerGhoulNative.SelectAppearance(-1)
EndFunction

Function ReconcileGhoulAppearance()
    If B21_GhoulAppearanceBusy
        Return
    EndIf
    Int request = B21:B21_TFA_PlayerGhoulNative.AppearanceRequest()
    If request == 0
        Return
    EndIf
    Actor player = Game.GetPlayer()
    If player == None || player.IsDead() || player.IsInPowerArmor() || player.IsInCombat()
        Return
    EndIf
    Bool restore = B21:B21_TFA_PlayerGhoulNative.Appearance() == 0
    HeadPart[] desired = B21:B21_TFA_PlayerGhoulNative.DesiredHeadParts()
    If !restore && desired.Length == 0
        Debug.Trace("[B21_TFA] Ghoul appearance unavailable; retaining current appearance")
        B21:B21_TFA_PlayerGhoulNative.AppearanceComplete(request)
        Return
    EndIf
    B21_GhoulAppearanceBusy = True
    If !restore && B21_GhoulOriginalParts.Length == 0
        B21_GhoulOriginalParts = B21:B21_TFA_PlayerGhoulNative.CurrentHeadParts()
        B21_GhoulOriginalSkin = B21:B21_TFA_PlayerGhoulNative.CurrentSkin()
    EndIf
    Armor skin = B21:B21_TFA_PlayerGhoulNative.GhoulSkin()
    If restore
        skin = B21_GhoulOriginalSkin
    EndIf
    If B21_GhoulOriginalParts.Length > 0 && !B21:B21_TFA_PlayerGhoulNative.ApplySkin(skin, request)
        B21_GhoulAppearanceBusy = False
        Return
    EndIf
    Int i = 0
    While i < B21_GhoulAppliedParts.Length
        player.ChangeHeadPart(B21_GhoulAppliedParts[i], true, true)
        i += 1
    EndWhile
    If restore
        If B21_GhoulOriginalParts.Length > 0
            i = 0
            While i < B21_GhoulOriginalParts.Length
                player.ChangeHeadPart(B21_GhoulOriginalParts[i])
                i += 1
            EndWhile
            B21_GhoulOriginalParts = new HeadPart[0]
            B21_GhoulAppliedParts = new HeadPart[0]
            B21_GhoulOriginalSkin = None
        EndIf
    Else
        i = 0
        While i < desired.Length
            player.ChangeHeadPart(desired[i])
            i += 1
        EndWhile
        B21_GhoulAppliedParts = desired
    EndIf
    B21_GhoulAppearanceBusy = False
    B21:B21_TFA_PlayerGhoulNative.AppearanceComplete(request)
EndFunction

B21:B21_TFA_PostReclamationBridge Property StartupCoordinator Auto Const Mandatory
SFL02_Track_QuestScript Property SFL02TrackQuest Auto Const Mandatory

Int StartupCoordinatorFormID = 0xFFF005
Int InitialConnectTimerID = 1
Int RetryTimerID = 2
Int LevelGateTimerID = 3
Int StartupCompleteStatus = 0
Int TransientRetryStatus = 1
Int LevelGatePendingStatus = 2
Int MQR204QuestFormID = 0x535E55
Int MQR204FreeLouPerkFormID = 0x572651
Int OutOfTimeQuestFormID = 0x01CC2A
Int OutOfTimeLeftVaultStage = 10
Int AlternateStartActiveFormID = 0xFFF151
Int ReclamationDayQuestFormID = 0x0D4D34
Int ReclamationOutsideVaultStage = 100
String TalesPluginName = "B21_TalesFromAppalachia.esm"
String SeventySixPluginName = "SeventySix.esm"
String FalloutPluginName = "Fallout4.esm"
Bool InitialConnectPending = False
Bool ForwardInProgress = False
Bool PlayerLoadRegistered = False
Bool WaitingForFO4Intro = False

Event OnQuestInit()
    Actor player = Game.GetPlayer()
    EnsurePlayerLoadRegistration(player)

    ; This quest's OnQuestInit runs during the new-game load, while the player is
    ; still in the prewar house; nothing from Tales may start until Fallout 4's start is over.
    If IsFO4IntroComplete()
        ScheduleInitialConnect()
    Else
        WaitForFO4Intro()
    EndIf
EndEvent

Event Actor.OnPlayerLoadGame(Actor akSender)
    B21_GhoulAppearanceBusy = False
    InitialConnectPending = False
    ReconcileReclamationSaveLock()
    If IsFO4IntroComplete()
        RequestPlayerConnect(akSender)
    Else
        WaitForFO4Intro()
    EndIf
EndEvent

Event Quest.OnStageSet(Quest akSender, Int auiStageID, Int auiItemID)
    If IsFO4IntroComplete()
        OpenFO4IntroGate()
    EndIf
EndEvent

; Out of Time completed.
Event Quest.OnQuestShutdown(Quest akSender)
    If IsFO4IntroComplete()
        OpenFO4IntroGate()
    EndIf
EndEvent

; The FO76 alternate start finishes MQ101 at once; its intro ends when the player leaves Vault 76. Otherwise Fallout 4's
; start is over at Out of Time stage 10: Vault 111's exit, or the hand-off at the end of another alternate start, which
; also finishes MQ101 at once.
Bool Function IsFO4IntroComplete()
    GlobalVariable alternateStart = Game.GetFormFromFile(AlternateStartActiveFormID, TalesPluginName) as GlobalVariable
    If alternateStart != None && alternateStart.GetValue() > 0.0
        Quest reclamationDay = Game.GetFormFromFile(ReclamationDayQuestFormID, SeventySixPluginName) as Quest
        Return reclamationDay.IsCompleted() || reclamationDay.GetStageDone(ReclamationOutsideVaultStage)
    EndIf
    Quest outOfTime = Game.GetFormFromFile(OutOfTimeQuestFormID, FalloutPluginName) as Quest
    Return outOfTime.IsCompleted() || outOfTime.GetStageDone(OutOfTimeLeftVaultStage)
EndFunction

; Saves made during the Vault 76 start soft-lock on load, so saving stays off until
; Reclamation Day completes. Re-applied on load: the engine flag is not trusted to persist.
Function ReconcileReclamationSaveLock() Global
    GlobalVariable alternateStart = Game.GetFormFromFile(0xFFF151, "B21_TalesFromAppalachia.esm") as GlobalVariable
    Quest reclamationDay = Game.GetFormFromFile(0x0D4D34, "SeventySix.esm") as Quest
    If alternateStart == None || reclamationDay == None || alternateStart.GetValue() <= 0.0
        Return
    EndIf
    Bool inProgress = !reclamationDay.IsCompleted() && (reclamationDay.IsRunning() || !reclamationDay.GetStageDone(100))
    Game.SetInChargen(inProgress, False, False)
    Debug.Trace("[B21_TFA_PlayerConnectBridge] Reclamation Day save lock=" + inProgress)
EndFunction

Function WaitForFO4Intro()
    If WaitingForFO4Intro
        Return
    EndIf

    Quest outOfTime = Game.GetFormFromFile(OutOfTimeQuestFormID, FalloutPluginName) as Quest
    RegisterForRemoteEvent(outOfTime, "OnStageSet")
    RegisterForRemoteEvent(outOfTime, "OnQuestShutdown")
    Quest reclamationDay = Game.GetFormFromFile(ReclamationDayQuestFormID, SeventySixPluginName) as Quest
    RegisterForRemoteEvent(reclamationDay, "OnStageSet")
    RegisterForRemoteEvent(reclamationDay, "OnQuestShutdown")
    WaitingForFO4Intro = True
    Debug.Trace("[B21_TFA_PlayerConnectBridge] waiting for Fallout 4's start to end before starting Tales")
EndFunction

Function OpenFO4IntroGate()
    If !WaitingForFO4Intro
        Return
    EndIf

    Quest outOfTime = Game.GetFormFromFile(OutOfTimeQuestFormID, FalloutPluginName) as Quest
    UnregisterForRemoteEvent(outOfTime, "OnStageSet")
    UnregisterForRemoteEvent(outOfTime, "OnQuestShutdown")
    Quest reclamationDay = Game.GetFormFromFile(ReclamationDayQuestFormID, SeventySixPluginName) as Quest
    UnregisterForRemoteEvent(reclamationDay, "OnStageSet")
    UnregisterForRemoteEvent(reclamationDay, "OnQuestShutdown")
    WaitingForFO4Intro = False
    Debug.Trace("[B21_TFA_PlayerConnectBridge] intro complete; starting Tales")
    ScheduleInitialConnect()
EndFunction

; A short timer supplies the new-game event. OnPlayerLoadGame cancels this
; pending request before timers can run on an existing-save load.
Function ScheduleInitialConnect()
    InitialConnectPending = True
    StartTimer(1.0, InitialConnectTimerID)
EndFunction

; These controllers have no StartGameEnabled flag so they cannot run during the
; FO4 intro. Starting a running quest is a no-op, which also covers saves that
; predate the deferral or gain a controller from an update.
Function StartDeferredControllers()
    StartDeferredController(0xFFF100) ; B21_TFA_qust_Allies
    StartDeferredController(0xFFD000) ; B21_TFA_BountyDesk
    StartDeferredController(0xFFC000) ; B21_TFA_DailyOpsController
    StartDeferredController(0xFFF04C) ; B21_TFA_qust_DailyOpsController
    StartDeferredController(0xFFF018) ; B21_TFA_qust_ExpeditionController
    StartDeferredController(0xFFF054) ; B21_TFA_qust_FissureBridge
    StartDeferredController(0xFFF016) ; B21_TFA_qust_NukeQuestBridge
    StartDeferredController(0xFFF017) ; B21_TFA_qust_PublicEventController
    StartDeferredController(0xFFF035) ; B21_TFA_qust_PlayerScripts
EndFunction

Function StartDeferredController(Int aiFormID)
    Quest controller = Game.GetFormFromFile(aiFormID, TalesPluginName) as Quest
    If controller == None
        Debug.Trace("[B21_TFA_PlayerConnectBridge] deferred controller missing: " + aiFormID)
    ElseIf !controller.IsRunning() && !controller.IsCompleted() && !controller.Start()
        Debug.Trace("[B21_TFA_PlayerConnectBridge] deferred controller failed to start: " + controller)
    EndIf
EndFunction

Event OnTimer(Int aiTimerID)
    If aiTimerID == InitialConnectTimerID
        If InitialConnectPending
            InitialConnectPending = False
            RequestPlayerConnect(Game.GetPlayer())
        EndIf
    ElseIf aiTimerID == RetryTimerID
        RequestStartupRetry(Game.GetPlayer())
    EndIf
EndEvent

Event OnTimerGameTime(Int aiTimerID)
    If aiTimerID == LevelGateTimerID
        RequestStartupRetry(Game.GetPlayer())
    EndIf
EndEvent

Function RequestPlayerConnect(Actor akPlayer)
    EnsurePlayerLoadRegistration(akPlayer)
    StartDeferredControllers()
    ReconcileMQR204FreeLouPerk(akPlayer)
    ReconcileSFL02TrackRuntime()
    If ForwardInProgress
        Debug.Trace("[B21_TFA_PlayerConnectBridge] duplicate connect request coalesced into active transaction")
        Return
    EndIf

    ForwardInProgress = True
    ReconcilePurveyor()
    Int startupStatus = ForwardPlayerConnect(akPlayer)
    ForwardInProgress = False
    ScheduleForStatus(startupStatus)
EndFunction

Function ReconcilePurveyor()
    Actor vendor = Game.GetFormFromFile(0x422154, SeventySixPluginName) as Actor
    ObjectReference placementMarker = Game.GetFormFromFile(0x59D550, SeventySixPluginName) as ObjectReference
    ObjectReference vendorIdleTarget = Game.GetFormFromFile(0x59A659, SeventySixPluginName) as ObjectReference
    If vendor == None || placementMarker == None || vendorIdleTarget == None
        Debug.Trace("[B21_TFA_PlayerConnectBridge] Purveyor placement unavailable: missing reference")
        Return
    EndIf
    If vendor.IsDead() || placementMarker.GetParentCell() == None
        Return
    EndIf

    ; The converted LGV01 setup script has no body to move its original vendor.
    Bool changed = False
    If vendor.GetLinkedRef() != vendorIdleTarget
        vendor.SetLinkedRef(vendorIdleTarget)
        changed = True
    EndIf
    If vendor.GetParentCell() != placementMarker.GetParentCell() || vendor.GetDistance(placementMarker) > 256.0
        vendor.MoveTo(placementMarker)
        changed = True
    EndIf
    If vendor.IsDisabled()
        vendor.Enable()
        changed = True
    EndIf
    If changed
        vendor.EvaluatePackage()
        Debug.Trace("[B21_TFA_PlayerConnectBridge] Purveyor placement reconciled; cell=" + vendor.GetParentCell())
    EndIf
EndFunction

Function ReconcileSFL02TrackRuntime()
    Quest trackQuest = SFL02TrackQuest as Quest
    If trackQuest != None && trackQuest.IsRunning() && !trackQuest.IsCompleted()
        SFL02TrackQuest.ReconcileRuntimeRegistrations()
    EndIf
EndFunction

Function ReconcileMQR204FreeLouPerk(Actor akPlayer)
    If akPlayer == None
        Return
    EndIf

    Quest mqr204 = Game.GetFormFromFile(MQR204QuestFormID, SeventySixPluginName) as Quest
    Perk freeLouPerk = Game.GetFormFromFile(MQR204FreeLouPerkFormID, SeventySixPluginName) as Perk
    If mqr204 == None || freeLouPerk == None
        Debug.Trace("[B21_TFA_PlayerConnectBridge] MQR204 Free Lou migration unavailable")
        Return
    EndIf

    Int stage = mqr204.GetCurrentStageID()
    Bool shouldHavePerk = stage >= 200 && stage < 300
    If shouldHavePerk && !akPlayer.HasPerk(freeLouPerk)
        akPlayer.AddPerk(freeLouPerk, False)
    ElseIf !shouldHavePerk && akPlayer.HasPerk(freeLouPerk)
        akPlayer.RemovePerk(freeLouPerk)
    EndIf
EndFunction

Function RequestStartupRetry(Actor akPlayer)
    EnsurePlayerLoadRegistration(akPlayer)
    If ForwardInProgress
        Debug.Trace("[B21_TFA_PlayerConnectBridge] duplicate retry coalesced into active transaction")
        Return
    EndIf

    ForwardInProgress = True
    Int startupStatus = ForwardStartupRetry(akPlayer)
    ForwardInProgress = False
    ScheduleForStatus(startupStatus)
EndFunction

Function EnsurePlayerLoadRegistration(Actor akPlayer)
    If akPlayer != None && !PlayerLoadRegistered
        RegisterForRemoteEvent(akPlayer, "OnPlayerLoadGame")
        PlayerLoadRegistered = True
    EndIf
EndFunction

Int Function ForwardPlayerConnect(Actor akPlayer)
    B21:B21_TFA_PostReclamationBridge coordinator = ResolveStartupCoordinator()
    If akPlayer == None || coordinator == None
        Debug.Trace("[B21_TFA_PlayerConnectBridge] coordinator or player unavailable; retrying")
        Return TransientRetryStatus
    EndIf

    Return coordinator.HandlePlayerConnect(akPlayer)
EndFunction

Int Function ForwardStartupRetry(Actor akPlayer)
    B21:B21_TFA_PostReclamationBridge coordinator = ResolveStartupCoordinator()
    If akPlayer == None || coordinator == None
        Debug.Trace("[B21_TFA_PlayerConnectBridge] retry coordinator or player unavailable")
        Return TransientRetryStatus
    EndIf

    Return coordinator.RetryPendingStartup(akPlayer)
EndFunction

Function ScheduleForStatus(Int aiStartupStatus)
    ReconcileReclamationSaveLock()
    If aiStartupStatus == TransientRetryStatus
        StartTimer(1.0, RetryTimerID)
    ElseIf aiStartupStatus == LevelGatePendingStatus
        StartTimerGameTime(1.0, LevelGateTimerID)
    ElseIf aiStartupStatus != StartupCompleteStatus
        Debug.Trace("[B21_TFA_PlayerConnectBridge] unknown startup status=" + aiStartupStatus + "; retrying")
        StartTimer(1.0, RetryTimerID)
    EndIf
EndFunction

B21:B21_TFA_PostReclamationBridge Function ResolveStartupCoordinator()
    If StartupCoordinator != None
        Return StartupCoordinator
    EndIf

    Return Game.GetFormFromFile(StartupCoordinatorFormID, TalesPluginName) as B21:B21_TFA_PostReclamationBridge
EndFunction
