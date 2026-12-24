ScriptName B21_NukeZones Native Hidden

Bool Function IsReady() Global Native
Bool Function UpdateZones(ObjectReference[] centers, Float radius, WorldSpace[] worlds, Form[] regions, Bool eventsActive = False) Global Native
ObjectReference Function FindSpawnAnchor(ObjectReference center, Float radius, WorldSpace world) Global Native
Float[] Function FindSpawnPosition(ObjectReference center, Float radius, WorldSpace world, Int slot) Global Native
ActorBase Function ChoosePopulationBase(Form actorList, ObjectReference center) Global Native
Function AnnounceQuestStart(Quest eventQuest) Global Native
Function PrepareCloud(ObjectReference cloud, WorldSpace world) Global Native
Function ApplyBlast(ObjectReference center, Float radius, WorldSpace world) Global Native
Bool Function MoveTarget(ObjectReference target, WorldSpace world, Float x, Float y, Float z) Global Native
