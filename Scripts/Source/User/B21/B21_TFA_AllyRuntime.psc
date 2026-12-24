Scriptname B21:B21_TFA_AllyRuntime Extends Quest

Struct AllyData
    ActorBase Base
    Quest CampQuest
    Int TalkSceneID
    Int EncounterReferenceID
    Int RecruitmentMarkerID
    Float OffsetX
    Float OffsetY
    Int AllyAliasID
    Int HomeAliasID
    Faction VendorFaction
    Quest IntroQuest
    Int IntroAliasID
    Int IntroReadyStage
    Int IntroFinishStage
EndStruct

AllyData[] Property Allies Auto Const Mandatory
WorkshopParentScript Property WorkshopParent Auto Const Mandatory
Perk Property InteractionPerk Auto Const Mandatory
Activator Property HomeBase Auto Const Mandatory
Keyword Property ActorToHomeLink Auto Const Mandatory
Keyword Property HomeToActorLink Auto Const Mandatory
Message Property AllyMenu Auto Const Mandatory
Message Property IntroRequired Auto Const Mandatory
Message Property NoJob Auto Const Mandatory
Message Property JobPending Auto Const Mandatory
Message Property NoVendor Auto Const Mandatory
Message Property RecruitFirst Auto Const Mandatory
Message Property CompanionRecruitMenu Auto Const Mandatory
Message Property CompanionFollowMenu Auto Const Mandatory
Message Property CompanionWaitMenu Auto Const Mandatory

Bool ready

; B21_Teams owns the team pool; without it allies can't travel with the player. Light allies are members B21_Teams
; lets Tales manage (Tales registers them through the B21_Teams API).
B21:B21_Teams_TeamScript Function Team()
    If !Game.IsPluginInstalled("B21_Teams.esp")
        Return None
    EndIf
    Return Game.GetFormFromFile(0x800, "B21_Teams.esp") as B21:B21_Teams_TeamScript
EndFunction
Bool spawning
Bool menuOpen
Bool workBusy
Actor radiantStarter
; The single ally slot's state before the team pool; read once by PrepareTeamState.
Bool followerWasTeammate
Bool followerHadWorkshopStatus
; Per ally index: teammate and settlement-work state from before they joined the team, restored when they leave.
Bool[] wasTeammate
Bool[] hadWorkshopStatus

Event OnQuestInit()
    Restore()
EndEvent

Function Restore()
    spawning = False
    menuOpen = False
    workBusy = False
    radiantStarter = None
    PrepareTeamState()
    RestoreTeamAllies()
    ready = True
    Actor player = Game.GetPlayer()
    If player && !player.HasPerk(InteractionPerk)
        player.AddPerk(InteractionPerk, False)
    EndIf
    CancelTimer(1)
    StartTimer(1.0, 1)
EndFunction

Bool Function ReserveRadiant(Actor candidate)
    If radiantStarter
        Return False
    EndIf
    radiantStarter = candidate
    Int index = 0
    While index < Allies.Length
        If OwnedJob(GetAlly(index))
            radiantStarter = None
            Return False
        EndIf
        index += 1
    EndWhile
    Return True
EndFunction

Function ReleaseRadiant(Actor candidate)
    If radiantStarter == candidate
        (GetAlias(41) as ReferenceAlias).Clear()
        (GetAlias(42) as ReferenceAlias).Clear()
        (GetAlias(43) as LocationAlias).Clear()
        radiantStarter = None
    EndIf
EndFunction

Bool Function SetRadiantContext(Actor giver, Location targetLocation, ObjectReference targetReference)
    If radiantStarter != giver
        Return False
    EndIf
    (GetAlias(41) as ReferenceAlias).ForceRefTo(giver)
    ReferenceAlias target = GetAlias(42) as ReferenceAlias
    LocationAlias site = GetAlias(43) as LocationAlias
    If targetReference
        target.ForceRefTo(targetReference)
    Else
        target.Clear()
    EndIf
    If targetLocation
        site.ForceLocationTo(targetLocation)
    Else
        site.Clear()
    EndIf
    Return True
