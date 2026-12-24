Scriptname B21:B21_TFA_CampWorkshop Extends ObjectReference

B21:B21_TFA_CampController Property CampController Auto Const Mandatory
WorldSpace Property CampWorldspace Auto
WorkshopScript Property CampWorkshopRef Auto
ObjectReference Property CampBuildAreaTrigger Auto
ObjectReference Property CampBorderRef Auto
ObjectReference Property CampHomeMarker Auto
ObjectReference Property CampMapMarker Auto
ObjectReference Property CampScrapStore Auto
ObjectReference Property CampAmmoStore Auto
Bool Property CampPlaced = False Auto
Bool Property LegacyMarker = False Auto

Struct BlueprintObject
    ObjectReference PlacedRef
    Float LocalX
    Float LocalY
    Float LocalZ
    Float AngleX
    Float AngleY
    Float LocalAngleZ
EndStruct

BlueprintObject[] CampBlueprint
Actor[] CampSettlers

Function RestoreCamp()
    CampWorkshopRef = (Self as ObjectReference) as WorkshopScript
    If CampPlaced
        RegisterCampWorkshop()
        B21:B21_TFA_CampNative.SyncStorage(CampWorkshopRef, CampScrapStore, CampAmmoStore)
        B21:B21_TFA_CampNative.PublishCamp(CampWorkshopRef, LegacyMarker)
    EndIf
EndFunction

Function RegisterCampWorkshop()
    WorkshopParentScript workshopParent = CampWorkshopRef.WorkshopParent
    If workshopParent.Workshops == None || workshopParent.Workshops.Find(CampWorkshopRef) < 0
        WorkshopScript[] newWorkshops = new WorkshopScript[1]
        newWorkshops[0] = CampWorkshopRef
        workshopParent.ReinitializeLocationsPUBLIC(newWorkshops, Self)
    EndIf
    Location currentLocation = CampWorkshopRef.GetCurrentLocation()
    Int workshopIndex = workshopParent.Workshops.Find(CampWorkshopRef)
    If currentLocation != None && workshopIndex >= 0
        CampWorkshopRef.myLocation = currentLocation
        workshopParent.WorkshopLocations[workshopIndex] = currentLocation
        workshopParent.RegisterForRemoteEvent(currentLocation, "OnLocationCleared")
    EndIf
    CampWorkshopRef.myMapMarker = CampMapMarker
    CampWorkshopRef.SetOwnedByPlayer(True)
EndFunction

Event WorkshopParentScript.WorkshopInitializeLocation(WorkshopParentScript akSender, Var[] akArgs)
    ; CAMPs have no authored settlement NPC collection or initialization quest.
    UnregisterForCustomEvent(akSender, "WorkshopInitializeLocation")
    CampWorkshopRef.RecalculateResources()
EndEvent

Bool Function RelocateCamp(WorldSpace akWorldspace, Float afX, Float afY, Float afZ, Float afAngleZ)
    If CampWorkshopRef == None || CampBuildAreaTrigger == None || CampBorderRef == None || CampHomeMarker == None || CampMapMarker == None
        Return False
    EndIf
    If CampWorkshopRef.WorkshopParent == None || Game.GetPlayer().GetWorldSpace() != akWorldspace
        Return False
    EndIf
    If CampWorldspace != None && CampWorldspace != akWorldspace
        Return False
    EndIf

    CaptureCampBlueprint()
    If CampBlueprint.Length > 0 || CampSettlers.Length > 0
        Debug.Notification("Moving C.A.M.P. and settlers...")
    EndIf
    CampBorderRef.Disable(False)
    ; A native main-thread move checks the confirmed worldspace before touching the anchor.
    If !B21:B21_TFA_CampNative.MoveAnchor(CampWorkshopRef, akWorldspace, afX, afY, afZ, afAngleZ)
        Return False
    EndIf
    CampWorldspace = akWorldspace
    CampBuildAreaTrigger.MoveTo(CampWorkshopRef)
    MoveCampSupport()
    MoveCampBlueprint(afAngleZ)
    MoveCampSettlers()
    CampMapMarker.MoveTo(CampWorkshopRef, 0.0, 0.0, 0.0, False)
    CampMapMarker.Enable(False)
    CampHomeMarker.Enable(False)
    CampMapMarker.AddToMap(True)
    CampBuildAreaTrigger.Enable(False)
    CampWorkshopRef.Enable(False)
    CampPlaced = True
    RestoreCamp()

    If CampWorkshopRef.WaitFor3DLoad()
        CampWorkshopRef.PlayAnimation("JumpState01")
        Utility.Wait(0.1)
        CampWorkshopRef.PlayAnimation("Play01")
    EndIf
    Return True
EndFunction

