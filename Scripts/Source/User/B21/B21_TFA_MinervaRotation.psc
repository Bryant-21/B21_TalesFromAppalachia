ScriptName B21:B21_TFA_MinervaRotation Extends Quest

GlobalVariable Property InventoryIndex Auto Const Mandatory
GlobalVariable Property LocationIndex Auto Const Mandatory
LeveledItem Property InventoryRoot Auto Const Mandatory
FormList Property StockLists Auto Const Mandatory
ReferenceAlias Property MinervaAlias Auto Const Mandatory
ObjectReference Property MerchantChest Auto Const Mandatory
Form Property XMarkerBase Auto Const Mandatory

ObjectReference FoundationRef
ObjectReference FortAtlasRef
ObjectReference CraterRef
ObjectReference WhitespringRef
ObjectReference FoundationMarker
ObjectReference FortAtlasMarker
ObjectReference CraterMarker
ObjectReference WhitespringMarker

Int WeeklyTimerID = 1

Event OnQuestInit()
    InitializeMinerva()
    StartTimerGameTime(168.0, WeeklyTimerID)
EndEvent

Event OnTimerGameTime(Int aiTimerID)
    If aiTimerID == WeeklyTimerID
        AdvanceRotation()
        StartTimerGameTime(168.0, WeeklyTimerID)
    EndIf
EndEvent

Function InitializeMinerva()
    ResolveSourceReferences()
    CreateLocationMarkers()

    Int inventory = InventoryIndex.GetValue() as Int
    If inventory < 1 || inventory > 24
        InventoryIndex.SetValueInt(1)
    EndIf
    Int locationIndexValue = LocationIndex.GetValue() as Int
    If locationIndexValue < 1 || locationIndexValue > 4
        LocationIndex.SetValueInt(1)
    EndIf

    ObjectReference minervaRef = MinervaAlias.GetReference()
    If minervaRef == None
        minervaRef = FoundationRef
        If minervaRef == None
            minervaRef = CraterRef
        EndIf
        If minervaRef != None
            MinervaAlias.ForceRefTo(minervaRef)
        EndIf
    EndIf

    DisableDuplicate(FortAtlasRef, minervaRef)
    DisableDuplicate(CraterRef, minervaRef)
    DisableDuplicate(WhitespringRef, minervaRef)
    If FoundationRef != minervaRef
        DisableDuplicate(FoundationRef, minervaRef)
    EndIf

    If minervaRef != None
        minervaRef.Enable(False)
        MoveMinerva(minervaRef)
    EndIf
    ApplyInventory()
EndFunction

Function AdvanceRotation()
    Int inventory = (InventoryIndex.GetValue() as Int) + 1
    If inventory > 24
        inventory = 1
    EndIf
    InventoryIndex.SetValueInt(inventory)

    Int locationIndexValue = (LocationIndex.GetValue() as Int) + 1
    If locationIndexValue > 4
        locationIndexValue = 1
    EndIf
    LocationIndex.SetValueInt(locationIndexValue)

    ObjectReference minervaRef = MinervaAlias.GetReference()
    If minervaRef == None
        InitializeMinerva()
        minervaRef = MinervaAlias.GetReference()
    EndIf
    If minervaRef != None
        MoveMinerva(minervaRef)
    EndIf
    ApplyInventory()
EndFunction

Function ApplyInventory()
    InventoryRoot.Revert()
    Form selectedStock = StockLists.GetAt((InventoryIndex.GetValue() as Int) - 1)
    If selectedStock != None
        InventoryRoot.AddForm(selectedStock, 1, 1)
    EndIf
    MerchantChest.Reset()
EndFunction

Function ResolveSourceReferences()
    FoundationRef = Game.GetFormFromFile(0x60A306, "SeventySix.esm") as ObjectReference
    FortAtlasRef = Game.GetFormFromFile(0x60A307, "SeventySix.esm") as ObjectReference
    CraterRef = Game.GetFormFromFile(0x60A308, "SeventySix.esm") as ObjectReference
    WhitespringRef = Game.GetFormFromFile(0x65B0CC, "SeventySix.esm") as ObjectReference
EndFunction

Function CreateLocationMarkers()
    If FoundationMarker == None && FoundationRef != None
        FoundationMarker = FoundationRef.PlaceAtMe(XMarkerBase, 1, True, False, False)
    EndIf
    If FortAtlasMarker == None && FortAtlasRef != None
        FortAtlasMarker = FortAtlasRef.PlaceAtMe(XMarkerBase, 1, True, False, False)
    EndIf
    If CraterMarker == None && CraterRef != None
        CraterMarker = CraterRef.PlaceAtMe(XMarkerBase, 1, True, False, False)
    EndIf
    If WhitespringMarker == None && WhitespringRef != None
        WhitespringMarker = WhitespringRef.PlaceAtMe(XMarkerBase, 1, True, False, False)
    EndIf
EndFunction

Function DisableDuplicate(ObjectReference akCandidate, ObjectReference akMinervaRef)
    If akCandidate != None && akCandidate != akMinervaRef
        akCandidate.Disable(False)
    EndIf
EndFunction

Function MoveMinerva(ObjectReference akMinervaRef)
    ObjectReference destination = FoundationMarker
    Int locationIndexValue = LocationIndex.GetValue() as Int
    If locationIndexValue == 2
        destination = CraterMarker
    ElseIf locationIndexValue == 3
        destination = FortAtlasMarker
    ElseIf locationIndexValue == 4
        destination = WhitespringMarker
    EndIf
    If destination != None
        akMinervaRef.MoveTo(destination)
    EndIf
EndFunction
