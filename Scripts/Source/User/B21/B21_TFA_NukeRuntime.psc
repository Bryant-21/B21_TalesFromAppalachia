ScriptName B21:B21_TFA_NukeRuntime Extends Quest

Quest Property DeathFromAbove Auto Const Mandatory
WorldSpace Property Appalachia Auto Const Mandatory
GlobalVariable Property BlastRadius Auto Const Mandatory
GlobalVariable Property CountdownSeconds Auto Const Mandatory
GlobalVariable Property CountdownLength Auto Const Mandatory
GlobalVariable Property ZoneLifetime Auto Const Mandatory
Form Property RadiationZone Auto Const Mandatory

ObjectReference PendingTarget
WorldSpace PendingWorld
Int PendingSilo = -1
Float DropRemaining = -1.0
ObjectReference[] ZoneCenters
WorldSpace[] ZoneWorlds
ObjectReference[] ZoneHazards
ObjectReference[] ZoneClouds
Bool[] ZoneCloudReady
Bool[] ZoneActivated
Float[] ZoneRemaining
Bool[] SeismicLaunched
Bool[] NeurologicalLaunched
WorldSpace[] PublishedWorlds
Weather NukeWeather
Weather PreviousWeather
Bool NukeWeatherActive = False
WorldSpace WeatherWorld
Spell RadiationHazard
Bool BlastCleanupInitialized = False
Bool RetryEncountersOnLoad = False

Event OnQuestInit()
    InitializeZones()
    InitializeLocalCodeHunt()
EndEvent

Event Actor.OnPlayerLoadGame(Actor akSender)
    InitializeZones()
    InitializeLocalCodeHunt()
    RetryEncountersOnLoad = True
    If PendingSilo >= 0
        StartTimer(1.0, 2)
    EndIf
    StartTimer(3.0, 3)
EndEvent

Event OnPlayerTeleport()
    Debug.Trace("[B21 Nuke] Player teleported: reevaluating zone exposure")
    RefreshExposure()
EndEvent

Function RefreshExposure()
    If ZoneCenters == None
        Return
    EndIf
    UpdateZoneWeather()
    If ZoneCenters[0] != None || ZoneCenters[1] != None || ZoneCenters[2] != None
        StartTimer(1.0, 4)
    EndIf
EndFunction

Function InitializeLocalCodeHunt()
    Quest codeQuest = Game.GetFormFromFile(0x003CD064, "SeventySix.esm") as Quest
    If codeQuest != None
        ScriptObject codeMaster = codeQuest.CastAs("Nuke_MasterScript")
        If codeMaster != None
            codeMaster.CallFunctionNoWait("UpdateLocalCodeCycle", new Var[0])
            codeMaster.CallFunctionNoWait("EnsureLocalOfficers", new Var[0])
        EndIf
    EndIf
EndFunction

