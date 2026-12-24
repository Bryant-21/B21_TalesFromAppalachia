Scriptname B21:B21_TFA_NukeWildlife Extends Quest

RefCollectionAlias Property ZoneEnemies Auto Const Mandatory
ActorBase Property ColossusBase Auto Const Mandatory
ActorBase Property WendigoBase Auto Const Mandatory
GlobalVariable Property SpawnChance Auto Const Mandatory

Bool[] Pending
Actor[] Enemies
Int[] Generations
Bool Busy = False
Actor[] Population
Actor[] PopulationAlpha
Actor[] PopulationBravo
Actor[] PopulationCharlie
Float[] RefillRemaining
Actor[] Looted
Bool PopulationInitialized = False
Int PopulationLayoutVersion = 0

Function Initialize()
    If Pending == None
        Pending = new Bool[3]
        Enemies = new Actor[9]
        Generations = new Int[3]
    EndIf
    If !PopulationInitialized
        Population = new Actor[0]
        RefillRemaining = new Float[3]
        Looted = new Actor[0]
        PopulationInitialized = True
    EndIf
    If PopulationLayoutVersion < 3
        Int oldSlot = 0
        While oldSlot < Population.Length
            Actor oldEnemy = Population[oldSlot]
            If oldEnemy != None
                ZoneEnemies.RemoveRef(oldEnemy)
                If !oldEnemy.IsDead()
                    oldEnemy.DisableNoWait()
                EndIf
                oldEnemy.Delete()
                Population[oldSlot] = None
            EndIf
            oldSlot += 1
        EndWhile
        Population = None
        PopulationAlpha = new Actor[72]
        PopulationBravo = new Actor[72]
        PopulationCharlie = new Actor[72]
        RefillRemaining = new Float[3]
        PopulationLayoutVersion = 3
    EndIf
EndFunction

Actor[] Function GetPopulation(Int aiSilo)
    If aiSilo == 0
        Return PopulationAlpha
    ElseIf aiSilo == 1
        Return PopulationBravo
    EndIf
    Return PopulationCharlie
EndFunction

Function Advance(Float afSeconds)
    Initialize()
    Int i = 0
    While i < 3
        RefillRemaining[i] -= afSeconds
        If RefillRemaining[i] < 0.0
            RefillRemaining[i] = 0.0
        EndIf
        i += 1
    EndWhile
EndFunction

Function RollZone(Int aiSilo)
    Initialize()
    Int roll = Utility.RandomInt(1, 100)
    Pending[aiSilo] = roll <= SpawnChance.GetValue()
    RefillRemaining[aiSilo] = 0.0
    Debug.Trace("[B21 Nuke] Colossus roll silo=" + aiSilo + " roll=" + roll + " chance=" + SpawnChance.GetValue() + " pending=" + Pending[aiSilo])
EndFunction

Function Refresh(ObjectReference[] akCenters, Float afRadius, WorldSpace[] akWorlds)
    Initialize()
    If Busy
        Return
    EndIf
    Busy = True
    Int actorIndex = 0
    While actorIndex < ZoneEnemies.GetCount()
        B21:B21_TFA_NukeCombat.Configure(ZoneEnemies.GetAt(actorIndex) as Actor)
        actorIndex += 1
    EndWhile
    Int corpseIndex = Looted.Length - 1
    While corpseIndex >= 0
        If Looted[corpseIndex] == None || !Looted[corpseIndex].Is3DLoaded()
            Looted.Remove(corpseIndex)
        EndIf
        corpseIndex -= 1
    EndWhile
    Int i = 0
    While i < 3
        Bool localZone = akCenters[i] != None && !Game.GetPlayer().IsInInterior() && Game.GetPlayer().GetWorldSpace() == akWorlds[i]
        If localZone && RefillRemaining[i] <= 0.0
            Refill(i, akCenters[i], afRadius, akWorlds[i])
        EndIf
        If Pending[i] && localZone
            Int generation = Generations[i]
            Float[] point = B21_NukeZones.FindSpawnPosition(akCenters[i], afRadius, akWorlds[i], 0)
            If point.Length == 3
                ActorValue stars = B21_TFA_LegendaryStarsNative.GetRankValue()
                Actor colossus = Spawn(akCenters[i], point, ColossusBase, stars, 3, i * 3, generation)
                If colossus != None && Generations[i] == generation
                    Pending[i] = False
                    Spawn(akCenters[i], point, WendigoBase, stars, -1, i * 3 + 1, generation)
                    Spawn(akCenters[i], point, WendigoBase, stars, -1, i * 3 + 2, generation)
                    Debug.Trace("[B21 Nuke] Wild colossus spawned silo=" + i + " actor=" + colossus)
                EndIf
            EndIf
        EndIf
        i += 1
    EndWhile
    Busy = False
