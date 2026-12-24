ScriptName B21:B21_FO76PlanLearn Extends ObjectReference

Quest Property LearningQuest Auto Const Mandatory
Int Property StageToSet Auto Const Mandatory

Event OnRead()
	If LearningQuest == None || LearningQuest.IsStageDone(StageToSet)
		Return
	EndIf

	LearningQuest.SetStage(StageToSet)
	If LearningQuest.IsStageDone(StageToSet)
		Game.GetPlayer().RemoveItem(GetBaseObject(), 1, true)
	EndIf
EndEvent
