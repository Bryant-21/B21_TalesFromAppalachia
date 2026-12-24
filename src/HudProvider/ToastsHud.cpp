#include "pch.h"
#include "HudProvider/Adapters.h"
#include "HudProvider/Provider.h"
#include "CasinoMenu.h"
#include "CombatPerkStacks.h"
#include "DailyOpsPresentation.h"
#include "ExperiencePresentation.h"
#include "RealtimeVATS.h"
#include "ReputationPresentation.h"
#include "RewardPresentation.h"
#include "TalesSettings.h"
#include "fusionhud/Codec.h"

#include <chrono>

namespace b21tfa::fusionhudprovider {
namespace {
namespace hud = fusionui::screens::hud;
namespace codec = fusionhud::codec;

// What the last advance published; the C views point into these until the next advance.
struct Published {
    std::optional<rewards::Banner> banner;
    codec::RewardView reward;
    std::optional<hud::ReputationUpdate> reputation;
    FUSIONHUD_Reputation reputationC{};
    std::optional<hud::RadioFlyout> radio;
    FUSIONHUD_Radio radioC{};
    casino::menu::HUDResult casino;
    FUSIONHUD_Casino casinoC{};
    FUSIONHUD_Fanfare fanfareC{};
    std::optional<realtimevats::HudParts> vats;
    codec::VatsView vatsC;
    FUSIONHUD_Experience xp{};
};
Published published;

// [HUD]'s banner keys stay Tales': the rewards are a Tales feature. Re-read once a second.
void ConfigureRewards()
{
    using Clock = std::chrono::steady_clock;
    static Clock::time_point next{};
    const auto now = Clock::now();
    if (now < next) return;
    next = now + std::chrono::seconds(1);
    const auto ini = settings::Load();
    rewards::Configure(ini.GetBool("HUD", "bQuestBanner", true), ini.GetBool("HUD", "bQuestStartBanner", true),
                       ini.GetBool("HUD", "bLocationBanner", true));
}
}

// UI thread, every HUD frame. The queues age only while `gameplay`; the full-HUD overlays show only while the HUD does.
void ToastsAdvance(const FUSIONHUD_Tick& tick, FUSIONHUD_Overlays* out)
{
    auto& p = published;
    const bool gameplay = tick.gameplay != 0, shown = tick.hudShown != 0;
    ConfigureRewards();
    combatperks::AdvanceHUD(tick.delta);
    p.banner = rewards::AdvanceHUD(tick.delta, gameplay);
    p.reputation = reputation::AdvanceHUD(tick.delta, gameplay);
    p.radio = dailyops::presentation::AdvanceHUD(tick.delta, gameplay);
    p.casino = casino::menu::AdvanceHUD(tick.delta, gameplay);
    p.vats = realtimevats::AdvanceHUD(tick.delta, shown);

    if (p.banner) {
        out->reward = codec::ToC(p.banner->reward, p.reward);
        out->rewardNotice = p.banner->notice;
        out->set |= FUSIONHUD_OVERLAY_REWARD;
    }
    if (shown && p.reputation) {
        out->reputation = codec::ToC(*p.reputation, p.reputationC);
        out->set |= FUSIONHUD_OVERLAY_REPUTATION;
    }
    if (shown && p.radio) {
        out->radio = codec::ToC(*p.radio, p.radioC);
        out->set |= FUSIONHUD_OVERLAY_RADIO;
    }
    if (shown && p.casino.widget) {
        out->casino = codec::ToC(*p.casino.widget, p.casinoC);
        out->set |= FUSIONHUD_OVERLAY_CASINO;
    }
    if (shown && p.casino.fanfare) {
        out->fanfare = codec::ToC(*p.casino.fanfare, p.fanfareC);
        out->set |= FUSIONHUD_OVERLAY_FANFARE;
    }
    if (shown && p.vats) {
        out->vats = codec::ToC(p.vats->look, p.vats->points, p.vatsC);
        out->set |= FUSIONHUD_OVERLAY_VATS;
    }
    if (const auto change = experience::AdvanceHUD(tick.xpDone, tick.delta)) {
        p.xp = {sizeof(FUSIONHUD_Experience), change->sequence, change->startLevel, change->endLevel, change->addedXP,
                change->percentStart, change->percentEnd};
        out->xp = &p.xp;
        out->set |= FUSIONHUD_OVERLAY_XP;
    }
    if (const float hold = dailyops::presentation::HUDHoldProgress(); hold >= 0) {
        out->holdProgress = hold;
        out->set |= FUSIONHUD_OVERLAY_HOLD;
    }
}

// The Daily Op leads the quest tracker.
void ToastsTracker(FUSIONHUD_TrackerSink* sink)
{
    codec::TrackerView view;
    if (const auto operation = dailyops::presentation::HUDQuest()) {
        hud::Quest quest{.title = operation->title, .main = operation->type == questtracker::DisplayType::kMain,
                         .event = operation->type == questtracker::DisplayType::kEvent};
        for (const auto& objective : operation->objectives) quest.objectives.push_back({objective.title});
        sink->add(sink->host, codec::ToC(quest, true, view));
    }
}

// Reward readiness is Fusion HUD's call (it keeps it while a menu covers the HUD), not this frame's extras.
void ToastsDrawing(bool frame, bool)
{
    experience::SetHUDReady(frame);
    rewards::SetReady(RewardsShown());
}

void ToastsBeforeLoad()
{
    rewards::Clear();
}
}
