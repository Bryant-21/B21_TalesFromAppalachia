ScriptName B21:B21_TFA_FissureBridge Extends Quest

; Every converted fissure site is sealed: the RubbleCap and CoverFX placements are
; enabled and the site's EnableMarker (the enable parent of the radiation hazards,
; the ScorchbeastFireFissure ambience and the low-yield ultracite veins) is
; Initially Disabled. Nothing in Fallout 4 sends the story event of the quest that
; opens a site, EN07_MQ_Fissure_SpawnerQuest, so without this every site stays capped.

Int[] Property FissureCapIDs Auto Const Mandatory
Int[] Property FissureCoverFXIDs Auto Const Mandatory
ObjectReference[] Property FissureEnableMarkers Auto Const Mandatory
Location[] Property FissureLocations Auto Const Mandatory
Quest Property FissureSpawnerQuest Auto Const Mandatory
Keyword Property FissureStartKeyword Auto Const Mandatory

Int SweepTimerID = 1
Float FirstSweepDelay = 5.0
Float SweepInterval = 600.0
Int NextLocationIndex = 0
ObjectReference[] FissureCaps
ObjectReference[] FissureCoverFX
Bool Reconciling = False
Bool LocalSitesInitialized = False
ObjectReference[] LocalOpenings
ObjectReference[] LocalCaps
ObjectReference[] MutedRefs
ObjectReference[] MutedOpenings
Bool[] MutedWasDisabled

Function Log(String asMessage)
    Debug.Trace("[B21_TFA_FissureBridge] " + asMessage)
EndFunction

Event OnQuestInit()
    Actor player = Game.GetPlayer()
    If player != None
        RegisterForRemoteEvent(player, "OnPlayerLoadGame")
    EndIf
    StartTimer(FirstSweepDelay, SweepTimerID)
EndEvent

Event Actor.OnPlayerLoadGame(Actor akSender)
    If akSender == Game.GetPlayer()
        Reconciling = False
        StartTimer(FirstSweepDelay, SweepTimerID)
    EndIf
EndEvent

Event OnTimer(Int aiTimerID)
    If aiTimerID != SweepTimerID
        Return
    EndIf

    OpenFissureSites()
    EnsureEncounterRunning()
    StartTimer(SweepInterval, SweepTimerID)
EndEvent

Function OpenFissureSites()
    If Reconciling
        Return
    EndIf
    Reconciling = True
    FissureCaps = ResolveSites(FissureCapIDs)
    FissureCoverFX = ResolveSites(FissureCoverFXIDs)
    Int i = 0
    While i < FissureCaps.Length
        SetDisabled(FissureCaps[i], !IsNuked(FissureCaps[i]))
        i += 1
    EndWhile
    i = 0
    While i < FissureCoverFX.Length
        SetDisabled(FissureCoverFX[i], !IsNuked(SiteAnchor(FissureCoverFX[i])))
        i += 1
    EndWhile
    i = 0
    While i < FissureEnableMarkers.Length
        ObjectReference marker = FissureEnableMarkers[i]
        SetDisabled(marker, IsNuked(SiteAnchor(marker)))
        i += 1
    EndWhile
    EN07_FissureQuestScript encounter = FissureSpawnerQuest as EN07_FissureQuestScript
    If encounter != None && FissureSpawnerQuest.IsRunning() && IsNuked(encounter.Fissure.GetReference())
        If !FissureSpawnerQuest.GetStageDone(100)
            FissureSpawnerQuest.SetStage(100)
        EndIf
        FissureSpawnerQuest.Stop()
        Log("closed the active fissure encounter inside a nuclear zone")
    EndIf
    ReconcileLocalOpenings()
    Reconciling = False
EndFunction

Function ReconcileLocalOpenings()
    If !LocalSitesInitialized
        LocalOpenings = new ObjectReference[0]
        LocalCaps = new ObjectReference[0]
        MutedRefs = new ObjectReference[0]
        MutedOpenings = new ObjectReference[0]
        MutedWasDisabled = new Bool[0]
        LocalSitesInitialized = True
    EndIf
    Int i = LocalOpenings.Length - 1
    While i >= 0
        If !IsNuked(LocalOpenings[i])
            LocalCaps[i].Disable(False)
            LocalCaps[i].Delete()
            Log("reopened local fissure=" + LocalOpenings[i])
            LocalOpenings.Remove(i)
            LocalCaps.Remove(i)
        EndIf
        i -= 1
    EndWhile
    i = MutedRefs.Length - 1
    While i >= 0
        If !IsNuked(MutedOpenings[i])
            SetDisabled(MutedRefs[i], MutedWasDisabled[i])
            MutedRefs.Remove(i)
            MutedOpenings.Remove(i)
            MutedWasDisabled.Remove(i)
        EndIf
        i -= 1
    EndWhile
    Actor player = Game.GetPlayer()
    If player == None || player.IsInInterior()
        Return
    EndIf
    Int[] openingIDs = new Int[8]
    openingIDs[0] = 0x33267C
    openingIDs[1] = 0x147622
    openingIDs[2] = 0x317C86
    openingIDs[3] = 0x3A0712
    openingIDs[4] = 0x37B015
    openingIDs[5] = 0x006F2B
    openingIDs[6] = 0x33267D
    openingIDs[7] = 0x5277DE
    i = 0
    While i < openingIDs.Length
        Int rubbleID = 0x397138
        If i >= 6
            rubbleID = 0x528576
        ElseIf i >= 3
            rubbleID = 0x397137
        EndIf
        Form openingBase = Game.GetFormFromFile(openingIDs[i], "SeventySix.esm")
        ObjectReference[] openings = player.FindAllReferencesOfType(openingBase, 32768.0)
        Int j = 0
        While j < openings.Length
            ObjectReference opening = openings[j]
            If !opening.IsDisabled() && IsNuked(opening)
                SealOpening(opening, rubbleID)
                MuteOpening(opening)
            EndIf
            j += 1
        EndWhile
        i += 1
    EndWhile
