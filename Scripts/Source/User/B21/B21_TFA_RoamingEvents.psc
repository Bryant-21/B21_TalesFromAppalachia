Scriptname B21:B21_TFA_RoamingEvents Hidden

; Now and then a horde, a swarm or a wandering boss starts near the player.
; The public-event controller's pacing pulse calls Pulse every minute in Appalachia;
; B21_TFA_RoamingEventsNative owns the clock and reads the [World] settings. The encounters
; themselves are BACUP's repaired SeventySix quest scripts, configured through B21BeginRoaming
; and reached by name so an older master without them only logs.

Function Pulse(Actor akPlayer, Location akRegion, Bool abInAppalachia, Bool abEngaged, Float afSeconds) Global
    If akPlayer == None
        Return
    EndIf
    Quest active = B21:B21_TFA_RoamingEventsNative.ActiveQuest()
    ObjectReference anchor
    ScriptObject activeScript = EncounterScript(active)
    If activeScript != None
        anchor = activeScript.CallFunction("B21RoamingAnchor", new Var[0]) as ObjectReference
    EndIf
    Int nextAction = B21:B21_TFA_RoamingEventsNative.Pulse(akPlayer, afSeconds, abInAppalachia, abEngaged, anchor)
    If nextAction == -1 && active != None
        Debug.Trace("[B21 Roaming] stopping " + active + "; the player left it behind", 0)
        active.Stop()
    ElseIf nextAction >= 1 && nextAction <= 3
        StartEncounter(nextAction, akPlayer, akRegion)
    EndIf
EndFunction

ScriptObject Function EncounterScript(Quest akQuest) Global
    If akQuest == None
        Return None
    EndIf
    ScriptObject encounter = akQuest.CastAs("GQ_HordeQuestScript")
    If encounter == None
        encounter = akQuest.CastAs("GQ_SwarmScript")
    EndIf
    If encounter == None
        encounter = akQuest.CastAs("GQ_WanderingBossScript")
    EndIf
    Return encounter
EndFunction

Function StartEncounter(Int aiKind, Actor akPlayer, Location akRegion) Global
    Quest encounter = B21:B21_TFA_RoamingEventsNative.EncounterQuest(aiKind)
    If encounter == None || encounter.IsRunning()
        Return
    EndIf
    ObjectReference anchor = PlaceAnchor(akPlayer, B21:B21_TFA_RoamingEventsNative.SpawnDistance())
    If anchor == None
        Return
    EndIf
    If aiKind == 1
        ; GQ_Horde is event scoped: only the Story Manager may start it (B21_TFA_smqn_RoamingHorde).
        ; An earlier SCPT node can take the first send, so retry until the horde itself runs.
        Keyword hordeStart = Game.GetFormFromFile(0x00001241, "SeventySix.esm") as Keyword
        Int tries = 0
        While hordeStart != None && tries < 3 && !encounter.IsRunning()
            hordeStart.SendStoryEventAndWait(akRegion)
            tries += 1
        EndWhile
    Else
        encounter.Start()
    EndIf
    ScriptObject script = EncounterScript(encounter)
    If !encounter.IsRunning() || script == None
        Debug.Trace("[B21 Roaming] kind " + aiKind + " did not start: " + encounter, 0)
        anchor.Delete()
        Return
    EndIf

    Var[] args = new Var[5]
    args[0] = B21:B21_TFA_RoamingEventsNative.CreatureKeyword(akPlayer)
    args[1] = anchor
    args[2] = akRegion
    args[3] = B21:B21_TFA_RoamingEventsNative.BossRank(akPlayer)
    args[4] = B21:B21_TFA_RoamingEventsNative.SwarmWaves()
    Bool begun = script.CallFunction("B21BeginRoaming", args) as Bool
    Debug.Trace("[B21 Roaming] kind " + aiKind + " began=" + begun + " creature=" + args[0] + " region=" + akRegion, 0)
    If !begun
        anchor.Delete()
        encounter.Stop()
    EndIf
EndFunction

; An XMarker on walkable ground about afDistance from the player.
ObjectReference Function PlaceAnchor(Actor akPlayer, Float afDistance) Global
    Form xMarker = Game.GetFormFromFile(0x0000003B, "Fallout4.esm")
    If xMarker == None
        Return None
    EndIf
    ObjectReference anchor = akPlayer.PlaceAtMe(xMarker, 1, False, False, False)
    If anchor != None
        Float angle = Utility.RandomFloat(0.0, 360.0)
        anchor.MoveTo(akPlayer, afDistance * Math.Cos(angle), afDistance * Math.Sin(angle), 0.0, True)
        anchor.MoveToNearestNavmeshLocation()
    EndIf
    Return anchor
EndFunction
