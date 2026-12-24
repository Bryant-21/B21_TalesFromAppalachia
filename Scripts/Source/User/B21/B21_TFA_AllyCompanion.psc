Scriptname B21:B21_TFA_AllyCompanion Extends CompanionScript

B21:B21_TFA_AllyRuntime Property Runtime Auto Const Mandatory
Quest[] Property DirectStartQuests Auto Const

Bool Function StartRadiantQuestByIndex(Int dataIndex)
    If dataIndex < 0 || !RadiantQuestData || dataIndex >= RadiantQuestData.Length
        Return False
    EndIf
    CompanionScript:RadiantQuestDatum datum = RadiantQuestData[dataIndex]
    Quest target = datum.akQuestTarget
    COMP_RQ_SpecificAliasesScript specific = target as COMP_RQ_SpecificAliasesScript
    If specific
        If specific.IsRunning() || specific.IsStarting()
            Return False
        EndIf
        target = specific.QuestTarget
    EndIf
    ; Specific-alias startup copies its aliases into a shared quest before
    ; sending the event. Reject occupied targets before that copy can happen.
    If !target || target.IsRunning() || target.IsStarting()
        Return False
    EndIf
    If !Runtime.ReserveRadiant(Self)
        Return False
    EndIf
    Runtime.SetRadiantContext(Self, datum.akLoc, datum.akRef2)
    CompanionScript:RadiantQuestExtraData extra = new CompanionScript:RadiantQuestExtraData
    extra.CustomFirstObjective = datum.CustomFirstObjective
    extra.CustomSecondObjective = datum.CustomSecondObjective
    extra.QuestNameOverrideLocation = datum.QuestNameOverrideLocation
    extra.QuestDescriptionOverrideLocation = datum.QuestDescriptionOverrideLocation
    extra.NextQuestAllowedCoolDown = datum.NextQuestAllowedCoolDown
    If extra.NextQuestAllowedCoolDown <= 0.0
        extra.NextQuestAllowedCoolDown = 1.0
    EndIf
    CurrentRadiantQuestExtraData = extra
    Actor player = Game.GetPlayer()
    player.SetValue(PlayerRadiantQuestDataIndex, dataIndex)
    Bool started = False
    If specific && DirectStartQuests && DirectStartQuests.Find(specific) >= 0
        Quest specificQuest = datum.akQuestTarget
        started = specificQuest.Start()
    Else
        Int setting = 0
        GlobalVariable questSetting = datum.aiValue2_QuestSetting
        Keyword startKeyword = datum.StoryEventKeyword
        If questSetting
            setting = questSetting.GetValueInt()
        EndIf
        ; An empty event location lets the source aliases choose a quest site.
        ; The settler's home may be in the Commonwealth and is not a job site.
        If startKeyword
            started = startKeyword.SendStoryEventAndWait(datum.akLoc, Self, datum.akRef2, datum.aiValue1, setting)
        EndIf
    EndIf
    Int attempts = 0
    While started && specific && (specific.IsRunning() || specific.IsStarting()) && attempts < 50
        Utility.Wait(0.1)
        attempts += 1
    EndWhile
    COMP_RQ_Script job = GetCurrentRadiantQuest()
    started = started && job != None
    If started
        InitializeRadiantDialogue(job, datum.aiValue2_QuestSetting)
    Else
        Debug.Trace("[B21_TFA_Allies] radiant startup failed: ally=" + Self + " index=" + dataIndex + " target=" + target, 1)
        player.SetValue(PlayerRadiantQuestDataIndex, -9999.0)
    EndIf
    Runtime.ReleaseRadiant(Self)
    Return started
EndFunction