EndFunction

Event OnTimer(Int aiTimerID)
    If aiTimerID != 1
        Return
    EndIf
    Int index = 0
    While index < Allies.Length
        EnsureAlly(index)
        index += 1
    EndWhile
    StartTimer(30.0, 1)
EndEvent

Actor Function GetAlly(Int index)
    Return (GetAlias(ActorAliasID(index)) as ReferenceAlias).GetActorReference()
EndFunction

ObjectReference Function GetHome(Int index)
    Return (GetAlias(HomeAliasID(index)) as ReferenceAlias).GetReference()
EndFunction

Int Function ActorAliasID(Int index)
    ; Keep the original actors/homes and radiant inputs in their saved slots.
    If index < 20
        Return index + 1
    EndIf
    Return 44 + (index - 20) * 2
EndFunction

Int Function HomeAliasID(Int index)
    If index < 20
        Return index + 21
    EndIf
    Return ActorAliasID(index) + 1
EndFunction

Bool Function IntroReady(Int index)
    Quest intro = Allies[index].IntroQuest
    Return !intro || intro.IsCompleted() || intro.IsStageDone(Allies[index].IntroReadyStage)
EndFunction

Function EnsureAlly(Int index)
    If spawning
        Return
    EndIf
    If !IntroReady(index)
        RestoreIntroActor(index)
        Return
    EndIf
    AllyData data = Allies[index]
    Actor current = GetAlly(index)
    If data.EncounterReferenceID > 0
        Actor encounter = Game.GetFormFromFile(data.EncounterReferenceID, "SeventySix.esm") as Actor
        If !encounter
            Return
        EndIf
        If current && current != encounter
            ; Keep settlement membership, inventory and quest state from earlier saves.
            If !IsRecruited(index) && !encounter.IsDisabled()
                current.MoveTo(encounter)
                current.MoveToNearestNavmeshLocation()
            EndIf
            encounter.DisableNoWait()
        ElseIf !current
            current = encounter
            (GetAlias(ActorAliasID(index)) as ReferenceAlias).ForceRefTo(current)
            current.EnableNoWait()
            Debug.Trace("[B21_TFA_Allies] encounter " + index + " = " + current)
        EndIf
    EndIf
    If current
        If IsRecruited(index) && !current.GetCurrentScene()
            PrepareConversation(current, index)
        EndIf
        Return
    EndIf
    ObjectReference anchor = Game.GetFormFromFile(data.RecruitmentMarkerID, "SeventySix.esm") as ObjectReference
    Actor introActor
    If data.IntroQuest
        ReferenceAlias introAlias = data.IntroQuest.GetAlias(data.IntroAliasID) as ReferenceAlias
        If introAlias
            introActor = introAlias.GetActorReference()
        EndIf
        If introActor
            If introActor.GetCurrentScene() || introActor.IsInCombat()
                Return
            EndIf
            anchor = introActor
        EndIf
    EndIf
    If !anchor
        Return
    EndIf
    spawning = True
    Actor ally = anchor.PlaceAtMe(data.Base, 1, True, True, False) as Actor
    If ally
        (GetAlias(ActorAliasID(index)) as ReferenceAlias).ForceRefTo(ally)
        ally.MoveTo(anchor, data.OffsetX, data.OffsetY)
        ally.MoveToNearestNavmeshLocation()
        If introActor && introActor != ally
            introActor.DisableNoWait()
        EndIf
        ally.EnableNoWait()
        Debug.Trace("[B21_TFA_Allies] canonical " + index + " = " + ally)
    EndIf
    spawning = False
EndFunction

