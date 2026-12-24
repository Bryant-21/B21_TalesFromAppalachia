Scriptname B21:B21_TFA_DailyOps Extends Quest

FormList[] Property Sites Auto Const Mandatory
Quest[] Property SourceModes Auto Const Mandatory
Float[] Property Settings Auto Const Mandatory
Message Property Menu Auto Const Mandatory
Book Property Orders Auto Const Mandatory
Form Property MarkerBase Auto Const Mandatory
Container Property RewardContainer Auto Const Mandatory
Spell[] Property Mutations Auto Const Mandatory
Spell Property SavageStrike Auto Const Mandatory
String[] Property MutationNames Auto Const Mandatory
Int[] Property DoubleFirst Auto Const Mandatory
Int[] Property DoubleSecond Auto Const Mandatory
String[] Property DoubleNames Auto Const Mandatory
ActorValue[] Property PendingRewards Auto Const Mandatory
LocationAlias Property Destination Auto Const Mandatory
ReferenceAlias Property Target Auto Const Mandatory
RefCollectionAlias Property Enemies Auto Const Mandatory
Int[] Property RewardReadyAt Auto Hidden
Bool Property VernonRewardGranted = False Auto Hidden

Float[] Snapshot
FormList Site
FormList EnemyFaction
Spell Mutation
Spell SecondMutation
Bool DoubleMutation = False
String MutationName
ObjectReference ReturnPoint
ObjectReference Arrival
ObjectReference StartTrigger
ObjectReference[] Stations
ObjectReference[] Enabled
ObjectReference[] Disabled
Actor[] Living
ObjectReference[] Retired
Actor Carrier
Int ClaimDay = -1
Int ClaimedTiers = 0
Int PriorTiers = 0
Int Objective = 0
Int FailedObjective = 0
Int SpawnCount = 0
Int SpawnCursor = 0
Bool Busy = False
Bool Settled = False
Bool EnteredArea = False
Bool SiteBound = False
Int HoldableStations = -1
Float LastClock = 0.0
Float LastSpawn = 0.0
Int ClockEpoch = -1
String[] RewardNames
Int[] RewardCounts

Event OnQuestInit()
    Install()
EndEvent

Function Install()
    Actor player = Game.GetPlayer()
    RegisterForRemoteEvent(player, "OnPlayerLoadGame")
    If Snapshot == None
        Snapshot = new Float[10]
        Snapshot[0] = 1.0
    EndIf
    If Retired == None
        Retired = new ObjectReference[0]
    EndIf
    EnsureRewardCooldowns()
    LastClock = B21:B21_TFA_DailyOpsNative.ActiveSeconds()
    ClockEpoch = B21:B21_TFA_DailyOpsNative.ClockEpoch()
    LastSpawn = LastClock
    SiteBound = False
    HoldableStations = -1
    StartTimer(1.0, 1)
EndFunction

Event Actor.OnPlayerLoadGame(Actor akSender)
    Install()
EndEvent

Function OpenMenu()
    If Busy
        Return
    EndIf
    If F4SE.GetPluginVersion("B21_TalesFromAppalachia") < 0
        Debug.MessageBox("Daily Ops requires the Tales from Appalachia F4SE plugin.")
        Return
    EndIf
    Busy = True
    If !B21:B21_TFA_MissionTravel.Prepare()
        Busy = False
        Return
    EndIf
    Int choice = Menu.Show()
    Busy = False
    SelectFromMap(choice)
EndFunction

Function SelectFromMap(Int choice)
    If Busy || choice < 0 || choice > 5
        Return
    EndIf
    If F4SE.GetPluginVersion("B21_TalesFromAppalachia") < 0
        Debug.MessageBox("Daily Ops requires the Tales from Appalachia F4SE plugin.")
        Return
    EndIf
    Busy = True
    If choice == 4
        Leave(True)
    ElseIf choice == 5 && Snapshot[2] == 7
        ShowReport()
    ElseIf choice >= 0 && choice < 4
        If Snapshot[2] != 0
            Debug.Notification("A Daily Op is already active. Use Daily Ops to leave or view the report.")
        Else
            Begin(choice % 2, (B21:B21_TFA_DailyOpsNative.Day() % (Sites.Length / 2)), choice >= 2)
        EndIf
    EndIf
    Busy = False
