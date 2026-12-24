#include "pch.h"
#include "HudProvider/Adapters.h"
#include "PlayerGhoul.h"
#include "QuestAreaGeometry.h"
#include "QuestAreas.h"
#include "Sustenance.h"
#include "fusionhud/Provider.h"

#include <cmath>
#include <limits>

namespace b21tfa::fusionhudprovider {
void SurvivalStatus(FUSIONHUD_Status* out)
{
    const auto ghoul = b21tfa::ghoul::Current();
    if (ghoul.active) fusionhud::Claim(out, FUSIONHUD_STATUS_NO_NEEDS, &FUSIONHUD_Status::noNeeds, 1);
    else if (const auto needs = sustenance::Current()) {
        fusionhud::Claim(out, FUSIONHUD_STATUS_HUNGER, &FUSIONHUD_Status::hunger, needs->hunger);
        fusionhud::Claim(out, FUSIONHUD_STATUS_THIRST, &FUSIONHUD_Status::thirst, needs->thirst);
    }
    if (ghoul.feral >= 0) fusionhud::Claim(out, FUSIONHUD_STATUS_FERAL, &FUSIONHUD_Status::feral, ghoul.feral);
    fusionhud::Claim(out, FUSIONHUD_STATUS_GLOW, &FUSIONHUD_Status::glow, ghoul.glow);
    const auto frame = areas::Snapshot();
    fusionhud::Claim(out, FUSIONHUD_STATUS_INSIDE_AREA, &FUSIONHUD_Status::insideArea,
                     std::any_of(frame.areas.begin(), frame.areas.end(), [](const auto& area) { return area.inside; }));
}

// A quest marker's FO76 objective area: the one the player stands in, else the nearest in this world or cell.
void QuestAreaMarker(uint32_t handle, int32_t iconType, FUSIONHUD_MarkerArea* out)
{
    if (iconType != static_cast<int32_t>(RE::MarkerIconTypes::kQuest)) return;
    const auto state = areas::Snapshot();
    const areas::Area* selected = nullptr;
    double closest = std::numeric_limits<double>::max();
    for (const auto& area : state.areas) {
        if (!area.suppressPoint || area.handle != handle || (area.world ? area.world != state.world : area.cell != state.cell)) continue;
        const auto distance = std::hypot(area.center.x - state.player.x, area.center.y - state.player.y);
        if (!selected || (area.inside && !selected->inside) || (area.inside == selected->inside && distance < closest)) {
            selected = &area;
            closest = distance;
        }
    }
    if (!selected) return;
    out->found = 1;
    out->inside = selected->inside;
    out->x = selected->center.x;
    out->y = selected->center.y;
    out->z = selected->center.z;
    out->radius = selected->radius;
    out->set |= FUSIONHUD_AREA_FOUND;
}

void MapAreas(FUSIONHUD_MapAreaSink* sink)
{
    for (const auto& area : areas::Snapshot().areas) {
        const FUSIONHUD_MapArea out{sizeof(FUSIONHUD_MapArea), area.world, area.cell, area.center.x, area.center.y, area.radius, area.hostile};
        sink->add(sink->host, &out);
    }
}
}