EndFunction

Function SealOpening(ObjectReference akOpening, Int aiRubbleID)
    If LocalOpenings.Find(akOpening) >= 0
        Return
    EndIf
    Int i = 0
    While i < FissureCaps.Length
        If FissureCaps[i] != None && FissureCaps[i].GetWorldSpace() == akOpening.GetWorldSpace() && FissureCaps[i].GetDistance(akOpening) < 128.0
            Return
        EndIf
        i += 1
    EndWhile
    Form rubbleBase = Game.GetFormFromFile(aiRubbleID, "SeventySix.esm")
    ObjectReference cap = akOpening.PlaceAtMe(rubbleBase, 1, True, True, False)
    If cap == None
        Log("local fissure cap placement failed opening=" + akOpening)
        Return
    EndIf
    cap.MoveTo(akOpening)
    cap.SetScale(akOpening.GetScale())
    LocalOpenings.Add(akOpening)
    LocalCaps.Add(cap)
    cap.Enable(False)
    Log("sealed local fissure=" + akOpening + " cap=" + cap + " base=" + rubbleBase)
EndFunction

Function MuteOpening(ObjectReference akOpening)
    Int[] effectIDs = new Int[10]
    effectIDs[0] = 0x056575
    effectIDs[1] = 0x4FD183
    effectIDs[2] = 0x435873
    effectIDs[3] = 0x43587E
    effectIDs[4] = 0x4FA7D7
    effectIDs[5] = 0x3D6A64
    effectIDs[6] = 0x4F5485
    effectIDs[7] = 0x3D0C4C
    effectIDs[8] = 0x434B2D
    effectIDs[9] = 0x434B2C
    Int i = 0
    While i < effectIDs.Length
        Form effectBase = Game.GetFormFromFile(effectIDs[i], "SeventySix.esm")
        ObjectReference[] effects = akOpening.FindAllReferencesOfType(effectBase, 1024.0)
        Int j = 0
        While j < effects.Length
            ObjectReference effectRef = effects[j]
            If MutedRefs.Find(effectRef) < 0
                MutedRefs.Add(effectRef)
                MutedOpenings.Add(akOpening)
                MutedWasDisabled.Add(effectRef.IsDisabled())
            EndIf
            SetDisabled(effectRef, True)
            j += 1
        EndWhile
        i += 1
    EndWhile
EndFunction

ObjectReference[] Function ResolveSites(Int[] aiForms)
    ObjectReference[] refs = new ObjectReference[aiForms.Length]
    Int i = 0
    While i < aiForms.Length
        refs[i] = Game.GetFormFromFile(aiForms[i], "SeventySix.esm") as ObjectReference
        i += 1
    EndWhile
    Return refs
EndFunction

Function SetDisabled(ObjectReference akRef, Bool abDisabled)
    If akRef == None || akRef.IsDisabled() == abDisabled
        Return
    EndIf
    If abDisabled
        akRef.Disable(False)
    Else
        akRef.Enable(False)
    EndIf
    Log("site reference=" + akRef + " disabled=" + abDisabled)
EndFunction

ObjectReference Function SiteAnchor(ObjectReference akRef)
    ObjectReference closest = akRef
    Float distance = 2048.0
    Int i = 0
    While akRef != None && i < FissureCaps.Length
        If FissureCaps[i] != None
            Float candidate = akRef.GetDistance(FissureCaps[i])
            If candidate < distance
                closest = FissureCaps[i]
                distance = candidate
            EndIf
        EndIf
        i += 1
    EndWhile
    Return closest
EndFunction

Bool Function IsNuked(ObjectReference akRef)
    B21:B21_TFA_NukeRuntime runtime = Game.GetFormFromFile(0xFFF112, "B21_TalesFromAppalachia.esm") as B21:B21_TFA_NukeRuntime
    Return runtime != None && runtime.IsPointInZone(akRef)
EndFunction

Bool Function LocationIsNuked(Location akLocation)
    Int i = 0
    While i < FissureCaps.Length
        If FissureCaps[i] != None && FissureCaps[i].GetCurrentLocation() == akLocation && IsNuked(FissureCaps[i])
            Return True
        EndIf
        i += 1
    EndWhile
    Return False
EndFunction

; One QUST form means one live instance in Fallout 4, so the wave encounter runs
; at a single site at a time and moves on once that instance stops.
Function EnsureEncounterRunning()
    If FissureLocations.Length == 0 || FissureSpawnerQuest.IsRunning()
        Return
    EndIf

    If NextLocationIndex >= FissureLocations.Length
        NextLocationIndex = 0
    EndIf
    Location fissureLoc = FissureLocations[NextLocationIndex]
    NextLocationIndex += 1
    If fissureLoc == None || LocationIsNuked(fissureLoc)
        Return
    EndIf

    Actor player = Game.GetPlayer()
    If FissureSpawnerQuest.IsStopped() && FissureSpawnerQuest.GetStageDone(10)
        FissureSpawnerQuest.Reset()
    EndIf
    Bool selected = FissureStartKeyword.SendStoryEventAndWait(fissureLoc, player, player)
    Log("fissure encounter at " + fissureLoc + ": selected=" + selected + \
        " running=" + FissureSpawnerQuest.IsRunning() + \
        " stage=" + FissureSpawnerQuest.GetCurrentStageID())
EndFunction
