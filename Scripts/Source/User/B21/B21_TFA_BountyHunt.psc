Scriptname B21:B21_TFA_BountyHunt Extends Quest

B21:B21_TFA_BountyDesk Property Desk Auto Const Mandatory
Bool Property IsHeadHunt Auto Const
FormList[] Property WaveGroups Auto Const Mandatory
FormList Property SupportGroup Auto Const Mandatory
MiscObject Property Poster Auto Const Mandatory
Spell[] Property GruntAbilities Auto Const
Spell Property OriginalHealing Auto Const
LocationAlias Property Destination Auto Const Mandatory
ReferenceAlias Property TravelMarker Auto Const Mandatory
ReferenceAlias Property SpawnMarker Auto Const Mandatory
ReferenceAlias Property BossAlias Auto Const
ReferenceAlias Property Beacon Auto Const
RefCollectionAlias Property GruntAlias Auto Const
RefCollectionAlias Property Enemies Auto Const Mandatory
GlobalVariable Property ActiveCount Auto Const Mandatory
GlobalVariable Property KillTimer Auto Const Mandatory
GlobalVariable Property WaitTimer Auto Const
GlobalVariable Property FindTimer Auto Const
GlobalVariable Property LaunchTimer Auto Const

Int Phase = 0
Int Rank = 1
ActorValue RankValue
ActorValue BossValue
Actor Target
Bool Spawning = False
Int Reinforcements = 0
Spell CurrentMutation
FormList Support

Bool Function HasActiveHunt()
    Return Phase > 0
EndFunction

Bool Function StartIdleHunt()
    If HasActiveHunt()
        Return False
    EndIf
    ; Converted quests can already be running without an initialized bounty.
    If !IsStopped()
        Stop()
    EndIf
    Int attempts = 0
    While !IsStopped() && attempts < 50
        Utility.Wait(0.1)
        attempts += 1
    EndWhile
    If !IsStopped()
        Return False
    EndIf
    Reset()
    Return Start()
EndFunction

Bool Function Begin(Location site, ObjectReference travel, ObjectReference spawn, ObjectReference flare, ActorValue stars, Int starCount, FormList supportPool)
    If Phase != 0 || !site || !travel || !spawn || !stars || WaveGroups.Length == 0
        Return False
    EndIf
    If IsHeadHunt
        BossValue = B21_TFA_LegendaryStarsNative.GetBountyBossValue()
        If !BossValue
            Return False
        EndIf
        starCount = 4
    EndIf
    Destination.ForceLocationTo(site)
    TravelMarker.ForceRefTo(travel)
    SpawnMarker.ForceRefTo(spawn)
    If IsHeadHunt
        Beacon.ForceRefTo(flare)
        flare.DisableNoWait()
    EndIf
    RankValue = stars
    Rank = starCount
    Target = None
    Reinforcements = 0
    Spawning = False
    CurrentMutation = None
    Support = SupportGroup
    If supportPool && supportPool.GetSize() > 0
        Support = supportPool.GetAt(Utility.RandomInt(0, supportPool.GetSize() - 1)) as FormList
    EndIf
    Phase = 10
    ActiveCount.SetValue(1)
    SetStage(100)
    SetObjectiveDisplayed(10)
    RegisterForRemoteEvent(Game.GetPlayer(), "OnPlayerLoadGame")
    StartTimer(2.0, 1)
    Return True
EndFunction

Event Actor.OnPlayerLoadGame(Actor akSender)
    If Phase > 0
        Int objective = Phase
        If !IsHeadHunt && Phase == 50
            objective = 20
        EndIf
        SetObjectiveDisplayed(objective, True, True)
        StartTimer(2.0, 1)
    EndIf
EndEvent

Actor Function SpawnCandidate(FormList candidates, Int stars, Int position)
    If !candidates || candidates.GetSize() == 0
        Return None
    EndIf
    Form base = candidates.GetAt(Utility.RandomInt(0, candidates.GetSize() - 1))
    ObjectReference marker = SpawnMarker.GetReference()
    Actor enemy = marker.PlaceAtMe(base, 1, True, True, False) as Actor
    If enemy
        Enemies.AddRef(enemy)
        enemy.SetEssential(False)
        enemy.SetProtected(False)
        ; LegendaryStars reads this saved rank on the first object-loaded event.
        ; Its negative sentinel also prevents ordinary reinforcements rolling stars.
        enemy.SetValue(RankValue, stars)
        If IsHeadHunt && position == 0 && BossValue
            enemy.SetValue(BossValue, 1)
        EndIf
        If !IsHeadHunt && CurrentMutation == GruntAbilities[4]
            enemy.RemoveSpell(OriginalHealing)
        EndIf
        If CurrentMutation && !enemy.HasSpell(CurrentMutation)
            enemy.AddSpell(CurrentMutation, False)
        EndIf
        If position > 0
            enemy.MoveTo(marker, Utility.RandomFloat(-250.0, 250.0), Utility.RandomFloat(-250.0, 250.0), 0.0)
        EndIf
        enemy.EnableNoWait()
    EndIf
    Return enemy
EndFunction

