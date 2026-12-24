#pragma once

#include "CombatPerkStacksState.h"

#include <span>
#include <string_view>

namespace b21tfa::combatperks {

struct EquippedCard {
    std::string_view key;
    std::uint8_t rank{};
};

inline EquippedCards AdaptEquippedCards(bool gameplayEffectsReady, std::span<const EquippedCard> cards)
{
    EquippedCards out;
    out.available = gameplayEffectsReady;
    if (!gameplayEffectsReady) return out;
    for (const auto& card : cards) {
        if (card.key == "31AF17:SeventySix.esm") out.bulletStormRank = std::min<std::uint8_t>(card.rank, 3);
        else if (card.key == "1C9D2E:SeventySix.esm") out.bringingTheBigGuns = true;
        else if (card.key == "16AFE9:SeventySix.esm") out.bearArms = true;
        else if (card.key == "32016B:SeventySix.esm") out.lockAndLoad = true;
        else if (card.key == "31AEF9:SeventySix.esm") out.gunslingerExpert = true;
        else if (card.key == "25A792:SeventySix.esm") out.gunslingerMaster = true;
        else if (card.key == "31AF0E:SeventySix.esm") out.guerrillaExpert = true;
        else if (card.key == "31AF0F:SeventySix.esm") out.guerrillaMaster = true;
    }
    return out;
}

struct ItemBindings {
    std::uint32_t actionHero{};
    std::uint32_t valkyrie{};
    std::uint32_t finalWord{};
    std::uint32_t foundationsVengeance{};
    std::uint32_t furious{};
    std::uint32_t eldersMark{};
    std::uint32_t ticketToRevenge{};
    std::uint32_t whackerSmacker{};
    std::uint32_t splinter{};
    std::uint32_t pounders{};
    bool convertedFuriousDamage{};
    bool convertedSplinterDamage{};
    bool convertedPoundersDamage{};
};

inline EquippedItemEffects AdaptEquippedItem(bool catalogReady, const ItemBindings& bindings,
    std::span<const std::uint32_t> attachedForms)
{
    EquippedItemEffects out;
    out.available = catalogReady;
    if (!catalogReady) return out;
    const auto has = [&](std::uint32_t id) {
        return id && std::ranges::find(attachedForms, id) != attachedForms.end();
    };
    out.finalWord = has(bindings.finalWord);
    out.foundationsVengeance = has(bindings.foundationsVengeance);
    out.furious = has(bindings.furious);
    out.splinter = has(bindings.splinter);
    out.convertedFuriousDamage = bindings.convertedFuriousDamage;
    out.convertedSplinterDamage = bindings.convertedSplinterDamage;
    out.convertedPoundersDamage = bindings.convertedPoundersDamage;
    return out;
}

}
