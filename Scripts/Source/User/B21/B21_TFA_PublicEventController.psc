ScriptName B21:B21_TFA_PublicEventController Extends Quest

CustomEvent B21EmoteV1

Function PublishEmote(Int aiVersion, Actor akPlayer, String asPlugin, Int aiSourceID, Int aiCategoryID)
    If aiVersion != 1 || akPlayer != Game.GetPlayer() || asPlugin != "SeventySix.esm" || aiSourceID <= 0 || aiCategoryID <= 0
        Return
    EndIf
    Var[] args = New Var[5]
    args[0] = aiVersion
    args[1] = akPlayer
    args[2] = asPlugin
    args[3] = aiSourceID
    args[4] = aiCategoryID
    SendCustomEvent("B21EmoteV1", args)
EndFunction

Quest[] Property PublicEvents Auto Const Mandatory
Quest[] Property EnabledPublicEvents Auto Const Mandatory
GlobalVariable Property PublicEventSelectionGlobal Auto Const Mandatory
Location Property PublicEventLocation Auto Const Mandatory
Int Property PublicEventSelectionValue Auto Const Mandatory
; Parallel arrays, one row per regional slot. The regionManager Story Manager
; branch only enters a region's event nodes when the sent keyword is that
; region's LocRegion* keyword; SQ_RegionManagerGeneral reaches none of them.
GlobalVariable[] Property DebugRegionalSelectorGlobals Auto Const Mandatory
Location[] Property DebugRegionalStoryLocations Auto Const Mandatory
Keyword[] Property DebugRegionalStoryKeywords Auto Const Mandatory
; Line in the Sand has no regional node, and its SeventySix QuickPlay node never
; runs, so Tales adds a node for its start keyword to the on-demand event branch.
Keyword Property OnDemandStoryKeyword Auto Const Mandatory
Location Property OnDemandStoryLocation Auto Const Mandatory
; Nothing in FO4 sends the script event that offers activities, so Tales mirrors the
; ActivityManager branch (B21_TFA_smbn_ActivityManager) and this keyword ticks it. The
; branch runs one scheduled activity at a time; activities the player starts (Riding
; Shotgun, Encryptid, Powering Up, Defend) enter through their own SeventySix nodes, so
; they are not counted and can run on top of the scheduled one.
Keyword Property ActivityDispatchKeyword Auto Const Mandatory
; The branch holds one node per region; each tests this global for its region index.
GlobalVariable Property ActivityRegionSelector Auto Const Mandatory

; Primal Cuts (54B3F3) takes its hunting ground from the story event that starts it.
; One site per region at most, parallel to Regions.
Keyword Property PrimalCutsKeyword Auto Const Mandatory
Location[] Property PrimalCutsSites Auto Const Mandatory
; Enable parent of the drums of every hunting ground and of Grahm's whole cookout.
ObjectReference Property MeatWeekMarker Auto Const Mandatory
Potion Property PrimeMeat Auto Const Mandatory

; Events and activities are offered only near the player: in their region or a
; neighbouring one. Per scheduled quest, the region mask (bit i = Regions[i],
; 0 = anywhere in Appalachia) and the aliases that show the player has engaged.
Location Property AppalachiaLocation Auto Const Mandatory
Location[] Property Regions Auto Const Mandatory
Int[] Property RegionNeighborMasks Auto Const Mandatory

Struct ScheduledQuest
    Quest EventQuest
    Int RegionMask
    Int EngageLocationAlias = -1
    Int AnchorRefAlias = -1
    Bool Activity
EndStruct

ScheduledQuest[] Property ScheduledQuests Auto Const Mandatory

; FO4 has no PEPF records, so the event playlists convert to nothing. These form
; lists carry the same payload, an ordered roster of event quests weighted by
; repetition, and the cursor global is the position in the default playlist.
FormList Property DefaultPlaylist Auto Const Mandatory
GlobalVariable Property PlaylistCursor Auto Const Mandatory
GlobalVariable Property PlaylistIntervalMinutes Auto Const Mandatory
; Seasonal playlists run while their enable global is set, with default events in
; between. Parallel arrays.
FormList[] Property SeasonalPlaylists Auto Const
GlobalVariable[] Property SeasonalPlaylistGlobals Auto Const

; Roots whose event anchor is a location ref type rather than a fixed marker
; (Free Range 498662, Tunnel of Love 65B0A8) only resolve their centre alias
; after the quest has filled, so anything anchor-dependent has to wait for it.
Int[] Property AnchorAliasIDs Auto Const Mandatory
Quest[] Property AnchorAliasQuests Auto Const Mandatory

Quest ActiveEvent
Bool PlaylistInitialized = False
Int DebugEventIndex = -1
Bool DebugOperationInProgress = False

Float PublicEventIntervalSeconds = 1200.0
; Retired timers from saves made before the pacing pulse; they only re-arm the pulse.
Int PublicEventTimerID = 76
Int ActivityTimerID = 78

; One pulse paces both schedules. Their clocks run only while the player is in
; Appalachia, and a fresh character gets its first activity 5 minutes and its
; first event 10 minutes after arriving. An event and an activity never start
; on the same pulse.
Int PacingTimerID = 79
Float PacingPulseSeconds = 60.0
Float ActivityIntervalSeconds = 600.0
Float NextActivitySeconds = 300.0
Float NextEventSeconds = 600.0
Float SecondsSinceEventTick = 0.0

; A scheduled event or activity starts and shows in the Pip-Boy, but its timers
; stay held until the player engages: enters its location or comes within
; EngageDistance of its anchor. Once engaged it runs to its end. One that is
; never engaged is withdrawn quietly when the next offer is due or when the
; player leaves its region and the neighbouring ones.
Int EngagementTimerID = 80
Float EngagementPollSeconds = 5.0
Float EngageDistance = 6000.0
Int AnywhereSelectorValue = 99
Quest TrackedEvent
Bool TrackedEventEngaged = False
Quest TrackedActivity
Bool TrackedActivityEngaged = False
; 1 = B21 timer scripts accept HoldTimers, -1 = an older master without it, 0 = unknown.
Int TimerHoldSupport = 0

Float SeasonalPlaylistCooldownSeconds = 3540.0
Float SeasonalCooldownRemaining = 0.0
Int SeasonalCursor = 0

