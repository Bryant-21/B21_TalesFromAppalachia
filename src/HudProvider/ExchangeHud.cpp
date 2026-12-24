#include "pch.h"
#include "ExchangeWindow.h"
#include "HudProvider/Provider.h"
#include "UiText.h"

#include <array>
#include <mutex>
#include <optional>

// The FO76 exchanges (Legendary Exchange, Purveyor, gold press, bullion / stamp / badge vendors) on Fusion HUD's
// exchange window. Tales keeps the trade rules and the FO76 wording; Fusion HUD draws the window and sends the presses.
namespace b21tfa::trade {
namespace {
struct State {
    Action handler{};
    Frame frame;
    std::uint64_t generation{};
    bool shown{};
};
std::mutex g_mutex;
std::array<State, 2> g_states;
std::optional<Channel> g_active;

State& Get(Channel channel) { return g_states[static_cast<std::size_t>(channel)]; }

bool Currency76(const Frame& frame) { return frame.bullion || frame.stamps || frame.badge; }

const char* CurrencyKey(const Frame& frame)
{
    if (frame.stamps) return "currency.stamps";
    if (frame.badge == 1) return "currency.tadpole";
    if (frame.badge) return "currency.badge";
    return frame.bullion ? "currency.bullion" : "currency.scrip";
}

std::string Notice(const Frame& frame)
{
    if (!frame.notice.empty()) return frame.notice;
    if (frame.badge == 2) return i18n::Text("Possum badges only. Earn badges from Operation Tidy and Stings and Things.");
    if (frame.badge) return i18n::Text("Tadpole badges only. Earn badges from Operation Tidy and Stings and Things.");
    if (frame.stamps) return i18n::Text("Stamps only. Earn more by completing Expeditions.");
    if (frame.bullion)
        return frame.buying ? i18n::Text("Gold Bullion only. Review your basket before accepting.") : i18n::Text("1 note = 10 bullion. No daily limit. Holding limit: 10,000 bullion.");
    return frame.buying ? i18n::Text("Scrip only. Legendary effects are revealed after purchase.") : i18n::Text("Quest, equipped and favorite items cannot be exchanged.");
}

// Hands the channel's frame to Fusion HUD; the caller holds g_mutex.
void Push(Channel channel)
{
    const auto& frame = Get(channel).frame;
    const bool other76 = Currency76(frame);
    const auto purveyor = frame.buying && !other76 && !frame.finiteStock;
    std::vector<FUSIONHUD_ExchangeRow> rows;
    rows.reserve(frame.rows.size());
    for (const auto& row : frame.rows)
        rows.push_back({sizeof(FUSIONHUD_ExchangeRow), row.name.c_str(), row.object, row.extra, row.preview, static_cast<int32_t>(row.category),
                        row.count, row.selected, row.price, row.stars, static_cast<float>(row.weight), row.countKnown ? 1 : 0});
    const auto title = !frame.title.empty() ? frame.title : frame.buying ? i18n::Text("PURVEYOR") : i18n::Text("LEGENDARY EXCHANGE");
    const auto playerTitle = frame.buying ? i18n::Text("YOUR PURCHASES") : i18n::Text("YOUR INVENTORY");
    const auto otherTitle = other76 ? (frame.buying ? i18n::Text("VENDOR INVENTORY") : i18n::Text("NOTES TO EXCHANGE"))
                                    : (frame.buying ? i18n::Text("MURMRGH'S INVENTORY") : i18n::Text("EXCHANGE MACHINE"));
    const auto help = other76 ? (frame.buying ? i18n::Text("Select purchases, then accept the trade.") : i18n::Text("1 Treasury Note = 10 Gold Bullion. No daily exchange limit."))
                              : (frame.buying ? i18n::Text("Buy a random item of the selected type and legendary tier.") : i18n::Text("Exchange legendary weapons and armor for Legendary Scrip."));
    const auto notice = Notice(frame);
    const auto revealed = i18n::Text("Legendary effects are revealed after purchase.");
    const FUSIONHUD_ExchangeFrame c{sizeof(FUSIONHUD_ExchangeFrame), frame.revision, frame.buying ? 1 : 0, frame.finiteStock ? 1 : 0, frame.busy ? 1 : 0,
                                    frame.balance, frame.bullion && !frame.buying ? 10'000U : 0U, CurrencyKey(frame), title.c_str(), playerTitle.c_str(),
                                    otherTitle.c_str(), help.c_str(), notice.c_str(), purveyor ? revealed.c_str() : nullptr,
                                    static_cast<std::uint32_t>(rows.size()), rows.data()};
    fusionhudprovider::ExchangeShow(c);
}
}

void Register(Channel channel, Action action)
{
    std::lock_guard lock(g_mutex);
    Get(channel).handler = action;
}

void Show(Channel channel)
{
    std::lock_guard lock(g_mutex);
    auto& state = Get(channel);
    state.shown = true;
    state.generation = state.frame.generation;
    g_active = channel;
    Push(channel);
}

void Hide(Channel channel)
{
    {
        std::lock_guard lock(g_mutex);
        Get(channel).shown = false;
        if (g_active != channel) return;
        g_active.reset();
    }
    fusionhudprovider::ExchangeHide();
}

void Publish(Channel channel, Frame frame)
{
    std::lock_guard lock(g_mutex);
    auto& state = Get(channel);
    state.frame = std::move(frame);
    if (state.shown && g_active == channel) Push(channel);
}

void OnAction(std::uint64_t revision, const char* action, std::uint32_t row)
{
    Action handler{};
    std::uint64_t generation{};
    {
        std::lock_guard lock(g_mutex);
        if (!g_active || !action) return;
        auto& state = Get(*g_active);
        handler = state.handler;
        generation = state.generation;
        if (std::string_view{action} == "closed") {
            state.shown = false;
            g_active.reset();
        }
    }
    if (handler) handler(generation, revision, action, row);
}
}
