Scriptname B21:B21_TFA_RoamingEventsNative Hidden Native

; One pacing pulse of the roaming-encounter clock, kept in the co-save.
; akAnchor is the running encounter's anchor or None. Returns 0 for nothing, 1 horde, 2 swarm,
; 3 wandering boss to start, or -1 to stop the running encounter the player left behind.
Int Function Pulse(Actor akPlayer, Float afSeconds, Bool abInAppalachia, Bool abEngaged, ObjectReference akAnchor) Global Native

; The running roaming quest (GQ_Horde, GQ_Swarm or GQ_WanderingBoss), or None.
Quest Function ActiveQuest() Global Native

; The SeventySix quest for a kind returned by Pulse.
Quest Function EncounterQuest(Int aiKind) Global Native

; The creature the encounter spawn system rolled for the player's location or its nearest parent, or None.
Keyword Function CreatureKeyword(Actor akPlayer) Global Native

Int Function BossRank(Actor akPlayer) Global Native
Int Function SwarmWaves() Global Native
Float Function SpawnDistance() Global Native