; A running roster event whose stage stops changing is released after these
; delays, so a hollow, idle or save-carried event cannot hold the rotation.
; Events this controller did not start (e.g. an old save's load-time Feed the
; People) get the shorter limit; both exceed the events' own clocks.
Float ForeignEventStallSeconds = 1200.0
Float DispatchedEventStallSeconds = 2400.0
Float LastTimerDelaySeconds = 0.0
Int DispatchedEventFormID = 0
Int WatchedEventFormID = 0
Int WatchedEventStage = -1
Float WatchedStalledSeconds = 0.0
Int RecoveredEventFormID = 0
Int CurrentOfferMask = -1
Int WithdrawnEventFormID = 0

Event OnQuestInit()
    Debug.Trace("[B21 PublicEvent] controller initialized", 0)
    Actor player = Game.GetPlayer()
    If player != None
        RegisterForRemoteEvent(player, "OnPlayerLoadGame")
    Else
        Debug.Trace("[B21 PublicEvent] controller could not register player load event: player is None", 0)
    EndIf
    ReconcileActiveEvent()
    StartEventTimers()
    AdoptRunningScheduledQuests()
    ArmPacingPulse()
    ArmEngagementPoll()
EndEvent

Event Actor.OnPlayerLoadGame(Actor akSender)
    Debug.Trace("[B21 PublicEvent] player load sender=" + akSender as String, 0)
    ; A save taken during a latent debug dispatch would otherwise block rotation forever.
    DebugOperationInProgress = False
    ReconcileActiveEvent()
    StartEventTimers()
    CancelTimer(PublicEventTimerID)
    CancelTimer(ActivityTimerID)
    AdoptRunningScheduledQuests()
    ArmPacingPulse()
    ArmEngagementPoll()
EndEvent

Function StartEventTimers()
    B21:B21_TFA_PublicEventTimers eventTimers = (Self as Quest) as B21:B21_TFA_PublicEventTimers
    If eventTimers != None
        eventTimers.ReconcileTimers()
    EndIf
EndFunction

Event OnTimer(Int aiTimerID)
    If aiTimerID == EngagementTimerID
        CheckEngagement()
        ArmEngagementPoll()
    ElseIf aiTimerID == PacingTimerID || aiTimerID == PublicEventTimerID || aiTimerID == ActivityTimerID
        PacingPulse()
        ArmPacingPulse()
    EndIf
EndEvent

Function ArmPacingPulse()
    CancelTimer(PacingTimerID)
    StartTimer(PacingPulseSeconds, PacingTimerID)
EndFunction

Function PacingPulse()
    Actor player = Game.GetPlayer()
    If player == None
        Return
    EndIf
    Int regionIndex = PlayerRegion(player)
    Bool inAppalachia = regionIndex >= 0 || (AppalachiaLocation != None && player.IsInLocation(AppalachiaLocation))
    Int offerMask = 0
    If regionIndex >= 0 && RegionNeighborMasks != None && regionIndex < RegionNeighborMasks.Length
        offerMask = RegionNeighborMasks[regionIndex]
    EndIf
    WithdrawOutOfReach(inAppalachia, offerMask)
    If !inAppalachia
        Return
    EndIf

    NextActivitySeconds -= PacingPulseSeconds
    NextEventSeconds -= PacingPulseSeconds
    SecondsSinceEventTick += PacingPulseSeconds
    If NextEventSeconds <= 0.0
        Debug.Trace("[B21 PublicEvent] event offer due region=" + regionIndex + " offerMask=" + offerMask, 0)
        If TrackedEvent != None && !TrackedEventEngaged && TrackedEvent.IsRunning()
            WithdrawScheduledQuest(TrackedEvent, "the next event is due")
        EndIf
        LastTimerDelaySeconds = SecondsSinceEventTick
        SecondsSinceEventTick = 0.0
        CurrentOfferMask = offerMask
        TryStartPublicEvent()
        CurrentOfferMask = -1
        NextEventSeconds = PlaylistIntervalSeconds()
        If NextActivitySeconds < PacingPulseSeconds
            NextActivitySeconds = PacingPulseSeconds
        EndIf
    ElseIf NextActivitySeconds <= 0.0
        DispatchActivities(player, offerMask)
        NextActivitySeconds = ActivityIntervalSeconds
    EndIf
    ; Vertibot patrols, the launch-card patrol and random air drops share this pulse
    ; (B21_TFA_qust_VertibotEvents, called by name).
    Quest vertibotQuest = Game.GetFormFromFile(0x00FFF3C0, "B21_TalesFromAppalachia.esm") as Quest
    ScriptObject vertibotEvents
    If vertibotQuest != None
        vertibotEvents = vertibotQuest.CastAs("B21:B21_TFA_VertibotEvents")
    EndIf
    If vertibotEvents != None
        Var[] pulseArgs = new Var[2]
        pulseArgs[0] = player
        pulseArgs[1] = PacingPulseSeconds
        vertibotEvents.CallFunction("Pulse", pulseArgs)
    EndIf
    ; Roaming hordes, swarms and wandering bosses share it too (B21_TFA_RoamingEvents, called by name).
    Var[] roamingArgs = new Var[5]
    roamingArgs[0] = player
    roamingArgs[1] = player.GetCurrentLocation()
    If regionIndex >= 0 && regionIndex < Regions.Length
        roamingArgs[1] = Regions[regionIndex]
    EndIf
    roamingArgs[2] = inAppalachia
    roamingArgs[3] = TrackedEventEngaged || TrackedActivityEngaged
    roamingArgs[4] = PacingPulseSeconds
    Utility.CallGlobalFunction("B21:B21_TFA_RoamingEvents", "Pulse", roamingArgs)
    ArmEngagementPoll()
EndFunction

Int Function PlayerRegion(Actor akPlayer)
    If Regions == None
        Return -1
    EndIf
    Int index = 0
    While index < Regions.Length
        If Regions[index] != None && akPlayer.IsInLocation(Regions[index])
            Return index
        EndIf
        index += 1
    EndWhile
    Return -1
EndFunction

Bool Function HasCommonRegion(Int aiMaskA, Int aiMaskB)
    Int bit = 1
    Int index = 0
    While index < 16
        If (aiMaskA / bit) % 2 == 1 && (aiMaskB / bit) % 2 == 1
            Return True
        EndIf
        bit *= 2
        index += 1
    EndWhile
    Return False
EndFunction

Int Function RegionBit(Int aiRegion)
    Int bit = 1
    Int index = 0
    While index < aiRegion
        bit *= 2
        index += 1
    EndWhile
    Return bit
EndFunction