Function InitializeZones()
    RegisterForRemoteEvent(Game.GetPlayer(), "OnPlayerLoadGame")
    RegisterForPlayerTeleport()
    If ZoneCenters == None
        ZoneCenters = new ObjectReference[3]
        ZoneHazards = new ObjectReference[3]
    EndIf
    If ZoneWorlds == None
        ZoneWorlds = new WorldSpace[3]
        Int worldIndex = 0
        While worldIndex < ZoneCenters.Length
            If ZoneCenters[worldIndex] != None
                ZoneWorlds[worldIndex] = Appalachia
            EndIf
            worldIndex += 1
        EndWhile
        If PendingTarget != None
            PendingWorld = Appalachia
        EndIf
    EndIf
    If PublishedWorlds == None
        PublishedWorlds = new WorldSpace[4]
    EndIf
    If NukeWeatherActive && WeatherWorld == None
        WeatherWorld = Appalachia
    EndIf
    If ZoneRemaining == None
        ZoneRemaining = new Float[3]
        Int i = 0
        While i < ZoneCenters.Length
            CancelTimer(20 + i)
            If ZoneCenters[i] != None
                ZoneRemaining[i] = 1800.0
            EndIf
            i += 1
        EndWhile
    EndIf
    If SeismicLaunched == None
        SeismicLaunched = new Bool[3]
    EndIf
    If NeurologicalLaunched == None
        NeurologicalLaunched = new Bool[3]
    EndIf
    If ZoneClouds == None
        ZoneClouds = new ObjectReference[3]
    EndIf
    If ZoneCloudReady == None
        ZoneCloudReady = new Bool[3]
    EndIf
    If ZoneActivated == None
        ZoneActivated = new Bool[3]
        Int activeIndex = 0
        While activeIndex < ZoneCenters.Length
            ZoneActivated[activeIndex] = ZoneCenters[activeIndex] != None
            activeIndex += 1
        EndWhile
    EndIf
    StartTimer(0.1, 4)
    If !BlastCleanupInitialized
        ScriptObject blastScript = DeathFromAbove.CastAs("EN07_FleeBlastQuestScript")
        If blastScript != None && blastScript.CallFunction("HasLocalDetonated", new Var[0]) as Bool
            blastScript.CallFunction("ClearLocalBlastArt", new Var[0])
        EndIf
        BlastCleanupInitialized = True
    EndIf
    Int cloudIndex = 0
    While cloudIndex < ZoneClouds.Length
        If ZoneHazards[cloudIndex] != None
            ZoneHazards[cloudIndex].Delete()
            ZoneHazards[cloudIndex] = None
        EndIf
        If ZoneCenters[cloudIndex] != None && CanActivateZone(cloudIndex)
            CreateZoneHazard(cloudIndex)
        EndIf
        If ZoneClouds[cloudIndex] != None && CanActivateZone(cloudIndex)
            B21_NukeZones.PrepareCloud(ZoneClouds[cloudIndex], ZoneWorlds[cloudIndex])
            ZoneCloudReady[cloudIndex] = False
        EndIf
        cloudIndex += 1
    EndWhile
EndFunction

Bool Function PrepareCountdown()
    If !B21_NukeZones.IsReady()
        Debug.Notification("Nuclear zone data is unavailable. Update Tales and its nuke catalog.")
        Return False
    EndIf
    ; A fast launch cycle, for existing saves too.
    CountdownSeconds.SetValue(30.0)
    Return True
EndFunction

Function TrackLaunch(Int aiSilo, ObjectReference akTarget, WorldSpace akWorld)
    InitializeZones()
    PendingSilo = aiSilo
    PendingTarget = akTarget
    PendingWorld = akWorld
    DropRemaining = -1.0
    DeathFromAbove.UpdateCurrentInstanceGlobal(CountdownSeconds)
    StartTimer(1.0, 2)
    Debug.Trace("[B21 Nuke] Tracking launch: silo=" + aiSilo + " target=" + akTarget + " world=" + akWorld)
    PushZones()
EndFunction

Event OnTimer(Int aiTimerID)
    If aiTimerID == 4
        RefreshExposure()
    ElseIf aiTimerID == 3
        PushZones()
        If RetryEncountersOnLoad
            RetryEncountersOnLoad = False
            RetryBossEncounters()
        EndIf
    ElseIf aiTimerID == 2 && PendingSilo >= 0
        ScriptObject blastScript = DeathFromAbove.CastAs("EN07_FleeBlastQuestScript")
        Bool detonated = blastScript.CallFunction("HasLocalDetonated", new Var[0]) as Bool
        If detonated
            CreateZone()
        ElseIf !DeathFromAbove.IsRunning()
            PendingTarget.Delete()
            PendingTarget = None
            PendingWorld = None
            PendingSilo = -1
            PushZones()
        Else
            Float remaining = CountdownSeconds.GetValue() - 1.0
            If remaining < 0.0
                remaining = 0.0
            EndIf
            CountdownSeconds.SetValue(remaining)
            DeathFromAbove.UpdateCurrentInstanceGlobal(CountdownSeconds)
            If (remaining as Int) % 5 == 0
                Debug.Trace("[B21 Nuke] Countdown remaining=" + remaining + " descent remaining=" + DropRemaining)
            EndIf
            If remaining <= 0.0
                If DropRemaining < 0.0
                    DropRemaining = 20.0
                    blastScript.CallFunctionNoWait("BeginLocalDescent", new Var[0])
                Else
                    DropRemaining -= 1.0
                    If DropRemaining <= 0.0
                        blastScript.CallFunctionNoWait("DetonateLocalBlast", new Var[0])
                    EndIf
                EndIf
            EndIf
            StartTimer(1.0, 2)
            PushMapZones()
        EndIf
    EndIf
EndEvent

