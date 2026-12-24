#include "pch.h"
#include "PerkCardGates.h"

namespace b21tfa::perkcards::gates {
namespace {
using Perks = std::vector<const RE::BGSPerk*>;

std::atomic<std::shared_ptr<const Perks>> satisfied{std::make_shared<const Perks>()};
}

bool Satisfies(const RE::BGSPerk& perk)
{
    const auto perks = satisfied.load(std::memory_order_acquire);
    return std::binary_search(perks->begin(), perks->end(), &perk);
}

void Set(Perks perks)
{
    std::ranges::sort(perks);
    perks.erase(std::unique(perks.begin(), perks.end()), perks.end());
    const auto previous = satisfied.load(std::memory_order_acquire);
    if (*previous == perks) return;
    spdlog::info("perk cards: vanilla gates now satisfy {} FO4 perk ranks", perks.size());
    satisfied.store(std::make_shared<const Perks>(std::move(perks)), std::memory_order_release);
}

void Clear() { Set({}); }
}
