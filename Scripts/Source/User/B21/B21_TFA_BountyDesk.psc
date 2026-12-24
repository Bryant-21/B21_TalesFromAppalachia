Scriptname B21:B21_TFA_BountyDesk Extends Quest

; One entry per bounty region in the four arrays.
B21:B21_TFA_BountyHunt[] Property GruntHunts Auto Const Mandatory
B21:B21_TFA_BountyHunt[] Property HeadHunts Auto Const Mandatory
Int[] Property RegionBoards Auto Const Mandatory
Int[] Property RegionStacks Auto Const Mandatory
Message Property RegionMenu Auto Const Mandatory
Cell Property BountyInterior Auto Const Mandatory
MiscObject Property CapsItem Auto Const Mandatory
MiscObject Property LegendaryModule Auto Const Mandatory
MiscObject Property TreasuryNote Auto Const Mandatory
GlobalVariable Property PosterPrice Auto Const Mandatory
GlobalVariable Property PosterMinimum Auto Const Mandatory
GlobalVariable Property PosterMaximum Auto Const Mandatory
ActorValue Property GruntsCompleted Auto Const Mandatory
ActorValue Property GruntRewardPending Auto Const Mandatory
ActorValue Property HeadRewardPending Auto Const Mandatory
Quest Property CastingOff Auto Const Mandatory
MiscObject Property ImprovedBait Auto Const Mandatory
Perk Property InteractionPerk Auto Const Mandatory
Message Property BountyMenu Auto Const Mandatory
Message Property RankMenu Auto Const Mandatory
Message Property GruntBriefing Auto Const Mandatory
Message Property HeadBriefing Auto Const Mandatory
; One entry per hunt site in the six arrays.
Location[] Property Locations Auto Const Mandatory
Int[] Property SiteRegions Auto Const Mandatory
ObjectReference[] Property GruntMarkers Auto Const Mandatory
ObjectReference[] Property HeadMarkers Auto Const Mandatory
FormList[] Property GruntSupport Auto Const Mandatory
FormList[] Property HeadSupport Auto Const Mandatory
Keyword Property GruntSpawnLink Auto Const Mandatory
Keyword Property HeadSpawnLink Auto Const Mandatory
Keyword Property BeaconLink Auto Const Mandatory

ActorValue RankValue
Bool Busy = False
Bool BountiesIntroduced = False
B21:B21_TFA_BountyActivator PostedBoard
Int HuntsUntilPoster = -1
Int PreviousGrunt = -1
Int PreviousHead = -1
ObjectReference[] Retired

Event OnQuestInit()
    Install()
EndEvent

Function Install()
    Actor player = Game.GetPlayer()
    player.AddPerk(InteractionPerk)
    RegisterForRemoteEvent(player, "OnPlayerLoadGame")
    If Retired == None
        Retired = new ObjectReference[0]
    EndIf
    Int regionIndex = 0
    While regionIndex < HeadHunts.Length
        ReleaseIdleHunt(GruntHunts[regionIndex])
        ReleaseIdleHunt(HeadHunts[regionIndex])
        regionIndex += 1
    EndWhile
    StartTimer(30.0, 1)
EndFunction

; A converted hunt quest can be running with no contract (Phase 0): the unmodified
; SeventySix Burn_BountyHunt_Master 7F1E8F still starts enabled and holds it. The
; map then lists it as an active event with nothing in the Pip-Boy. Phase is
; saved, so on load a running Phase 0 hunt is never a contract being started.
Function ReleaseIdleHunt(B21:B21_TFA_BountyHunt akHunt)
    If akHunt != None && akHunt.IsRunning() && !akHunt.HasActiveHunt()
        Debug.Trace("[B21 Bounty] stopping idle hunt without a contract quest=" + akHunt)
        akHunt.Stop()
    EndIf
EndFunction

B21:B21_TFA_BountyHunt Function ActiveHunt(Bool head)
    B21:B21_TFA_BountyHunt[] hunts = GruntHunts
    If head
        hunts = HeadHunts
    EndIf
    Int regionIndex = 0
    While regionIndex < hunts.Length
        If hunts[regionIndex] && hunts[regionIndex].HasActiveHunt()
            Return hunts[regionIndex]
        EndIf
        regionIndex += 1
    EndWhile
    Return None
EndFunction

Bool Function LaunchFlare(ObjectReference flare)
    B21:B21_TFA_BountyHunt hunt = ActiveHunt(True)
    Return hunt && hunt.LaunchFlare(flare)
EndFunction

; The region a board or contract stack serves; one Tales does not know serves the first.
Int Function RegionOf(ObjectReference source, Int[] sources)
    Int regionIndex = sources.Length - 1
    While regionIndex > 0
        If Game.GetFormFromFile(sources[regionIndex], "SeventySix.esm") == source
            Return regionIndex
        EndIf
        regionIndex -= 1
    EndWhile
    Return 0
