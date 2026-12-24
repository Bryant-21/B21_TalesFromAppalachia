#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <map>
#include <numeric>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace b21tfa::perkcards {

using Special = std::array<std::uint8_t, 7>;
using InstanceID = std::uint32_t;
constexpr std::size_t kMaxCopies = 65536;
constexpr std::size_t kMaxLoadouts = 20;

struct Rank {
    std::uint8_t cost{};
    std::string perk;
    bool available{};
    std::uint8_t nativeAdapter{};
    bool operator==(const Rank&) const = default;
};

struct Card {
    std::uint8_t special{};
    std::uint16_t minLevel{1};
    std::vector<Rank> ranks;
    std::uint8_t race{};
    bool operator==(const Card&) const = default;
};

struct Catalog {
    std::map<std::string, Card> cards;
    std::vector<std::string> startingDeck;

    bool Valid() const
    {
        if (cards.empty()) return false;
        for (const auto& [key, card] : cards) {
            if (key.empty() || key.size() > 255 || card.special >= 7 || !card.minLevel ||
                card.ranks.empty() || card.ranks.size() > 15) return false;
            for (const auto& rank : card.ranks)
                if (!rank.cost || rank.cost > 15 || (rank.available && rank.perk.empty() && !rank.nativeAdapter)) return false;
        }
        std::set<std::string> seen;
        for (const auto& key : startingDeck)
            if (!cards.contains(key) || !seen.insert(key).second) return false;
        return true;
    }
};

struct Copy {
    InstanceID id{};
    std::string card;
    std::uint8_t rank{1};
    bool foil{};
    bool operator==(const Copy&) const = default;
};

struct VanillaSnapshot {
    std::map<std::string, std::uint8_t> perks;
    std::array<float, 7> baseSpecial{};
    std::int8_t perkPoints{};
    bool operator==(const VanillaSnapshot&) const = default;
};

struct Loadout {
    Special allocation{};
    std::vector<InstanceID> equipped;
    bool operator==(const Loadout&) const = default;
};

struct State {
    bool initialized{};
    bool active{};
    std::uint32_t highestLevel{1};
    std::uint32_t picks{};
    std::uint32_t specialPoints{};
    std::uint32_t bonusPoints{};
    std::uint32_t packs{};
    std::uint32_t rewardPacks{};
    bool suppressPackPrompt{};
    InstanceID nextID{1};
    Special allocation{1, 1, 1, 1, 1, 1, 1};
    Special bonuses{};
    Special legendaryBonuses{};
    VanillaSnapshot vanilla;
    std::map<std::string, std::uint8_t> effectBaseline;
    std::map<std::string, std::uint8_t> appliedPerks;
    std::map<std::uint32_t, std::string> companionChoices;
    std::map<std::string, std::uint8_t> sharedCards;
    std::vector<Copy> owned;
    std::vector<InstanceID> equipped;
    std::map<std::string, Loadout> loadouts;
    std::string activeLoadout;
    std::vector<InstanceID> lastPack;
    std::uint64_t revision{};
    bool ghoul{};

    bool RaceEligible(const Card& card) const { return card.race == 0 || card.race == (ghoul ? 2 : 1); }

    bool ReconcileAvailability(const Catalog& catalog)
    {
        bool changed{};
        const auto eligible = [&](const std::string& key, std::uint8_t rank) {
            const auto& card = catalog.cards.at(key);
            return RaceEligible(card) && card.ranks.at(rank - 1).available;
        };
        const auto trim = [&](std::vector<InstanceID>& ids) {
            changed |= std::erase_if(ids, [&](auto id) {
                const auto* copy = Find(id);
                return !copy || !eligible(copy->card, copy->rank);
            }) != 0;
        };
        trim(equipped);
        for (auto& [name, loadout] : loadouts) trim(loadout.equipped);
        changed |= std::erase_if(sharedCards, [&](const auto& card) {
            return !eligible(card.first, card.second);
        }) != 0;
        if (changed) ++revision;
        return changed;
    }