EndFunction

; An operation is in progress (not idle, not just showing its report).
Bool Function IsActive()
    Return Snapshot != None && Snapshot.Length > 2 && Snapshot[2] != 0 && Snapshot[2] != 7
EndFunction

Function Change(Int command, Int argument = 0, Float seconds = 0.0, Bool occupied = False)
    If Snapshot == None
        Snapshot = new Float[10]
        Snapshot[0] = 1.0
    EndIf
    Float[] next = B21:B21_TFA_DailyOpsNative.Transition(Snapshot, command, argument, seconds, occupied, Settings)
    If next.Length == 10
        Snapshot = next
    Else
        Debug.Trace("B21 Daily Ops rejected an invalid saved state or configuration.", 2)
    EndIf
EndFunction

Function TestSite(Int mode, Int locationIndex, Bool doubleOp = False)
    If Busy
        Return
    EndIf
    Busy = True
    Begin(mode, locationIndex, doubleOp)
    Busy = False
EndFunction

Function StartMode(Int mode)
    TestSite(mode, B21:B21_TFA_DailyOpsNative.Day() % (Sites.Length / 2))
EndFunction

Function SetEnabled(ObjectReference item, Bool enable)
    If !item
        Return
    EndIf
    If enable && item.IsDisabled()
        Enabled.Add(item)
        item.EnableNoWait()
    ElseIf !enable && !item.IsDisabled()
        Disabled.Add(item)
        item.DisableNoWait()
    EndIf
EndFunction

Function ApplyList(Int index, Bool enable)
    FormList members = B21:B21_TFA_DailyOpsNative.Member(Site, index) as FormList
    Int i = 0
    While i < B21:B21_TFA_DailyOpsNative.Count(members)
        SetEnabled(B21:B21_TFA_DailyOpsNative.ReferenceAt(members, i), enable)
        i += 1
    EndWhile
EndFunction

; The exit doors are the site's enable objects carrying the converted ReturnToPreviousLocOnActivate,
; which has no body; activating one leaves the operation like the menu's Leave entry.
Function RegisterExits()
    FormList members = B21:B21_TFA_DailyOpsNative.Member(Site, 7) as FormList
    Int i = 0
    While i < B21:B21_TFA_DailyOpsNative.Count(members)
        ObjectReference item = B21:B21_TFA_DailyOpsNative.ReferenceAt(members, i)
        If IsExit(item)
            RegisterForRemoteEvent(item, "OnActivate")
        EndIf
        i += 1
    EndWhile
EndFunction

Bool Function IsExit(ObjectReference item)
    Return item && item.CastAs("ReturnToPreviousLocOnActivate")
EndFunction

