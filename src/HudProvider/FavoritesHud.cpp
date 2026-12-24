#include "pch.h"
#include "HudProvider/Adapters.h"
#include "SurvivalTent.h"
#include "fusionhud/Provider.h"

#include <string>

// Tales' slot on Fusion HUD's favorites wheel: the Survival Tent (B21_CND claims the condition meters). Fusion
// HUD draws each item's own icon itself.
namespace b21tfa::fusionhudprovider {

int32_t FavoritesTent(int32_t place)
{
    if (!survivaltent::Available()) return 0;
    if (place) survivaltent::Open();
    return 1;
}
}