    bool SetGhoul(const Catalog& catalog, bool value)
    {
        bool changed = ghoul != value;
        ghoul = value;
        const auto trim = [&](std::vector<InstanceID>& ids) {
            changed |= std::erase_if(ids, [&](auto id) {
                const auto* copy = Find(id);
                return !copy || !RaceEligible(catalog.cards.at(copy->card));
            }) != 0;
        };
        trim(equipped);
        for (auto& [name, loadout] : loadouts) trim(loadout.equipped);
        // A companion's ghoul-only card (Hancock) stops applying the moment the player is cured.
        changed |= std::erase_if(sharedCards, [&](const auto& card) { return !RaceEligible(catalog.cards.at(card.first)); }) != 0;
        if (changed) ++revision;
        return changed;
    }

    static std::uint32_t Total(const Special& values)
    {
        return std::accumulate(values.begin(), values.end(), 0U);
    }

    static bool ValidAllocation(const Special& values)
    {
        return Total(values) <= 56 && std::all_of(values.begin(), values.end(),
            [](auto n) { return n >= 1 && n <= 15; });
    }

    static std::uint32_t PacksThrough(std::uint32_t level)
    {
        return static_cast<std::uint32_t>(level >= 4) + static_cast<std::uint32_t>(level >= 6) +
            static_cast<std::uint32_t>(level >= 8) + static_cast<std::uint32_t>(level >= 10) +
            (level > 10 ? (level - 10) / 5 : 0);
    }

    const Copy* Find(InstanceID id) const
    {
        const auto it = std::find_if(owned.begin(), owned.end(), [id](const auto& c) { return c.id == id; });
        return it == owned.end() ? nullptr : &*it;
    }

    bool Referenced(InstanceID id) const
    {
        if (std::find(equipped.begin(), equipped.end(), id) != equipped.end()) return true;
        return std::any_of(loadouts.begin(), loadouts.end(), [id](const auto& pair) {
            const auto& ids = pair.second.equipped;
            return std::find(ids.begin(), ids.end(), id) != ids.end();
        });
    }

    bool CanEquip(const Catalog& catalog, const std::vector<InstanceID>& ids, const Special& stats,
        std::uint32_t level, bool requireAvailable = true) const
    {
        if (!ValidAllocation(stats)) return false;
        std::set<std::string> selected;
        std::array<std::uint32_t, 7> spent{};
        for (auto id : ids) {
            const auto* copy = Find(id);
            if (!copy) return false;
            const auto definition = catalog.cards.find(copy->card);
            if (definition == catalog.cards.end() || !selected.insert(copy->card).second) return false;
            const auto& card = definition->second;
            if (requireAvailable && !RaceEligible(card)) return false;
            if (!copy->rank || copy->rank > card.ranks.size() || card.special >= 7 || card.minLevel > level) return false;
            const auto& rank = card.ranks[copy->rank - 1];
            if (requireAvailable && !rank.available) return false;
            spent[card.special] += rank.cost;
            if (spent[card.special] > std::min(15U, std::uint32_t(stats[card.special]) + bonuses[card.special] + legendaryBonuses[card.special])) return false;
        }
        return true;
    }

    bool SetLegendaryBonuses(const Catalog& catalog, const Special& values)
    {
        if (legendaryBonuses == values) return false;
        legendaryBonuses = values;
        const auto trim = [&](std::vector<InstanceID>& ids, const Special& stats) {
            std::vector<InstanceID> retained;
            for (auto id : ids) {
                retained.push_back(id);
                if (!CanEquip(catalog, retained, stats, highestLevel, false)) retained.pop_back();
            }
            ids = std::move(retained);
        };
        trim(equipped, allocation);
        for (auto& [name, loadout] : loadouts) trim(loadout.equipped, loadout.allocation);
        ++revision;
        return true;
    }

