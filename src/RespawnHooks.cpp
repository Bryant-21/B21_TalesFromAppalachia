#include "pch.h"
#include "RespawnHooks.h"
#include "CurrencyNotifications.h"
#include "LegendaryPerkAbilities.h"
#include "NukeZones.h"
#include "PerkCardSavior.h"
#include "Raid.h"
#include "ReputationPresentation.h"
#include "RespawnActivity.h"

#include "fusionframework/Api.h"
#include "fusionframework/contracts/B21Respawn.h"

#include <algorithm>

namespace b21tfa::respawnhooks {
namespace {
const B21Respawn_Api* api{};

void Copy(char* out, std::size_t size, const std::string& text)
{
    const auto count = std::min(size - 1, text.size());
    std::copy_n(text.data(), count, out);
    out[count] = '\0';
}

std::uint32_t Reputation(B21Respawn_Standing* out, std::uint32_t capacity)
{
    const auto rows = reputation::Snapshot();
    for (std::uint32_t i = 0; out && i < capacity && i < rows.size(); ++i) {
        const auto& row = rows[i];
        auto& standing = out[i];
        Copy(standing.code, sizeof(standing.code), row.code);
        Copy(standing.name, sizeof(standing.name), row.name);
        Copy(standing.tier, sizeof(standing.tier), row.tier);
        standing.value = row.value;
        standing.progress = row.progress;
        standing.remaining = row.remaining;
        standing.maximum = row.maximum;
        standing.tierIndex = row.tierIndex;
    }
    return static_cast<std::uint32_t>(rows.size());
}

const B21Respawn_Hooks hooks{
    sizeof(B21Respawn_Hooks),
    [](RE::PlayerCharacter* player) { return legendary::abilities::InterceptPlayerDeath(player); },
    [](RE::PlayerCharacter* player) {
        return player ? static_cast<std::int32_t>(raid::ClassifyPlayerDeath(*player)) : B21Respawn_DeathNone;
    },
    [] { return raid::RecoverAfterDeath(); },
    [](RE::PlayerCharacter* player) { return player && perksavior::Rolls(*player); },
    [](RE::PlayerCharacter* player) { return player ? perksavior::Spawn(*player) : nullptr; },
    [] { perksavior::Dismiss(); },
    [](RE::PlayerCharacter* player) { return player && respawn::InFO76Activity(*player); },
    [](RE::PlayerCharacter* player) { return player && respawn::InDailyOp(*player); },
    [] { return respawn::DailyOpRunning(); },
    [](std::uint32_t world, float x, float y) { return nukes::UnsafeRespawn(world, x, y); },
    [](const RE::TESBoundObject* object) { return currency::IsCurrency(object); },
    Reputation,
};
static_assert(static_cast<int>(raid::DeathHandling::Absorb) == B21Respawn_DeathAbsorb);
static_assert(static_cast<int>(raid::DeathHandling::DeathScreen) == B21Respawn_DeathScreen);
}

void Install()
{
    api = fusionframework::api::Find<B21Respawn_Api>(kB21RespawnApi);
    if (!api) {
        spdlog::warn("respawn: B21_Respawn is not installed; Fallout 4's death applies");
        return;
    }
    api->registerHooks(&hooks);
    spdlog::info("respawn: B21_Respawn found; raid, Savior, activity, nuke, currency and reputation hooks registered");
}

bool DeathHookReady()
{
    if (!api) api = fusionframework::api::Find<B21Respawn_Api>(kB21RespawnApi);
    return api && FUSIONFRAMEWORK_API_HAS(api, deathHookReady) && api->deathHookReady();
}
}
