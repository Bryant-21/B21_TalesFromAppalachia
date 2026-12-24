#pragma once

#include <algorithm>
#include <cstdint>
#include <cmath>
#include <limits>
#include <map>
#include <optional>
#include <string>

namespace b21tfa::perkcrafting {

struct Ranks {
    unsigned ammosmith{}, chemist{}, armorer{}, powerSmith{}, contractor{};
    friend bool operator==(const Ranks&, const Ranks&) = default;
};

inline Ranks CardRanks(const std::map<std::string, std::uint8_t>& cards)
{
    const auto rank = [&](const char* key) {
        const auto found = cards.find(key);
        return found == cards.end() ? 0u : static_cast<unsigned>(found->second);
    };
    return {rank("3BB50F:SeventySix.esm"), rank("3BD59C:SeventySix.esm"),
        rank("3440D9:SeventySix.esm"), rank("3440DB:SeventySix.esm"), rank("3E21E4:SeventySix.esm")};
}

struct Item {
    bool ammunition{}, chem{}, armor{}, powerArmor{};
};

inline std::uint32_t ReturnQuantity(std::uint32_t base, const Item& item, const Ranks& ranks)
{
    std::uint64_t numerator = base;
    std::uint64_t denominator = 1;
    if (item.ammunition && ranks.ammosmith) {
        numerator *= ranks.ammosmith >= 2 ? 9 : 7;
        denominator *= 5;
    }
    if (item.chem && ranks.chemist) numerator *= 2;
    const auto result = numerator / denominator;
    return result <= std::numeric_limits<std::uint16_t>::max() ? static_cast<std::uint32_t>(result) : base;
}

inline std::uint32_t WorkshopMaterialCount(std::uint32_t base, unsigned contractor)
{
    if (!base || !contractor) return base;
    const auto numerator = static_cast<std::uint64_t>(base) * (contractor >= 2 ? 2 : 3);
    return std::max(1u, static_cast<std::uint32_t>(numerator / 4));
}

inline float CraftedHealth(const Item& item, const Ranks& ranks, float maximumDurability, float base = 1.0F)
{
    base = std::isfinite(base) ? std::clamp(base,0.0F,2.0F) : 1.0F;
    if (!std::isfinite(maximumDurability) || maximumDurability <= 0) return base;
    const auto bonus = (item.armor && ranks.armorer ? 25.0F : 0.0F) +
        (item.powerArmor && ranks.powerSmith ? 25.0F : 0.0F);
    return std::clamp(base + bonus / maximumDurability,0.0F,2.0F);
}

inline bool ReducedCreationLevel(const Item& item, const Ranks& ranks)
{
    return (item.armor && !item.powerArmor && ranks.armorer) ||
        (item.powerArmor && ranks.powerSmith);
}

inline std::uint16_t CreationLevel(std::uint16_t level, const Item& item, const Ranks& ranks)
{
    return ReducedCreationLevel(item,ranks) ? level / 2 : level;
}

inline std::optional<std::uint32_t> CreationMaterialCount(std::uint32_t count,
    std::optional<float> baseCurve, std::optional<float> levelCurve)
{
    const auto truncate = [](float value) -> std::optional<std::uint32_t> {
        if (!std::isfinite(value) || value < 0 || static_cast<double>(value) > std::numeric_limits<std::uint32_t>::max())
            return std::nullopt;
        return static_cast<std::uint32_t>(value);
    };
    const auto base = baseCurve ? truncate(*baseCurve) : std::optional{count};
    const auto leveled = levelCurve ? truncate(*levelCurve) : std::optional{0u};
    if (!base || !leveled || *leveled > std::numeric_limits<std::uint32_t>::max() - *base) return std::nullopt;
    return *base + *leveled;
}

template<class T> class RecipeValue {
public:
    explicit RecipeValue(T baseline) : baseline_(baseline), applied_(baseline) {}

    bool Owns(T current) const { return current == applied_; }

    template<class Calculate> T Apply(T current, Calculate calculate)
    {
        if (current != applied_) baseline_ = current;
        applied_ = calculate(baseline_);
        return applied_;
    }

    T Restore(T current)
    {
        if (current != applied_) baseline_ = current;
        applied_ = baseline_;
        return baseline_;
    }

private:
    T baseline_;
    T applied_;
};

}
