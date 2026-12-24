Scriptname B21:B21_TFA_BountyActivator Extends ObjectReference

B21:B21_TFA_BountyDesk Property Desk Auto Const Mandatory
Int Property BountyAction Auto Const
Spell Property FlareSpell Auto Const
Keyword Property FlareOrigin Auto Const
Keyword Property FlareTarget Auto Const
Explosion Property MortarExplosion Auto Const
Keyword Property PosterLink Auto Const
Keyword Property KnifeLink Auto Const

Event OnActivate(ObjectReference akActionRef)
    If akActionRef != Game.GetPlayer()
        Return
    EndIf
    If BountyAction == 0
        Desk.OfferGrunt(Self)
    ElseIf BountyAction == 1
        Desk.OfferHead(Self)
    ElseIf BountyAction == 2 && Desk.LaunchFlare(Self)
        ObjectReference origin = GetLinkedRef(FlareOrigin)
        ObjectReference target = GetLinkedRef(FlareTarget)
        If origin && target
            If MortarExplosion
                origin.PlaceAtMe(MortarExplosion)
            EndIf
            FlareSpell.Cast(origin, target)
        EndIf
    EndIf
EndEvent

Function SetPosterDisplayed(Bool displayed)
    ObjectReference poster = GetLinkedRef(PosterLink)
    ObjectReference knife = GetLinkedRef(KnifeLink)
    If displayed
        If poster
            poster.EnableNoWait()
        EndIf
        If knife
            knife.EnableNoWait()
        EndIf
    Else
        If poster
            poster.DisableNoWait()
        EndIf
        If knife
            knife.DisableNoWait()
        EndIf
    EndIf
EndFunction
