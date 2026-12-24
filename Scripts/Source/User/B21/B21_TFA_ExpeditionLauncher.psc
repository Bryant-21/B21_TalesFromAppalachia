ScriptName B21:B21_TFA_ExpeditionLauncher Extends ObjectReference Const

B21:B21_TFA_ExpeditionController Property Controller Auto Const Mandatory

Event OnRead()
    Utility.WaitMenuMode(0.1)
    If Controller != None
        Controller.OpenMissionMenu()
    EndIf
EndEvent
