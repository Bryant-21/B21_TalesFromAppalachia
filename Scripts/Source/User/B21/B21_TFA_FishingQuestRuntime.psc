Scriptname B21:B21_TFA_FishingQuestRuntime extends Quest

Quest Property Casting Auto Const
Quest Property BigFish Auto Const
Keyword Property CastingStart Auto Const
Keyword Property BigFishStart Auto Const
Location Property FishermansRest Auto Const
ActorValue Property CastingCaughtAV Auto Const
ActorValue Property DailyCaughtAV Auto Const
Form Property FishBits Auto Const
GlobalVariable Property CastingCaught Auto Const
GlobalVariable Property CookingBits Auto Const
GlobalVariable Property DailyCaught Auto Const

Float NextDailyDay = -1.0
Bool Updating = False
String LastStartupStatus = ""
String LastStoryResult = ""

Event OnQuestInit()
    Resume()
EndEvent

Function Resume()
    LastStartupStatus = ""
    LastStoryResult = ""
    Debug.Trace("[B21 Fishing] Resume; dialogue running=" + IsRunning() + " updating=" + Updating)
    If !IsRunning()
        Bool started = Start()
        Debug.Trace("[B21 Fishing] Dialogue Start returned=" + started + " running=" + IsRunning())
    EndIf
    StartTimer(1.0)
EndFunction

Event OnTimer(Int aiTimerID)
    If Updating
        Return
    EndIf
    Updating = True
    UpdateFishing()
    Updating = False
    StartTimer(5.0)
EndEvent

Function UpdateFishing()
    Actor playerRef = Game.GetPlayer()
    If playerRef == None || Casting == None || BigFish == None
        TraceStartup("Missing binding: player=" + playerRef + " Casting=" + Casting + " BigFish=" + BigFish)
        Return
    EndIf
    Bool atRest = playerRef.IsInLocation(FishermansRest)
    TraceStartup("location=" + playerRef.GetCurrentLocation() + " atRest=" + atRest + \
        " dialogueRunning=" + IsRunning() + " CastingRunning=" + Casting.IsRunning() + \
        " CastingCompleted=" + Casting.IsCompleted() + " CastingStage=" + Casting.GetStage())
    If !Casting.IsCompleted()
        If atRest && !Casting.IsRunning()
            SendStartEvent(Casting, CastingStart, playerRef)
        EndIf
        If Casting.IsRunning()
            If atRest && Casting.GetStage() < 200
                Casting.SetStage(200)
            EndIf
            UpdateCounter(Casting, CastingCaught, playerRef.GetValue(CastingCaughtAV))
            UpdateCounter(Casting, CookingBits, playerRef.GetItemCount(FishBits))
            If Casting.IsStageDone(700) && !Casting.IsStageDone(800) && playerRef.GetItemCount(FishBits) >= 3
                Casting.SetStage(800)
            EndIf
        EndIf
        Return
    EndIf

    If BigFish.IsCompleted()
        If NextDailyDay < 0.0
            NextDailyDay = Utility.GetCurrentGameTime() + 1.0
        EndIf
        If !atRest || Utility.GetCurrentGameTime() < NextDailyDay
            Return
        EndIf
        BigFish.Stop()
        BigFish.Reset()
        NextDailyDay = -1.0
    EndIf
    If atRest && !BigFish.IsRunning()
        SendStartEvent(BigFish, BigFishStart, playerRef)
    EndIf
    If BigFish.IsRunning()
        UpdateCounter(BigFish, DailyCaught, playerRef.GetValue(DailyCaughtAV))
    EndIf
EndFunction

Function TraceStartup(String status)
    If status != LastStartupStatus
        LastStartupStatus = status
        Debug.Trace("[B21 Fishing] " + status)
    EndIf
EndFunction

Function SendStartEvent(Quest targetQuest, Keyword startKeyword, Actor playerRef)
    If LastStoryResult == ""
        Debug.Trace("[B21 Fishing] Sending Story Manager event=" + startKeyword + " target=" + targetQuest)
    EndIf
    Bool started = startKeyword.SendStoryEventAndWait(FishermansRest, playerRef, playerRef)
    String result = "Story Manager event=" + startKeyword + " returned=" + started + \
        " target=" + targetQuest + " running=" + targetQuest.IsRunning() + " stage=" + targetQuest.GetStage()
    If result != LastStoryResult
        LastStoryResult = result
        Debug.Trace("[B21 Fishing] " + result)
    EndIf
EndFunction

Function UpdateCounter(Quest targetQuest, GlobalVariable counter, Float amount)
    If counter != None
        counter.SetValue(amount)
        targetQuest.UpdateCurrentInstanceGlobal(counter)
    EndIf
EndFunction