Int Function FindScheduledRow(Quest akQuest)
    If ScheduledQuests == None || akQuest == None
        Return -1
    EndIf
    Int formID = akQuest.GetFormID()
    Int index = 0
    While index < ScheduledQuests.Length
        Quest rowQuest = ScheduledQuests[index].EventQuest
        If rowQuest != None && rowQuest.GetFormID() == formID
            Return index
        EndIf
        index += 1
    EndWhile
    Return -1
EndFunction

; CurrentOfferMask is the player's region and neighbours while a pulse is offering,
; and -1 (no restriction) for debug starts.
Bool Function IsOfferable(Quest akQuest)
    If CurrentOfferMask < 0
        Return True
    EndIf
    If !IsWithinEventHours(akQuest)
        Debug.Trace("[B21 PublicEvent] skip: quest=" + akQuest + " only runs at night", 0)
        Return False
    EndIf
    Int row = FindScheduledRow(akQuest)
    If row < 0 || ScheduledQuests[row].RegionMask == 0
        Return True
    EndIf
    Return HasCommonRegion(ScheduledQuests[row].RegionMask, CurrentOfferMask)
EndFunction

; Campfire Tales (E01C_Tales_Dark) gates all its dialogue on IsTimeSpanNight OR IsTimeSpanMidnight,
; so a daytime start leaves Penny with no start line.
Bool Function IsWithinEventHours(Quest akQuest)
    If akQuest != Game.GetFormFromFile(0x004648C3, "SeventySix.esm") as Quest
        Return True
    EndIf
    Float now = Utility.GetCurrentGameTime()
    Float hour = (now - Math.Floor(now)) * 24.0
    Return IsInTimeSpan(hour, "fTimeSpanNightStart", "fTimeSpanNightEnd") || IsInTimeSpan(hour, "fTimeSpanMidnightStart", "fTimeSpanMidnightEnd")
EndFunction

; Same rule as the engine's Calendar::CheckTimeSpan, including spans that wrap past midnight.
Bool Function IsInTimeSpan(Float afHour, String asStartSetting, String asEndSetting)
    Float spanStart = Game.GetGameSettingFloat(asStartSetting)
    Float spanEnd = Game.GetGameSettingFloat(asEndSetting)
    If spanEnd <= spanStart
        Return afHour >= spanStart || afHour < spanEnd
    EndIf
    Return afHour >= spanStart && afHour < spanEnd
EndFunction

Bool Function IsWithinReach(Quest akQuest, Bool abInAppalachia, Int aiOfferMask)
    If !abInAppalachia
        Return False
    EndIf
    Int row = FindScheduledRow(akQuest)
    If row < 0 || ScheduledQuests[row].RegionMask == 0
        Return True
    EndIf
    Return HasCommonRegion(ScheduledQuests[row].RegionMask, aiOfferMask)
EndFunction

Function WithdrawOutOfReach(Bool abInAppalachia, Int aiOfferMask)
    If TrackedEvent != None && !TrackedEventEngaged && TrackedEvent.IsRunning() && !IsWithinReach(TrackedEvent, abInAppalachia, aiOfferMask)
        WithdrawScheduledQuest(TrackedEvent, "the player left its region")
    EndIf
    If TrackedActivity != None && !TrackedActivityEngaged && TrackedActivity.IsRunning() && !IsWithinReach(TrackedActivity, abInAppalachia, aiOfferMask)
        WithdrawScheduledQuest(TrackedActivity, "the player left its region")
    EndIf
EndFunction

; The quest's own shutdown runs (aliases, RunOnStop stages); nothing reports a failure.
Function WithdrawScheduledQuest(Quest akQuest, String asReason)
    Debug.Trace("[B21 PublicEvent] withdrawing unengaged quest=" + akQuest + " because " + asReason, 0)
    If akQuest == TrackedEvent
        TrackedEvent = None
        TrackedEventEngaged = False
        If ActiveEvent != None && ActiveEvent.GetFormID() == akQuest.GetFormID()
            ActiveEvent = None
        EndIf
        RecoveredEventFormID = akQuest.GetFormID()
        WithdrawnEventFormID = RecoveredEventFormID
    ElseIf akQuest == TrackedActivity
        TrackedActivity = None
        TrackedActivityEngaged = False
    EndIf
    StopScheduledQuest(akQuest)
EndFunction

Function StopScheduledQuest(Quest akQuest)
    akQuest.Stop()
EndFunction

; Saves from before engagement tracking can carry a running event or activity the
; player never went near; it is held like a fresh offer until the player engages.
Function AdoptRunningScheduledQuests()
    If TrackedEvent == None
        Quest runningEvent = FindRunningPublicEvent()
        If runningEvent != None
            BeginTracking(runningEvent, False)
        EndIf
    EndIf
    If TrackedActivity == None
        Quest runningActivity = FindUntrackedRunningActivity()
        If runningActivity != None
            BeginTracking(runningActivity, True)
        EndIf
    EndIf
EndFunction

Function BeginTracking(Quest akQuest, Bool abActivity)
    If abActivity
        TrackedActivity = akQuest
        TrackedActivityEngaged = False
    Else
        TrackedEvent = akQuest
        TrackedEventEngaged = False
    EndIf
    HoldTimers(akQuest, True)
    Debug.Trace("[B21 PublicEvent] holding timers until the player engages quest=" + akQuest + " activity=" + abActivity, 0)
    CheckEngagement()
    ArmEngagementPoll()
EndFunction

Function ArmEngagementPoll()
    If (TrackedEvent != None && !TrackedEventEngaged) || (TrackedActivity != None && !TrackedActivityEngaged)
        StartTimer(EngagementPollSeconds, EngagementTimerID)
    EndIf
EndFunction

Function CheckEngagement()
    If TrackedEvent != None
        If !TrackedEvent.IsRunning()
            TrackedEvent = None
            TrackedEventEngaged = False
        ElseIf !TrackedEventEngaged
            TrackedEventEngaged = IsPlayerEngaged(TrackedEvent)
            HoldTimers(TrackedEvent, !TrackedEventEngaged)
            If TrackedEventEngaged
                Debug.Trace("[B21 PublicEvent] player engaged event=" + TrackedEvent + "; timers released", 0)
            EndIf
        EndIf
    EndIf
    If TrackedActivity != None
        If !TrackedActivity.IsRunning()
            TrackedActivity = None
            TrackedActivityEngaged = False
        ElseIf !TrackedActivityEngaged
            TrackedActivityEngaged = IsPlayerEngaged(TrackedActivity)
            HoldTimers(TrackedActivity, !TrackedActivityEngaged)
            If TrackedActivityEngaged
                Debug.Trace("[B21 Activity] player engaged activity=" + TrackedActivity + "; timers released", 0)
            EndIf
        EndIf
    EndIf
