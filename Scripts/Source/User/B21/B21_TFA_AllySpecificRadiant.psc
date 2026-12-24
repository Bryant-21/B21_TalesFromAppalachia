Scriptname B21:B21_TFA_AllySpecificRadiant Extends COMP_RQ_SpecificAliasesScript

B21:B21_TFA_AllyRuntime Property Runtime Auto Const Mandatory

Event OnQuestInit()
    ObjectReference target
    If Alias_TargetActor
        target = Alias_TargetActor.GetReference()
    EndIf
    If !target && Alias_Object
        target = Alias_Object.GetReference()
    EndIf
    Location site
    If Alias_Location
        site = Alias_Location.GetLocation()
    EndIf
    If !Alias_Companion || !Runtime.SetRadiantContext(Alias_Companion.GetActorReference(), site, target)
        Stop()
        Return
    EndIf
    Parent.OnQuestInit()
EndEvent
