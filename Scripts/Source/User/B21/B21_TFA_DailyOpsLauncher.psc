ScriptName B21:B21_TFA_DailyOpsLauncher Extends ObjectReference Const

B21:B21_TFA_DailyOpsController Property Controller Auto Const Mandatory

Event OnRead()
    If Controller != None
        Controller.OpenOperationMenu()
    EndIf
EndEvent