EndFunction

; B21_TFA_PublicEventTimers asks before arming a fallback timer.
Bool Function IsEventProgressAllowed(Quest akQuest)
    If akQuest == None
        Return True
    EndIf
    Int formID = akQuest.GetFormID()
    If TrackedEvent != None && TrackedEvent.GetFormID() == formID
        Return TrackedEventEngaged
    EndIf
    If TrackedActivity != None && TrackedActivity.GetFormID() == formID
        Return TrackedActivityEngaged
    EndIf
    Return True
EndFunction

Bool Function IsPlayerEngaged(Quest akQuest)
    Int row = FindScheduledRow(akQuest)
    If row < 0
        Return True
    EndIf
    ScheduledQuest data = ScheduledQuests[row]
    If data.EngageLocationAlias < 0 && data.AnchorRefAlias < 0
        Return True
    EndIf
    Actor player = Game.GetPlayer()
    If data.EngageLocationAlias >= 0
        LocationAlias eventLocation = akQuest.GetAlias(data.EngageLocationAlias) as LocationAlias
        If eventLocation != None && eventLocation.GetLocation() != None && player.IsInLocation(eventLocation.GetLocation())
            Return True
        EndIf
    EndIf
    If data.AnchorRefAlias >= 0
        ObjectReference anchor = AliasReference(akQuest, data.AnchorRefAlias)
        If anchor != None && anchor.Is3DLoaded() && player.GetDistance(anchor) <= EngageDistance
            Return True
        EndIf
    EndIf
    Return False
EndFunction

ObjectReference Function AliasReference(Quest akQuest, Int aiAliasID)
    Alias found = akQuest.GetAlias(aiAliasID)
    ReferenceAlias single = found as ReferenceAlias
    If single != None
        Return single.GetReference()
    EndIf
    RefCollectionAlias collection = found as RefCollectionAlias
    If collection != None && collection.GetCount() > 0
        Return collection.GetAt(0)
    EndIf
    Return None
EndFunction

; B21:QuestTimer and B21:ObjectiveTimers are attached by the converter. Masters that
; predate their HoldTimers only let the quest timer be topped up to its full length.
Function HoldTimers(Quest akQuest, Bool abHold)
    ScriptObject questTimer = akQuest.CastAs("B21:QuestTimer")
    ScriptObject objectiveTimers = akQuest.CastAs("B21:ObjectiveTimers")
    Var[] args = new Var[1]
    args[0] = abHold
    If TimerHoldSupport >= 0
        If questTimer != None
            RecordHoldSupport(questTimer.CallFunction("HoldTimers", args))
        EndIf
        If objectiveTimers != None && TimerHoldSupport >= 0
            RecordHoldSupport(objectiveTimers.CallFunction("HoldTimers", args))
        EndIf
    EndIf
    If TimerHoldSupport < 0 && abHold && questTimer != None
        GlobalVariable timerLength = questTimer.GetPropertyValue("TimerLength") as GlobalVariable
        If timerLength != None
            Var[] seconds = new Var[1]
            seconds[0] = timerLength.GetValue()
            questTimer.CallFunction("EnsureQuestTimerRemaining", seconds)
        EndIf
    EndIf
EndFunction

Function RecordHoldSupport(Var akResult)
    If TimerHoldSupport == 0
        If akResult as Bool
            TimerHoldSupport = 1
        Else
            TimerHoldSupport = -1
            Debug.Trace("[B21 PublicEvent] converter timers cannot be held on this master; only quest timers are topped up", 1)
        EndIf
    EndIf
EndFunction

Quest Function FindUntrackedRunningActivity()
    If ScheduledQuests == None
        Return None
    EndIf
    Int index = 0
    While index < ScheduledQuests.Length
        ScheduledQuest row = ScheduledQuests[index]
        If row.Activity && row.EventQuest != None && row.EventQuest != TrackedActivity && row.EventQuest.IsRunning() && !row.EventQuest.IsStopping()
            Return row.EventQuest
        EndIf
        index += 1
    EndWhile
    Return None
EndFunction

Bool Function DispatchActivities(Actor akPlayer, Int aiOfferMask)
    If ActivityDispatchKeyword == None || ActivityRegionSelector == None
        Debug.Trace("[B21 Activity] dispatch keyword or region selector unbound", 1)
        Return False
    EndIf
    If TrackedActivity != None && TrackedActivity.IsRunning()
        If TrackedActivityEngaged
            Debug.Trace("[B21 Activity] skipped: engaged activity still running=" + TrackedActivity, 0)
            Return False
        EndIf
        WithdrawScheduledQuest(TrackedActivity, "the next activity is due")
    EndIf

    ; The player's region and its neighbours, from a random start so none is favoured.
    Int count = 0
    If Regions != None
        count = Regions.Length
    EndIf
    Int start = 0
    If count > 0
        start = Utility.RandomInt(0, count - 1)
    EndIf
    Int probed = 0
    While probed < count
        Int regionIndex = (start + probed) % count
        If HasCommonRegion(aiOfferMask, RegionBit(regionIndex)) && TryActivityNode(regionIndex, akPlayer)
            Return True
        EndIf
        probed += 1
    EndWhile
    Return TryActivityNode(AnywhereSelectorValue, akPlayer)
EndFunction

Bool Function TryActivityNode(Int aiSelectorValue, Actor akPlayer)
    ActivityRegionSelector.SetValue(aiSelectorValue as Float)
    Quest started = None
    Int attempt = 0
    While attempt < 2 && started == None
        Bool sentEvent = ActivityDispatchKeyword.SendStoryEventAndWait(akPlayer.GetCurrentLocation(), akPlayer)
        started = FindUntrackedRunningActivity()
        If sentEvent
            ; GQ_DropGovtNode (SeventySix 0004FE7D) sits on the same script-event root with no
            ; conditions and no Shares Event, so it can consume a send before this branch sees it.
            attempt += 1
        Else
            attempt = 2
        EndIf
    EndWhile
    ActivityRegionSelector.SetValue(-1.0)
    Debug.Trace("[B21 Activity] dispatch selector=" + aiSelectorValue + " started=" + started, 0)
    If started == None
        Return False
    EndIf
    BeginTracking(started, True)
    Return True