Bool Function SpawnEncounter()
    Spawning = True
    Int selected = Utility.RandomInt(0, WaveGroups.Length - 1)
    FormList wave = WaveGroups[selected]
    If !IsHeadHunt
        CurrentMutation = GruntAbilities[selected]
    EndIf
    Target = SpawnCandidate(wave.GetAt(0) as FormList, Rank, 0)
    If !Target
        Spawning = False
        Return False
    EndIf
    If IsHeadHunt
        BossAlias.ForceRefTo(Target)
    Else
        GruntAlias.AddRef(Target)
    EndIf
    Int slot = 1
    While slot < wave.GetSize()
        Actor member = SpawnCandidate(wave.GetAt(slot) as FormList, 2, slot)
        If member
            member.StartCombat(Game.GetPlayer())
        EndIf
        slot += 1
    EndWhile
    SpawnSupport()
    Target.StartCombat(Game.GetPlayer())
    Spawning = False
    Return True
EndFunction

Function SpawnSupport()
    ; A hunt saved before sites had their own reinforcements.
    If !Support
        Support = SupportGroup
    EndIf
    Int living = 0
    Int i = 0
    While i < Enemies.GetCount()
        Actor enemy = Enemies.GetAt(i) as Actor
        If enemy && !enemy.IsDead()
            living += 1
        EndIf
        i += 1
    EndWhile
    If living >= 12 || Reinforcements >= 60
        Return
    EndIf
    i = 0
    While i < Support.GetSize() && living < 12 && Reinforcements < 60
        Actor enemy = SpawnCandidate(Support.GetAt(i) as FormList, -1, i + 1)
        If enemy
            enemy.StartCombat(Game.GetPlayer())
            living += 1
            Reinforcements += 1
        EndIf
        i += 1
    EndWhile
EndFunction

Bool Function LaunchFlare(ObjectReference flare)
    If !IsHeadHunt || Phase != 30 || flare != Beacon.GetReference() || Spawning
        Return False
    EndIf
    Phase = 40
    CancelTimer(2)
    SetObjectiveCompleted(30)
    SetStage(400)
    If !SpawnEncounter()
        Game.GetPlayer().AddItem(Poster, 1)
        Debug.Notification("The bounty could not spawn. Your poster has been returned.")
        Finish(False)
        Return False
    EndIf
    SetStage(420)
    SetObjectiveDisplayed(40)
    StartTimer(FindTimer.GetValue(), 2)
    StartTimer(60.0, 4)
    Return True
EndFunction

Event OnTimer(Int aiTimerID)
    If Phase == 0
        Return
    EndIf
    If aiTimerID == 2
        Finish(False)
        Return
    ElseIf aiTimerID == 3 && Phase == 20
        Phase = 30
        SetObjectiveCompleted(20)
        SetStage(300)
        SetObjectiveDisplayed(30)
        Beacon.GetReference().EnableNoWait()
        StartTimer(LaunchTimer.GetValue(), 2)
        Return
    ElseIf aiTimerID == 4 && Phase >= 40
        If !Spawning
            Spawning = True
            SpawnSupport()
            Spawning = False
        EndIf
        StartTimer(60.0, 4)
        Return
    ElseIf aiTimerID != 1
        Return
    EndIf
    Actor player = Game.GetPlayer()
    If !Spawning
        If Phase == 10 && player.GetDistance(TravelMarker.GetReference()) < 3500.0
            SetObjectiveCompleted(10)
            SetStage(200)
            If IsHeadHunt
                Phase = 20
                SetObjectiveDisplayed(20)
                StartTimer(WaitTimer.GetValue(), 3)
            Else
                Phase = 50
                If !SpawnEncounter()
                    Finish(False)
                    Return
                EndIf
                SetStage(250)
                SetObjectiveDisplayed(20)
                Debug.Notification("Grunt Hunt: " + (KillTimer.GetValueInt() / 60) + " minutes to eliminate the bounty.")
                StartTimer(KillTimer.GetValue(), 2)
            EndIf
        ElseIf Phase >= 40 && Target
            If Target.IsDead()
                Finish(True)
                Return
            ElseIf Phase == 40 && player.GetDistance(Target) < 2000.0
                Phase = 50
                SetObjectiveCompleted(40)
                SetStage(450)
                SetObjectiveDisplayed(50)
                Debug.Notification("Head Hunt: " + (KillTimer.GetValueInt() / 60) + " minutes to eliminate the bounty.")
                StartTimer(KillTimer.GetValue(), 2)
            EndIf
        EndIf
    EndIf
    If Phase > 0
        StartTimer(2.0, 1)
    EndIf
EndEvent

Function Finish(Bool success)
    If Phase == 0
        Return
    EndIf
    Phase = 0
    If IsHeadHunt
        Desk.ClearPostedPoster()
    EndIf
    CancelTimer(1)
    CancelTimer(2)
    CancelTimer(3)
    CancelTimer(4)
    If success
        CompleteAllObjectives()
        SetStage(9000)
        Desk.Reward(IsHeadHunt, Rank, Poster)
    Else
        FailAllObjectives()
        SetStage(9990)
    EndIf
    If IsHeadHunt && Beacon.GetReference()
        Beacon.GetReference().DisableNoWait()
    EndIf
    Int i = Enemies.GetCount() - 1
    While i >= 0
        Actor enemy = Enemies.GetAt(i) as Actor
        If enemy
            If CurrentMutation && !enemy.IsDead()
                enemy.RemoveSpell(CurrentMutation)
            EndIf
            enemy.SetEssential(False)
            Desk.Retire(enemy)
        EndIf
        i -= 1
    EndWhile
    Enemies.RemoveAll()
    Target = None
    ActiveCount.SetValue(0)
    SetStage(9999)
    Stop()
EndFunction
