#include "pch.h"
#include "MenuRefs.h"
#include "PerkCardMenu.h"
#include "PerkCards.h"
#include "PerkCardPlayer.h"

#include "fusionframework/PerkSystem.h"

namespace b21tfa::perkcards::menu {
namespace {
constexpr const char* kChart = "LevelUpMenu";

bool OwnsChart()
{
    const auto* owner = fusionframework::perksystem::ChartOwner();
    return owner && std::string_view(owner) == kPerkSystem;
}

class ChartRoute final : public RE::BSTEventSink<RE::MenuOpenCloseEvent> {
public:
    RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent& event,
        RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
    {
        if (event.menuName == kChart) {
            if (event.opening) {
                auto* ui = RE::UI::GetSingleton();
                auto chart = ui ? menurefs::Get(kChart) : nullptr;
                if (!chart_ && chart && OwnsChart() && ShowMenu()) {
                    chart_ = chart;
                    visible_ = chart_->menuCanBeVisible;
                    inputEnabled_ = chart_->inputEventHandlingEnabled;
                    // Keep FO4's menu alive for its input-context/camera cleanup on close.
                    chart_->menuCanBeVisible = false;
                    chart_->inputEventHandlingEnabled = false;
                    spdlog::info("perk cards: LevelUpMenu routed to the card movie");
                }
            } else if (chart_) {
                Restore();
                Hide();
            }
        } else if (event.menuName == kName && !event.opening && chart_) {
            Restore();
            if (auto* queue = RE::UIMessageQueue::GetSingleton())
                queue->AddMessage(kChart, RE::UI_MESSAGE_TYPE::kHide);
        }
        return RE::BSEventNotifyControl::kContinue;
    }

    void Restore()
    {
        if (!chart_) return;
        chart_->menuCanBeVisible = visible_;
        chart_->inputEventHandlingEnabled = inputEnabled_;
        chart_ = nullptr;
    }

private:
    menurefs::Ref<RE::IMenu> chart_;
    bool visible_{}, inputEnabled_{};
};

ChartRoute route;
}

void RegisterRoute()
{
    if (auto* ui = RE::UI::GetSingleton()) {
        ui->RegisterSink<RE::MenuOpenCloseEvent>(&route);
        spdlog::info("perk cards: LevelUpMenu routing registered");
    }
}

void RestoreChart()
{
    route.Restore();
}
}