EndFunction

Float Function PlaylistIntervalSeconds()
    If PlaylistIntervalMinutes == None
        Return PublicEventIntervalSeconds
    EndIf
    Float minutes = PlaylistIntervalMinutes.GetValue()
    If minutes <= 0.0
        Return PublicEventIntervalSeconds
    EndIf
    Return minutes * 60.0
EndFunction

Function ReconcileActiveEvent()
    If ActiveEvent != None && !ActiveEvent.IsRunning()
        Debug.Trace("[B21 PublicEvent] cleared inactive event=" + ActiveEvent as String, 0)
        ActiveEvent = None
    EndIf
EndFunction

Quest Function FindRunningPublicEvent()
    If PublicEvents == None
        Return None
    EndIf

    Int index = 0
    While index < PublicEvents.Length
        Quest publicEvent = PublicEvents[index]
        If publicEvent != None
            Bool recovered = RecoveredEventFormID != 0 && publicEvent.GetFormID() == RecoveredEventFormID
            If recovered && !publicEvent.IsRunning()
                RecoveredEventFormID = 0
            ElseIf publicEvent.IsRunning() && !publicEvent.IsStopping()
                If !recovered
                    Return publicEvent
                EndIf
                ; Stop() did not take: never let the same stalled quest hold the rotation again.
                Debug.Trace("[B21 PublicEvent] ignoring recovered event that has not stopped=" + publicEvent as String, 1)
            EndIf
        EndIf
        index += 1
    EndWhile

    Return None
EndFunction

Quest Function FindBlockingEvent()
    ReconcileActiveEvent()
    If ActiveEvent != None && !ActiveEvent.IsStopping() && ActiveEvent.GetFormID() != RecoveredEventFormID
        Return ActiveEvent
    EndIf
    Return FindRunningPublicEvent()
EndFunction

Function TryStartPublicEvent()
    If DebugOperationInProgress
        Debug.Trace("[B21 PublicEvent] skipped: debug operation in progress", 0)
        Return
    EndIf

    Float elapsed = LastTimerDelaySeconds
    SeasonalCooldownRemaining -= elapsed
    ; An event withdrawn unengaged this pulse is not offered again straight away.
    Int recoveredThisCycle = WithdrawnEventFormID
    WithdrawnEventFormID = 0
    Quest blockingEvent = FindBlockingEvent()
    If blockingEvent != None && RecoverStalledEvent(blockingEvent, elapsed)
        recoveredThisCycle = RecoveredEventFormID
        blockingEvent = FindBlockingEvent()
    EndIf
    If blockingEvent != None
        ActiveEvent = blockingEvent
        Debug.Trace("[B21 PublicEvent] skipped: roster event already running=" + blockingEvent as String + " stage=" + blockingEvent.GetStage() as String, 0)
        Return
    EndIf
    ActiveEvent = None

    Actor player = Game.GetPlayer()
    If player == None
        Debug.Trace("[B21 PublicEvent] skipped: player is None", 0)
        Return
    EndIf

    If SeasonalCooldownRemaining <= 0.0 && TryStartSeasonalEvent(player, recoveredThisCycle)
        SeasonalCooldownRemaining = SeasonalPlaylistCooldownSeconds
        Return
    EndIf

    FormList playlist = DefaultPlaylist
    If playlist == None || playlist.GetSize() == 0
        Debug.Trace("[B21 PublicEvent] skipped: default playlist is empty", 0)
        Return
    EndIf

    Int count = playlist.GetSize()
    Int cursor = 0
    If PlaylistCursor != None
        cursor = PlaylistCursor.GetValue() as Int
    EndIf
    If cursor < 0 || cursor >= count
        cursor = 0
    EndIf
    If !PlaylistInitialized
        cursor = Utility.RandomInt(0, count - 1)
        PlaylistInitialized = True
    EndIf
    Debug.Trace("[B21 PublicEvent] playlist count=" + count + " cursor=" + cursor, 0)

    ; Walk the whole playlist from the cursor. A slot that cannot run right now
    ; costs that slot, not the cycle.
    Int probed = 0
    While probed < count
        Int slot = cursor + probed
        If slot >= count
            slot = slot - count
        EndIf
        Quest candidate = playlist.GetAt(slot) as Quest
        If PlaylistCursor != None
            PlaylistCursor.SetValue(((slot + 1) % count) as Float)
        EndIf
        If candidate == None
            Debug.Trace("[B21 PublicEvent] skip and advance: playlist slot=" + slot + " is not a loaded quest", 1)
        ElseIf recoveredThisCycle != 0 && candidate.GetFormID() == recoveredThisCycle
            Debug.Trace("[B21 PublicEvent] skip and advance: slot=" + slot + " was released as stalled this cycle quest=" + candidate, 0)
        ElseIf !IsOfferable(candidate)
            Debug.Trace("[B21 PublicEvent] skip and advance: slot=" + slot + " quest=" + candidate + " is outside the player's region and its neighbours", 0)
        ElseIf DispatchPublicEvent(candidate, player)
            Return
        Else
            Debug.Trace("[B21 PublicEvent] skip and advance: slot=" + slot + " quest=" + candidate + " did not start", 0)
        EndIf
        probed += 1
    EndWhile

    Debug.Trace("[B21 PublicEvent] no playlist entry could be dispatched this cycle", 0)
EndFunction

Bool Function TryStartSeasonalEvent(Actor akPlayer, Int aiSkipFormID)
    If SeasonalPlaylists == None || SeasonalPlaylistGlobals == None
        Return False
    EndIf
    Int count = SeasonalPlaylists.Length
    Int probed = 0
    While probed < count
        Int slot = (SeasonalCursor + probed) % count
        FormList playlist = SeasonalPlaylists[slot]
        GlobalVariable enabled = None
        If slot < SeasonalPlaylistGlobals.Length
            enabled = SeasonalPlaylistGlobals[slot]
        EndIf
        ; Grahm also holds his cookout for a hunter who brings Prime Meat, Meat Week or not.
        Bool invited = playlist != None && playlist.HasForm(PublicEvents[28]) && akPlayer.GetItemCount(PrimeMeat) > 0
        If playlist != None && enabled != None && (invited || enabled.GetValue() >= 1.0)
            Int entry = 0
            While entry < playlist.GetSize()
                Quest candidate = playlist.GetAt(entry) as Quest
                If candidate != None && candidate.GetFormID() != aiSkipFormID && IsOfferable(candidate) && DispatchPublicEvent(candidate, akPlayer)
                    SeasonalCursor = (slot + 1) % count
                    Debug.Trace("[B21 PublicEvent] seasonal playlist slot=" + slot + " dispatched quest=" + candidate, 0)
                    Return True
                EndIf
                entry += 1
            EndWhile
            Debug.Trace("[B21 PublicEvent] skip and advance: seasonal playlist slot=" + slot + " could not dispatch", 1)
        EndIf
        probed += 1
    EndWhile
    Return False