Function Begin(Int mode, Int locationIndex, Bool doubleOp = False)
    If Snapshot[2] != 0 || mode < 0 || mode > 1 || locationIndex < 0 || locationIndex >= Sites.Length / 2
        Return
    EndIf
    Int sourceMode = 0
    While sourceMode < SourceModes.Length
        If SourceModes[sourceMode].IsRunning()
            Debug.Notification("Finish the earlier Daily Op before starting a new operation.")
            Return
        EndIf
        sourceMode += 1
    EndWhile
    Int pending = 0
    While pending < PendingRewards.Length
        If Game.GetPlayer().GetValue(PendingRewards[pending]) > 0
            Debug.Notification("Your previous Daily Ops legendary reward is still being delivered.")
            Return
        EndIf
        pending += 1
    EndWhile
    Site = Sites[locationIndex * 2 + mode]
    If !B21:B21_TFA_DailyOpsNative.ReferencesReady()
        Debug.MessageBox("Daily Ops runtime files are missing or outdated. Install the matching Tales runtime and reference catalog.")
        Return
    EndIf
    ObjectReference entry = B21:B21_TFA_DailyOpsNative.ReferenceAt(Sites[locationIndex * 2], 1)
    FormList factions = B21:B21_TFA_DailyOpsNative.Member(Site, 9) as FormList
    If !entry || !factions || B21:B21_TFA_DailyOpsNative.Count(factions) == 0
        Debug.Trace("B21 Daily Ops entry lookup failed: site=" + Site + " entry=" + entry + " factions=" + factions, 2)
        Debug.MessageBox("The Daily Ops entrance is unavailable. Check that the matching Tales and SeventySix files are installed.")
        Return
    EndIf
    Int day = B21:B21_TFA_DailyOpsNative.Day()
    EnemyFaction = B21:B21_TFA_DailyOpsNative.Member(factions, (day / (Sites.Length / 2)) % B21:B21_TFA_DailyOpsNative.Count(factions)) as FormList
    Int mutationIndex = day % Mutations.Length
    Mutation = Mutations[mutationIndex]
    MutationName = MutationNames[mutationIndex]
    DoubleMutation = doubleOp
    SecondMutation = None
    If DoubleMutation
        Int pair = day % DoubleFirst.Length
        Mutation = Mutations[DoubleFirst[pair]]
        SecondMutation = Mutations[DoubleSecond[pair]]
        MutationName = DoubleNames[pair]
    EndIf
    If !B21:B21_TFA_MissionTravel.Prepare()
        Return
    EndIf
    ReturnPoint = Game.GetPlayer().PlaceAtMe(MarkerBase, 1, True)
    If !ReturnPoint
        Return
    EndIf
    If FailedObjective > 0
        SetObjectiveDisplayed(FailedObjective, False)
        SetObjectiveFailed(FailedObjective, False)
        FailedObjective = 0
    EndIf
    Enabled = new ObjectReference[0]
    Disabled = new ObjectReference[0]
    Living = new Actor[0]
    Stations = new ObjectReference[3]
    SpawnCount = 0
    SpawnCursor = 0
    Carrier = None
    Settled = False
    RewardNames = new String[3]
    RewardCounts = new Int[3]
    Destination.ForceLocationTo(B21:B21_TFA_DailyOpsNative.Member(Site, 0) as Location)
    Change(0, mode)
    EnteredArea = False
    SiteBound = False
    HoldableStations = -1
    B21:B21_TFA_TeamNative.ExpectArrival()
    Game.GetPlayer().MoveTo(entry)
    Int attempts = 0
    While !ResolveLoadedSite() && attempts < 100
        Utility.Wait(0.1)
        attempts += 1
    EndWhile
    If !ResolveLoadedSite()
        Debug.Trace("B21 Daily Ops cell lookup failed: site=" + Site + " arrival=" + Arrival + " trigger=" + StartTrigger + " stations=" + Stations, 2)
        Leave()
        Debug.MessageBox("The operation's markers did not load. You have been returned to your starting point.")
        Return
    EndIf
    If Arrival != entry
        B21:B21_TFA_TeamNative.ExpectArrival()
        Game.GetPlayer().MoveTo(Arrival)
    EndIf
    Int i = 0
    While i < 3
        ; Stations are persistent world references, so old runs can leave their animation/script state behind.
        Stations[i].Reset()
        SetEnabled(Stations[i], True)
        RegisterForRemoteEvent(Stations[i], "OnActivate")
        i += 1
    EndWhile
    ApplyList(8, False)
    ApplyList(7, True)
    RegisterExits()
    SetEnabled(StartTrigger, True)
    RegisterForRemoteEvent(StartTrigger, "OnTriggerEnter")
    SiteBound = True
    LastClock = B21:B21_TFA_DailyOpsNative.ActiveSeconds()
    LastSpawn = LastClock
    SetActive(True)
    Refresh()
    Debug.Notification("Daily Ops: " + MutationName + ". Move into the operation area to start.")
EndFunction

Bool Function ResolveLoadedSite()
    Arrival = B21:B21_TFA_DailyOpsNative.ReferenceAt(Site, 1)
    StartTrigger = B21:B21_TFA_DailyOpsNative.ReferenceAt(Site, 2)
    Int i = 0
    While i < 3
        Stations[i] = B21:B21_TFA_DailyOpsNative.ReferenceAt(Site, i + 3)
        i += 1
    EndWhile
    Return Arrival && StartTrigger && Stations[0] && Stations[1] && Stations[2]
