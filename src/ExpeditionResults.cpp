#include "pch.h"
#include "ScaleformMenu.h"
#include "ExpeditionResults.h"

#include <algorithm>
#include <atomic>
#include <mutex>
#include <ranges>
#include <string_view>
#include <vector>

namespace b21tfa::expeditionresults {
namespace {
using Value = Scaleform::GFx::Value;
constexpr auto kMenu = "B21_TFAExpeditionResultsMenu";
constexpr auto kScript = "B21:B21_TFA_ExpeditionResultsNative";

struct Report {
    std::string expedition;
    std::vector<std::string> optionalLabels;
    std::vector<std::int32_t> optionalStates;
    std::int32_t xp{};
    std::int32_t stamps{};
};

std::mutex reportMutex;
Report report;
std::atomic_uint32_t generation{GetTickCount()};

void Close()
{
    if (auto* queue = RE::UIMessageQueue::GetSingleton()) queue->AddMessage(kMenu, RE::UI_MESSAGE_TYPE::kHide);
}

class Menu final : public RE::IMenu {
public:
    Menu()
    {
        menuName = kMenu;
        menuFlags.set(RE::UI_MENU_FLAGS::kPausesGame, RE::UI_MENU_FLAGS::kUsesCursor,
            RE::UI_MENU_FLAGS::kUsesMenuContext, RE::UI_MENU_FLAGS::kModal, RE::UI_MENU_FLAGS::kRequiresUpdate);
        inputContext = RE::UserEvents::INPUT_CONTEXT_ID::kBasicMenuNav;
        depthPriority = RE::UI_DEPTH_PRIORITY::kGameMessage;
        { std::lock_guard lock(reportMutex); snapshot_ = report; }
        auto* manager = RE::BSScaleformManager::GetSingleton();
        if (!manager || !b21tfa::scaleformmenu::Load(*manager, *this,
                "Interface/B21/TalesFromAppalachia/Expeditions/expeditionspostmatchmenu.swf")) {
            spdlog::error("Expedition results: converted movie unavailable");
            Close();
        }
    }

    static RE::IMenu* Create(const RE::UIMessage&) { return new Menu(); }

    bool ShouldHandleEvent(const RE::InputEvent*) override
    {
        return inputEventHandlingEnabled && OnStack() && IsMenuDisplayEnabled();
    }

    void Call(const Params& args) override
    {
        if (args.argCount == 1 && args.args[0].IsString() && std::string_view(args.args[0].GetString()) == "close") Close();
    }

    void OnRemovedFromMenuStack() override
    {
        if (menuObj.IsObject()) menuObj.SetMember("BGSCodeObj", Value());
        RE::IMenu::OnRemovedFromMenuStack();
    }

    void OnButtonEvent(const RE::ButtonEvent* event) override
    {
        if (!menuObj.IsObject() || !event || !event->QJustPressed()) return;
        const char* action{};
        switch (event->GetBSButtonCode()) {
        case RE::BS_BUTTON_CODE::kEnter:
        case RE::BS_BUTTON_CODE::kE:
        case RE::BS_BUTTON_CODE::kAButton: action = "Accept"; break;
        case RE::BS_BUTTON_CODE::kEscape:
        case RE::BS_BUTTON_CODE::kTab:
        case RE::BS_BUTTON_CODE::kBButton: action = "Cancel"; break;
        default: return;
        }
        Value argument(action);
        if (!menuObj.Invoke("Navigate", nullptr, &argument, 1)) Close();
    }

