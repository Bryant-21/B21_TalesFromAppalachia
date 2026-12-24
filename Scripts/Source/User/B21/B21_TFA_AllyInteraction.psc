Scriptname B21:B21_TFA_AllyInteraction Extends Perk

B21:B21_TFA_AllyRuntime Property Runtime Auto Const Mandatory

; Entry 0 is ALLY (FO76 allies). Light companions' TEAM entry is B21_Teams' own perk.
Event OnEntryRun(Int auiEntryID, ObjectReference akTarget, Actor akOwner)
    If akOwner != Game.GetPlayer()
        Return
    EndIf
    B21:B21_TFA_AllyIdentity ally = akTarget as B21:B21_TFA_AllyIdentity
    If ally
        Runtime.OpenMenu(ally, ally.AllyIndex)
    EndIf
EndEvent
