Scriptname B21:B21_TFA_BountyInteraction Extends Perk

B21:B21_TFA_BountyDesk Property Desk Auto Const Mandatory

Event OnEntryRun(Int auiEntryID, ObjectReference akTarget, Actor akOwner)
    If akOwner == Game.GetPlayer()
        Desk.OpenMenu(akTarget)
    EndIf
EndEvent