    void AdvanceMovie(float delta, std::uint64_t time) override
    {
        RE::IMenu::AdvanceMovie(delta, time);
        if (!menuObj.IsObject() && !BindMovie() && ++bindAttempts_ == 3) {
            spdlog::error("Expedition results: movie root did not expose its bridge");
            Close();
            return;
        }
        if (menuObj.IsObject() && !delivered_) Deliver();
    }

private:
    bool BindMovie()
    {
        if (!uiMovie) return false;
        for (const auto* root : {"root1", "root"}) {
            Value candidate;
            if (!uiMovie->GetVariable(&candidate, root) || !candidate.IsObject() ||
                !candidate.HasMember("B21SetData") || !candidate.HasMember("Navigate") ||
                !candidate.HasMember("ExpeditionResultsVersion")) continue;
            Value code, callback;
            uiMovie->CreateObject(&code);
            uiMovie->CreateFunction(&callback, this);
            code.SetMember("ExpeditionResultsAction", callback);
            if (!candidate.SetMember("BGSCodeObj", code)) continue;
            candidate.SetMember("NativeInput", Value(true));
            menuObj = candidate;
            RefreshPlatform();
            return true;
        }
        return false;
    }

    void Deliver()
    {
        Value data, objectives, rewards;
        uiMovie->CreateObject(&data);
        uiMovie->CreateArray(&objectives);
        uiMovie->CreateArray(&rewards);
        for (std::size_t i = 0; i < snapshot_.optionalStates.size(); ++i) {
            Value objective;
            uiMovie->CreateObject(&objective);
            objective.SetMember("name", Value(snapshot_.optionalLabels[i].c_str()));
            objective.SetMember("complete", Value(snapshot_.optionalStates[i] != 0));
            objectives.PushBack(objective);
        }
        Value xp;
        uiMovie->CreateObject(&xp);
        xp.SetMember("name", Value("$XP"));
        xp.SetMember("count", Value(static_cast<unsigned>(snapshot_.xp)));
        xp.SetMember("type", Value(1U));
        xp.SetMember("special", Value(false));
        rewards.PushBack(xp);
        Value stamp;
        uiMovie->CreateObject(&stamp);
        stamp.SetMember("name", Value("Stamps"));
        stamp.SetMember("count", Value(static_cast<unsigned>(snapshot_.stamps)));
        stamp.SetMember("type", Value(3U));
        stamp.SetMember("special", Value(false));
        rewards.PushBack(stamp);
        data.SetMember("expeditionName", Value(snapshot_.expedition.c_str()));
        data.SetMember("objectives", objectives);
        data.SetMember("rewards", rewards);
        if (menuObj.Invoke("B21SetData", nullptr, &data, 1)) delivered_ = true;
        else {
            spdlog::error("Expedition results: movie rejected completion data");
            Close();
        }
    }

    Report snapshot_;
    unsigned bindAttempts_{};
    bool delivered_{};
};

void ShowResults(std::monostate, std::string expedition, std::vector<std::string> optionalLabels,
    std::vector<std::int32_t> optionalStates, std::int32_t xp, std::int32_t stamps)
{
    if (expedition.empty() || expedition.size() > 128 || optionalLabels.size() != 3 ||
        optionalStates.size() != optionalLabels.size() || xp <= 0 || stamps <= 0 ||
        std::ranges::any_of(optionalLabels, [](const auto& label) { return label.empty() || label.size() > 128; }) ||
        std::ranges::any_of(optionalStates, [](auto state) { return state != 0 && state != 1; })) return;
    const auto epoch = generation.load();
    F4SE::GetTaskInterface()->AddTask([epoch, next = Report{std::move(expedition), std::move(optionalLabels),
                                            std::move(optionalStates), xp, stamps}] {
        if (epoch != generation) return;
        { std::lock_guard lock(reportMutex); report = std::move(next); }
        if (auto* queue = RE::UIMessageQueue::GetSingleton()) queue->AddMessage(kMenu, RE::UI_MESSAGE_TYPE::kShow);
    });
}

bool Bind(RE::BSScript::IVirtualMachine* vm)
{
    vm->BindNativeMethod(kScript, "ShowResults", ShowResults);
    return true;
}
}

bool RegisterPapyrus()
{
    auto* papyrus = F4SE::GetPapyrusInterface();
    return papyrus && papyrus->Register(Bind);
}

void Install()
{
    if (auto* ui = RE::UI::GetSingleton()) ui->RegisterMenu(kMenu, Menu::Create);
}

void BeforeLoad()
{
    ++generation;
    Close();
    std::lock_guard lock(reportMutex);
    report = {};
}
}
