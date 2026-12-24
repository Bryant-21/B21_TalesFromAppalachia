Scriptname B21:B21_TFA_NukeOfficerFallback Hidden

; Called by the Tales DLL (src/NukeOfficers.cpp) only after the Story Manager path has had its
; configured number of minute-long checks. Officers are always created by BACUP's
; Nuke_CodesScript.InitializeLocalOfficers, so pages, beacons, respawn and the tracking
; terminal behave exactly as when the quest starts normally.

Quest Function NukeCodes() Global
    Return Game.GetFormFromFile(0x003DA647, "SeventySix.esm") as Quest
EndFunction

Function ForceStart() Global
    Quest codes = NukeCodes()
    If codes != None && !codes.IsRunning() && B21:B21_TFA_NukeOfficersNative.BeginForcedStart()
        Bool started = codes.Start()
        B21:B21_TFA_NukeOfficersNative.EndForcedStart(started)
    EndIf
    If codes != None && codes.IsRunning()
        FillSlots(codes)
    EndIf
    B21:B21_TFA_NukeOfficersNative.Finished()
EndFunction

Function RepairSlots() Global
    Quest codes = NukeCodes()
    If codes != None && codes.IsRunning()
        FillSlots(codes)
    EndIf
    B21:B21_TFA_NukeOfficersNative.Finished()
EndFunction

Function FillSlots(Quest codes) Global
    Int planned = B21:B21_TFA_NukeOfficersNative.PreparePlan()
    Int slot = 0
    While planned > 0 && slot < 8
        ObjectReference marker = B21:B21_TFA_NukeOfficersNative.PlannedMarker(slot)
        If marker != None
            ReferenceAlias spawnPoint = codes.GetAlias(B21:B21_TFA_NukeOfficersNative.SpawnPointAlias(slot)) as ReferenceAlias
            If spawnPoint != None
                spawnPoint.ForceRefTo(marker)
            EndIf
        EndIf
        slot += 1
    EndWhile
    codes.CallFunction("InitializeLocalOfficers", new Var[0])
EndFunction
