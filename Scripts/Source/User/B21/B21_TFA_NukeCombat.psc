Scriptname B21:B21_TFA_NukeCombat Hidden

Function Configure(Actor akEnemy, Bool abScorched = False) Global
    If akEnemy == None || akEnemy.IsDead()
        Return
    EndIf
    Faction allies = Game.GetFormFromFile(0xFFF128, "B21_TalesFromAppalachia.esm") as Faction
    If abScorched || akEnemy.HasKeyword(Game.GetFormFromFile(0x05CB01, "SeventySix.esm") as Keyword)
        allies = Game.GetFormFromFile(0xFFF129, "B21_TalesFromAppalachia.esm") as Faction
    EndIf
    If allies != None && !akEnemy.IsInFaction(allies)
        akEnemy.StopCombat()
        ; Never RemoveFromAllFactions here: stripped Scorched hold their gun but never fire.
        akEnemy.SetFactionRank(allies, 0)
        Debug.Trace("[B21 Nuke] Combat faction assigned actor=" + akEnemy)
    EndIf
EndFunction