EndFunction

Function Refill(Int aiSilo, ObjectReference akCenter, Float afRadius, WorldSpace akWorld)
    RefillRemaining[aiSilo] = 30.0
    Int epoch = Generations[aiSilo]
    Actor[] zonePopulation = GetPopulation(aiSilo)
    Int i = 0
    Int spawned = 0
    While i < zonePopulation.Length && Generations[aiSilo] == epoch
        Actor enemy = zonePopulation[i]
        If enemy != None && enemy.IsDead()
            zonePopulation[i] = None
            ZoneEnemies.RemoveRef(enemy)
            ; Delete without disabling keeps a loaded corpse available for looting.
            enemy.Delete()
            enemy = None
        EndIf
        If enemy == None
            enemy = PlaceRoamer(akCenter, afRadius, akWorld, aiSilo, epoch, i)
            If enemy != None
                If Generations[aiSilo] == epoch
                    zonePopulation[i] = enemy
                    spawned += 1
                Else
                    ZoneEnemies.RemoveRef(enemy)
                    enemy.DisableNoWait()
                    enemy.Delete()
                EndIf
            EndIf
        EndIf
        i += 1
    EndWhile
    Debug.Trace("[B21 Nuke] Population refill silo=" + aiSilo + " spawned=" + spawned + " cap=72 next=30s")
EndFunction

Actor Function PlaceRoamer(ObjectReference akCenter, Float afRadius, WorldSpace akWorld, Int aiSilo, Int aiGeneration, Int aiSlot)
    Float[] point = B21_NukeZones.FindSpawnPosition(akCenter, afRadius, akWorld, aiSlot)
    If point.Length != 3
        Return None
    EndIf
    Int choice = Utility.RandomInt(0, 4)
    Form actorList = Game.GetFormFromFile(0x0D39EE, "Fallout4.esm")
    If choice == 2
        actorList = Game.GetFormFromFile(0x83A218, "SeventySix.esm")
    ElseIf choice == 3
        actorList = Game.GetFormFromFile(0x3CBC60, "SeventySix.esm")
    ElseIf choice == 4
        actorList = Game.GetFormFromFile(0x26BB4C, "SeventySix.esm")
    EndIf
    If aiSlot % 3 == 2
        actorList = Game.GetFormFromFile(0x49466F, "SeventySix.esm")
    EndIf
    ActorBase creature = B21_NukeZones.ChoosePopulationBase(actorList, akCenter)
    If creature == None && aiSlot % 3 != 2
        creature = B21_NukeZones.ChoosePopulationBase(Game.GetFormFromFile(0x0D39EE, "Fallout4.esm"), akCenter)
    EndIf
    If creature == None
        Return None
    EndIf
    Actor enemy = akCenter.PlaceAtMe(creature, 1, True, True, False) as Actor
    If enemy == None
        Return None
    EndIf
    enemy.MoveTo(akCenter, point[0] - akCenter.GetPositionX(), point[1] - akCenter.GetPositionY(), point[2] - akCenter.GetPositionZ(), False)
    Float dx = enemy.GetPositionX() - akCenter.GetPositionX()
    Float dy = enemy.GetPositionY() - akCenter.GetPositionY()
    If Generations[aiSilo] != aiGeneration || enemy.GetWorldSpace() != akWorld || dx * dx + dy * dy > afRadius * afRadius
        enemy.Delete()
        Return None
    EndIf
    ZoneEnemies.AddRef(enemy)
    B21:B21_TFA_NukeCombat.Configure(enemy, aiSlot % 3 == 2)
    Int rank = -1
    If Utility.RandomInt(1, 100) <= 20
        rank = Utility.RandomInt(1, 3)
    EndIf
    ActorValue stars = B21_TFA_LegendaryStarsNative.GetRankValue()
    If stars != None
        enemy.SetValue(stars, rank)
    EndIf
    enemy.EnableNoWait()
    Debug.Trace("[B21 Nuke] Zone population placed silo=" + aiSilo + " slot=" + aiSlot + " actor=" + enemy + " list=" + actorList + " base=" + creature + " rank=" + rank + " x=" + point[0] + " y=" + point[1])
    Return enemy
EndFunction

Function EnableReplacementID(Int aiFormID)
    EnableReplacement(Game.GetForm(aiFormID) as Actor)
EndFunction

; A dead actor inside a new zone respawns where it was placed, re-rolling its template with the zone live.
Function ResetForZoneID(Int aiFormID)
    Actor victim = Game.GetForm(aiFormID) as Actor
    If victim != None && victim.IsDead()
        victim.Reset()
    EndIf