Function RetryBossEncounters()
    Int eventIndex = 0
    While eventIndex < 2
        Int questID = 0x3E271D
        If eventIndex == 1
            questID = 0x583D14
        EndIf
        B21:B21_TFA_NukeBossQuest encounter = Game.GetFormFromFile(questID, "SeventySix.esm") as B21:B21_TFA_NukeBossQuest
        Int i = 0
        While encounter != None && !encounter.IsCompleted() && !encounter.IsEncounterActive() && i < ZoneCenters.Length
            If ZoneCenters[i] != None && CanActivateZone(i) && ZoneActivated[i]
                StartBossEvent(questID, ZoneCenters[i])
            EndIf
            i += 1
        EndWhile
        eventIndex += 1
    EndWhile
    RetryRegionBossEncounters()
EndFunction

Function CreateZone()
    Int silo = PendingSilo
    ClearZone(silo)
    ZoneCenters[silo] = PendingTarget
    ZoneWorlds[silo] = PendingWorld
    PendingTarget = None
    PendingWorld = None
    PendingSilo = -1
    CountdownSeconds.SetValue(0.0)
    DeathFromAbove.UpdateCurrentInstanceGlobal(CountdownSeconds)
    ZoneRemaining[silo] = 1800.0
    B21:B21_TFA_NukeWildlife wildlife = (Self as Quest) as B21:B21_TFA_NukeWildlife
    If wildlife != None
        wildlife.RollZone(silo)
    Else
        Debug.Trace("[B21 Nuke] Wildlife controller missing from the installed launcher quest; silo=" + silo)
    EndIf
    ActivateZone(silo)
    Debug.Trace("[B21 Nuke] Irradiated zone recorded: silo=" + silo + " center=" + ZoneCenters[silo] + " world=" + ZoneWorlds[silo] + " active=" + ZoneActivated[silo])
    PushZones()
EndFunction

Bool Function CanActivateZone(Int aiSilo)
    Actor player = Game.GetPlayer()
    Return ZoneCenters[aiSilo] != None && ZoneRemaining[aiSilo] > 0.0 && ZoneWorlds[aiSilo] != None && !player.IsInInterior() && player.GetWorldSpace() == ZoneWorlds[aiSilo]
EndFunction

Function ActivateZone(Int aiSilo)
    If ZoneActivated[aiSilo] || !CanActivateZone(aiSilo)
        Return
    EndIf
    ZoneActivated[aiSilo] = True
    CreateZoneHazard(aiSilo)
    B21_NukeZones.ApplyBlast(ZoneCenters[aiSilo], BlastRadius.GetValue(), ZoneWorlds[aiSilo])
    SyncFissures()
    StartBossEvent(0x3E271D, ZoneCenters[aiSilo])
    StartBossEvent(0x583D14, ZoneCenters[aiSilo])
    RetryRegionBossEncounters()
    CreateZoneCloud(aiSilo)
    Debug.Trace("[B21 Nuke] Irradiated zone activated: silo=" + aiSilo + " remaining=" + ZoneRemaining[aiSilo])
EndFunction

Function CreateZoneHazard(Int aiSilo)
    If ZoneCenters[aiSilo] != None && ZoneHazards[aiSilo] == None && RadiationZone != None
        ZoneHazards[aiSilo] = ZoneCenters[aiSilo].PlaceAtMe(RadiationZone, 1, True)
    EndIf
EndFunction

Function CreateZoneCloud(Int aiSilo)
    Form cloudForm = Game.GetFormFromFile(0x00293C0C, "SeventySix.esm")
    If cloudForm == None
        Debug.Trace("[B21 Nuke] Fallout cloud form missing: 293C0C:SeventySix.esm")
        Return
    EndIf
    ObjectReference cloud = ZoneCenters[aiSilo].PlaceAtMe(cloudForm, 1, True, True)
    ZoneClouds[aiSilo] = cloud
    ZoneCloudReady[aiSilo] = False
    If cloud != None
        B21_NukeZones.PrepareCloud(cloud, ZoneWorlds[aiSilo])
        cloud.EnableNoWait()
        Var[] args = new Var[2]
        args[0] = aiSilo
        args[1] = cloud
        CallFunctionNoWait("FormZoneCloud", args)
    EndIf
EndFunction