Function InitializeRadiantDialogue(COMP_RQ_Script job, GlobalVariable questSetting)
    SetValue(COMP_QuestStage, 0.0)
    ; The converted parent synchronizes with the higher saved value on load.
    ; Clear the previous job's stage on both sides before offering a new one.
    Int index = 0
    If SyncedActorValueData
        While index < SyncedActorValueData.Length
            CompanionScript:SyncedActorValueDatum pair = SyncedActorValueData[index]
            If pair.AllyAV == COMP_QuestStage && pair.PlayerAV
                Game.GetPlayer().SetValue(pair.PlayerAV, 0.0)
            EndIf
            index += 1
        EndWhile
    EndIf
    If questSetting
        SetValue(job.COMP_QuestSetting, questSetting.GetValue())
    EndIf
    If CurrentRadiantQuestExtraData.QuestNameOverrideLocation
        job.Alias_QuestNameOverride.ForceLocationTo(CurrentRadiantQuestExtraData.QuestNameOverrideLocation)
    EndIf
    If CurrentRadiantQuestExtraData.QuestDescriptionOverrideLocation
        job.Alias_QuestDescriptionOverride.ForceLocationTo(CurrentRadiantQuestExtraData.QuestDescriptionOverrideLocation)
    EndIf
    COMP_RQ_MasterScript master = COMP_RQ_Master as COMP_RQ_MasterScript
    If !master
        Debug.Trace("[B21_TFA_Allies] missing radiant dialogue master for " + Self, 2)
        Return
    EndIf
    Form target
    Form item
    If job.Alias_TargetActor
        target = job.Alias_TargetActor.GetReference()
    EndIf
    If job.Alias_Object
        ObjectReference itemRef = job.Alias_Object.GetReference()
        If itemRef
            item = itemRef.GetBaseObject()
        EndIf
    EndIf
    SetRadiantDialogueValue(master.COMP_QuestType, master.ResolveQuestType(job.QuestTypeKeyword))
    SetRadiantDialogueValue(master.COMP_QuestLocation, master.ResolveQuestLocation(job.Alias_Location.GetLocation()))
    SetRadiantDialogueValue(master.COMP_QuestTargetActor, master.ResolveQuestTargetActor(target))
    SetRadiantDialogueValue(master.COMP_QuestEnemy, master.ResolveQuestEnemy(target))
    SetRadiantDialogueValue(master.COMP_QuestObject, master.ResolveQuestObject(item))
EndFunction

Function SetRadiantDialogueValue(ActorValue value, GlobalVariable selection)
    If value && selection
        SetValue(value, selection.GetValue())
    EndIf
EndFunction

COMP_RQ_Script Function GetCurrentRadiantQuest()
    COMP_RQ_Script job = SelectedRadiantQuest()
    If job && job.IsRunning() && job.Alias_Companion && job.Alias_Companion.GetActorReference() == Self
        Return job
    EndIf
    Return None
EndFunction

COMP_RQ_Script Function SelectedRadiantQuest()
    If !RadiantQuestData || RadiantQuestData.Length == 0 || !PlayerRadiantQuestDataIndex
        Return None
    EndIf
    Int index = Math.Floor(Game.GetPlayer().GetValue(PlayerRadiantQuestDataIndex))
    If index < 0 || index >= RadiantQuestData.Length
        Return None
    EndIf
    Quest target = RadiantQuestData[index].akQuestTarget
    COMP_RQ_SpecificAliasesScript specific = target as COMP_RQ_SpecificAliasesScript
    If specific
        target = specific.QuestTarget
    EndIf
    Return target as COMP_RQ_Script
EndFunction

Function AdoptRadiantFrom(Actor previous)
    COMP_RQ_Script job = SelectedRadiantQuest()
    CompanionScript oldCompanion = previous as CompanionScript
    If oldCompanion && job && job.IsRunning() && job.Alias_Companion && job.Alias_Companion.GetActorReference() == previous
        CurrentRadiantQuestExtraData = oldCompanion.CurrentRadiantQuestExtraData
        job.Alias_Companion.ForceRefTo(Self)
        job.RefreshRuntimeReferences()
    EndIf
EndFunction

Function SetRQAcceptanceStage()
    COMP_RQ_Script job = GetCurrentRadiantQuest()
    If job && !job.IsStageDone(job.QuestStageAcceptQuest)
        job.SetStage(job.QuestStageAcceptQuest)
    EndIf
EndFunction
