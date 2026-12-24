#pragma once

namespace b21tfa::questtrace {
// With [Debug] bQuestTrace on, logs every quest start and stop with the refs its aliases hold, and each
// runtime-created actor (FF ref) with the quest aliases it belongs to when it loads.
void Install();
}
