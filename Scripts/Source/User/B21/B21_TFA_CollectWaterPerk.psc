ScriptName B21:B21_TFA_CollectWaterPerk Extends Perk
{Collecting water at a water source, in place of the converted SURV_CollectWaterPerk: its script needs a script on the
player that the FO4 player never carries.}

Potion Property WaterDirty Auto Const Mandatory
Potion Property WaterPurified Auto Const Mandatory
Potion Property WaterToxic Auto Const Mandatory
Potion Property WaterToxicGoo Auto Const Mandatory
MiscObject Property WaterFilter Auto Const Mandatory
Keyword Property NoRadsKeyword Auto Const Mandatory
Spell Property RadsOnCollect Auto Const Mandatory
Sound Property CollectSound Auto Const Mandatory

Bool Busy = False

; Entry IDs: 0 filtered, 1 toxic, 2 dirty, 3 toxic goo.
Event OnEntryRun(Int auiEntryID, ObjectReference akTarget, Actor akOwner)
    Potion water = WaterFor(auiEntryID)
    If Busy || akOwner != Game.GetPlayer() || water == None
        Return
    EndIf
    Busy = True
    If auiEntryID != 0 || akOwner.GetItemCount(WaterFilter) > 0
        If auiEntryID == 0
            akOwner.RemoveItem(WaterFilter, 1, True)
        EndIf
        CollectSound.Play(akOwner)
        akOwner.AddItem(water, 1)
        If akTarget == None || !akTarget.HasKeyword(NoRadsKeyword)
            RadsOnCollect.Cast(akOwner, akOwner)
        EndIf
    EndIf
    Busy = False
EndEvent

; Tales' native water key (tap at water). akSource is the placed water, or None for cell water; aiEntryID is 1, 2 or 3.
; A Water Filter turns dirty or toxic water into the filtered collect.
Function CollectFromWater(ObjectReference akSource, Int aiEntryID)
    Actor player = Game.GetPlayer()
    If aiEntryID != 3 && player.GetItemCount(WaterFilter) > 0
        aiEntryID = 0
    EndIf
    OnEntryRun(aiEntryID, akSource, player)
EndFunction

Potion Function WaterFor(Int auiEntryID)
    If auiEntryID == 0
        Return WaterPurified
    ElseIf auiEntryID == 1
        Return WaterToxic
    ElseIf auiEntryID == 2
        Return WaterDirty
    ElseIf auiEntryID == 3
        Return WaterToxicGoo
    EndIf
    Return None
EndFunction
