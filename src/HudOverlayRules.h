#pragma once
// Engine-free conversions from Tales' reputation, casino and Daily Ops state into fusionui's FO76 feature
// overlays (fusionhud/HudOverlays.h). Text arrives translated; these only pick and compose.
#include "ReputationQueue.h"
#include "fusionhud/HudOverlays.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cctype>
#include <cmath>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace b21tfa::hudoverlays {
namespace hud = fusionui::screens::hud;

// FO76 strings carry "{1}", "{2}" for their arguments.
inline std::string Format(std::string_view pattern, std::string_view first, std::string_view second = {})
{
    std::string out(pattern);
    if (const auto at = out.find("{1}"); at != std::string::npos) out.replace(at, 3, first);
    if (const auto at = out.find("{2}"); at != std::string::npos) out.replace(at, 3, second);
    return out;
}

inline std::string Upper(std::string text)
{
    for (auto& c : text) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return text;
}

// Which status graphics flank the meter: within a tier, this tier and the next; after a tier change,
// the new tier both sides. A full Ally bar shows Neighborly -> Ally rather than requesting tier 7.
inline std::pair<int, int> ReputationFaces(const reputation::Presentation& presentation)
{
    const auto start = static_cast<int>(presentation.displayTierStart), end = static_cast<int>(presentation.displayTierEnd);
    if (start != end) return {end, end};
    const int left = std::min(start, 5);
    return {left, left + 1};
}

// `code` is the catalog's faction code (Crater / Foundation), `title` the translated "<faction> Reputation",
// `standing` the translated "CURRENT STANDING: {1}" pattern, `tiers` the faction's tier labels.
inline hud::ReputationUpdate ReputationView(const reputation::Presentation& presentation, std::string code, std::string title,
    std::string_view standing, std::span<const std::string> tiers, std::string banner)
{
    hud::ReputationUpdate view;
    for (auto& c : code) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    view.faction = std::move(code);
    view.title = Upper(std::move(title));
    const auto [left, right] = ReputationFaces(presentation);
    view.leftTier = left;
    view.rightTier = right;
    const auto label = static_cast<std::size_t>(left) < tiers.size() ? tiers[static_cast<std::size_t>(left)] : std::string{};
    view.standing = Upper(Format(standing, label));
    view.from = presentation.percentStart;
    view.to = presentation.percentEnd;
    view.loss = presentation.change.after < presentation.change.before;
    view.levelUp = presentation.levelUp;
    view.banner = std::move(banner);
    return view;
}

// Colour codes: 0 red, 1 black, 2 green.
inline hud::CasinoResult::Color RouletteColor(std::uint32_t code)
{
    using Color = hud::CasinoResult::Color;
    return code == 0 ? Color::Red : code == 1 ? Color::Black : code == 2 ? Color::Green : Color::None;
}

// The bet's text: roulette option names, the dice total as a number. `text(key, english)`
// translates a FO76 key.
template <class Text>
std::string CasinoBet(std::uint32_t game, std::uint32_t bet, Text&& text)
{
    if (game == 2) return std::to_string(bet);
    if (game != 0) return {};
    switch (bet) {
    case 0: return "0";
    case 1: return text("$CASINO_ROULETTE_FIRST_THIRD", "1st 12");
    case 2: return text("$CASINO_ROULETTE_SECOND_THIRD", "2nd 12");
    case 3: return text("$CASINO_ROULETTE_LAST_THIRD", "3rd 12");
    case 4: return text("$CASINO_ROULETTE_RED", "RED") + " / " + text("$CASINO_ROULETTE_EVEN", "EVEN");
    case 5: return text("$CASINO_ROULETTE_BLACK", "BLACK") + " / " + text("$CASINO_ROULETTE_ODD", "ODD");
    default: return {};
    }
}

// Casino game types 1 (Derby) and 3..5 (slots) play the fanfare; the art says win or lose.
inline hud::CasinoFanfare::Kind FanfareKind(std::uint32_t game, bool won)
{
    using Kind = hud::CasinoFanfare::Kind;
    if (game == 1) return won ? Kind::DerbyWin : Kind::DerbyLose;
    if (!won) return Kind::SlotsLose;
    return game == 5 ? Kind::Slots5 : Kind::Slots3;
}