; Beckett's jail actor is placed initially disabled. Saves that passed that stage on
; an older conversion keep him disabled, which strands the intro before its ready stage.
Function RestoreIntroActor(Int index)
    Quest intro = Allies[index].IntroQuest
    If !intro || !intro.IsRunning()
        Return
    EndIf
    ReferenceAlias introAlias = intro.GetAlias(Allies[index].IntroAliasID) as ReferenceAlias
    If !introAlias
        Return
    EndIf
    Actor introActor = introAlias.GetActorReference()
    If introActor && introActor.IsDisabled() && !introActor.IsDead()
        introActor.Enable()
        Debug.Trace("[B21_TFA_Allies] re-enabled intro actor " + index + " = " + introActor)
    EndIf
EndFunction

Bool Function VerifyActor(Actor candidate, Int index, Bool storyInstance)
    If storyInstance
        Return True
    EndIf
    If !ready || spawning
        Return False
    EndIf
    If !GetAlly(index)
        EnsureAlly(index)
    EndIf
    If !GetAlly(index)
        Return False
    EndIf
    If candidate != GetAlly(index)
        B21:B21_TFA_AllyCompanion canonical = GetAlly(index) as B21:B21_TFA_AllyCompanion
        If canonical
            canonical.AdoptRadiantFrom(candidate)
        EndIf
        candidate.DisableNoWait()
        Debug.Trace("[B21_TFA_Allies] retired duplicate " + index + " = " + candidate)
    EndIf
    Return True
EndFunction

Function OpenMenu(Actor target, Int index)
    If menuOpen || !target || target.IsDead() || target.IsInCombat()
        Return
    EndIf
    If !IntroReady(index)
        IntroRequired.Show()
        Return
    EndIf
    EnsureAlly(index)
    Actor ally = GetAlly(index)
    If !ally
        Return
    EndIf
    menuOpen = True
    Int choice = AllyMenu.Show()
    ; Only the message box needs guarding; a choice that never returns must not lock the menu.
    menuOpen = False
    If choice == 0
        Recruit(index)
    ElseIf choice == 1
        OfferWork(index)
    ElseIf choice == 2
        OpenVendor(index)
    ElseIf choice == 3
        Talk(index)
    ElseIf choice == 4
        OpenCompanionMenu(index)
    EndIf
EndFunction

Function OpenCompanionMenu(Int index)
    If !IsRecruited(index)
        RecruitFirst.Show()
        Return
    EndIf
    Actor ally = GetAlly(index)
    If ally.GetCurrentScene() || !Team()
        Return
    EndIf
    If !Team().IsInPool(ally)
        If CompanionRecruitMenu.Show() == 0
            FollowAlly(index)
        EndIf
        Return
    EndIf
    Bool waiting = Team().IsWaiting(ally)
    Int choice
    If waiting
        choice = CompanionWaitMenu.Show()
    Else
        choice = CompanionFollowMenu.Show()
    EndIf
    If choice == 0
        Team().SetWaiting(ally, !waiting)
    ElseIf choice == 1
        ally.OpenInventory(True)
    ElseIf choice == 2
        LeaveTeam(ally)
    EndIf
EndFunction

Function FollowAlly(Int index)
    Actor ally = GetAlly(index)
    If !ally || !IsRecruited(index) || !IntroReady(index) || ally.IsDead() || ally.IsInCombat() || ally.GetCurrentScene()
        Return
    EndIf
    If !Team()
        Return
    EndIf
    If Team().IsInPool(ally)
        Team().SetWaiting(ally, False)
        Return
    EndIf
    Bool full = Team().FreeSlot() < 0
    If full && B21:B21_TFA_TeamNative.Enabled()
        B21:B21_TFA_TeamNative.Notice("$B21_TFA_TeamFullCantJoin", ally)
        Return
    EndIf
    PrepareConversation(ally, index)
    If full
        ; One slot, as before the team: the new ally replaces whoever holds it.
        Actor previous = Team().Follower(0).GetActorReference()
        If previous as B21:B21_TFA_AllyIdentity
            LeaveTeam(previous)
        Else
            Team().SendHome(previous)
        EndIf
    EndIf
    WorkshopNPCScript settler = ally as WorkshopNPCScript
    Bool teammate = ally.IsPlayerTeammate()
    Bool workshop = settler.bWorkshopStatusOn
    If !Team().AddToPool(ally, False)
        B21:B21_TFA_TeamNative.Notice("$B21_TFA_TeamFullCantJoin", ally)
        Return
    EndIf
    wasTeammate[index] = teammate
    hadWorkshopStatus[index] = workshop
    RestoreAlly(ally)
