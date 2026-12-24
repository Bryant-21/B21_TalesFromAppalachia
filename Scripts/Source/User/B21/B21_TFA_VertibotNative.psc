Scriptname B21:B21_TFA_VertibotNative Hidden Native

; The SQ_AirDropMarker between afMinDistance and afMaxDistance from akFrom: the nearest one, or a
; random one with abRandom. Searches the worldspace's persistent markers, loaded or not.
; BACUP's SQ_AirDropMasterScript calls this through Utility.CallGlobalFunction.
ObjectReference Function FindAirDropMarker(ObjectReference akFrom, Float afMinDistance, Float afMaxDistance, Bool abRandom) Global Native

; One pacing pulse of the vertibot schedules. Returns the patrol, launch-card and air-drop clocks
; followed by the action to take now: 0 none, 1 patrol, 2 launch-card patrol, 3 air drop.
Float[] Function Pulse(Float[] akState, Float afSeconds, Bool abPatrolBusy, Bool abLaunchCardBusy, Bool abAirDropBusy) Global Native