Function FormZoneCloud(Int aiSilo, ObjectReference akCloud)
    Int polls = 0
    While !akCloud.Is3DLoaded() && polls < 50 && ZoneClouds[aiSilo] == akCloud
        Utility.Wait(0.1)
        polls += 1
    EndWhile
    If ZoneClouds[aiSilo] == akCloud && akCloud.Is3DLoaded()
        Default2StateActivator controller = akCloud as Default2StateActivator
        If controller != None
            controller.AllowInterrupt = True
            controller.SetOpen(True)
            ZoneCloudReady[aiSilo] = True
            Debug.Trace("[B21 Nuke] Fallout cloud forming: silo=" + aiSilo + " ref=" + akCloud + " loaded=" + akCloud.Is3DLoaded() + " open=" + controller.isOpen)
        Else
            Debug.Trace("[B21 Nuke] Fallout cloud controller missing: " + akCloud)
        EndIf
    ElseIf ZoneClouds[aiSilo] == akCloud
        Debug.Trace("[B21 Nuke] Fallout cloud awaiting loaded model; will retry: " + akCloud)
    EndIf
EndFunction

Function ClearZone(Int aiSilo)
    B21:B21_TFA_NukeWildlife wildlife = (Self as Quest) as B21:B21_TFA_NukeWildlife
    If wildlife != None
        wildlife.ClearZone(aiSilo)
    EndIf
    CancelTimer(20 + aiSilo)
    ZoneRemaining[aiSilo] = 0.0
    ObjectReference zoneHazard = ZoneHazards[aiSilo]
    ObjectReference center = ZoneCenters[aiSilo]
    ObjectReference cloud = ZoneClouds[aiSilo]
    ZoneHazards[aiSilo] = None
    ZoneCenters[aiSilo] = None
    ZoneWorlds[aiSilo] = None
    ZoneClouds[aiSilo] = None
    ZoneCloudReady[aiSilo] = False
    SeismicLaunched[aiSilo] = False
    NeurologicalLaunched[aiSilo] = False
    ZoneActivated[aiSilo] = False
    If cloud != None
        cloud.Disable()
        cloud.Delete()
    EndIf
    If zoneHazard != None
        zoneHazard.Delete()
    EndIf
    If center != None
        center.Delete()
    EndIf
EndFunction

Function AdvanceZones(Float afSeconds)
    If ZoneRemaining == None || afSeconds <= 0.0
        Return
    EndIf
    AdvanceBossEvent(0x3E271D, afSeconds)
    AdvanceBossEvent(0x583D14, afSeconds)
    Bool expired = False
    Int i = 0
    While i < ZoneCenters.Length
        If ZoneCenters[i] != None
            ZoneRemaining[i] -= afSeconds
            If ZoneRemaining[i] <= 0.0
                ClearZone(i)
                Debug.Trace("[B21 Nuke] Zone expired: silo=" + i)
                expired = True
            EndIf
        EndIf
        i += 1
    EndWhile
    RetryRegionBossEncounters()
    B21:B21_TFA_NukeWildlife wildlife = (Self as Quest) as B21:B21_TFA_NukeWildlife
    If wildlife != None
        wildlife.Advance(afSeconds)
    EndIf
    If expired
        PushZones()
    EndIf
EndFunction

String Function ZoneJSON(ObjectReference akCenter, String asLabel, Float afSeconds, Bool abInbound)
    Int inbound = abInbound as Int
    Return "{\"x\":" + akCenter.GetPositionX() + ",\"y\":" + akCenter.GetPositionY() + ",\"radius\":" + BlastRadius.GetValue() + ",\"label\":\"" + asLabel + "\",\"remaining\":" + afSeconds + ",\"inbound\":" + inbound + "}"
EndFunction

