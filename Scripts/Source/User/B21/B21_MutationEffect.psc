Scriptname B21:B21_MutationEffect Extends ActiveMagicEffect

Int Property Kind Auto Const
Spell Property Ability Auto Const
Spell Property DangerSpell Auto Const
Form Property DeathExplosion Auto Const
ActorValue Property HealthValue Auto Const Mandatory
ActorValue Property ReflectiveValue Auto Const
Perk Property CombatPerk Auto Const
Keyword Property MeleeOneHand Auto Const
Keyword Property MeleeTwoHand Auto Const
Keyword Property Unarmed Auto Const
EffectShader Property WarningShader Auto Const
EffectShader Property ReflectShader Auto Const

Actor Subject
Actor Emitter
Bool AddedAbility = False
Bool AddedPerk = False
Bool MadeEssential = False
Bool ResilientReady = False
Bool Finished = False
Int ReflectPhase = 0

Event OnEffectStart(Actor akTarget, Actor akCaster)
    If !akTarget || (akTarget == Game.GetPlayer() && Kind != 10) || akTarget.IsDead()
        Return
    EndIf
    Subject = akTarget
    Emitter = akCaster
    If Kind == 10
        If Subject == Game.GetPlayer() && Emitter && !Emitter.IsDead() && DangerSpell
            DangerSpell.Cast(Emitter, Subject)
        EndIf
        Return
    EndIf
    If Kind == 9
        If !Ability || !Emitter || Emitter == Subject || !Subject.HasSpell(Ability) || Subject.IsHostileToActor(Emitter)
            Subject = None
            Return
        EndIf
        HealGroup()
        StartTimer(1.0, 1)
        Return
    EndIf
    If Ability && !Subject.HasSpell(Ability)
        AddedAbility = Subject.AddSpell(Ability, False)
    EndIf
    If CombatPerk && !Subject.HasPerk(CombatPerk)
        Subject.AddPerk(CombatPerk)
        AddedPerk = True
    EndIf
    If Kind == 0 && AddedAbility
        RegisterForRemoteEvent(Subject, "OnLoad")
        WatchAttacks()
        RegisterForHitEvent(Game.GetPlayer(), Subject)
    ElseIf Kind == 2
        If !Subject.IsEssential()
            MadeEssential = True
            Subject.SetEssential(True)
            RegisterForRemoteEvent(Subject, "OnEnterBleedout")
            RegisterForHitEvent(Subject)
        EndIf
    ElseIf DeathExplosion
        RegisterForRemoteEvent(Subject, "OnDeath")
    ElseIf Kind == 8
        Subject.SetValue(ReflectiveValue, 0)
        StartTimer(Utility.RandomFloat(0.0, 5.0), 1)
    EndIf
EndEvent

Event Actor.OnEnterBleedout(Actor akSender)
    If !Finished && Kind == 2 && MadeEssential && akSender == Subject
        ResilientReady = True
    EndIf
EndEvent

Function HealGroup()
    If Emitter && !Emitter.IsDead() && Emitter.HasSpell(Ability)
        Subject.RestoreValue(HealthValue, Subject.GetBaseValue(HealthValue) * 0.2)
    EndIf
EndFunction

Function WatchAttacks()
    RegisterForAnimationEvent(Subject, "WeaponFire")
    RegisterForAnimationEvent(Subject, "HitFrame")
EndFunction

Event ObjectReference.OnLoad(ObjectReference akSender)
    If !Finished && Kind == 0 && akSender == Subject
        WatchAttacks()
    EndIf
EndEvent

Function Reveal()
    If AddedAbility && !Finished
        Subject.RemoveSpell(Ability)
        StartTimer(1.5, 1)
    EndIf
EndFunction

Event OnAnimationEvent(ObjectReference akSource, String asEventName)
    If Kind == 0 && akSource == Subject
        Reveal()
    EndIf
EndEvent

Event OnTimer(Int aiTimerID)
    If Finished || !Subject || Subject.IsDead()
        Return
    EndIf
    If Kind == 0 && AddedAbility
        Subject.AddSpell(Ability, False)
    ElseIf Kind == 9
        HealGroup()
        StartTimer(1.0, 1)
    ElseIf Kind == 8
        If ReflectPhase == 0
            ReflectPhase = 1
            If WarningShader
                WarningShader.Play(Subject, 2.0)
            EndIf
            StartTimer(2.0, 1)
        ElseIf ReflectPhase == 1
            ReflectPhase = 2
            Subject.SetValue(ReflectiveValue, 1)
            If ReflectShader
                ReflectShader.Play(Subject, 3.0)
            EndIf
            StartTimer(3.0, 1)
        Else
            ReflectPhase = 0
            Subject.SetValue(ReflectiveValue, 0)
            StartTimer(6.0, 1)
        EndIf
    EndIf
EndEvent

Event OnHit(ObjectReference akTarget, ObjectReference akAggressor, Form akSource, Projectile akProjectile, Bool abPowerAttack, Bool abSneakAttack, Bool abBashAttack, Bool abHitBlocked, String apMaterial)
    If Finished || !Subject
        Return
    EndIf
    If Kind == 0
        RegisterForHitEvent(Game.GetPlayer(), Subject)
        Reveal()
    ElseIf Kind == 2 && MadeEssential
        RegisterForHitEvent(Subject)
        Bool melee = abBashAttack
        If akSource && (akSource.HasKeyword(MeleeOneHand) || akSource.HasKeyword(MeleeTwoHand) || akSource.HasKeyword(Unarmed))
            melee = True
        EndIf
        If !melee && !akSource && !akProjectile && akAggressor as Actor
            melee = (akAggressor as Actor).GetEquippedWeapon() == None
        EndIf
        If Subject.IsBleedingOut() || Subject.GetValue(HealthValue) <= 1.0
            ResilientReady = True
        EndIf
        If melee && !abHitBlocked && ResilientReady
            Finished = True
            Subject.SetEssential(False)
            MadeEssential = False
            Subject.Kill(akAggressor as Actor)
        EndIf
    EndIf
EndEvent

Event Actor.OnDeath(Actor akSender, Actor akKiller)
    If !Finished && akSender == Subject && DeathExplosion
        Finished = True
        UnregisterForRemoteEvent(Subject, "OnDeath")
        Subject.PlaceAtMe(DeathExplosion)
    EndIf
EndEvent

Event OnEffectFinish(Actor akTarget, Actor akCaster)
    Finished = True
    CancelTimer(1)
    UnregisterForAllHitEvents()
    UnregisterForAllRemoteEvents()
    If Subject
        If Kind == 0
            UnregisterForAnimationEvent(Subject, "WeaponFire")
            UnregisterForAnimationEvent(Subject, "HitFrame")
        EndIf
        If AddedAbility
            Subject.RemoveSpell(Ability)
        EndIf
        If AddedPerk
            Subject.RemovePerk(CombatPerk)
        EndIf
        If MadeEssential
            Subject.SetEssential(False)
        EndIf
        If Kind == 8
            Subject.SetValue(ReflectiveValue, 0)
            If WarningShader
                WarningShader.Stop(Subject)
            EndIf
            If ReflectShader
                ReflectShader.Stop(Subject)
            EndIf
        EndIf
    EndIf
EndEvent
