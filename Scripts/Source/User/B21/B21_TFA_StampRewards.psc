Scriptname B21:B21_TFA_StampRewards Hidden

Int Function MissionKind(Quest mission) Global
    If mission == None
        Return -1
    EndIf
    If mission == Game.GetFormFromFile(0x6274EC, "SeventySix.esm")
        Return 0
    ElseIf mission == Game.GetFormFromFile(0x648280, "SeventySix.esm")
        Return 1
    ElseIf mission == Game.GetFormFromFile(0x6B231C, "SeventySix.esm")
        Return 2
    ElseIf mission == Game.GetFormFromFile(0x6BAA3D, "SeventySix.esm")
        Return 3
    ElseIf mission == Game.GetFormFromFile(0x6DBABB, "SeventySix.esm")
        Return 4
    EndIf
    Return -1
EndFunction

String[] Function OptionalLabels(Quest mission) Global
    Int kind = MissionKind(mission)
    String[] labels = New String[3]
    If kind == 0
        labels[0] = "$XPD_Pitt01_OptionalObjective1"
        labels[1] = "$XPD_Pitt01_OptionalObjective2"
        labels[2] = "$XPD_Pitt01_OptionalObjective3"
    ElseIf kind == 1
        labels[0] = "$XPD_Pitt02_OptionalObjective1"
        labels[1] = "$XPD_Pitt02_OptionalObjective2"
        labels[2] = "$XPD_Pitt02_OptionalObjective3"
    ElseIf kind == 2
        labels[0] = "$XPD_AC02_OptionalObjective1"
        labels[1] = "$XPD_AC02_OptionalObjective2"
        labels[2] = "$XPD_AC02_OptionalObjective3"
    ElseIf kind == 3
        labels[0] = "$XPD_AC01_OptionalObjective1"
        labels[1] = "$XPD_AC01_OptionalObjective2"
        labels[2] = "$XPD_AC01_OptionalObjective3"
    ElseIf kind == 4
        labels[0] = "$XPD_AC03_OptionalObjective1"
        labels[1] = "$XPD_AC03_OptionalObjective2"
        labels[2] = "$XPD_AC03_OptionalObjective3"
    EndIf
    Return labels
EndFunction

String Function Title(Quest mission) Global
    Int kind = MissionKind(mission)
    If kind == 0
        Return "$XPD_Pitt01_MissionTitle"
    ElseIf kind == 1
        Return "$XPD_Pitt02_MissionTitle"
    ElseIf kind == 2
        Return "$XPD_AC02_MissionTitle"
    ElseIf kind == 3
        Return "$XPD_AC01_MissionTitle"
    ElseIf kind == 4
        Return "$XPD_AC03_MissionTitle"
    EndIf
    Return "Expedition"
EndFunction
