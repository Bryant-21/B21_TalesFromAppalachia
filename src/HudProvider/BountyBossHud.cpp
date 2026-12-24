#include "pch.h"
#include "HudProvider/Adapters.h"
#include "LegendaryApi.h"
#include "fusionhud/Provider.h"

// B21_Legendary claims the stars; Tales adds the bounty-boss crown.
namespace b21tfa::fusionhudprovider {
void BountyBoss(const void* opaque, FUSIONHUD_Actor* out)
{
    const auto* actor = static_cast<const RE::Actor*>(opaque);
    const auto* boss = actor ? legendaryapi::BountyBossValue() : nullptr;
    if (boss) fusionhud::Claim(out, FUSIONHUD_ACTOR_BOSS, &FUSIONHUD_Actor::boss, actor->GetActorValue(*boss) > 0);
}
}
