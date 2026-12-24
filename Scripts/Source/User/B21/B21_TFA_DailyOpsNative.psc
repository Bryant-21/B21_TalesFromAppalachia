Scriptname B21:B21_TFA_DailyOpsNative Hidden Native

Float[] Function Transition(Float[] snapshot, Int command, Int argument, Float seconds, Bool occupied, Float[] settings) Global Native
Function ShowReport(String site, String mode, String enemy, String mutation, Float elapsed, Int rank, Int prior, String[] rewards, Int[] counts, Bool doubleMutation) Global Native
Function PublishHUD(Float[] snapshot, String site, Bool occupied, Int target) Global Native
Float Function ActiveSeconds() Global Native
Int Function Day() Global Native
Int[] Function InitialRewardCooldowns(Int previousDay, Int tiers) Global Native
Int[] Function ClaimRewards(Int[] readyAt, Int rank) Global Native
Form[] Function RollRewards(Int prior, Int rank, Bool doubleMutation) Global Native
Int[] Function RolledCounts() Global Native
Int[] Function RolledRows() Global Native
Int Function RolledXP() Global Native
Int Function ClockEpoch() Global Native
Bool Function ReferencesReady() Global Native
Int Function Count(FormList members) Global Native
Form Function Member(FormList members, Int index) Global Native
ObjectReference Function ReferenceAt(FormList members, Int index) Global Native
Bool Function InStartArea(ObjectReference entrance) Global Native
Bool Function InUplinkArea(ObjectReference uplink) Global Native
Int Function HoldStations(Float[] snapshot, ObjectReference[] stations) Global Native
Bool Function ConsumeHold(ObjectReference station) Global Native