// The Daily Ops operation report. Rewards 0..2 are the rare (daily unlock) rows, a count of 0 meaning none
// rolled; the rest are the base rewards. `rank` is this run's rank 0..3, `prior` the ranks earned earlier today
// (bit per rank). `text(key, english)` translates a FO76 key.
struct DailyOpsRun {
    std::string location, mode, enemy, mutation;
    float elapsed{};
    std::uint32_t rank{}, prior{};
    std::vector<std::string> rewards;
    std::vector<std::int32_t> counts;
    bool doubleMutation{};
    std::array<float, 3> rankSeconds{};
};
template <class Text>
hud::DailyOpsReport DailyOpsView(const DailyOpsRun& run, Text&& text)
{
    using State = hud::DailyOpsRank::State;
    hud::DailyOpsReport view;
    view.timeLabel = text("$DOCOMPLETIONTIME", "COMPLETION TIME");
    const auto seconds = static_cast<std::uint32_t>(std::ceil(std::max(run.elapsed, 0.0F)));
    view.time = Format(text("$DO_TIME", "{1} MINUTES {2} SECONDS"), std::to_string(seconds / 60), std::to_string(seconds % 60));
    auto mode = run.mode;
    for (auto& c : mode) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    view.info = {{text("$DO_MODE", "GAME MODE"), mode}, {text("$DO_LOCATION", "LOCATION"), run.location},
        {text("$DO_FACTION", "FACTION"), run.enemy}, {text("$DO_MUTATOR", "MUTATION"), run.mutation}};
    constexpr std::array<std::array<const char*, 2>, 3> kRanks{{{"$DO_INITIATE", "INITIATE"}, {"$DO_PALADIN", "PALADIN"}, {"$DO_ELDER", "ELDER"}}};
    constexpr std::array<std::array<const char*, 6>, 3> kUnlocks{{
        {"$DO_INITIATEUNLOCKS", "LOW CHANCE OF RARE DAILY OPS REWARD", "$DO_INITIATEUNLOCKS2", "ADDITIONAL XP", nullptr, nullptr},
        {"$DO_PALADINUNLOCKS", "BETTER CHANCE OF RARE DAILY OPS REWARD", "$DO_PALADINUNLOCKS2", "ADDITIONAL LEGENDARY ITEM", nullptr, nullptr},
        {"$DO_ELDERUNLOCKS", "GUARANTEED RARE DAILY OPS REWARD", "$DO_ELDERUNLOCKS2", "ADDITIONAL CURRENCY", "$DO_ELDERUNLOCKS3",
            "ADDITIONAL LEGENDARY MODULES"}}};
    for (std::size_t i = 0; i < 3; ++i) {
        auto& rank = view.ranks[i];
        rank.title = text(kRanks[i][0], kRanks[i][1]);
        rank.time = Format(text("$DO_RANKTIME", "< {1} MINUTES"), std::to_string(static_cast<int>(run.rankSeconds[i] / 60.0F + 0.5F)));
        const bool now = run.rank >= i + 1, before = (run.prior & (1U << i)) != 0;
        rank.state = now ? State::Earned : before ? State::Previously : State::Locked;
        rank.note = now ? text("$DO_RANKACHIEVED", "RANK ACHIEVED") : before ? text("$DO_EARNED", "PREVIOUSLY EARNED") :
            i == 2 ? text("$DO_TEAM_RECOMMENDED", "(TEAM RECOMMENDED)") : std::string{};
        auto& unlock = view.unlocks[i];
        unlock.rank = rank.title;
        for (std::size_t line = 0; line < 6 && kUnlocks[i][line]; line += 2) unlock.lines.push_back(text(kUnlocks[i][line], kUnlocks[i][line + 1]));
        unlock.earned = now || before;
    }
    for (std::size_t i = 0; i < run.rewards.size() && i < run.counts.size(); ++i) {
        if (run.counts[i] <= 0) continue;
        (i < 3 ? view.rare : view.rewards).push_back("(" + std::to_string(run.counts[i]) + ") " + run.rewards[i]);
    }
    if (view.rare.empty())
        view.rare.push_back((run.prior & 4U) ? text("$DO_NO_DAILY_CHANCES", "NO REMAINING DAILY RARE REWARD CHANCES") : text("$NONE", "NONE"));
    view.rewardsTitle = text("$DO_REWARDS", "REWARDS");
    view.rareTitle = text("$DO_RAREREWARDS", "RARE REWARDS");
    view.unlocksTitle = text("$DO_DAILYUNLOCKS", "DAILY UNLOCKS");
    view.tooltip = run.doubleMutation ? text("$DO_TOOLTIP_DOUBLE", "GAIN DOUBLE XP, CURRENCY, AND LEGENDARY MODULES DURING DOUBLE MUTATION WEEKENDS!")
                                      : text("$DO_TOOLTIP", "COMPLETE DAILY OPS QUICKLY TO UNLOCK THE BEST DAILY PRIZES!");
    view.viewRewards = text("$VIEW_REWARDS", "VIEW REWARDS");
    view.exit = text("$EXIT", "EXIT");
    return view;
}
}
