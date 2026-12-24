Scriptname B21:B21_TFA_MissionTravel Hidden

Bool Function Prepare() Global
    Return CloseAndWait("BookMenu") && CloseAndWait("PipboyMenu") && CloseAndWait("MessageBoxMenu")
EndFunction

Bool Function CloseAndWait(String menuName) Global
    If !UI.IsMenuOpen(menuName)
        Return True
    EndIf
    If !UI.CloseMenu(menuName)
        Debug.Notification("Close the inventory menus before travelling.")
        Return False
    EndIf
    Int attempts = 0
    While UI.IsMenuOpen(menuName) && attempts < 50
        Utility.WaitMenuMode(0.1)
        attempts += 1
    EndWhile
    If UI.IsMenuOpen(menuName)
        Debug.Trace("B21 mission travel: menu did not close: " + menuName, 2)
        Debug.Notification("Close the inventory menus before travelling.")
        Return False
    EndIf
    Return True
EndFunction