Function CaptureCampBlueprint()
    CampBlueprint = new BlueprintObject[0]
    CampSettlers = new Actor[0]
    ObjectReference[] campItems = CampWorkshopRef.GetLinkedRefChildren(CampWorkshopRef.WorkshopParent.WorkshopItemKeyword)
    Float originX = CampWorkshopRef.GetPositionX()
    Float originY = CampWorkshopRef.GetPositionY()
    Float originZ = CampWorkshopRef.GetPositionZ()
    Float originAngle = CampWorkshopRef.GetAngleZ()
    Float cosAngle = Math.Cos(originAngle)
    Float sinAngle = Math.Sin(originAngle)
    Int i = 0
    While i < campItems.Length
        ObjectReference itemRef = campItems[i]
        If itemRef != None && itemRef != CampWorkshopRef && !itemRef.IsDeleted()
            Actor settler = itemRef as Actor
            If settler != None
                If settler != Game.GetPlayer() && !settler.IsDead()
                    CampSettlers.Add(settler)
                EndIf
            Else
                ; Keep the actual references: recreating base forms loses inventory, scripts and job assignments.
                BlueprintObject item = new BlueprintObject
                item.PlacedRef = itemRef
                Float dx = itemRef.GetPositionX() - originX
                Float dy = itemRef.GetPositionY() - originY
                item.LocalX = dx * cosAngle - dy * sinAngle
                item.LocalY = dx * sinAngle + dy * cosAngle
                item.LocalZ = itemRef.GetPositionZ() - originZ
                item.AngleX = itemRef.GetAngleX()
                item.AngleY = itemRef.GetAngleY()
                item.LocalAngleZ = itemRef.GetAngleZ() - originAngle
                CampBlueprint.Add(item)
            EndIf
        EndIf
        i += 1
    EndWhile
    Debug.Trace("[B21 CAMP] blueprint captured: " + CampBlueprint.Length + " objects, " + CampSettlers.Length + " settlers")
EndFunction

Function MoveCampBlueprint(Float afAngleZ)
    Float cosAngle = Math.Cos(afAngleZ)
    Float sinAngle = Math.Sin(afAngleZ)
    Int i = 0
    While i < CampBlueprint.Length
        BlueprintObject item = CampBlueprint[i]
        ObjectReference itemRef = item.PlacedRef
        If itemRef != None && !itemRef.IsDeleted()
            Float dx = item.LocalX * cosAngle + item.LocalY * sinAngle
            Float dy = -item.LocalX * sinAngle + item.LocalY * cosAngle
            itemRef.MoveTo(CampWorkshopRef, dx, dy, item.LocalZ, False)
            itemRef.SetAngle(item.AngleX, item.AngleY, item.LocalAngleZ + afAngleZ)
        EndIf
        i += 1
    EndWhile

    ; Furniture's linked interaction markers must be refreshed after the whole structure arrives.
    i = 0
    While i < CampBlueprint.Length
        WorkshopObjectScript workshopObject = CampBlueprint[i].PlacedRef as WorkshopObjectScript
        If workshopObject != None && !workshopObject.IsDeleted()
            workshopObject.OnWorkshopObjectMoved(CampWorkshopRef)
        EndIf
        i += 1
    EndWhile
EndFunction

Function MoveCampSettlers()
    Int i = 0
    While i < CampSettlers.Length
        Actor settler = CampSettlers[i]
        If settler != None && !settler.IsDead() && !settler.IsDeleted()
            If settler.GetLinkedRef(CampWorkshopRef.WorkshopParent.WorkshopItemKeyword) == CampWorkshopRef
                Float angle = (i % 12) * 30.0
                Float radius = 128.0 + (i / 12) * 96.0
                CampWorkshopRef.WorkshopParent.AssignHomeMarkerToActor(settler, CampWorkshopRef)
                settler.MoveTo(CampHomeMarker, Math.Sin(angle) * radius, Math.Cos(angle) * radius, 0.0, False)
                settler.MoveToNearestNavmeshLocation()
                settler.EvaluatePackage()
            EndIf
        EndIf
        i += 1
    EndWhile
    CampWorkshopRef.RecalculateResources()
EndFunction

Function MoveCampSupport()
    CampBorderRef.MoveTo(CampWorkshopRef)
    CampBorderRef.SetLinkedRef(CampWorkshopRef, CampController.WorkshopLinkedBuildAreaEdge)
    CampHomeMarker.MoveTo(CampWorkshopRef, 0.0, 0.0, 0.0, False)
    WorkshopParentScript workshopParent = CampWorkshopRef.WorkshopParent
    CampWorkshopRef.SetLinkedRef(CampHomeMarker, workshopParent.WorkshopLinkCenter)
    CampWorkshopRef.SetLinkedRef(CampHomeMarker, workshopParent.WorkshopLinkSpawn)
EndFunction

Function SetCampBorderVisible(Bool abVisible)
    If CampController.IsMoving() || !CampPlaced || CampBorderRef == None
        Return
    EndIf
    If abVisible
        MoveCampSupport()
        CampBorderRef.Enable(False)
    Else
        CampBorderRef.Disable(False)
    EndIf
EndFunction

Event OnWorkshopMode(Bool aStart)
    If aStart && CampController.IsMoving()
        StartWorkshop(False)
        Return
    EndIf
    SetCampBorderVisible(aStart)
    If aStart
        B21:B21_TFA_CampNative.SyncStorage(CampWorkshopRef, CampScrapStore, CampAmmoStore)
        CampController.AdvanceCampQuests()
    ElseIf CampPlaced
        CaptureCampBlueprint()
    EndIf
EndEvent
