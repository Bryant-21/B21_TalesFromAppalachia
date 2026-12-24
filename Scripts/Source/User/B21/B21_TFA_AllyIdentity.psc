Scriptname B21:B21_TFA_AllyIdentity Extends Actor

B21:B21_TFA_AllyRuntime Property Runtime Auto Const Mandatory
Int Property AllyIndex Auto Const Mandatory
Bool Property StoryInstance Auto Const

Event OnLoad()
    CheckIdentity()
EndEvent

Event OnTimer(Int aiTimerID)
    CheckIdentity()
EndEvent

Function CheckIdentity()
    If !Runtime.VerifyActor(Self, AllyIndex, StoryInstance)
        StartTimer(3.0, 1)
    EndIf
EndFunction

Event OnActivate(ObjectReference akActionRef)
    If akActionRef == Game.GetPlayer()
        Runtime.PrepareDialogue(Self, AllyIndex)
    EndIf
EndEvent
