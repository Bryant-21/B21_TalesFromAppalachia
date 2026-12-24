Scriptname B21:B21_TFA_DailyOpsOrders Extends ObjectReference

B21:B21_TFA_DailyOps Property Controller Auto Const Mandatory

Event OnRead()
    Utility.WaitMenuMode(0.1)
    Controller.OpenMenu()
EndEvent
