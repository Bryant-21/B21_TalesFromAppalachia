Scriptname B21_TFA_LegendaryStarsNative Native Hidden

Int Function GetQuestRewardAPIVersion() Global Native

; Set a dedicated player actor value to 1-5 before requesting delivery.
; Success clears it on the game thread; retry while it remains positive.
Function RequestQuestReward(ActorValue akPendingRank) Global Native

Bool Function IsReady() Global Native
ActorValue Function GetRankValue() Global Native
ActorValue Function GetBountyBossValue() Global Native
