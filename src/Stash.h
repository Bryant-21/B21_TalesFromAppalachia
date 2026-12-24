#pragma once

#include "fusionframework/Api.h"
#include "fusionframework/contracts/B21Stash.h"

// The shared stash is B21_Stash's (fusionframework/contracts/B21Stash.h). Without it every caller behaves as if
// there were no stash.
namespace b21tfa::stash {

inline const B21Stash_Api* Api()
{
    static const B21Stash_Api* api{};
    if (!api) api = fusionframework::api::Find<B21Stash_Api>(kB21StashApi);
    return api;
}

inline RE::TESObjectREFR* Home()
{
    const auto* api = Api();
    return FUSIONFRAMEWORK_API_HAS(api, stashHome) ? api->stashHome() : nullptr;
}

inline bool IsMember(const RE::TESObjectREFR* ref)
{
    const auto* api = Api();
    return ref && FUSIONFRAMEWORK_API_HAS(api, isStashMember) && api->isStashMember(const_cast<RE::TESObjectREFR*>(ref));
}

inline bool Full()
{
    const auto* api = Api();
    return FUSIONFRAMEWORK_API_HAS(api, stashFull) && api->stashFull();
}

inline void SyncCamp(RE::TESObjectREFR* workshop, RE::TESObjectREFR* scrap, RE::TESObjectREFR* ammoStore)
{
    if (const auto* api = Api(); FUSIONFRAMEWORK_API_HAS(api, syncCamp)) api->syncCamp(workshop, scrap, ammoStore);
}

} // namespace b21tfa::stash
