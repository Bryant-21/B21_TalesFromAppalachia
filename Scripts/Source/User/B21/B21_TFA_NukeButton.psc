ScriptName B21:B21_TFA_NukeButton Extends WorkshopObjectScript

B21:B21_TFA_NukeLauncher Property Launcher Auto Const Mandatory

Event OnActivate(ObjectReference akActionRef)
    If akActionRef == Game.GetPlayer()
        PlayAnimation("stage2")
        Launcher.SelectTarget()
    EndIf
EndEvent
