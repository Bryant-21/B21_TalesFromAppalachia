#include "pch.h"
#include "Challenges.h"
#include "PerkCards.h"

#include "fusionframework/Api.h"
#include "fusionframework/contracts/B21Challenges.h"

namespace b21tfa::challenges {
namespace {
const B21Challenges_Api* api{};

const B21Challenges_Hooks hooks{sizeof(B21Challenges_Hooks), [] { return perkcards::Enabled(); },
                                [] { return perkcards::Available(); },
                                [](std::uint64_t count) { return perkcards::GrantPacks(count); }};

std::optional<bool> Answer(std::int32_t state)
{
    if (state == B21Challenges_Unknown) return std::nullopt;
    return state == B21Challenges_Yes;
}
}

void Install()
{
    api = fusionframework::api::Find<B21Challenges_Api>(kB21ChallengesApi);
    if (!FUSIONFRAMEWORK_API_HAS(api, registerHooks)) {
        api = nullptr;
        spdlog::warn("challenges: B21_Challenges is not installed; no challenges");
        return;
    }
    api->registerHooks(&hooks);
    spdlog::info("challenges: B21_Challenges found; perk card pack rewards registered");
}

std::optional<bool> IsCompleted(std::uint32_t id)
{
    return api ? Answer(api->isCompleted(id)) : std::nullopt;
}

std::optional<bool> IsActive(std::uint32_t id)
{
    return api ? Answer(api->isActive(id)) : std::nullopt;
}
}
