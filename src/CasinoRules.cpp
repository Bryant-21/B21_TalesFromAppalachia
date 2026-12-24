#include "CasinoRules.h"

#include <algorithm>
#include <array>
#include <limits>

namespace b21tfa::casino {
namespace {
constexpr std::array<double, 9> kThreeTumbler{0.088657, 0.440509, 0.847917, 0.996065,
    0.997917, 0.998843, 0.999151, 0.999306, 1.0};
constexpr std::array<double, 14> kFiveTumbler{0.088657, 0.440509, 0.847917, 0.896065,
    0.897917, 0.898843, 0.899151, 0.899306, 0.996065, 0.997917, 0.998843,
    0.999151, 0.999306, 1.0};
constexpr std::array<std::uint32_t, 9> kThreePayout{0, 1, 2, 5, 8, 12, 20, 40, 100};
constexpr std::array<std::uint32_t, 14> kFivePayout{0, 1, 2, 5, 8, 12, 20, 40, 10, 16, 24, 40, 80, 250};
constexpr std::array<std::uint32_t, 6> kLosingSymbols{0, 2, 3, 4, 5, 0};

template<std::size_t N>
std::size_t Pick(const std::array<double, N>& thresholds, std::uint64_t bits)
{
    const double value = static_cast<double>(bits >> 11) * (1.0 / 9007199254740992.0);
    return static_cast<std::size_t>(std::lower_bound(thresholds.begin(), thresholds.end(), value) - thresholds.begin());
}

std::uint32_t RouletteMultiplier(std::uint32_t bet)
{
    constexpr std::array<std::uint32_t, 6> multipliers{36, 3, 3, 3, 2, 2};
    return bet < multipliers.size() ? multipliers[bet] : 0;
}

std::uint32_t DiceMultiplier(std::uint32_t bet)
{
    constexpr std::array<std::uint32_t, 11> multipliers{36, 18, 12, 9, 7, 6, 7, 9, 12, 18, 36};
    return bet >= 2 && bet <= 12 ? multipliers[bet - 2] : 0;
}

std::uint32_t RouletteColor(std::uint32_t number)
{
    if (!number) return 2;
    constexpr std::array red{1U, 3U, 5U, 7U, 9U, 12U, 14U, 16U, 18U,
        19U, 21U, 23U, 25U, 27U, 30U, 32U, 34U, 36U};
    return std::ranges::find(red, number) != red.end() ? 0U : 1U;
}

bool RouletteWin(std::uint32_t bet, std::uint32_t number)
{
    switch (bet) {
    case 0: return number == 0;
    case 1: return number >= 1 && number <= 12;
    case 2: return number >= 13 && number <= 24;
    case 3: return number >= 25 && number <= 36;
    case 4: return number && number % 2 == 0;
    case 5: return number % 2 == 1;
    default: return false;
    }
}
}

std::uint32_t EntryCost(Game game)
{
    constexpr std::array<std::uint32_t, 6> costs{50, 100, 50, 10, 25, 100};
    return costs[static_cast<std::size_t>(game)];
}

Presentation ResultPresentation(Game game)
{
    return game == Game::Roulette || game == Game::LuckyDice ? Presentation::HUDWidget : Presentation::Fanfare;
}

std::optional<std::uint32_t> PossiblePayout(Game game, std::uint32_t chosenBet)
{
    std::uint32_t multiplier{};
    switch (game) {
    case Game::Roulette: multiplier = RouletteMultiplier(chosenBet); break;
    case Game::Derby: multiplier = chosenBet < 5 ? 5 : 0; break;
    case Game::LuckyDice: multiplier = DiceMultiplier(chosenBet); break;
    default: return std::nullopt;
    }
    if (!multiplier) return std::nullopt;
    return EntryCost(game) * multiplier;
}

std::optional<Outcome> Resolve(Game game, std::uint32_t chosenBet, std::uint64_t bits)
{
    Outcome outcome;
    if (game == Game::Roulette) {
        if (!RouletteMultiplier(chosenBet)) return std::nullopt;
        outcome.result = static_cast<std::uint32_t>(bits % 37);
        outcome.color = RouletteColor(outcome.result);
        outcome.won = RouletteWin(chosenBet, outcome.result);
        outcome.payout = outcome.won ? *PossiblePayout(game, chosenBet) : 0;
        return outcome;
    }
    if (game == Game::Derby) {
        if (chosenBet >= 5) return std::nullopt;
        outcome.result = static_cast<std::uint32_t>(bits % 5);
        outcome.won = outcome.result == chosenBet;
        outcome.payout = outcome.won ? *PossiblePayout(game, chosenBet) : 0;
        return outcome;
    }
    if (game == Game::LuckyDice) {
        if (!DiceMultiplier(chosenBet)) return std::nullopt;
        outcome.result = static_cast<std::uint32_t>(bits % 6 + (bits / 6) % 6 + 2);
        outcome.won = outcome.result == chosenBet;
        outcome.payout = outcome.won ? *PossiblePayout(game, chosenBet) : 0;
        return outcome;
    }
    const bool five = game == Game::Slots100;
    const auto index = five ? Pick(kFiveTumbler, bits) : Pick(kThreeTumbler, bits);
    outcome.result = static_cast<std::uint32_t>(index);
    outcome.tumblerCount = five ? 5 : 3;
    const auto resultCount = five ? kFiveTumbler.size() : kThreeTumbler.size();
    const auto count = index + 1 == resultCount ? outcome.tumblerCount :
        index < 3 ? static_cast<std::uint32_t>(index) : five && index >= 8 ? 4U : outcome.tumblerCount;
    const auto symbol = index + 1 == resultCount ? 0U :
        index >= 3 ? static_cast<std::uint32_t>((index - 3) % 5 + 1) : 1U;
    for (std::uint32_t i = 0; i < outcome.tumblerCount; ++i)
        outcome.tumblers[i] = i < count ? symbol : kLosingSymbols[(bits >> (i * 5)) % kLosingSymbols.size()];
    outcome.won = index != 0;
    const auto multiplier = five ? kFivePayout[index] : kThreePayout[index];
    outcome.payout = EntryCost(game) * multiplier;
    return outcome;
}

void Session::Open(Game game, std::uint32_t caps)
{
    ++generation_;
    game_ = game;
    balance_ = caps;
    revision_ = 1;
    open_ = true;
}

void Session::Close()
{
    ++generation_;
    ++revision_;
    open_ = false;
}

std::optional<std::uint32_t> Session::Preview(std::uint64_t generation, std::uint64_t revision,
                                              std::uint32_t chosenBet)
{
    if (!open_ || generation != generation_ || revision != revision_) return std::nullopt;
    return PossiblePayout(game_, chosenBet);
}

std::optional<Outcome> Session::Submit(std::uint64_t generation, std::uint64_t revision,
                                       std::uint32_t chosenBet, std::uint64_t randomBits)
{
    if (!open_ || generation != generation_ || revision != revision_ || balance_ < EntryCost(game_)) return std::nullopt;
    auto outcome = Resolve(game_, chosenBet, randomBits);
    if (!outcome || outcome->payout > std::numeric_limits<std::uint32_t>::max() - balance_ + EntryCost(game_)) return std::nullopt;
    balance_ -= EntryCost(game_);
    balance_ += outcome->payout;
    ++revision_;
    return outcome;
}
}