EndFunction

Bool Function CarriesPoster()
    Int regionIndex = 0
    While regionIndex < HeadHunts.Length
        If Game.GetPlayer().GetItemCount(HeadHunts[regionIndex].Poster) > 0
            Return True
        EndIf
        regionIndex += 1
    EndWhile
    Return False
EndFunction

Event Actor.OnPlayerLoadGame(Actor akSender)
    Install()
EndEvent

Bool Function DependenciesReady()
    RankValue = B21_TFA_LegendaryStarsNative.GetRankValue()
    If !RankValue || !B21_TFA_LegendaryStarsNative.IsReady()
        Debug.MessageBox("Tales legendary services are not initialized. Check the Tales runtime log.")
        Return False
    EndIf
    Return True
EndFunction

Bool Function IsBountyGiver(ObjectReference giver)
    ObjectReference bountyGiver = Game.GetFormFromFile(0x852E86, "SeventySix.esm") as ObjectReference
    Return giver && giver == bountyGiver && giver.GetParentCell() == BountyInterior && Game.GetPlayer().GetParentCell() == BountyInterior
EndFunction

Function OpenMenu(ObjectReference giver)
    If Busy || !IsBountyGiver(giver)
        Return
    EndIf
    Busy = True
    BountiesIntroduced = True
    Int choice = BountyMenu.Show()
    If choice == 0
        GruntBriefing.Show()
    ElseIf choice == 1
        HeadBriefing.Show()
    EndIf
    Busy = False
    If choice == 2
        BuyPoster(giver)
    EndIf
EndFunction

Bool Function IsContractSource(ObjectReference source, Bool head)
    Int baseID = 0x848D64
    If head
        baseID = 0x8206C1
    EndIf
    Return source && source.GetBaseObject() == Game.GetFormFromFile(baseID, "SeventySix.esm")
EndFunction

Bool Function CanUseContracts()
    If !BountiesIntroduced
        ; Existing bounty saves have already met the Ghoul.
        Actor player = Game.GetPlayer()
        BountiesIntroduced = player.GetValue(GruntsCompleted) > 0 || CarriesPoster() || ActiveHunt(False) || ActiveHunt(True)
    EndIf
    If !BountiesIntroduced
        Debug.Notification("Talk to the Ghoul about bounty hunting first.")
    EndIf
    Return BountiesIntroduced
EndFunction

Function OfferGrunt(ObjectReference pile)
    If Busy || !IsContractSource(pile, False) || !CanUseContracts()
        Return
    EndIf
    If ActiveHunt(False)
        Debug.Notification("A Grunt Hunt is already underway.")
        Return
    EndIf
    Busy = True
    Int choice = RankMenu.Show()
    If choice >= 0 && choice < 3 && DependenciesReady()
        BeginHunt(False, choice + 1, RegionOf(pile, RegionStacks))
    EndIf
    Busy = False
EndFunction

Function BuyPoster(ObjectReference giver)
    If Busy || !IsBountyGiver(giver)
        Return
    EndIf
    Busy = True
    Int regionIndex = 0
    If HeadHunts.Length > 1
        regionIndex = RegionMenu.Show()
        If regionIndex < 0 || regionIndex >= HeadHunts.Length
            Busy = False
            Return
        EndIf
    EndIf
    Actor player = Game.GetPlayer()
    Int price = PosterPrice.GetValueInt()
    If price <= 0
        Debug.Notification("The wanted poster price is unavailable.")
    ElseIf player.GetItemCount(CapsItem) < price
        Debug.Notification("You need " + price + " caps for a wanted poster.")
    Else
        player.RemoveItem(CapsItem, price, True)
        player.AddItem(HeadHunts[regionIndex].Poster, 1)
        Debug.Notification("Hang your wanted poster on that region's bounty board.")
    EndIf
    Busy = False
EndFunction

Function OfferHead(ObjectReference board)
    If Busy || !IsContractSource(board, True) || !CanUseContracts()
        Return
    EndIf
    Busy = True
    Int regionIndex = RegionOf(board, RegionBoards)
    MiscObject poster = HeadHunts[regionIndex].Poster
    If ActiveHunt(True)
        Debug.Notification("A Head Hunt is already underway.")
    ElseIf Game.GetPlayer().GetItemCount(poster) < 1
        Debug.Notification("Bring this region's wanted poster to start a Head Hunt.")
    ElseIf DependenciesReady()
        If BeginHunt(True, 3, regionIndex)
            Game.GetPlayer().RemoveItem(poster, 1, True)
            PostedBoard = board as B21:B21_TFA_BountyActivator
            PostedBoard.SetPosterDisplayed(True)
        EndIf
    EndIf
    Busy = False
EndFunction