EndFunction

; Releases a running roster event whose stage has not changed for the stall
; limit. Stop() runs the quest's own shutdown (aliases, RunOnStop stages);
; DispatchPublicEvent resets it before its next start.
Bool Function RecoverStalledEvent(Quest akEvent, Float afElapsedSeconds)
    Int formID = akEvent.GetFormID()
    Int stage = akEvent.GetStage()
    If formID != WatchedEventFormID || stage != WatchedEventStage
        WatchedEventFormID = formID
        WatchedEventStage = stage
        WatchedStalledSeconds = 0.0
        Return False
    EndIf

    WatchedStalledSeconds += afElapsedSeconds
    Float limit = ForeignEventStallSeconds
    If formID == DispatchedEventFormID
        limit = DispatchedEventStallSeconds
    EndIf
    If WatchedStalledSeconds < limit
        Debug.Trace("[B21 PublicEvent] running event=" + akEvent + " unchanged at stage=" + stage + " for seconds=" + WatchedStalledSeconds + " limit=" + limit, 0)
        Return False
    EndIf

    Debug.Trace("[B21 PublicEvent] RECOVERY stopping stalled event=" + akEvent + " stage=" + stage + " seconds=" + WatchedStalledSeconds + " startedByController=" + (formID == DispatchedEventFormID), 1)
    WatchedEventFormID = 0
    WatchedEventStage = -1
    WatchedStalledSeconds = 0.0
    RecoveredEventFormID = formID
    If ActiveEvent != None && ActiveEvent.GetFormID() == formID
        ActiveEvent = None
    EndIf
    If TrackedEvent != None && TrackedEvent.GetFormID() == formID
        TrackedEvent = None
        TrackedEventEngaged = False
    EndIf
    StopScheduledQuest(akEvent)
    Return True
EndFunction

Bool Function DispatchPublicEvent(Quest akEvent, Actor akPlayer)
    If akEvent == None || akPlayer == None
        Return False
    EndIf
    If akEvent.IsRunning()
        If akEvent.GetFormID() == RecoveredEventFormID
            Return False
        EndIf
        ActiveEvent = akEvent
        Return True
    EndIf

    Int rosterIndex = FindPublicEventIndex(akEvent)
    If rosterIndex < 0
        Debug.Trace("[B21 PublicEvent] unavailable playlist entry=" + akEvent + " rosterIndex=" + rosterIndex, 1)
        Return False
    EndIf
    If akEvent.IsStopped() || akEvent.IsCompleted()
        akEvent.Reset()
        Debug.Trace("[B21 PublicEvent] reset candidate=" + akEvent as String, 0)
    EndIf
    Int regionalSlot = FindRegionalDispatchSlot(rosterIndex)
    Bool started = False

    If rosterIndex == 28 || rosterIndex == 32
        MeatWeekMarker.Enable()
    EndIf
    If rosterIndex == 32
        started = DispatchPrimalCuts(akEvent, akPlayer)
    ElseIf rosterIndex == 10
        started = DispatchThroughOnDemandNode(akEvent, OnDemandStoryKeyword, OnDemandStoryLocation, akPlayer)
    ElseIf regionalSlot >= 0
        started = DispatchThroughStoryManager(akEvent, regionalSlot, akPlayer)
    Else
        ; Permitted only because these roots carry no ENAM: an event-scoped quest
        ; refuses Start() outright, and the roster's support mode records which
        ; roots are unscoped.
        started = akEvent.Start()
        Debug.Trace("[B21 PublicEvent] direct start quest=" + akEvent as String + " result=" + started as String, 0)
    EndIf

    If !started || !akEvent.IsRunning()
        Debug.Trace("[B21 PublicEvent] dispatch failed quest=" + akEvent as String + " rosterIndex=" + rosterIndex as String, 1)
        Return False
    EndIf

    MarkDispatched(akEvent)
    If CurrentOfferMask >= 0
        BeginTracking(akEvent, False)
    EndIf
    ResolveEventAnchor(akEvent)
    Return True
EndFunction

Function MarkDispatched(Quest akEvent)
    ActiveEvent = akEvent
    DispatchedEventFormID = akEvent.GetFormID()
    If RecoveredEventFormID == DispatchedEventFormID
        RecoveredEventFormID = 0
    EndIf
EndFunction

Bool Function DispatchThroughStoryManager(Quest akEvent, Int aiRegionalSlot, Actor akPlayer)
    If DebugRegionalSelectorGlobals == None || DebugRegionalStoryLocations == None || DebugRegionalStoryKeywords == None
        Return False
    EndIf
    If aiRegionalSlot < 0 || aiRegionalSlot >= DebugRegionalSelectorGlobals.Length || aiRegionalSlot >= DebugRegionalStoryLocations.Length || aiRegionalSlot >= DebugRegionalStoryKeywords.Length
        Return False
    EndIf

    GlobalVariable selector = DebugRegionalSelectorGlobals[aiRegionalSlot]
    Location eventLocation = DebugRegionalStoryLocations[aiRegionalSlot]
    Keyword regionKeyword = DebugRegionalStoryKeywords[aiRegionalSlot]
    If selector == None || eventLocation == None || regionKeyword == None
        Return False
    EndIf

    Int selectorValue = GetRegionalSelectorValue(aiRegionalSlot)
    Float previousSelectionValue = selector.GetValue()
    selector.SetValue(selectorValue as Float)
    Bool sentEvent = regionKeyword.SendStoryEventAndWait(eventLocation, akPlayer)
    ; The level branch ahead of the region offers the event to RunOnce quests that
    ; do not share it. One can take the first send; it cannot start again, so the
    ; second send reaches the event node.
    If !akEvent.IsRunning()
        sentEvent = regionKeyword.SendStoryEventAndWait(eventLocation, akPlayer)
    EndIf
    selector.SetValue(previousSelectionValue)
    Debug.Trace("[B21 PublicEvent] story dispatch quest=" + akEvent as String + " slot=" + aiRegionalSlot as String + " keyword=" + regionKeyword as String + " sent=" + sentEvent as String + " running=" + akEvent.IsRunning() as String, 0)
    Return akEvent.IsRunning()
