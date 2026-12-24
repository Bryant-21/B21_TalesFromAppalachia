#include "pch.h"
#include "HudProvider/Adapters.h"
#include "Raid.h"

namespace b21tfa::fusionhudprovider {
void RaidEncounters(FUSIONHUD_EncounterSink* sink)
{
    for (const auto& bar : raid::GetEncounterBars()) {
        const FUSIONHUD_Encounter row{sizeof(FUSIONHUD_Encounter), bar.id, bar.name.c_str(), bar.fraction};
        sink->add(sink->host, &row);
    }
}
}