EndFunction

Event ObjectReference.OnTriggerEnter(ObjectReference akSender, ObjectReference akActionRef)
    If akActionRef == Game.GetPlayer() && akSender == StartTrigger && Snapshot[2] == 1
        EnteredArea = True
    EndIf
EndEvent

Event ObjectReference.OnActivate(ObjectReference akSender, ObjectReference akActionRef)
    If akActionRef == Game.GetPlayer() && !Busy && Snapshot[2] != 0 && Stations.Find(akSender) < 0 && IsExit(akSender)
        Busy = True
        Leave(True)
        Busy = False
        Return
    EndIf
    If akActionRef != Game.GetPlayer() || !B21:B21_TFA_DailyOpsNative.ConsumeHold(akSender) || Busy || Snapshot[2] == 0
        Return
    EndIf
    Int station = Stations.Find(akSender)
    If station < 0
        Return
    EndIf
    Busy = True
    AdvanceClock()
    Change(2, station)
    Refresh()
    Busy = False
EndEvent

Actor Function Spawn(Bool boss)
    FormList wave = B21:B21_TFA_DailyOpsNative.Member(EnemyFaction, 1) as FormList
    If boss && (Snapshot[1] == 0 || Snapshot[3] == 2)
        wave = B21:B21_TFA_DailyOpsNative.Member(EnemyFaction, 2) as FormList
    EndIf
    If B21:B21_TFA_DailyOpsNative.Count(wave) == 0
        Return None
    EndIf
    FormList slot = B21:B21_TFA_DailyOpsNative.Member(wave, SpawnCursor % B21:B21_TFA_DailyOpsNative.Count(wave)) as FormList
    If boss
        slot = B21:B21_TFA_DailyOpsNative.Member(wave, 0) as FormList
    EndIf
    FormList spawnGroups = B21:B21_TFA_DailyOpsNative.Member(Site, 6) as FormList
    If B21:B21_TFA_DailyOpsNative.Count(slot) == 0 || B21:B21_TFA_DailyOpsNative.Count(spawnGroups) == 0
        Return None
    EndIf
    Int spawnGroup = SpawnCursor % B21:B21_TFA_DailyOpsNative.Count(spawnGroups)
    If Snapshot[1] == 0
        spawnGroup = (Snapshot[3] as Int) + 1
        If Snapshot[2] == 2
            spawnGroup = 0
        ElseIf Snapshot[2] == 6
            spawnGroup = 4
        EndIf
    EndIf
    FormList points = B21:B21_TFA_DailyOpsNative.Member(spawnGroups, spawnGroup) as FormList
    If !points || B21:B21_TFA_DailyOpsNative.Count(points) == 0
        Return None
    EndIf
    ObjectReference point = B21:B21_TFA_DailyOpsNative.ReferenceAt(points, SpawnCursor % B21:B21_TFA_DailyOpsNative.Count(points))
    SpawnCursor += 1
    If !point
        Debug.Trace("B21 Daily Ops spawn reference unavailable in " + Site + " group " + spawnGroup, 2)
        Return None
    EndIf
    Actor enemy = point.PlaceAtMe(B21:B21_TFA_DailyOpsNative.Member(slot, Utility.RandomInt(0, B21:B21_TFA_DailyOpsNative.Count(slot) - 1)), 1, True, True, False) as Actor
    If !enemy
        Debug.Trace("B21 Daily Ops failed to spawn a converted wave member.", 2)
        Return None
    EndIf
    Enemies.AddRef(enemy)
    Living.Add(enemy)
    enemy.SetEssential(False)
    enemy.SetProtected(False)
    ActorValue stars = B21_TFA_LegendaryStarsNative.GetRankValue()
    If stars
        enemy.SetValue(stars, -1)
    EndIf
    enemy.AddSpell(Mutation, False)
    If SecondMutation
        enemy.AddSpell(SecondMutation, False)
    EndIf
    If Snapshot[1] == 1
        enemy.AddSpell(SavageStrike, False)
    EndIf
    Spell visited = Game.GetFormFromFile(0x803, "B21_MutatedEnemies.esl") as Spell
    If visited
        enemy.AddSpell(visited, False)
    EndIf
    enemy.EnableNoWait()
    If Snapshot[1] == 0
        enemy.StartCombat(Game.GetPlayer())
    EndIf
    SpawnCount += 1
    Return enemy