EndFunction

; The player's own region first, else a hunting ground the current offer reaches.
Bool Function DispatchPrimalCuts(Quest akEvent, Actor akPlayer)
    Int regionIndex = PlayerRegion(akPlayer)
    If regionIndex < 0 || PrimalCutsSites[regionIndex] == None
        Int start = Utility.RandomInt(0, PrimalCutsSites.Length - 1)
        Int probed = 0
        regionIndex = -1
        While regionIndex < 0 && probed < PrimalCutsSites.Length
            Int candidate = (start + probed) % PrimalCutsSites.Length
            If PrimalCutsSites[candidate] != None && (CurrentOfferMask < 0 || HasCommonRegion(CurrentOfferMask, RegionBit(candidate)))
                regionIndex = candidate
            EndIf
            probed += 1
        EndWhile
        If regionIndex < 0
            Return False
        EndIf
    EndIf
    Return DispatchThroughOnDemandNode(akEvent, PrimalCutsKeyword, PrimalCutsSites[regionIndex], akPlayer)
EndFunction

Bool Function DispatchThroughOnDemandNode(Quest akEvent, Keyword akKeyword, Location akLocation, Actor akPlayer)
    If akKeyword == None || akLocation == None
        Return False
    EndIf
    Bool sentEvent = akKeyword.SendStoryEventAndWait(akLocation, akPlayer)
    If !akEvent.IsRunning()
        ; GQ_DropGovtNode (SeventySix 0004FE7D) has no conditions and does not share the event,
        ; so it consumes the first send that reaches this root and never repeats.
        sentEvent = akKeyword.SendStoryEventAndWait(akLocation, akPlayer)
    EndIf
    Debug.Trace("[B21 PublicEvent] on-demand dispatch quest=" + akEvent as String + " keyword=" + akKeyword as String + " location=" + akLocation as String + " sent=" + sentEvent as String + " running=" + akEvent.IsRunning() as String, 0)
    Return akEvent.IsRunning()
EndFunction

Function ResolveEventAnchor(Quest akEvent)
    ; Free Range and Tunnel of Love anchor on a location ref type, so the centre
    ; alias is empty for a moment after the start. Report whether it resolved
    ; rather than acting on an empty alias.
    If AnchorAliasQuests == None || AnchorAliasIDs == None
        Return
    EndIf
    Int index = 0
    While index < AnchorAliasQuests.Length && index < AnchorAliasIDs.Length
        If AnchorAliasQuests[index] == akEvent
            Int aliasID = AnchorAliasIDs[index]
            Int attempts = 0
            While attempts < 10
                ReferenceAlias anchor = akEvent.GetAlias(aliasID) as ReferenceAlias
                If anchor != None && anchor.GetReference() != None
                    Debug.Trace("[B21 PublicEvent] anchor resolved quest=" + akEvent as String + " alias=" + aliasID as String + " ref=" + anchor.GetReference() as String, 0)
                    Return
                EndIf
                Utility.Wait(1.0)
                attempts += 1
            EndWhile
            Debug.Trace("[B21 PublicEvent] anchor did NOT resolve quest=" + akEvent as String + " alias=" + aliasID as String, 1)
            Return
        EndIf
        index += 1
    EndWhile
EndFunction

Function DebugLogAll()
    If PublicEvents == None
        Debug.Trace("[B21 PublicEvent Debug] roster is None", 0)
        Return
    EndIf

    Debug.Trace("[B21 PublicEvent Debug] roster begin count=" + PublicEvents.Length as String, 0)
    Int index = 0
    While index < PublicEvents.Length
        Quest publicEvent = PublicEvents[index]
        If publicEvent == None
            Debug.Trace("[B21 PublicEvent Debug] index=" + index as String + " support=" + GetDebugSupportMode(index) + " quest=None", 0)
        Else
            Debug.Trace("[B21 PublicEvent Debug] index=" + index as String + " support=" + GetDebugSupportMode(index) + " quest=" + publicEvent as String + " running=" + publicEvent.IsRunning() as String + " stopped=" + publicEvent.IsStopped() as String + " completed=" + publicEvent.IsCompleted() as String + " stage=" + publicEvent.GetStage() as String, 0)
        EndIf
        index += 1
    EndWhile
    Debug.Trace("[B21 PublicEvent Debug] roster end", 0)
EndFunction

Function DebugStart(Int aiIndex)
    If DebugOperationInProgress
        Debug.Trace("[B21 PublicEvent Debug] start refused: another debug operation is in progress", 0)
        Return
    EndIf

    DebugOperationInProgress = True
    DebugStartInternal(aiIndex)
    DebugOperationInProgress = False
EndFunction

Function DebugAdvance()
    If DebugOperationInProgress
        Debug.Trace("[B21 PublicEvent Debug] advance refused: another debug operation is in progress", 0)
        Return
    EndIf

    If PublicEvents == None || PublicEvents.Length == 0
        Debug.Trace("[B21 PublicEvent Debug] advance skipped: roster is empty", 0)
        Return
    EndIf

    ReconcileActiveEvent()
    Quest runningEvent = FindRunningPublicEvent()
    If runningEvent != None
        ActiveEvent = runningEvent
        Debug.Trace("[B21 PublicEvent Debug] advance refused: roster event still running index=" + FindPublicEventIndex(runningEvent) as String + " quest=" + runningEvent as String, 0)
        Return
    EndIf

    DebugOperationInProgress = True
    Int nextIndex = DebugEventIndex + 1
    If nextIndex < 0 || nextIndex >= PublicEvents.Length
        nextIndex = 0
    EndIf
    DebugEventIndex = nextIndex
    Debug.Trace("[B21 PublicEvent Debug] advance selected index=" + nextIndex as String, 0)
    DebugStartInternal(nextIndex)
    DebugOperationInProgress = False
EndFunction