    bool Initialize(const Catalog& catalog, const VanillaSnapshot& snapshot, const Special& stats, std::uint32_t level)
    {
        if (initialized || !catalog.Valid() || !ValidAllocation(stats) || level < 1 || level > 65535) return false;
        State next;
        next.initialized = next.active = true;
        next.vanilla = snapshot;
        next.allocation = stats;
        next.packs = packs;
        next.rewardPacks = rewardPacks;
        next.highestLevel = highestLevel;
        next.picks = picks;
        next.specialPoints = specialPoints;
        if (Total(stats) + next.specialPoints > 56) return false;
        for (const auto& key : catalog.startingDeck) next.owned.push_back({next.nextID++, key, 1, false});
        next.AwardLevel(level);
        next.revision = revision + 1;
        *this = std::move(next);
        return true;
    }

    bool AwardLevel(std::uint32_t level)
    {
        if ((initialized && !active) || level <= highestLevel || level > 65535) return false;
        const auto levels = level - highestLevel;
        const auto reserved = (initialized ? Total(allocation) : 28U) + specialPoints;
        if (reserved > 56) return false;
        picks += levels;
        specialPoints += std::min(levels, 56 - reserved);
        packs += PacksThrough(level) - PacksThrough(highestLevel);
        highestLevel = level;
        ++revision;
        return true;
    }

    bool SetActive(bool enabled, std::uint32_t level)
    {
        if (!initialized || active == enabled || level < 1 || level > 65535) return false;
        active = enabled;
        if (enabled) AwardLevel(level);
        ++revision;
        return true;
    }

    bool GrantPacks(std::uint64_t count)
    {
        if (!count || count > UINT32_MAX - PacksThrough(65535) - rewardPacks) return false;
        packs += static_cast<std::uint32_t>(count);
        rewardPacks += static_cast<std::uint32_t>(count);
        ++revision;
        return true;
    }

    bool Pick(const Catalog& catalog, const std::string& key, std::uint32_t level,
        std::optional<std::uint8_t> stat = std::nullopt)
    {
        if (!active || !picks || owned.size() >= kMaxCopies || nextID == UINT32_MAX) return false;
        const auto found = catalog.cards.find(key);
        if (found == catalog.cards.end() || found->second.ranks.empty() || found->second.minLevel > level ||
            (found->second.ranks[0].perk.empty() && !found->second.ranks[0].nativeAdapter) ||
            !RaceEligible(found->second) || (found->second.race == 2 && !found->second.ranks[0].available)) return false;
        if (stat && !CanAllocate(*stat)) return false;
        if (stat) AllocatePoint(*stat);
        owned.push_back({nextID++, key, 1, false});
        --picks;
        ++revision;
        return true;
    }

    bool Allocate(std::uint8_t stat)
    {
        if (!active || !CanAllocate(stat)) return false;
        AllocatePoint(stat);
        ++revision;
        return true;
    }

    bool CanAllocate(std::uint8_t stat) const
    {
        return stat < 7 && (bonusPoints ? bonuses[stat] < UINT8_MAX : specialPoints && allocation[stat] < 15);
    }

    void AllocatePoint(std::uint8_t stat)
    {
        if (bonusPoints) { ++bonuses[stat]; --bonusPoints; }
        else { ++allocation[stat]; --specialPoints; }
    }

    bool Equip(const Catalog& catalog, InstanceID id, std::uint32_t level)
    {
        if (!active) return false;
        const auto* copy = Find(id);
        if (!copy || std::find(equipped.begin(), equipped.end(), id) != equipped.end()) return false;
        auto next = equipped;
        std::erase_if(next, [&](auto other) { const auto* c = Find(other); return c && c->card == copy->card; });
        next.push_back(id);
        if (!CanEquip(catalog, next, allocation, level)) return false;
        equipped = std::move(next);
        ++revision;
        return true;
    }

    bool Unequip(InstanceID id)
    {
        if (!active || !std::erase(equipped, id)) return false;
        ++revision;
        return true;
    }

