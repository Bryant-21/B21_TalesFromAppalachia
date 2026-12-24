Scriptname B21:B21_TFA_ChallengesNative Hidden
{BACUP's patched ExamTerminalQuest calls Scripted by this name; challenges live in B21_Challenges now.}

Function Scripted(Form akTrigger) Global
    Var[] args = new Var[1]
    args[0] = akTrigger
    Utility.CallGlobalFunction("B21:B21_Challenges_Native", "Scripted", args)
EndFunction