Function DebugStartInternal(Int aiIndex)
    Quest selectedEvent = GetPublicEventForDebug(aiIndex)
    If selectedEvent == None
        DebugEventIndex = aiIndex
        Return
    EndIf

    ReconcileActiveEvent()
    Quest runningEvent = FindRunningPublicEvent()
    If runningEvent != None
        ActiveEvent = runningEvent
        Debug.Trace("[B21 PublicEvent Debug] start refused: roster event already running index=" + FindPublicEventIndex(runningEvent) as String + " quest=" + runningEvent as String, 0)
        Return
    EndIf

    If selectedEvent.IsStopped() || selectedEvent.IsCompleted()
        selectedEvent.Reset()
        Debug.Trace("[B21 PublicEvent Debug] reset candidate before direct start index=" + aiIndex as String + " quest=" + selectedEvent as String, 0)
    EndIf

    DebugEventIndex = aiIndex
    If aiIndex == 32
        DispatchPublicEvent(selectedEvent, Game.GetPlayer())
        Return
    EndIf
    If aiIndex == 10
        DebugDispatchOnDemand(aiIndex, selectedEvent)
        Return
    EndIf

    Int regionalSlot = FindRegionalDispatchSlot(aiIndex)
    If regionalSlot >= 0
        DebugDispatchRegional(aiIndex, regionalSlot, selectedEvent)
        Return
    EndIf

    Debug.Trace("[B21 PublicEvent Debug] DIRECT START permitted only because converted QUST has no ENAM index=" + aiIndex as String + " quest=" + selectedEvent as String, 1)
    Bool startedEvent = selectedEvent.Start()
    Debug.Trace("[B21 PublicEvent Debug] direct start result=" + startedEvent as String + " running=" + selectedEvent.IsRunning() as String + " stopped=" + selectedEvent.IsStopped() as String + " completed=" + selectedEvent.IsCompleted() as String + " stage=" + selectedEvent.GetStage() as String, 0)
    If selectedEvent.IsRunning()
        MarkDispatched(selectedEvent)
    EndIf
EndFunction

Function DebugDispatchRegional(Int aiIndex, Int aiRegionalSlot, Quest akEvent)
    Actor player = Game.GetPlayer()
    Debug.Trace("[B21 PublicEvent Debug] STORY MANAGER dispatch index=" + aiIndex as String + " slot=" + aiRegionalSlot as String, 1)
    Bool started = DispatchThroughStoryManager(akEvent, aiRegionalSlot, player)
    Debug.Trace("[B21 PublicEvent Debug] Story Manager result=" + started as String + " running=" + akEvent.IsRunning() as String + " stage=" + akEvent.GetStage() as String, 0)
    If akEvent.IsRunning()
        MarkDispatched(akEvent)
    EndIf
EndFunction

Function DebugDispatchOnDemand(Int aiIndex, Quest akEvent)
    Actor player = Game.GetPlayer()
    Debug.Trace("[B21 PublicEvent Debug] ON-DEMAND STORY MANAGER dispatch index=" + aiIndex as String, 1)
    Bool started = DispatchThroughOnDemandNode(akEvent, OnDemandStoryKeyword, OnDemandStoryLocation, player)
    Debug.Trace("[B21 PublicEvent Debug] On-demand result=" + started as String + " running=" + akEvent.IsRunning() as String + " stage=" + akEvent.GetStage() as String, 0)
    If akEvent.IsRunning()
        MarkDispatched(akEvent)
    EndIf
EndFunction

Quest Function GetPublicEventForDebug(Int aiIndex)
    If PublicEvents == None
        Debug.Trace("[B21 PublicEvent Debug] invalid index=" + aiIndex as String + ": roster is None", 0)
        Return None
    EndIf
    If aiIndex < 0 || aiIndex >= PublicEvents.Length
        Debug.Trace("[B21 PublicEvent Debug] invalid index=" + aiIndex as String + " validRange=0.." + (PublicEvents.Length - 1) as String, 0)
        Return None
    EndIf

    Quest selectedEvent = PublicEvents[aiIndex]
    If selectedEvent == None
        Debug.Trace("[B21 PublicEvent Debug] unavailable index=" + aiIndex as String + " reason=quest binding is None (missing from current SeventySix.esm)", 1)
    EndIf
    Return selectedEvent
EndFunction

Int Function FindPublicEventIndex(Quest akEvent)
    If PublicEvents == None || akEvent == None
        Return -1
    EndIf

    ; Attached script objects can differ while identifying the same native quest.
    Int eventFormID = akEvent.GetFormID()
    Int index = 0
    While index < PublicEvents.Length
        Quest rosterEvent = PublicEvents[index]
        If rosterEvent != None && rosterEvent.GetFormID() == eventFormID
            Return index
        EndIf
        index += 1
    EndWhile
    Return -1
EndFunction

Int Function FindRegionalDispatchSlot(Int aiIndex)
    If aiIndex == 9
        Return 0
    ElseIf aiIndex == 11
        Return 1
    ElseIf aiIndex == 14
        Return 2
    ElseIf aiIndex == 20
        Return 3
    ElseIf aiIndex == 23
        Return 4
    ElseIf aiIndex == 25
        Return 5
    ElseIf aiIndex == 21
        Return 6
    EndIf
    Return -1
EndFunction

Int Function GetRegionalSelectorValue(Int aiRegionalSlot)
    If aiRegionalSlot == 0
        Return 3
    ElseIf aiRegionalSlot == 1
        Return 1
    ElseIf aiRegionalSlot == 2
        Return 4
    ElseIf aiRegionalSlot == 3
        Return 2
    ElseIf aiRegionalSlot == 4
        Return 3
    ElseIf aiRegionalSlot == 5
        Return 1
    ElseIf aiRegionalSlot == 6
        Return 6
    EndIf
    Return -1
EndFunction

String Function GetDebugSupportMode(Int aiIndex)
    If PublicEvents == None || aiIndex < 0 || aiIndex >= PublicEvents.Length || PublicEvents[aiIndex] == None
        Return "unavailable-missing"
    ElseIf aiIndex == 10 || aiIndex == 32 || FindRegionalDispatchSlot(aiIndex) >= 0
        Return "story-manager"
    EndIf
    Return "direct-no-ENAM"
EndFunction

Function DebugDispatchActivities()
    Debug.Trace("[B21 Activity Debug] manual dispatch", 1)
    Actor player = Game.GetPlayer()
    Int regionIndex = PlayerRegion(player)
    Int offerMask = 0
    If regionIndex >= 0
        offerMask = RegionNeighborMasks[regionIndex]
    EndIf
    Bool started = DispatchActivities(player, offerMask)
    Debug.Trace("[B21 Activity Debug] manual dispatch region=" + regionIndex + " started=" + started, 0)
EndFunction
