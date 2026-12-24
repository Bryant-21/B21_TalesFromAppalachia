ScriptName B21:B21_TFA_AlternateStart Extends FusionFramework:AlternateStartQuest

GlobalVariable Property AlternateStartActive Auto Const Mandatory
Quest Property CharGenQuest Auto Const Mandatory
Keyword Property CharGenQuestKeyword Auto Const Mandatory
Quest Property ReclamationDay Auto Const Mandatory
ObjectReference Property CharGenStartMarker Auto Const Mandatory
Armor Property Pipboy Auto Const Mandatory

Int PhotoModeTimerID = 3

Int CharGenExitedFaceGenStage = 200
Int CharGenExitedPhotoModeStage = 210
Int CharGenTookPipBoyStage = 220
Int ReclamationOutsideVaultStage = 100

Bool HandoffDone = False
Bool GavePipBoy2000 = False
Idle FaceCameraIdle
Idle BodyCameraIdle

String Function StartId()
    Return "tales.vault76"
EndFunction

ObjectReference Function StartMarker()
    Return CharGenStartMarker
EndFunction

; Set before MQ101 changes stage so the Player Connect bridge waits for Vault 76 instead.
Function OnBeforeFinishMQ101()
    AlternateStartActive.SetValue(1.0)
EndFunction

Function OnPlayerAtStart()
    PrepareCreatorCamera()
    ; After MQ101 stage 1000 and the move, either of which may re-enable saving.
    B21:B21_TFA_PlayerConnectBridge.ReconcileReclamationSaveLock()
    RegisterForRemoteEvent(CharGenQuest, "OnStageSet")
    RegisterForRemoteEvent(ReclamationDay, "OnStageSet")
    Bool startedQuest = CharGenQuest.Start()
    Log("76CharGenQuest local start; started=" + startedQuest + " running=" + CharGenQuest.IsRunning())
    If !CharGenQuest.IsRunning()
        ReleaseCreatorCamera()
        Log("76CharGenQuest failed to start; character creation cannot continue")
        Debug.MessageBox("Vault 76 character creation could not start. Check the Tales and Papyrus logs before continuing this new game.")
    EndIf
EndFunction

Function OnTakeOverFailed()
    Debug.MessageBox("Vault 76 character creation could not close the original appearance menu. Return to the main menu and start a new game after updating Tales.")
EndFunction

Event OnTimer(Int aiTimerID)
    If aiTimerID == PhotoModeTimerID
        CheckPhotoMode()
    Else
        Parent.OnTimer(aiTimerID)
    EndIf
EndEvent

Function PrepareCreatorCamera()
    ; Use the camera animations from vaultExitElevatorSCRIPT's portable face editor.
    FaceCameraIdle = Game.GetFormFromFile(0x01A9EE, "Fallout4.esm") as Idle
    BodyCameraIdle = Game.GetFormFromFile(0x01B491, "Fallout4.esm") as Idle
    Actor player = Game.GetPlayer()
    player.SetHasCharGenSkeleton(True)
    Game.ForceThirdPerson()
    Utility.Wait(1.0)
    Bool played = player.PlayIdle(FaceCameraIdle)
    Utility.Wait(3.0)
    RegisterForLooksMenuEvent()
    Log("creator camera ready; faceIdle=" + played + " sitState=" + player.GetSitState() + " movement=" + Game.IsMovementControlsEnabled())
EndFunction

Event OnLooksMenuEvent(Int aiFlavor)
    If !CharGenQuest.GetStageDone(CharGenExitedFaceGenStage)
        If aiFlavor == 10
            Game.GetPlayer().PlayIdle(BodyCameraIdle)
        ElseIf aiFlavor == 11
            Game.GetPlayer().PlayIdle(FaceCameraIdle)
        EndIf
    EndIf
EndEvent

Function ReleaseCreatorCamera()
    UnregisterForLooksMenuEvent()
    B21:B21_TFA_AlternateStartNative.ReleaseCreatorIdle()
    Utility.Wait(0.1)
    Game.GetPlayer().SetHasCharGenSkeleton(False)
    Game.ForceFirstPerson()
EndFunction

Event Quest.OnStageSet(Quest akSender, Int auiStageID, Int auiItemID)
    If akSender == CharGenQuest && auiStageID == CharGenExitedFaceGenStage
        BeginPhotoMode()
    ElseIf akSender == CharGenQuest && auiStageID == CharGenTookPipBoyStage
        GivePipBoy2000()
    ElseIf akSender == ReclamationDay && auiStageID == ReclamationOutsideVaultStage
        HandOffToMQ102()
    EndIf
EndEvent

; The Vault 76 ID photo is skipped.
Function BeginPhotoMode()
    ReleaseCreatorCamera()
    Log("ID photo skipped; continuing to Pip-Boy pickup")
    FinishPhotoMode()
EndFunction

Function CheckPhotoMode()
    Int photoState = B21:B21_TFA_AlternateStartNative.GetPhotoModeState()
    If photoState < 2
        StartTimer(1.0, PhotoModeTimerID)
        Return
    EndIf
    If photoState == 3
        Log("photo mode did not open; continuing character creation")
    EndIf
    FinishPhotoMode()
EndFunction

Function FinishPhotoMode()
    CancelTimer(PhotoModeTimerID)
    Game.ForceFirstPerson()
    Log("ID photo finished; movement=" + Game.IsMovementControlsEnabled() + " sitState=" + Game.GetPlayer().GetSitState())
    If CharGenQuest.IsRunning() && !CharGenQuest.GetStageDone(CharGenExitedPhotoModeStage)
        CharGenQuest.SetStage(CharGenExitedPhotoModeStage)
    EndIf
EndFunction

; Vault 76 issues the Pip-Boy 2000 Mk VI, which Tales fits as a model mod on the vanilla Pip-Boy.
; The console fragment adds a Pip-Boy only when the player has none, then equips it, so this
; works whether it runs before or after that fragment.
Function GivePipBoy2000()
    If GavePipBoy2000
        Return
    EndIf
    GavePipBoy2000 = True
    ObjectMod model2000 = Game.GetFormFromFile(0x020104, "B21_TalesFromAppalachia.esm") as ObjectMod
    Actor player = Game.GetPlayer()
    ObjectReference pipBoy2000 = player.PlaceAtMe(Pipboy, 1, False, True)
    If model2000 == None || pipBoy2000 == None || !pipBoy2000.AttachMod(model2000)
        Log("could not fit the Pip-Boy 2000; keeping the Pip-Boy 3000")
        If pipBoy2000 != None
            pipBoy2000.Delete()
        EndIf
        Return
    EndIf
    player.RemoveItem(Pipboy, -1, True)
    player.AddItem(pipBoy2000, 1, True)
    player.EquipItem(Pipboy, False, True)
    Log("issued the Pip-Boy 2000 Mk VI")
EndFunction

; Leaving Vault 76 stands in for leaving Vault 111 (the framework's Fallout 4 main quest handoff).
Function HandOffToMQ102()
    If HandoffDone
        Return
    EndIf
    HandoffDone = True
    UnregisterForRemoteEvent(CharGenQuest, "OnStageSet")
    UnregisterForRemoteEvent(ReclamationDay, "OnStageSet")
    StartFallout4MainQuest()
    B21:B21_TFA_PlayerConnectBridge.ReconcileReclamationSaveLock()
    Stop()
EndFunction