EndFunction

Function PrepareTeamState()
    If wasTeammate && wasTeammate.Length == Allies.Length
        Return
    EndIf
    Bool[] teammates = new Bool[Allies.Length]
    Bool[] workshops = new Bool[Allies.Length]
    Int i = 0
    While wasTeammate && i < wasTeammate.Length && i < Allies.Length
        teammates[i] = wasTeammate[i]
        workshops[i] = hadWorkshopStatus[i]
        i += 1
    EndWhile
    If !wasTeammate && Team()
        B21:B21_TFA_AllyIdentity first = Team().Follower(0).GetActorReference() as B21:B21_TFA_AllyIdentity
        If first
            teammates[first.AllyIndex] = followerWasTeammate
            workshops[first.AllyIndex] = followerHadWorkshopStatus
        EndIf
    EndIf
    wasTeammate = teammates
    hadWorkshopStatus = workshops
EndFunction

Function RestoreTeamAllies()
    B21:B21_Teams_TeamScript pool = Team()
    Int index = 0
    While pool && index < Allies.Length
        Actor ally = GetAlly(index)
        If ally && pool.IsInPool(ally)
            RestoreAlly(ally)
        EndIf
        index += 1
    EndWhile
EndFunction

Function TeamOrder(Actor ally, Int kind)
    B21:B21_Teams_TeamScript pool = Team()
    If !pool || !ally || !pool.IsInPool(ally) || ally.IsDead() || ally.IsDisabled() || ally.IsBleedingOut() || ally.GetCurrentScene()
        Return
    EndIf
    ; B21Teams_Order: follow (0) and wait (1) change the hold. Come (2) leaves a waiting ally in place.
    If kind == 0 || kind == 1
        pool.SetWaiting(ally, kind == 1)
    ElseIf kind == 2 && !pool.IsWaiting(ally) && !ally.IsInCombat() && ally.Is3DLoaded()
        ally.PathToReference(Game.GetPlayer(), 1.0)
    EndIf
EndFunction

Function RestoreAlly(Actor ally)
    WorkshopNPCScript settler = ally as WorkshopNPCScript
    ; Repeating SetWorkshopStatus(False) would overwrite its saved permissions.
    If settler.bWorkshopStatusOn
        settler.SetWorkshopStatus(False)
    EndIf
    ally.SetPlayerTeammate(True, False, True)
    ally.EvaluatePackage()
EndFunction

; Allies go back to their settlement with the teammate and settlement-work state they had before joining.
Function LeaveTeam(Actor ally)
    If !Team()
        Return
    EndIf
    Int slot = Team().SlotOf(ally)
    B21:B21_TFA_AllyIdentity identity = ally as B21:B21_TFA_AllyIdentity
    If slot < 0 || !identity
        Return
    EndIf
    Team().ReleaseSlot(slot)
    ally.IgnoreFriendlyHits(False)
    ally.SetPlayerTeammate(wasTeammate[identity.AllyIndex])
    WorkshopNPCScript settler = ally as WorkshopNPCScript
    If hadWorkshopStatus[identity.AllyIndex] && !settler.bWorkshopStatusOn
        settler.SetWorkshopStatus(True)
    EndIf
    ally.EvaluatePackage()
EndFunction

