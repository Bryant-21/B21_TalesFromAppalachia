#pragma once

#include <array>
#include <cstdint>
#include <optional>

namespace b21tfa::casino {
enum class Game : std::uint8_t { Roulette, Derby, LuckyDice, Slots10, Slots25, Slots100 };
enum class Presentation : std::uint8_t { HUDWidget, Fanfare };

struct Outcome {
    bool won{};
    std::uint32_t payout{};
    std::uint32_t result{};
    std::uint32_t color{2};
    std::array<std::uint32_t, 5> tumblers{};
    std::uint32_t tumblerCount{};
};

std::uint32_t EntryCost(Game game);
Presentation ResultPresentation(Game game);
std::optional<std::uint32_t> PossiblePayout(Game game, std::uint32_t chosenBet);
std::optional<Outcome> Resolve(Game game, std::uint32_t chosenBet, std::uint64_t randomBits);

template<class Count, class Debit, class Credit>
bool ApplyCapTransaction(std::uint32_t before, std::uint32_t cost, std::uint32_t payout,
                         Count&& count, Debit&& debit, Credit&& credit)
{
    if (cost > before) return false;
    const auto restore = [&] {
        const auto current = count();
        if (current < before) credit(before - current);
        else if (current > before) debit(current - before);
        return count() == before;
    };
    debit(cost);
    if (count() != before - cost) { restore(); return false; }
    credit(payout);
    if (count() != before - cost + payout) { restore(); return false; }
    return true;
}

class Session {
public:
    void Open(Game game, std::uint32_t caps);
    void Close();
    std::uint64_t Generation() const { return generation_; }
    std::uint64_t Revision() const { return revision_; }
    std::uint32_t Balance() const { return balance_; }
    bool Opened() const { return open_; }
    std::optional<std::uint32_t> Preview(std::uint64_t generation, std::uint64_t revision,
                                         std::uint32_t chosenBet);
    std::optional<Outcome> Submit(std::uint64_t generation, std::uint64_t revision,
                                  std::uint32_t chosenBet, std::uint64_t randomBits);
private:
    Game game_{};
    std::uint64_t generation_{}, revision_{};
    std::uint32_t balance_{};
    bool open_{};
};
}
