Scriptname B21:B21_TFA_TeamNative Hidden Native
{Tales' bridge to B21_Teams (fusionframework/contracts/B21Teams.h); does nothing without it.}

; Multiple companions are on in B21_Teams.
Bool Function Enabled() Global Native
; Shows Tales' translated key; <Name> in it becomes the actor's name.
Function Notice(String key, Actor who) Global Native
; Call right before a Tales script moves the player (raids, Daily Ops): the team catches up when they arrive.
Function ExpectArrival() Global Native