Function Talk(Int index)
    Actor ally = GetAlly(index)
    If !IsRecruited(index)
        RecruitFirst.Show()
        Return
    EndIf
    PrepareDialogue(ally, index)
    If ally.GetCurrentScene()
        Return
    EndIf
    Scene conversation
    If Allies[index].TalkSceneID > 0
        conversation = Game.GetFormFromFile(Allies[index].TalkSceneID, "SeventySix.esm") as Scene
    EndIf
    CompanionScript companion = ally as CompanionScript
    Bool needsJob = companion && companion.RadiantQuestData && companion.RadiantQuestData.Length > 0
    If conversation && conversation.GetOwningQuest() == Allies[index].CampQuest && (!needsJob || OwnedJob(ally))
        conversation.Start()
    Else
        ally.Activate(Game.GetPlayer())
    EndIf
EndFunction

Function PrepareDialogue(Actor ally, Int index)
    If ally != GetAlly(index) || !IsRecruited(index)
        Return
    EndIf
    PrepareConversation(ally, index)
    CompanionScript companion = ally as CompanionScript
    If companion && companion.RadiantQuestData && companion.RadiantQuestData.Length > 0 && !OwnedJob(ally)
        companion.StartDailyQuest()
    EndIf
EndFunction

Function Recruit(Int index)
    If !IntroReady(index)
        IntroRequired.Show()
        Return
    EndIf
    Actor ally = GetAlly(index)
    WorkshopNPCScript settler = ally as WorkshopNPCScript
    If !settler
        Debug.Trace("[B21_TFA_Allies] missing WorkshopNPCScript: " + ally, 2)
        Return
    EndIf
    Location chosen = WorkshopParent.AddPermanentActorToWorkshopPlayerChoice(ally)
    If !chosen
        Return
    EndIf
    WorkshopScript workshop = WorkshopParent.GetWorkshopFromLocation(chosen)
    If !workshop || settler.GetWorkshopID() != workshop.GetWorkshopID()
        Debug.Trace("[B21_TFA_Allies] workshop registration did not complete: " + ally, 2)
        Return
    EndIf
    LeaveTeam(ally)
    PrepareConversation(ally, index)
    Quest intro = Allies[index].IntroQuest
    If intro && intro.IsRunning() && !intro.IsStageDone(Allies[index].IntroFinishStage)
        intro.SetObjectiveCompleted(Allies[index].IntroReadyStage)
        intro.SetStage(Allies[index].IntroFinishStage)
        If intro.IsRunning() && !intro.IsStageDone(9000)
            intro.SetStage(9000)
        EndIf
    EndIf
    ally.EvaluatePackage()
    Debug.Trace("[B21_TFA_Allies] assigned " + ally + " to " + workshop)
EndFunction

Bool Function IsRecruited(Int index)
    WorkshopNPCScript settler = GetAlly(index) as WorkshopNPCScript
    Return settler && settler.GetWorkshopID() >= 0
EndFunction