Function ClearPostedPoster()
    If PostedBoard
        PostedBoard.SetPosterDisplayed(False)
        PostedBoard = None
    EndIf
EndFunction

Bool Function BeginHunt(Bool head, Int rank, Int regionIndex)
    B21:B21_TFA_BountyHunt hunt = GruntHunts[regionIndex]
    ObjectReference[] markers = GruntMarkers
    FormList[] supports = GruntSupport
    Int previous = PreviousGrunt
    If head
        hunt = HeadHunts[regionIndex]
        markers = HeadMarkers
        supports = HeadSupport
        previous = PreviousHead
    EndIf
    ActorValue pending = GruntRewardPending
    If head
        pending = HeadRewardPending
    EndIf
    If Game.GetPlayer().GetValue(pending) > 0
        B21_TFA_LegendaryStarsNative.RequestQuestReward(pending)
        Debug.Notification("Your previous bounty reward is still being delivered.")
        Return False
    EndIf
    Int[] candidates = new Int[0]
    Int i = 0
    While i < Locations.Length
        If i != previous && SiteRegions[i] == regionIndex && markers[i]
            candidates.Add(i)
        EndIf
        i += 1
    EndWhile
    If candidates.Length == 0 || ActiveHunt(head)
        Return False
    EndIf
    Int selected = candidates[Utility.RandomInt(0, candidates.Length - 1)]
    ObjectReference marker = markers[selected]
    Keyword spawnLink = GruntSpawnLink
    ObjectReference beacon = None
    If head
        spawnLink = HeadSpawnLink
        beacon = marker.GetLinkedRef(BeaconLink)
    EndIf
    ObjectReference spawn = marker.GetLinkedRef(spawnLink)
    If !spawn || (head && !beacon)
        Debug.MessageBox("This bounty site is missing its converted spawn marker or flare. The poster has been kept.")
        Return False
    EndIf
    If !hunt.StartIdleHunt()
        Debug.Notification("The bounty quest could not start.")
        Return False
    EndIf
    If !hunt.Begin(Locations[selected], marker, spawn, beacon, RankValue, rank, supports[selected])
        hunt.Stop()
        Return False
    EndIf
    If head
        PreviousHead = selected
    Else
        PreviousGrunt = selected
    EndIf
    Return True
EndFunction

Function Reward(Bool head, Int rank, MiscObject poster)
    Actor player = Game.GetPlayer()
    If head
        player.AddItem(LegendaryModule, Utility.RandomInt(3, 5))
        player.AddItem(TreasuryNote, 2)
        If CastingOff.IsCompleted()
            player.AddItem(ImprovedBait, Utility.RandomInt(1, 3))
        EndIf
        player.SetValue(HeadRewardPending, 3)
        B21_TFA_LegendaryStarsNative.RequestQuestReward(HeadRewardPending)
    Else
        player.SetValue(GruntRewardPending, rank)
        B21_TFA_LegendaryStarsNative.RequestQuestReward(GruntRewardPending)
        player.SetValue(GruntsCompleted, player.GetValue(GruntsCompleted) + 1)
        If HuntsUntilPoster < 0
            HuntsUntilPoster = Utility.RandomInt(PosterMinimum.GetValueInt(), PosterMaximum.GetValueInt())
        EndIf
        If HuntsUntilPoster > 0
            HuntsUntilPoster -= 1
        EndIf
        If HuntsUntilPoster <= 0 && player.GetItemCount(poster) == 0
            player.AddItem(poster, 1)
            HuntsUntilPoster = Utility.RandomInt(PosterMinimum.GetValueInt(), PosterMaximum.GetValueInt())
        EndIf
    EndIf
EndFunction

Function Retire(ObjectReference enemy)
    If enemy
        If Retired == None
            Retired = new ObjectReference[0]
        EndIf
        Retired.Add(enemy)
    EndIf
EndFunction

Event OnTimer(Int aiTimerID)
    If PostedBoard && !ActiveHunt(True)
        ClearPostedPoster()
    EndIf
    If Game.GetPlayer().GetValue(GruntRewardPending) > 0
        B21_TFA_LegendaryStarsNative.RequestQuestReward(GruntRewardPending)
    EndIf
    If Game.GetPlayer().GetValue(HeadRewardPending) > 0
        B21_TFA_LegendaryStarsNative.RequestQuestReward(HeadRewardPending)
    EndIf
    Int i = Retired.Length - 1
    While i >= 0
        ObjectReference enemy = Retired[i]
        If !enemy
            Retired.Remove(i)
        ElseIf !enemy.Is3DLoaded() && enemy.GetDistance(Game.GetPlayer()) > 6000.0
            enemy.DisableNoWait()
            enemy.Delete()
            Retired.Remove(i)
        EndIf
        i -= 1
    EndWhile
    StartTimer(30.0, 1)
EndEvent