EndFunction

Function ObserveDeaths()
    Int i = Living.Length - 1
    While i >= 0
        Actor enemy = Living[i]
        If !enemy || enemy.IsDead()
            If enemy
                Int boss = 0
                If enemy == Carrier
                    boss = 1
                EndIf
                Change(3, boss)
            EndIf
            Living.Remove(i)
        EndIf
        i -= 1
    EndWhile
EndFunction

Function AdvanceClock()
    Float now = B21:B21_TFA_DailyOpsNative.ActiveSeconds()
    Int epoch = B21:B21_TFA_DailyOpsNative.ClockEpoch()
    If epoch != ClockEpoch
        ClockEpoch = epoch
        LastClock = now
        LastSpawn = now
        Return
    EndIf
    Bool occupied = False
    If Snapshot[2] == 4
        occupied = B21:B21_TFA_DailyOpsNative.InUplinkArea(Stations[(Snapshot[3] as Int) + 1])
    EndIf
    Change(4, 0, now - LastClock, occupied)
    LastClock = now
EndFunction

Function Refresh()
    If Stations == None
        Stations = new ObjectReference[3]
    EndIf
    Int holdable = B21:B21_TFA_DailyOpsNative.HoldStations(Snapshot, Stations)
    If holdable != HoldableStations
        HoldableStations = holdable
        Int station = 0
        While station < Stations.Length
            Bool blocked = holdable % 2 == 0
            Stations[station].BlockActivation(blocked, blocked)
            holdable /= 2
            station += 1
        EndWhile
    EndIf
    Int phase = Snapshot[2] as Int
    Int nextObjective = 0
    ObjectReference marker = Arrival
    If phase == 1
        nextObjective = 10
        marker = StartTrigger
    ElseIf phase == 2
        nextObjective = 20
        marker = Stations[0]
    ElseIf phase == 3 && Snapshot[1] == 0
        nextObjective = 30
        marker = Stations[(Snapshot[3] as Int) + 1]
    ElseIf phase == 3
        nextObjective = 70
        Int i = 0
        Int bits = Snapshot[5] as Int
        While i < 3 && bits % 2 == 1
            bits /= 2
            i += 1
        EndWhile
        If i < 3
            marker = Stations[i]
        EndIf
    ElseIf phase == 4
        nextObjective = 40
        marker = Stations[(Snapshot[3] as Int) + 1]
    ElseIf phase == 5
        nextObjective = 50
        If Living.Length > 0
            marker = Living[0]
        EndIf
    ElseIf phase == 6
        nextObjective = 60
        If !Carrier || Carrier.IsDead()
            Carrier = Spawn(True)
            If !Carrier
                Debug.MessageBox("The operation leader could not spawn. Leaving the operation.")
                Leave()
                Return
            EndIf
        EndIf
        marker = Carrier
    ElseIf phase == 7
        nextObjective = 80
        If !Settled
            Settle()
        EndIf
    EndIf
    Bool markerChanged = marker != Target.GetReference()
    If markerChanged
        Target.ForceRefTo(marker)
    EndIf
    If nextObjective != Objective || markerChanged
        If Objective > 0
            SetObjectiveDisplayed(Objective, False)
        EndIf
        Objective = nextObjective
        If Objective > 0
            SetObjectiveDisplayed(Objective, True, True)
        EndIf
    EndIf
    Int quota = 0
    If phase == 5
        Int index = 3
        If Snapshot[1] == 1
            index += Snapshot[3] as Int
        EndIf
        quota = Settings[index] as Int
    EndIf
    B21:B21_TFA_DailyOpsNative.PublishHUD(Snapshot, Fusion:Form.GetName(B21:B21_TFA_DailyOpsNative.Member(Site, 0)), phase == 4 && B21:B21_TFA_DailyOpsNative.InUplinkArea(marker), quota)
EndFunction