Function PrepareConversation(Actor ally, Int index)
    If ally != GetAlly(index) || !IsRecruited(index)
        Return
    EndIf
    CompanionScript companion = ally as CompanionScript
    If !companion
        Return
    EndIf
    ObjectReference home = GetHome(index)
    If !home
        home = ally.PlaceAtMe(HomeBase, 1, True, False, False)
        If !home
            Return
        EndIf
        (GetAlias(HomeAliasID(index)) as ReferenceAlias).ForceRefTo(home)
    EndIf
    home.SetLinkedRef(ally, HomeToActorLink)
    ally.SetLinkedRef(home, ActorToHomeLink)
    ally.SetLinkedRef(Game.GetPlayer(), companion.CampActorToPlayerLink)
    WorkshopNPCScript settler = ally as WorkshopNPCScript
    WorkshopScript workshop = WorkshopParent.GetWorkshop(settler.GetWorkshopID())
    If workshop && companion.CampActorToWorkshopLink
        ally.SetLinkedRef(workshop, companion.CampActorToWorkshopLink)
        If home.GetLinkedRef(companion.CampActorToWorkshopLink) != workshop
            ObjectReference destination = workshop.GetLinkedRef(WorkshopParent.WorkshopLinkSpawn)
            If !destination
                destination = workshop.GetLinkedRef(WorkshopParent.WorkshopLinkCenter)
            EndIf
            If !destination
                destination = workshop
            EndIf
            If !Team() || !Team().IsInPool(ally)
                ally.MoveTo(destination, 128.0, 0.0)
                ally.MoveToNearestNavmeshLocation()
            EndIf
            ; HomeBase has no 3D and MoveTo waits for 3D, so in a loaded cell home.MoveTo never returned.
            ObjectReference moved = destination.PlaceAtMe(HomeBase, 1, True, False, False)
            If moved
                (GetAlias(HomeAliasID(index)) as ReferenceAlias).ForceRefTo(moved)
                moved.SetLinkedRef(ally, HomeToActorLink)
                ally.SetLinkedRef(moved, ActorToHomeLink)
                home.DisableNoWait()
                home.Delete()
                home = moved
            EndIf
            home.SetLinkedRef(workshop, companion.CampActorToWorkshopLink)
        EndIf
    EndIf
    companion.DoneSpawning = True
    Quest camp = Allies[index].CampQuest
    If !camp.IsRunning()
        If !camp.Start()
            Debug.Trace("[B21_TFA_Allies] CAMP dialogue quest failed to start: " + camp, 2)
            Return
        EndIf
    EndIf
    ReferenceAlias campActor = camp.GetAlias(Allies[index].AllyAliasID) as ReferenceAlias
    ReferenceAlias campHome = camp.GetAlias(Allies[index].HomeAliasID) as ReferenceAlias
    If campActor.GetReference() != ally
        campActor.ForceRefTo(ally)
    EndIf
    If campHome.GetReference() != home
        campHome.ForceRefTo(home)
    EndIf
    If Allies[index].VendorFaction && !ally.IsInFaction(Allies[index].VendorFaction)
        ally.AddToFaction(Allies[index].VendorFaction)
    EndIf
EndFunction

Function OpenVendor(Int index)
    If !IsRecruited(index)
        RecruitFirst.Show()
        Return
    EndIf
    If !Allies[index].VendorFaction
        NoVendor.Show()
        Return
    EndIf
    Actor ally = GetAlly(index)
    PrepareConversation(ally, index)
    Utility.Wait(0.25)
    ally.ShowBarterMenu()
EndFunction

COMP_RQ_Script Function OwnedJob(Actor ally)
    CompanionScript companion = ally as CompanionScript
    If companion
        COMP_RQ_Script job = companion.GetCurrentRadiantQuest()
        If job && job.IsRunning() && job.Alias_Companion && job.Alias_Companion.GetActorReference() == ally
            Return job
        EndIf
    EndIf
    Return None
EndFunction

Function OfferWork(Int index)
    If !IsRecruited(index)
        RecruitFirst.Show()
        Return
    EndIf
    If workBusy
        Return
    EndIf
    workBusy = True
    Actor ally = GetAlly(index)
    PrepareConversation(ally, index)
    CompanionScript companion = ally as CompanionScript
    COMP_RQ_Script job = OwnedJob(ally)
    If job
        If job.IsStageDone(job.SecondObjective)
            job.SetStage(job.QuestStageReturnToQuestGiver)
        ElseIf !job.IsStageDone(job.QuestStageAcceptQuest)
            companion.SetRQAcceptanceStage()
        Else
            JobPending.Show()
        EndIf
    Else
        Int other = 0
        Bool active = False
        While other < Allies.Length && !active
            active = OwnedJob(GetAlly(other)) != None
            other += 1
        EndWhile
        If active
            JobPending.Show()
        ElseIf companion && companion.RadiantQuestData && companion.RadiantQuestData.Length > 0
            companion.StartDailyQuest()
            job = OwnedJob(ally)
            If job
                companion.SetRQAcceptanceStage()
            Else
                NoJob.Show()
            EndIf
        Else
            Talk(index)
        EndIf
    EndIf
    workBusy = False
EndFunction
