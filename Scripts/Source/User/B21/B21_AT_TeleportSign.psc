ScriptName B21:B21_AT_TeleportSign Extends ObjectReference

ObjectReference Property Destination Auto Const Mandatory

Event OnActivate(ObjectReference akActionRef)
	If akActionRef == Game.GetPlayer() as ObjectReference && Destination
		Game.GetPlayer().MoveTo(Destination)
	EndIf
EndEvent