Function EnsureRewardCooldowns()
    If RewardReadyAt == None
        RewardReadyAt = B21:B21_TFA_DailyOpsNative.InitialRewardCooldowns(ClaimDay, ClaimedTiers)
    EndIf
EndFunction

Function Settle()
    Actor player = Game.GetPlayer()
    ObjectReference rewards = player.PlaceAtMe(RewardContainer, 1, True, True)
    If !rewards
        Debug.Trace("B21 Daily Ops reward container could not be created.", 2)
        Return
    EndIf
    EnsureRewardCooldowns()
    Int[] claim = B21:B21_TFA_DailyOpsNative.ClaimRewards(RewardReadyAt, Snapshot[6] as Int)
    If claim.Length != 5
        rewards.Delete()
        Return
    EndIf
    Int[] deadlines = new Int[3]
    deadlines[0] = claim[0]
    deadlines[1] = claim[1]
    deadlines[2] = claim[2]
    RewardReadyAt = deadlines
    PriorTiers = claim[4]
    Settled = True
    CreditVernonDodge()
    ; The rewards: tier unlocks, the repeatable bundle, double-op bonuses and XP.
    Form[] items = B21:B21_TFA_DailyOpsNative.RollRewards(PriorTiers, Snapshot[6] as Int, DoubleMutation)
    Int[] amounts = B21:B21_TFA_DailyOpsNative.RolledCounts()
    Int[] rows = B21:B21_TFA_DailyOpsNative.RolledRows()
    Int experience = B21:B21_TFA_DailyOpsNative.RolledXP()
    If items.Length == 0 && experience == 0
        Debug.Trace("B21 Daily Ops reward table is unavailable; check contextual_loot.json.", 2)
    EndIf
    If experience > 0
        Game.RewardPlayerXP(experience)
        RewardNames.Add("XP")
        RewardCounts.Add(experience)
    EndIf
    Int count = 1
    Int rank = Utility.RandomInt(1, 2)
    If Snapshot[6] >= 2
        count = 2
        rank = 3
    EndIf
    Int i = 0
    While i < count
        If player.GetValue(PendingRewards[i]) == 0
            player.SetValue(PendingRewards[i], rank)
        EndIf
        B21_TFA_LegendaryStarsNative.RequestQuestReward(PendingRewards[i])
        i += 1
    EndWhile
    RewardNames.Add("Legendary reward queued")
    RewardCounts.Add(count)
    i = 0
    While i < items.Length && i < amounts.Length && i < rows.Length
        ; The container resolves leveled rewards so the report names what actually dropped.
        rewards.AddItem(items[i], amounts[i], True)
        AddReportRows(rewards, rows[i])
        rewards.RemoveAllItems(player)
        i += 1
    EndWhile
    rewards.Delete()
    ShowReport()
EndFunction

Function AddReportRows(ObjectReference rewards, Int row)
    Form[] items = Fusion:Form.GetInventoryItems(rewards)
    Int i = 0
    While i < items.Length
        String itemName = Fusion:Form.GetName(items[i])
        Int amount = rewards.GetItemCount(items[i])
        If row < 3
            If itemName == ""
                itemName = "Rare reward"
            EndIf
            If RewardNames[row] != ""
                RewardNames[row] += " + "
            EndIf
            RewardNames[row] += itemName
            If amount > 1
                RewardNames[row] += " x" + amount
            EndIf
            RewardCounts[row] = 1
        ElseIf amount > 0
            If itemName == ""
                itemName = "Reward"
            EndIf
            RewardNames.Add(itemName)
            RewardCounts.Add(amount)
        EndIf
        i += 1
    EndWhile
EndFunction

Function CreditVernonDodge()
    Quest introduction = Game.GetFormFromFile(0x005CF0C7, "SeventySix.esm") as Quest
    If introduction && introduction.IsRunning() && introduction.IsStageDone(450) && !introduction.IsStageDone(500) && !introduction.IsCompleted()
        introduction.SetStage(500)
    EndIf
EndFunction