    bool Upgrade(const Catalog& catalog, InstanceID target, InstanceID consume, std::uint32_t level)
    {
        if (!active || target == consume || Referenced(consume)) return false;
        const auto* a = Find(target);
        const auto* b = Find(consume);
        if (!a || !b || a->card != b->card || b->rank != 1) return false;
        const auto definition = catalog.cards.find(a->card);
        if (definition == catalog.cards.end() || a->rank >= definition->second.ranks.size() ||
            (definition->second.ranks[a->rank].perk.empty() && !definition->second.ranks[a->rank].nativeAdapter)) return false;
        auto next = *this;
        for (auto& copy : next.owned) if (copy.id == target) {
            ++copy.rank;
            copy.foil = a->foil || b->foil;
        }
        std::erase_if(next.owned, [consume](const auto& copy) { return copy.id == consume; });
        std::erase(next.lastPack, consume);
        if (!next.CanEquip(catalog, next.equipped, next.allocation, level)) return false;
        for (const auto& [name, loadout] : next.loadouts)
            if (!next.CanEquip(catalog, loadout.equipped, loadout.allocation, level)) return false;
        ++next.revision;
        *this = std::move(next);
        return true;
    }

    std::optional<std::uint32_t> Scrap(InstanceID id, std::uint32_t coinCapacity)
    {
        if (!active || Referenced(id)) return std::nullopt;
        const auto* copy = Find(id);
        if (!copy || !copy->rank) return std::nullopt;
        const auto coins = 2U * copy->rank;
        if (coins > coinCapacity) return std::nullopt;
        std::erase_if(owned, [id](const auto& copy) { return copy.id == id; });
        std::erase(lastPack, id);
        ++revision;
        return coins;
    }

    bool OpenPack(const Catalog& catalog, const std::vector<std::pair<std::string, bool>>& draws,
        std::uint32_t maximumCardLevel)
    {
        if (!active || !lastPack.empty() || draws.empty() || draws.size() % 4 || draws.size() / 4 > packs || owned.size() + draws.size() > kMaxCopies ||
            draws.size() > UINT32_MAX - nextID) return false;
        for (const auto& [key, foil] : draws) {
            const auto card = catalog.cards.find(key);
            if (card == catalog.cards.end() || card->second.ranks.empty() || card->second.minLevel > maximumCardLevel ||
                card->second.ranks[0].perk.empty()) return false;
        }
        lastPack.clear();
        for (const auto& [key, foil] : draws) {
            lastPack.push_back(nextID);
            owned.push_back({nextID++, key, 1, foil});
        }
        packs -= static_cast<std::uint32_t>(draws.size() / 4);
        ++revision;
        return true;
    }

    bool Respec(const Catalog& catalog, const Special& stats, std::uint32_t level)
    {
        if (!active || Total(stats) != Total(allocation) || !CanEquip(catalog, equipped, stats, level)) return false;
        allocation = stats;
        ++revision;
        return true;
    }

    bool SaveLoadout(const std::string& name)
    {
        if (!active || name.empty() || name.size() > 80 || (loadouts.size() >= kMaxLoadouts && !loadouts.contains(name))) return false;
        loadouts[name] = {allocation, equipped};
        ++revision;
        return true;
    }

    void SyncLoadout()
    {
        if (!activeLoadout.empty()) loadouts.at(activeLoadout) = {allocation, equipped};
    }

    bool Reallocate(const Catalog& catalog, const Special& stats, std::uint32_t level)
    {
        const auto budget = Total(allocation) + specialPoints;
        if (!active || !ValidAllocation(stats) || Total(stats) > budget) return false;
        std::vector<InstanceID> retained;
        for (auto id : equipped) {
            retained.push_back(id);
            if (!CanEquip(catalog, retained, stats, level)) retained.pop_back();
        }
        allocation = stats;
        specialPoints = budget - Total(stats);
        equipped = std::move(retained);
        SyncLoadout();
        ++revision;
        return true;
    }

    bool RenameLoadout(const std::string& oldName, const std::string& name)
    {
        if (!active || !loadouts.contains(oldName) || name.empty() || name.size() > 80 ||
            name.find_first_of("\r\n\t") != std::string::npos || loadouts.contains(name)) return false;
        auto entry = loadouts.extract(oldName);
        entry.key() = name;
        loadouts.insert(std::move(entry));
        if (activeLoadout == oldName) activeLoadout = name;
        ++revision;
        return true;
    }

