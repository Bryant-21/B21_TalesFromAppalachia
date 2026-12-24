#include "pch.h"
#include "HudProvider/Adapters.h"
#include "CampSession.h"
#include "Diseases.h"
#include "DiseasesRules.h"
#include "FormLookup.h"
#include "GameplayInput.h"
#include "HotkeyCatalog.h"
#include "LegendaryPerks.h"
#include "MenuRefs.h"
#include "PipboyQuestCategories.h"
#include "PipboyTabs76/core/EffectIcon.h"
#include "ScaleformTranslations.h"
#include "SurvivalTent.h"
#include "fusionhud/Provider.h"
#include "fusionframework/Task.h"
#include "fusionframework/InputHandlers.h"

#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

// Tales' data in Fusion HUD's Pip-Boy: FO76 quest categories, FO76 effect keyword icons,
// disease timers, the C.A.M.P. / Survival Tent / item lock hints, and the perk chart's Legendary Perks hint.
namespace b21tfa::fusionhudprovider {
namespace {
namespace core = pipboytabs::core;

// Index order MUST match core::EffectKeyword.
constexpr std::array<unsigned, core::kEffectKeywordCount> kEffectKeywordIDs{
    0x033AF2, 0x001EAE, 0x001EAF, 0x001EB1, 0x4FA7C3, 0x4FA7C4, 0x4F87FF, 0x50CBBB,
};
std::array<const RE::BGSKeyword*, core::kEffectKeywordCount> effectKeywords{};

// The strings handed to Fusion HUD stay alive until the same callback runs again.
std::vector<std::pair<std::string, std::string>> timers;
struct Hint {
    std::string id, key, label;
    bool enabled{};
    std::uint32_t flags{}, keyboard{}, gamepad{};
    float hold{};
};
std::vector<Hint> hints;
std::mutex hintMutex;
}

void PipboyInstall()
{
    pipboyquests::Load();
    for (std::size_t i = 0; i < effectKeywords.size(); ++i)
        effectKeywords[i] = forms::LookupForm<RE::BGSKeyword>(kEffectKeywordIDs[i], "SeventySix.esm");
}

void PipboyQuest(const void* opaque, FUSIONHUD_PipboyQuest* out)
{
    const auto* quest = static_cast<const RE::TESQuest*>(opaque);
    if (const auto category = quest ? pipboyquests::Claimed(quest->formID) : std::nullopt)
        fusionhud::Claim(out, FUSIONHUD_PIPBOY_QUEST_CATEGORY, &FUSIONHUD_PipboyQuest::category, *category);
}

void SpellIcon(const void* opaque, FUSIONHUD_SpellIcon* out)
{
    const auto* keywords = opaque ? static_cast<const RE::TESForm*>(opaque)->As<RE::BGSKeywordForm>() : nullptr;
    if (!keywords) return;
    std::uint32_t mask = 0;
    for (std::size_t i = 0; i < effectKeywords.size(); ++i)
        if (effectKeywords[i] && keywords->HasKeywordID(effectKeywords[i]->formID)) mask |= 1u << i;
    if (const auto icon = core::MatchEffectIcon(core::kSpelFormType, mask))
        fusionhud::Claim(out, FUSIONHUD_SPELL_ICON, &FUSIONHUD_SpellIcon::icon, *icon);
}

// FO76's EFFECTS tab shows how long each disease has left.
void EffectTimers(FUSIONHUD_EffectTimerSink* sink)
{
    timers.clear();
    for (const auto& status : diseases::Timers())
        if (status.remaining > 0) timers.emplace_back(status.name, diseases::FormatRemaining(status.remaining));
    for (const auto& [name, remaining] : timers) {
        const FUSIONHUD_EffectTimer row{sizeof(FUSIONHUD_EffectTimer), name.c_str(), remaining.c_str()};
        sink->add(sink->host, &row);
    }
}

void PipboyHotkeys(FUSIONHUD_PipboyHotkeySink* sink)
{
    static const auto tent = translations::Translate("$B21_TFA_SurvivalTent");
    static const auto legendaryLabel = translations::Translate("$B21_TFA_LegendaryPerks");
    constexpr auto kStat = FUSIONHUD_HOTKEY_STAT | FUSIONHUD_HOTKEY_AFTER_CLOSE;
    std::vector<Hint> rows{
        {"camp", hotkeys::Name("CampPipboy"), "C.A.M.P.", true, kStat, hotkeys::ButtonCode("CampPipboy"), hotkeys::ButtonCode("CampPipboyPad")},
        {"tent", hotkeys::Name("TentPipboy"), tent, survivaltent::Available(), kStat, hotkeys::ButtonCode("TentPipboy"),
         hotkeys::ButtonCode("TentPipboyPad")},
        // Fusion HUD's perk chart, not the Pip-Boy (its held L3 there doubled Quick-Boy's L3); the perk cards have their
        // own LEGENDARY PERKS button. The keyboard key is LegendaryPerks' own input handler.
        {"legendary", hotkeys::Name("LegendaryPerks"), legendaryLabel, legendary::Available(), FUSIONHUD_HOTKEY_PERKCHART, 0,
         hotkeys::ButtonCode("LegendaryPerksPad"), 1.0F},
    };
    std::lock_guard lock(hintMutex);
    hints = std::move(rows);
    for (const auto& hint : hints) {
        const FUSIONHUD_PipboyHotkey row{sizeof(FUSIONHUD_PipboyHotkey), hint.id.c_str(), hint.key.c_str(), hint.label.c_str(), hint.enabled,
                                         hint.flags, hint.keyboard, hint.gamepad, hint.hold};
        sink->add(sink->host, &row);
    }
}

// Fusion HUD calls back once no menu is open, but the closing Pip-Boy gives movement and fighting back a few
// frames later; until then gameplayinput::Available() refuses and the placement would silently not open.
std::atomic<void (*)()> openWhenPlayable{};
std::atomic<std::chrono::steady_clock::time_point> openDeadline{};

void OpenWhenPlayable(void (*open)())
{
    static std::once_flag ticking;
    std::call_once(ticking, [] {
        fusionframework::task::Every(std::chrono::milliseconds(16), [] { return openWhenPlayable.load() != nullptr; }, [] {
            auto* open = openWhenPlayable.load();
            if (!open) return;
            if (gameplayinput::Available()) {
                openWhenPlayable = nullptr;
                open();
            } else if (std::chrono::steady_clock::now() > openDeadline.load()) {
                openWhenPlayable = nullptr;
                spdlog::warn("Pip-Boy hotkey: gameplay input stayed unavailable; placement not opened");
            }
        });
    });
    openDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(4);
    openWhenPlayable = open;
}

void PipboyHotkey(const char* id)
{
    if (!id) return;
    if (!std::strcmp(id, "camp")) OpenWhenPlayable([] { session::Open(); });
    else if (!std::strcmp(id, "tent")) OpenWhenPlayable([] { survivaltent::Open(); });
    else if (!std::strcmp(id, "legendary")) legendary::OpenFromPerkChart("Fusion HUD's perk chart hint");
}

namespace {
// Fusion HUD's Pip-Boy hotkey focus: the STAT page, with no modal or pausing menu over the Pip-Boy.
bool StatPageFocused()
{
    const auto* ui = RE::UI::GetSingleton();
    const auto pipboy = menurefs::Get<RE::PipboyMenu>();
    if (!ui || !pipboy || !pipboy->OnStack() || pipboy->disableInputCounter != 0 || pipboy->showingModalMessage || pipboy->pipboyHiddenByAnotherMenu)
        return false;
    Scaleform::GFx::Value page;
    if (!pipboy->dataObj.IsObject() || !pipboy->dataObj.GetMember("CurrentPage", &page) || !page.IsNumber() || page.GetNumber() != 0.0)
        return false;
    RE::BSAutoReadLock lock{RE::UI::GetMenuMapRWLock()};
    for (const auto& [name, entry] : ui->menuMap) {
        const auto& menu = entry.menu;
        if (!menu || !menu->OnStack() || name == RE::PipboyMenu::MENU_NAME || name == "HUDMenu" || name == "ButtonBarMenu" || name == "CursorMenu")
            continue;
        if (menu->menuFlags.any(RE::UI_MENU_FLAGS::kPausesGame, RE::UI_MENU_FLAGS::kModal, RE::UI_MENU_FLAGS::kUsesMenuContext,
                                RE::UI_MENU_FLAGS::kInventoryItemMenu))
            return false;
    }
    return true;
}

class StatKeys final : public RE::BSInputEventUser {
public:
    bool ShouldHandleEvent(const RE::InputEvent* event) override
    {
        return event && event->eventType == RE::INPUT_EVENT_TYPE::kButton;
    }
    void OnButtonEvent(const RE::ButtonEvent* event) override
    {
        if (!event || event->disabled || !event->QJustPressed()) return;
        const bool camp = hotkeys::Matches(*event, "CampPipboy");
        if (!camp && !hotkeys::Matches(*event, "TentPipboy")) return;
        F4SE::GetTaskInterface()->AddUITask([camp] {
            auto* queue = RE::UIMessageQueue::GetSingleton();
            if (!queue || !StatPageFocused() || (!camp && !survivaltent::Available())) return;
            queue->AddMessage(RE::PipboyMenu::MENU_NAME, RE::UI_MESSAGE_TYPE::kHide);
            PipboyHotkey(camp ? "camp" : "tent");
        });
    }
};
}

void PipboyHotkeysWithoutHud()
{
    static StatKeys keys;
    static bool installed{};
    auto* controls = RE::MenuControls::GetSingleton();
    if (installed || !controls || !F4SE::GetTaskInterface()) return;
    fusionframework::input::Register(&keys);
    installed = true;
    spdlog::info("Pip-Boy hotkeys: no Fusion HUD; Tales listens for its C.A.M.P. and Survival Tent keys on the STAT page");
}

}