Function RewardVernonDodge()
    If VernonRewardGranted
        Return
    EndIf
    Quest introduction = Game.GetFormFromFile(0x005CF0C7, "SeventySix.esm") as Quest
    If !introduction || !introduction.IsStageDone(9000)
        Return
    EndIf
    Actor player = Game.GetPlayer()
    ActorValue pendingRank = None
    Int i = 0
    While i < PendingRewards.Length && !pendingRank
        If player.GetValue(PendingRewards[i]) == 0
            pendingRank = PendingRewards[i]
        EndIf
        i += 1
    EndWhile
    If !pendingRank
        Return
    EndIf
    Form[] items = new Form[3]
    items[0] = Game.GetFormFromFile(0x0050E3FB, "SeventySix.esm")
    items[1] = Game.GetFormFromFile(0x0043934D, "SeventySix.esm")
    items[2] = Game.GetFormFromFile(0x0043934C, "SeventySix.esm")
    If !items[0] || !items[1] || !items[2]
        Debug.Trace("B21 Vernon Dodge reward lists are missing from the conversion.", 2)
        Return
    EndIf
    Bool[] grant = new Bool[3]
    i = 0
    While i < items.Length
        grant[i] = !HasConvertedVernonReward(introduction, items[i])
        i += 1
    EndWhile
    VernonRewardGranted = True
    player.SetValue(pendingRank, 1.0)
    i = 0
    While i < items.Length
        If grant[i]
            player.AddItem(items[i], 1, False)
        EndIf
        i += 1
    EndWhile
    B21_TFA_LegendaryStarsNative.RequestQuestReward(pendingRank)
EndFunction

Bool Function HasConvertedVernonReward(Quest introduction, Form item)
    ; A newer conversion may already deliver this row through its generic reward script.
    B21:QuestRewards rewards = introduction as B21:QuestRewards
    If !rewards
        Return False
    EndIf
    Form[] items = rewards.RewardItems
    Int[] stages = rewards.ItemStages
    Int[] counts = rewards.RewardCounts
    If items == None || stages == None || counts == None
        Return False
    EndIf
    Int i = 0
    While i < items.Length && i < stages.Length && i < counts.Length
        If items[i] == item && stages[i] == 9000 && counts[i] > 0
            Return True
        EndIf
        i += 1
    EndWhile
    Return False
EndFunction

Function ShowReport()
    If RewardNames == None || RewardCounts == None
        RewardNames = new String[3]
        RewardCounts = new Int[3]
    EndIf
    String mode = "Uplink"
    If Snapshot[1] == 1
        mode = "Decryption"
    EndIf
    B21:B21_TFA_DailyOpsNative.ShowReport(Fusion:Form.GetName(B21:B21_TFA_DailyOpsNative.Member(Site, 0)), mode, Fusion:Form.GetName(B21:B21_TFA_DailyOpsNative.Member(EnemyFaction, 0)), MutationName, Snapshot[7], Snapshot[6] as Int, PriorTiers, RewardNames, RewardCounts, DoubleMutation)
EndFunction

