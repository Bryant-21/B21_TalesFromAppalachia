ScriptName B21:B21_TFA_NukeQuestBridge Extends Quest

Quest Property UncleSam Auto Const Mandatory
Keyword Property UncleSamStartKeyword Auto Const Mandatory
Quest Property BunkerBuster Auto Const Mandatory
Keyword Property BunkerBusterStartKeyword Auto Const Mandatory
Quest Property OneOfUs Auto Const Mandatory
Keyword Property OneOfUsStartKeyword Auto Const Mandatory
Quest Property BackToBasic Auto Const Mandatory
Keyword Property BackToBasicStartKeyword Auto Const Mandatory
Quest Property OfficerOnDeck Auto Const Mandatory
Keyword Property OfficerOnDeckStartKeyword Auto Const Mandatory
Quest Property IAmBecomeDeath Auto Const Mandatory
Keyword Property IAmBecomeDeathStartKeyword Auto Const Mandatory
Quest Property NukeCodes Auto Const Mandatory
Keyword Property NukeCodesStartKeyword Auto Const Mandatory

Int UpdateTimerID = 1
Int LevelGate = 20

Event OnQuestInit()
    StartTimer(5.0, UpdateTimerID)
EndEvent

Event OnTimer(Int aiTimerID)
    If aiTimerID != UpdateTimerID
        Return
    EndIf

    Actor player = Game.GetPlayer()
    If player != None
        StartBunkerController()
    EndIf
    If player == None || player.GetLevel() < LevelGate
        If player != None
            Debug.Trace("[B21_TFA_NukeQuestBridge] waiting for level " + LevelGate + "; level=" + player.GetLevel())
        EndIf
        StartTimer(30.0, UpdateTimerID)
        Return
    EndIf

    If !UncleSam.IsRunning() && !UncleSam.IsCompleted()
        StartNextQuest(UncleSam, UncleSamStartKeyword, player)
    ElseIf UncleSam.IsCompleted()
        StartNextQuest(BunkerBuster, BunkerBusterStartKeyword, player)
    EndIf
    If BunkerBuster.IsCompleted()
        StartNextQuest(OneOfUs, OneOfUsStartKeyword, player)
    EndIf
    If OneOfUs.IsCompleted()
        StartNextQuest(BackToBasic, BackToBasicStartKeyword, player)
    EndIf
    If BackToBasic.IsCompleted()
        StartNextQuest(OfficerOnDeck, OfficerOnDeckStartKeyword, player)
    EndIf
    If OfficerOnDeck.IsCompleted()
        StartNextQuest(IAmBecomeDeath, IAmBecomeDeathStartKeyword, player)
        StartNextQuest(NukeCodes, NukeCodesStartKeyword, player)
    EndIf

    If (IAmBecomeDeath.IsRunning() || IAmBecomeDeath.IsCompleted()) && NukeCodes.IsRunning()
        Stop()
    Else
        StartTimer(10.0, UpdateTimerID)
    EndIf
EndEvent

Function StartBunkerController()
    Quest bunkerController = Game.GetFormFromFile(0x071505, "SeventySix.esm") as Quest
    If bunkerController != None && !bunkerController.IsRunning() && !bunkerController.IsCompleted()
        Bool started = bunkerController.Start()
        Debug.Trace("[B21_TFA_NukeQuestBridge] bunker controller started=" + started)
    EndIf
EndFunction

Function StartNextQuest(Quest akQuest, Keyword akStartKeyword, Actor akPlayer)
    If !akQuest.IsRunning() && !akQuest.IsCompleted()
        Bool accepted = akStartKeyword.SendStoryEventAndWait(None, akPlayer, akPlayer)
        Debug.Trace("[B21_TFA_NukeQuestBridge] quest=" + akQuest + " accepted=" + accepted + " running=" + akQuest.IsRunning() + " level=" + akPlayer.GetLevel())
    EndIf
EndFunction
