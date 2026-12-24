Scriptname B21:B21_TFA_BountyMutation Extends ActiveMagicEffect

Int Property Kind Auto Const
Bool Property HostilesOnly Auto Const
Spell Property Ability Auto Const
Spell Property FreezeSpell Auto Const
Explosion Property DeathExplosion Auto Const
ActorValue Property HealthValue Auto Const
Float Property HealingPerSecond Auto Const
Keyword Property MeleeOneHand Auto Const
Keyword Property MeleeTwoHand Auto Const
Keyword Property Unarmed Auto Const

Actor Subject
Bool AddedAbility = False
Bool MadeEssential = False
Bool Finished = False

Event OnEffectStart(Actor akTarget, Actor akCaster)
    If !akTarget || akTarget == Game.GetPlayer() || akTarget.IsDead()
        Return
    EndIf
    If HostilesOnly && !akTarget.IsHostileToActor(Game.GetPlayer())
        Return
    EndIf
    Subject = akTarget
    If Ability && !Subject.HasSpell(Ability)
        AddedAbility = Subject.AddSpell(Ability, False)
    EndIf
    If Kind == 1
        RegisterForHitEvent(Game.GetPlayer(), Subject)
    ElseIf Kind == 2
        If !Subject.IsEssential()
            MadeEssential = True
            Subject.SetEssential(True)
        EndIf
        RegisterForHitEvent(Subject)
    ElseIf DeathExplosion
        RegisterForRemoteEvent(Subject, "OnDeath")
    ElseIf Kind == 5
        StartTimer(1.0, 1)
    EndIf
EndEvent

Event OnTimer(Int aiTimerID)
    If !Finished && Kind == 5 && Subject && !Subject.IsDead()
        Subject.RestoreValue(HealthValue, HealingPerSecond)
        StartTimer(1.0, 1)
    EndIf
EndEvent

Event OnHit(ObjectReference akTarget, ObjectReference akAggressor, Form akSource, Projectile akProjectile, Bool abPowerAttack, Bool abSneakAttack, Bool abBashAttack, Bool abHitBlocked, String apMaterial)
    If Finished || !Subject
        Return
    EndIf
    If Kind == 1
        RegisterForHitEvent(Game.GetPlayer(), Subject)
        If FreezeSpell && !Subject.IsDead() && !abHitBlocked
            FreezeSpell.Cast(Subject, Game.GetPlayer())
        EndIf
    ElseIf Kind == 2 && MadeEssential
        RegisterForHitEvent(Subject)
        Bool melee = abBashAttack
        If akSource && (akSource.HasKeyword(MeleeOneHand) || akSource.HasKeyword(MeleeTwoHand) || akSource.HasKeyword(Unarmed))
            melee = True
        EndIf
        If !akSource && !akProjectile && akAggressor as Actor
            melee = (akAggressor as Actor).GetEquippedWeapon() == None
        EndIf
        If melee && !abHitBlocked && (Subject.IsBleedingOut() || Subject.GetValue(HealthValue) <= 1.0)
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
        If AddedAbility
            Subject.RemoveSpell(Ability)
        EndIf
        If MadeEssential
            Subject.SetEssential(False)
        EndIf
    EndIf
EndEvent