Function Leave(Bool failed = False)
    If Snapshot[2] == 0
        Return
    EndIf
    ; A player who fast travelled out is already gone, so travel is neither prepared nor reversed.
    Bool atSite = Site != None && Game.GetPlayer().IsInLocation(B21:B21_TFA_DailyOpsNative.Member(Site, 0) as Location)
    If atSite && !B21:B21_TFA_MissionTravel.Prepare()
        Return
    EndIf
    If failed && Snapshot[2] > 1 && Snapshot[2] < 7
        If Objective > 0
            SetObjectiveFailed(Objective)
            FailedObjective = Objective
        EndIf
        Debug.Notification("Daily Op failed: you left the operation.")
    EndIf
    Snapshot = new Float[10]
    Snapshot[0] = 1.0
    B21:B21_TFA_DailyOpsNative.PublishHUD(Snapshot, "", False, 0)
    If ReturnPoint
        If atSite
            B21:B21_TFA_TeamNative.ExpectArrival()
            Game.GetPlayer().MoveTo(ReturnPoint)
        EndIf
        ReturnPoint.Delete()
        ReturnPoint = None
    EndIf
    UnregisterForAllRemoteEvents()
    RegisterForRemoteEvent(Game.GetPlayer(), "OnPlayerLoadGame")
    Int i = 0
    While i < Enemies.GetCount()
        Actor enemy = Enemies.GetAt(i) as Actor
        If enemy
            enemy.RemoveSpell(Mutation)
            If SecondMutation
                enemy.RemoveSpell(SecondMutation)
            EndIf
            enemy.DisableNoWait()
            Retired.Add(enemy)
        EndIf
        i += 1
    EndWhile
    Enemies.RemoveAll()
    i = 0
    While i < Enabled.Length
        Enabled[i].DisableNoWait()
        i += 1
    EndWhile
    i = 0
    While i < Disabled.Length
        Disabled[i].EnableNoWait()
        i += 1
    EndWhile
    i = 0
    While i < Stations.Length
        If Stations[i]
            Stations[i].Reset()
            Stations[i].BlockActivation(False, False)
        EndIf
        i += 1
    EndWhile
    B21:B21_TFA_DailyOpsNative.HoldStations(Snapshot, Stations)
    Target.Clear()
    Destination.Clear()
    If Objective > 0 && Objective != FailedObjective
        SetObjectiveDisplayed(Objective, False)
    EndIf
    Objective = 0
    SiteBound = False
    HoldableStations = -1
    EnteredArea = False
    SetActive(False)
EndFunction

Event OnTimer(Int aiTimerID)
    If aiTimerID != 1
        Return
    EndIf
    If !Busy
        Busy = True
        If Snapshot[2] > 0 && !Game.GetPlayer().IsDead()
            If !Game.GetPlayer().IsInLocation(B21:B21_TFA_DailyOpsNative.Member(Site, 0) as Location)
                Leave(True)
                Busy = False
                StartTimer(1.0, 1)
                Return
            EndIf
            If !SiteBound
                If !ResolveLoadedSite()
                    Debug.MessageBox("The operation's stations could not be restored. Leaving the operation.")
                    Leave()
                    Busy = False
                    StartTimer(1.0, 1)
                    Return
                EndIf
                Int station = 0
                While station < Stations.Length
                    SetEnabled(Stations[station], True)
                    RegisterForRemoteEvent(Stations[station], "OnActivate")
                    station += 1
                EndWhile
                ApplyList(8, False)
                ApplyList(7, True)
                RegisterExits()
                SetEnabled(StartTrigger, True)
                RegisterForRemoteEvent(StartTrigger, "OnTriggerEnter")
                SiteBound = True
            EndIf
            AdvanceClock()
            If Snapshot[2] == 1 && (EnteredArea || B21:B21_TFA_DailyOpsNative.InStartArea(StartTrigger))
                Change(1)
                LastClock = B21:B21_TFA_DailyOpsNative.ActiveSeconds()
            EndIf
            ObserveDeaths()
            Refresh()
            If Snapshot[2] == 7 && Snapshot[9] <= 0.0
                Leave()
            ElseIf Snapshot[2] > 1 && Snapshot[2] < 7 && Snapshot[2] != 6 && LastClock - LastSpawn >= 4.0 && Living.Length < 8
                If SpawnCount < 200
                    If !Spawn(False)
                        Debug.MessageBox("The operation's reinforcements could not spawn. Leaving the operation.")
                        Leave()
                    EndIf
                    LastSpawn = LastClock
                Else
                    Debug.MessageBox("The operation reached its reinforcement limit. Leaving the operation.")
                    Leave()
                EndIf
            EndIf
        EndIf
        Int i = Retired.Length - 1
        While i >= 0
            If !Retired[i] || !Retired[i].Is3DLoaded()
                If Retired[i]
                    Retired[i].Delete()
                EndIf
                Retired.Remove(i)
            EndIf
            i -= 1
        EndWhile
        RewardVernonDodge()
        i = 0
        While i < PendingRewards.Length
            If Game.GetPlayer().GetValue(PendingRewards[i]) > 0
                B21_TFA_LegendaryStarsNative.RequestQuestReward(PendingRewards[i])
            EndIf
            i += 1
        EndWhile
        Busy = False
    EndIf
    StartTimer(1.0, 1)
EndEvent