EndFunction

Function HandleDeathID(Int aiFormID)
    HandleDeath(Game.GetForm(aiFormID) as Actor)
EndFunction

Function EnableReplacement(Actor akEnemy)
    B21:B21_TFA_NukeRuntime runtime = (Self as Quest) as B21:B21_TFA_NukeRuntime
    If akEnemy == None || akEnemy.IsDead() || !runtime.IsPointInZone(akEnemy)
        Return
    EndIf
    B21:B21_TFA_NukeCombat.Configure(akEnemy)
    If runtime.IsPointInZone(akEnemy)
        akEnemy.EnableNoWait()
    EndIf
EndFunction

Function HandleDeath(Actor akVictim)
    Initialize()
    If akVictim == None || !akVictim.IsDead() || akVictim == Game.GetPlayer() || Looted.Find(akVictim) >= 0
        Return
    EndIf
    B21:B21_TFA_NukeRuntime runtime = (Self as Quest) as B21:B21_TFA_NukeRuntime
    If !runtime.IsPointInZone(akVictim)
        Return
    EndIf
    Bool scorched = akVictim.HasKeyword(Game.GetFormFromFile(0x05CB01, "SeventySix.esm") as Keyword)
    Bool zoneEnemy = akVictim.IsInFaction(Game.GetFormFromFile(0xFFF128, "B21_TalesFromAppalachia.esm") as Faction) || akVictim.IsInFaction(Game.GetFormFromFile(0xFFF129, "B21_TalesFromAppalachia.esm") as Faction)
    If !scorched && !zoneEnemy && !akVictim.IsHostileToActor(Game.GetPlayer())
        Return
    EndIf
    Looted.Add(akVictim)
    Int level = akVictim.GetLevel()
    Int chance = 10
    If level >= 60
        chance = 100
    ElseIf level >= 50
        chance = 70
    ElseIf level >= 40
        chance = 60
    ElseIf level >= 30
        chance = 50
    ElseIf level >= 20
        chance = 35
    ElseIf level >= 10
        chance = 25
    EndIf
    Int roll = Utility.RandomInt(1, 100)
    If roll <= chance
        akVictim.AddItem(Game.GetFormFromFile(0x3D0290, "SeventySix.esm"), 1, True)
    EndIf
    Debug.Trace("[B21 Nuke] Corpse resource roll actor=" + akVictim + " scorched=" + scorched + " roll=" + roll + " chance=" + chance + " pool=3D0290 (includes hardened mass)")
EndFunction

Actor Function Spawn(ObjectReference akAnchor, Float[] afPoint, ActorBase akBase, ActorValue akStars, Int aiRank, Int aiSlot, Int aiGeneration)
    If Generations[aiSlot / 3] != aiGeneration
        Return None
    EndIf
    Actor enemy = akAnchor.PlaceAtMe(akBase, 1, True, True, False) as Actor
    If enemy != None
        If Generations[aiSlot / 3] != aiGeneration
            enemy.Delete()
            Return None
        EndIf
        enemy.MoveTo(akAnchor, afPoint[0] - akAnchor.GetPositionX(), afPoint[1] - akAnchor.GetPositionY(), afPoint[2] - akAnchor.GetPositionZ(), False)
        Enemies[aiSlot] = enemy
        ZoneEnemies.AddRef(enemy)
        B21:B21_TFA_NukeCombat.Configure(enemy)
        If akStars != None
            enemy.SetValue(akStars, aiRank)
        EndIf
        enemy.EnableNoWait()
    EndIf
    Return enemy
EndFunction

Function ClearZone(Int aiSilo)
    Initialize()
    Pending[aiSilo] = False
    Generations[aiSilo] += 1
    RefillRemaining[aiSilo] = 0.0
    Actor[] zonePopulation = GetPopulation(aiSilo)
    Int slot = 0
    While slot < zonePopulation.Length
        Actor roamer = zonePopulation[slot]
        zonePopulation[slot] = None
        If roamer != None
            ZoneEnemies.RemoveRef(roamer)
            If !roamer.IsDead()
                roamer.DisableNoWait()
            EndIf
            roamer.Delete()
        EndIf
        slot += 1
    EndWhile
    Int i = aiSilo * 3
    While i < aiSilo * 3 + 3
        Actor enemy = Enemies[i]
        Enemies[i] = None
        If enemy != None
            enemy.DisableNoWait()
            ZoneEnemies.RemoveRef(enemy)
            enemy.Delete()
        EndIf
        i += 1
    EndWhile
EndFunction