Function PushZones()
    RefreshExposure()
    Int i = 0
    While i < ZoneCenters.Length
        If CanActivateZone(i)
            ActivateZone(i)
            CreateZoneHazard(i)
            If ZoneClouds[i] == None
                CreateZoneCloud(i)
            ElseIf !ZoneCloudReady[i]
                B21_NukeZones.PrepareCloud(ZoneClouds[i], ZoneWorlds[i])
                FormZoneCloud(i, ZoneClouds[i])
            EndIf
        EndIf
        i += 1
    EndWhile
    PushMapZones()
    SyncFissures()
    B21:B21_TFA_NukeWildlife wildlife = (Self as Quest) as B21:B21_TFA_NukeWildlife
    If wildlife != None
        wildlife.Refresh(ZoneCenters, BlastRadius.GetValue(), ZoneWorlds)
    EndIf
    Quest seismic = Game.GetFormFromFile(0x63461B, "SeventySix.esm") as Quest
    Quest neurological = Game.GetFormFromFile(0x6AD506, "SeventySix.esm") as Quest
    Bool eventsActive = BossEventActive(0x3E271D) || BossEventActive(0x583D14) || (seismic != None && seismic.IsRunning()) || (neurological != None && neurological.IsRunning())
    Bool refreshWorld = False
    ; The native can't take a None array, and these exist only once InitializeZones has run.
    If ZoneCenters != None && ZoneWorlds != None
        refreshWorld = B21_NukeZones.UpdateZones(ZoneCenters, BlastRadius.GetValue(), ZoneWorlds, ZoneRegions(), eventsActive)
    EndIf
    If refreshWorld || ZoneCenters[0] != None || ZoneCenters[1] != None || ZoneCenters[2] != None
        StartTimer(5.0, 3)
    EndIf
EndFunction

; NukeRegionA/B/C per silo: the BlastRegion EN07 gives each launch code.
Form[] Function ZoneRegions()
    Form[] regions = new Form[3]
    EN07_NukeMasterScript master = Game.GetFormFromFile(0x2D0F67, "SeventySix.esm") as EN07_NukeMasterScript
    If master != None && master.CodeData != None
        Int i = 0
        While i < regions.Length && i < master.CodeData.Length
            If master.CodeData[i] != None
                regions[i] = master.CodeData[i].BlastRegion
            EndIf
            i += 1
        EndWhile
    EndIf
    Return regions
EndFunction

Function SyncFissures()
    B21:B21_TFA_FissureBridge fissures = Game.GetFormFromFile(0xFFF054, "B21_TalesFromAppalachia.esm") as B21:B21_TFA_FissureBridge
    If fissures != None
        fissures.OpenFissureSites()
    EndIf
EndFunction

Bool Function IsPointInZone(ObjectReference akPoint)
    If akPoint == None || ZoneCenters == None || akPoint.GetWorldSpace() == None
        Return False
    EndIf
    Int i = 0
    While i < ZoneCenters.Length
        If ZoneCenters[i] != None && akPoint.GetWorldSpace() == ZoneWorlds[i]
            Float dx = akPoint.GetPositionX() - ZoneCenters[i].GetPositionX()
            Float dy = akPoint.GetPositionY() - ZoneCenters[i].GetPositionY()
            Float radius = BlastRadius.GetValue()
            If dx * dx + dy * dy <= radius * radius
                Return True
            EndIf
        EndIf
        i += 1
    EndWhile
    Return False
EndFunction

Bool Function PointInRadius(ObjectReference akPoint, ObjectReference akCenter, Float afRadius) Global
    If akPoint == None || akCenter == None || afRadius <= 0.0 || akPoint.GetWorldSpace() == None || akPoint.GetWorldSpace() != akCenter.GetWorldSpace()
        Return False
    EndIf
    Float dx = akPoint.GetPositionX() - akCenter.GetPositionX()
    Float dy = akPoint.GetPositionY() - akCenter.GetPositionY()
    Return dx * dx + dy * dy <= afRadius * afRadius
EndFunction

Function RetryRegionBossEncounters()
    If ZoneCenters == None || ZoneWorlds == None || SeismicLaunched == None || NeurologicalLaunched == None
        Return
    EndIf
    Quest masterQuest = Game.GetFormFromFile(0x4DF720, "SeventySix.esm") as Quest
    Quest seismic = Game.GetFormFromFile(0x63461B, "SeventySix.esm") as Quest
    Quest neurological = Game.GetFormFromFile(0x6AD506, "SeventySix.esm") as Quest
    ObjectReference titanImpact = Game.GetFormFromFile(0x6650CE, "SeventySix.esm") as ObjectReference
    Location stormRegion = Game.GetFormFromFile(0x6923E8, "SeventySix.esm") as Location
    ScriptObject master = masterQuest.CastAs("RB_MasterQuestScript")
    If master == None
        Debug.Trace("[B21 Nuke] Region boss master is missing")
        Return
    EndIf
    Int silo = 0
    While silo < ZoneCenters.Length
        ObjectReference center = ZoneCenters[silo]
        If center != None && ZoneWorlds[silo] == Appalachia && CanActivateZone(silo) && ZoneActivated[silo]
            If !SeismicLaunched[silo] && seismic != None && PointInRadius(titanImpact, center, BlastRadius.GetValue())
                Var[] startArgs = new Var[2]
                startArgs[0] = seismic
                startArgs[1] = center
                SeismicLaunched[silo] = master.CallFunction("BeginLocalBossEvent", startArgs) as Bool
                Debug.Trace("[B21 Nuke] Seismic Activity impact silo=" + silo + " started=" + SeismicLaunched[silo])
            EndIf
            If !NeurologicalLaunched[silo] && neurological != None && stormRegion != None && center.IsInLocation(stormRegion)
                Var[] startArgs = new Var[2]
                startArgs[0] = neurological
                startArgs[1] = center
                NeurologicalLaunched[silo] = master.CallFunction("BeginLocalBossEvent", startArgs) as Bool
                Debug.Trace("[B21 Nuke] Neurological Warfare impact silo=" + silo + " started=" + NeurologicalLaunched[silo])
            EndIf
        EndIf
        silo += 1
    EndWhile
