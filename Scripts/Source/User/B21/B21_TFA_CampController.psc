Scriptname B21:B21_TFA_CampController Extends Quest

WorkshopScript Property CampWorkshopRef Auto Const Mandatory
ObjectReference Property CampBuildAreaTrigger Auto Const Mandatory
Location Property CampLocation Auto Const Mandatory
Quest Property TutorialPlaceCAMP Auto Const Mandatory
Quest Property TentativePlans Auto Const Mandatory
WorldSpace Property AppalachiaWorldspace Auto Const Mandatory
Message Property CampPlacedMessage Auto Const Mandatory
ObjectReference Property CampMapMarker Auto Const Mandatory
ObjectReference Property LegacySharedStashRef Auto Const Mandatory
ObjectReference Property CampBorderRef Auto Const Mandatory
ObjectReference Property CampHomeMarker Auto Const Mandatory
Keyword Property WorkshopLinkedBuildAreaEdge Auto Const Mandatory

; Older saves refer to this struct type; new snapshots live on each CampWorkshop instance.
Struct BlueprintObject
    ObjectReference PlacedRef
    Float LocalX
    Float LocalY
    Float LocalZ
    Float AngleX
    Float AngleY
    Float LocalAngleZ
EndStruct

B21:B21_TFA_CampWorkshop[] Camps
Bool bCampPlaced = False
Bool bOperationInProgress = False
Bool bLegacyStashMigrated = False

Event OnQuestInit()
    RegisterForRemoteEvent(Game.GetPlayer(), "OnPlayerLoadGame")
    InitializeCamps()
    MigrateLegacyStash()
EndEvent

Event Actor.OnPlayerLoadGame(Actor akSender)
    InitializeCamps()
    MigrateLegacyStash()
    AdvanceCampQuests()
EndEvent

Function InitializeCamps()
    If Camps == None
        Camps = new B21:B21_TFA_CampWorkshop[0]
        B21:B21_TFA_CampWorkshop original = (CampWorkshopRef as ObjectReference) as B21:B21_TFA_CampWorkshop
        If original == None
            Camps = None
            Return
        EndIf
        original.CampWorkshopRef = CampWorkshopRef
        original.CampBuildAreaTrigger = CampBuildAreaTrigger
        original.CampBorderRef = CampBorderRef
        original.CampHomeMarker = CampHomeMarker
        original.CampMapMarker = CampMapMarker
        original.CampScrapStore = Game.GetFormFromFile(0xFFF031, "B21_TalesFromAppalachia.esm") as ObjectReference
        original.CampAmmoStore = Game.GetFormFromFile(0xFFF032, "B21_TalesFromAppalachia.esm") as ObjectReference
        original.LegacyMarker = True
        original.CampPlaced = bCampPlaced
        If bCampPlaced
            original.CampWorldspace = CampWorkshopRef.GetWorldSpace()
        EndIf
        Camps.Add(original)
    EndIf
    Int i = 0
    While i < Camps.Length
        Camps[i].RestoreCamp()
        i += 1
    EndWhile
EndFunction

Function MigrateLegacyStash()
    If bLegacyStashMigrated
        Return
    EndIf
    ; Not marked done while either end is missing: a save whose script instance
    ; predates the property would otherwise burn its one chance on a no-op.
    If LegacySharedStashRef == None || CampWorkshopRef == None
        Return
    EndIf

    bLegacyStashMigrated = True
    LegacySharedStashRef.RemoveAllItems(CampWorkshopRef)
EndFunction

B21:B21_TFA_CampWorkshop Function FindCamp(WorldSpace akWorldspace)
    Int i = 0
    While i < Camps.Length
        If Camps[i].CampWorldspace == akWorldspace
            Return Camps[i]
        EndIf
        i += 1
    EndWhile
    Return None
EndFunction

Bool Function IsCampPlaced()
    B21:B21_TFA_CampWorkshop current = FindCamp(Game.GetPlayer().GetWorldSpace())
    Return current != None && current.CampPlaced
EndFunction

Bool Function IsMoving()
    Return bOperationInProgress
EndFunction

Function PlaceCampAt(Float afX, Float afY, Float afZ, Float afAngleZ)
    PlaceCampAtInWorld(Game.GetPlayer().GetWorldSpace(), afX, afY, afZ, afAngleZ)
EndFunction

Function PlaceCampAtInWorld(WorldSpace akWorldspace, Float afX, Float afY, Float afZ, Float afAngleZ)
    If bOperationInProgress || akWorldspace == None || Game.GetPlayer().GetWorldSpace() != akWorldspace
        Return
    EndIf
    bOperationInProgress = True
    RegisterForRemoteEvent(Game.GetPlayer(), "OnPlayerLoadGame")
    InitializeCamps()
    B21:B21_TFA_CampWorkshop current = FindCamp(akWorldspace)
    If current == None && Camps.Length > 0 && !Camps[0].CampPlaced
        current = Camps[0]
    EndIf
    If current == None
        ObjectReference[] created = B21:B21_TFA_CampNative.CreateCamp(akWorldspace, afX, afY, afZ, afAngleZ)
        If created.Length == 7
            current = created[0] as B21:B21_TFA_CampWorkshop
            If current != None
                current.CampWorkshopRef = created[0] as WorkshopScript
                current.CampBuildAreaTrigger = created[1]
                current.CampBorderRef = created[2]
                current.CampHomeMarker = created[3]
                current.CampMapMarker = created[4]
                current.CampScrapStore = created[5]
                current.CampAmmoStore = created[6]
                current.CampWorldspace = akWorldspace
                Camps.Add(current)
            Else
                Int i = 0
                While i < created.Length
                    created[i].Delete()
                    i += 1
                EndWhile
            EndIf
        EndIf
    EndIf
    If current != None && current.RelocateCamp(akWorldspace, afX, afY, afZ, afAngleZ)
        bCampPlaced = True
        AdvanceCampQuests()
        Debug.Notification("C.A.M.P. placed.")
    Else
        Debug.Notification("C.A.M.P. could not be placed. Please try again.")
    EndIf
    bOperationInProgress = False
EndFunction

Function SetCampBorderVisible(Bool abVisible)
    B21:B21_TFA_CampWorkshop current = FindCamp(Game.GetPlayer().GetWorldSpace())
    If current != None
        current.SetCampBorderVisible(abVisible)
    EndIf
EndFunction

Function AdvanceCampQuests()
    If !bCampPlaced
        Return
    EndIf

    If TutorialPlaceCAMP != None && TutorialPlaceCAMP.IsRunning()
        If !TutorialPlaceCAMP.IsStageDone(20)
            If TutorialPlaceCAMP.SetStage(20)
                Debug.Trace("[B21 CAMP] Place CAMP tutorial advanced to stage 20")
            Else
                Debug.Trace("[B21 CAMP] Place CAMP tutorial rejected stage 20; will retry")
            EndIf
        EndIf
        If TutorialPlaceCAMP.IsStageDone(20) && !TutorialPlaceCAMP.IsObjectiveCompleted(10)
            TutorialPlaceCAMP.SetObjectiveCompleted(10)
        EndIf
    EndIf
    If TentativePlans != None && TentativePlans.IsRunning()
        If TentativePlans.IsStageDone(2000) && !TentativePlans.IsStageDone(2100)
            TentativePlans.SetStage(2100)
        EndIf
    EndIf
EndFunction