    bool ApplyLoadout(const Catalog& catalog, const std::string& name, std::uint32_t level)
    {
        const auto it = loadouts.find(name);
        const auto budget = Total(allocation) + specialPoints;
        if (!active || it == loadouts.end() || Total(it->second.allocation) > budget ||
            !CanEquip(catalog, it->second.equipped, it->second.allocation, level)) return false;
        SyncLoadout();
        allocation = it->second.allocation;
        equipped = it->second.equipped;
        specialPoints = budget - Total(allocation);
        activeLoadout = name;
        ++revision;
        return true;
    }

    bool Valid(const Catalog& catalog) const
    {
        if ((initialized && !catalog.Valid()) || highestLevel < 1 || highestLevel > 65535 || nextID == 0 ||
            rewardPacks > UINT32_MAX - PacksThrough(65535) ||
            picks >= highestLevel || packs > std::uint64_t(PacksThrough(highestLevel)) + rewardPacks || !ValidAllocation(allocation) ||
            (initialized ? Total(allocation) : 28U) + specialPoints > 56 || bonusPoints > 7U * UINT8_MAX ||
            effectBaseline.size() > kMaxCopies || appliedPerks.size() > kMaxCopies ||
            companionChoices.size() > kMaxCopies || sharedCards.size() > catalog.cards.size() ||
            owned.size() > kMaxCopies || loadouts.size() > kMaxLoadouts ||
            (!activeLoadout.empty() && !loadouts.contains(activeLoadout)) ||
            (!initialized && (active || !owned.empty() || !loadouts.empty()))) return false;
        std::set<InstanceID> ids;
        for (const auto& [actor, card] : companionChoices)
            if (!actor || !catalog.cards.contains(card)) return false;
        for (const auto& [key, rank] : sharedCards) {
            const auto card = catalog.cards.find(key);
            if (card == catalog.cards.end() || !rank || rank > card->second.ranks.size()) return false;
        }
        for (const auto& copy : owned) {
            const auto found = catalog.cards.find(copy.card);
            if (copy.id == 0 || copy.id >= nextID || !ids.insert(copy.id).second || found == catalog.cards.end() ||
                copy.rank == 0 || copy.rank > found->second.ranks.size()) return false;
        }
        if (!CanEquip(catalog, equipped, allocation, highestLevel, false)) return false;
        for (const auto& [name, loadout] : loadouts) {
            if (name.empty() || name.size() > 80 || Total(loadout.allocation) > Total(allocation) + specialPoints ||
                !CanEquip(catalog, loadout.equipped, loadout.allocation, highestLevel, false)) return false;
        }
        std::set<InstanceID> revealed;
        for (auto id : lastPack) if (!ids.contains(id) || !revealed.insert(id).second) return false;
        return lastPack.size() <= kMaxCopies;
    }

    bool operator==(const State&) const = default;
};

inline std::map<std::string, std::uint8_t> EffectiveCards(const State& state)
{
    auto cards = state.sharedCards;
    for (auto id : state.equipped)
        if (const auto* copy = state.Find(id)) cards[copy->card] = std::max(cards[copy->card], copy->rank);
    return cards;
}

inline std::map<std::string, std::uint8_t> EffectiveCards(const State& state, const Catalog& catalog,
    const std::map<std::string, std::uint8_t>& equipment)
{
    auto cards = EffectiveCards(state);
    for (const auto& [key, bonus] : equipment) {
        const auto card = catalog.cards.find(key);
        if (!bonus || card == catalog.cards.end() || card->second.ranks.empty() || !state.RaceEligible(card->second)) continue;
        const auto found = cards.find(key);
        const auto base = found == cards.end() ? 0u : found->second;
        const auto rank = std::min<unsigned>(base + bonus, static_cast<unsigned>(card->second.ranks.size()));
        if (card->second.ranks[rank - 1].available) cards[key] = static_cast<std::uint8_t>(rank);
    }
    return cards;
}

}