EndFunction

Function StartBossEvent(Int aiFormID, ObjectReference akCenter)
    B21:B21_TFA_NukeBossQuest bossEvent = Game.GetFormFromFile(aiFormID, "SeventySix.esm") as B21:B21_TFA_NukeBossQuest
    If bossEvent == None
        Debug.Trace("[B21 Nuke] Boss controller missing from installed quest: " + aiFormID)
        Return
    EndIf
    If bossEvent.ImpactMarker == None
        Debug.Trace("[B21 Nuke] Boss impact marker unavailable: quest=" + bossEvent)
        Return
    EndIf
    Bool hit = PointInRadius(bossEvent.ImpactMarker, akCenter, BlastRadius.GetValue())
    Debug.Trace("[B21 Nuke] Boss trigger checked: quest=" + bossEvent + " marker=" + bossEvent.ImpactMarker + " center=" + akCenter + " hit=" + hit)
    If hit
        bossEvent.BeginEncounter()
    EndIf
EndFunction

Function AdvanceBossEvent(Int aiFormID, Float afSeconds)
    B21:B21_TFA_NukeBossQuest bossEvent = Game.GetFormFromFile(aiFormID, "SeventySix.esm") as B21:B21_TFA_NukeBossQuest
    If bossEvent != None
        bossEvent.Advance(afSeconds)
    EndIf
EndFunction

Bool Function BossEventActive(Int aiFormID)
    B21:B21_TFA_NukeBossQuest bossEvent = Game.GetFormFromFile(aiFormID, "SeventySix.esm") as B21:B21_TFA_NukeBossQuest
    Return bossEvent != None && bossEvent.IsEncounterActive()
EndFunction

Function UpdateZoneWeather()
    Actor player = Game.GetPlayer()
    WorldSpace playerWorld = player.GetWorldSpace()
    Bool inside = False
    If !player.IsInInterior() && playerWorld != None
        Float radius = BlastRadius.GetValue()
        Int i = 0
        While i < ZoneCenters.Length && !inside
            If ZoneCenters[i] != None && ZoneWorlds[i] == playerWorld
                Float dx = player.GetPositionX() - ZoneCenters[i].GetPositionX()
                Float dy = player.GetPositionY() - ZoneCenters[i].GetPositionY()
                inside = dx * dx + dy * dy <= radius * radius
            EndIf
            i += 1
        EndWhile
    EndIf
    UpdateRadiationExposure(player, inside)
    If NukeWeatherActive && (!inside || WeatherWorld != playerWorld)
        TraceExposure(player, "left")
        Weather currentWeather = Weather.GetCurrentWeather()
        If currentWeather == NukeWeather || Weather.GetOutgoingWeather() == NukeWeather
            Weather.ReleaseOverride()
            If currentWeather != None && currentWeather != NukeWeather
                currentWeather.ForceActive(False)
            ElseIf PreviousWeather != None && WeatherWorld == playerWorld
                PreviousWeather.ForceActive(False)
            EndIf
        EndIf
        NukeWeatherActive = False
        PreviousWeather = None
        WeatherWorld = None
        Debug.Trace("[B21 Nuke] Left active zones: released nuke weather")
    EndIf
    If inside
        If NukeWeather == None
            NukeWeather = Game.GetFormFromFile(0x002BDCA8, "SeventySix.esm") as Weather
        EndIf
        If NukeWeather != None
            If !NukeWeatherActive
                TraceExposure(player, "inside")
                If Weather.GetCurrentWeather() != NukeWeather
                    PreviousWeather = Weather.GetCurrentWeather()
                EndIf
                NukeWeatherActive = True
                WeatherWorld = playerWorld
                Debug.Trace("[B21 Nuke] Entered active zone: applying weather=" + NukeWeather)
            EndIf
            If Weather.GetCurrentWeather() != NukeWeather
                NukeWeather.ForceActive(True)
            EndIf
        Else
            Debug.Trace("[B21 Nuke] Zone weather is missing: 2BDCA8:SeventySix.esm")
        EndIf
    EndIf
