Scriptname B21:B21_TFA_PlayerMutationEffects extends ActiveMagicEffect

import B21:B21_TFA_PlayerMutationsNative

Actor playerRef
bool finished = false

Event OnEffectStart(Actor akTarget, Actor akCaster)
    playerRef = akTarget
    RegisterForHitEvent(playerRef)
    RegisterForRemoteEvent(playerRef, "OnPlayerLoadGame")
    StartTimer(1)
EndEvent

Event Actor.OnPlayerLoadGame(Actor akSender)
    RegisterForHitEvent(playerRef)
    StartTimer(1)
EndEvent

Event OnEffectFinish(Actor akTarget, Actor akCaster)
    finished = true
    CancelTimer()
EndEvent

Event OnHit(ObjectReference akTarget, ObjectReference akAggressor, Form akSource, Projectile akProjectile, bool abPowerAttack, bool abSneakAttack, bool abBashAttack, bool abHitBlocked, string apMaterial)
    RegisterForHitEvent(playerRef)
    if !Ready() || akAggressor == playerRef || !akAggressor || akProjectile || !MeleeHit(akSource, abBashAttack)
        return
    endif
    int burstIndex = 0
    while burstIndex < 2
        float selfDamage = Burst(burstIndex)
        if selfDamage >= 0
            int spellId = 0xFEA8A3 + burstIndex * 2
            float radius = 256
            if Enhanced()
                spellId += 32
                if burstIndex == 1
                    radius = 320
                endif
            endif
            CastNearby(spellId, radius)
            if selfDamage > 0
                playerRef.DamageValue(Game.GetFormFromFile(0x0002D4, "Fallout4.esm") as ActorValue, selfDamage)
            endif
        endif
        burstIndex += 1
    endwhile
EndEvent

Event OnTimer(int aiTimerID)
    if finished
        return
    endif
    if Ready() && Positive(13) && !playerRef.IsDead()
        int count = Diseases()
        if count > 0
            int spellId = 0xFEA8A7 + (count - 1) * 2
            float radius = 213.3333
            if Enhanced()
                spellId += 32
                radius = 256
            endif
            CastNearby(spellId, radius)
        endif
    endif
    StartTimer(1)
EndEvent

Function CastNearby(int spellId, float radius)
    Spell damageSpell = Game.GetFormFromFile(spellId, "B21_TalesFromAppalachia.esm") as Spell
    Form[] targets = Nearby(radius)
    int i = 0
    while i < targets.Length
        Actor targetActor = targets[i] as Actor
        if targetActor && targetActor.IsHostileToActor(playerRef)
            damageSpell.Cast(playerRef, targetActor)
        endif
        i += 1
    endwhile
EndFunction