EndFunction

Function UpdateRadiationExposure(Actor akPlayer, Bool abInside)
    Spell legacyExposure = Game.GetFormFromFile(0x00FFF124, "B21_TalesFromAppalachia.esm") as Spell
    If legacyExposure != None
        akPlayer.RemoveSpell(legacyExposure)
        akPlayer.DispelSpell(legacyExposure)
    EndIf
    If RadiationHazard == None
        RadiationHazard = Game.GetFormFromFile(0x0009253E, "Fallout4.esm") as Spell
    EndIf
    If abInside && !akPlayer.IsDead() && RadiationHazard != None
        RadiationHazard.Cast(akPlayer, akPlayer)
        Debug.Trace("[B21 Nuke] Radiation hazard cast")
    EndIf
EndFunction

Function TraceExposure(Actor akPlayer, String asLocation)
    ActorValue rads = Game.GetFormFromFile(0x000002E1, "Fallout4.esm") as ActorValue
    ActorValue resistance = Game.GetFormFromFile(0x000002EA, "Fallout4.esm") as ActorValue
    Debug.Trace("[B21 Nuke] Exposure " + asLocation + ": world=" + akPlayer.GetWorldSpace() + " x=" + akPlayer.GetPositionX() + " y=" + akPlayer.GetPositionY() + " health=" + akPlayer.GetValue(Game.GetHealthAV()) + " rads=" + akPlayer.GetValue(rads) + " radResistance=" + akPlayer.GetValue(resistance) + " dead=" + akPlayer.IsDead())
EndFunction

Function PushMapZones()
    WorldSpace[] worlds = new WorldSpace[4]
    Int count = 0
    Int i = 0
    While i < ZoneWorlds.Length
        If ZoneCenters[i] != None && ZoneWorlds[i] != None && worlds.Find(ZoneWorlds[i]) < 0
            worlds[count] = ZoneWorlds[i]
            count += 1
        EndIf
        i += 1
    EndWhile
    If PendingTarget != None && PendingWorld != None && worlds.Find(PendingWorld) < 0
        worlds[count] = PendingWorld
    EndIf
    i = 0
    While i < PublishedWorlds.Length
        If PublishedWorlds[i] != None && worlds.Find(PublishedWorlds[i]) < 0
            PublishMapWorld(PublishedWorlds[i])
        EndIf
        i += 1
    EndWhile
    PublishedWorlds = worlds
    i = 0
    While i < worlds.Length
        If worlds[i] != None
            PublishMapWorld(worlds[i])
        EndIf
        i += 1
    EndWhile
EndFunction

Function PublishMapWorld(WorldSpace akWorld)
    String zones = ""
    Int i = 0
    While i < ZoneCenters.Length
        If ZoneCenters[i] != None && ZoneWorlds[i] == akWorld
            If zones != ""
                zones += ","
            EndIf
            zones += ZoneJSON(ZoneCenters[i], "Nuke zone", ZoneRemaining[i], False)
        EndIf
        i += 1
    EndWhile
    If PendingTarget != None && PendingWorld == akWorld
        If zones != ""
            zones += ","
        EndIf
        zones += ZoneJSON(PendingTarget, "Nuclear strike inbound", CountdownSeconds.GetValue(), True)
    EndIf
    String mapJSON = "{\"zones\":[" + zones + "],\"exclusions\":[]}"
    Var[] args = new Var[2]
    args[0] = akWorld
    args[1] = mapJSON
    If !(Utility.CallGlobalFunction("FusionMap", "SetNukeMapData", args) as Bool)
        Debug.Trace("[B21 Nuke] Map rejected zone payload: world=" + akWorld + " " + mapJSON)
    EndIf
EndFunction
