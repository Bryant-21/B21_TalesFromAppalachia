#include "pch.h"
#include "HotkeyCatalog.h"
#include "ScaleformMenu.h"
#include "CasinoMenu.h"
#include "HudOverlayRules.h"
#include "ScaleformTranslations.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <mutex>

namespace b21tfa::casino::menu {
namespace {
using Value = Scaleform::GFx::Value;
constexpr auto kName = "B21_TFACasinoMenu";
std::mutex mutex;
Frame frame;
Action handler{};
std::mutex resultMutex;
ResultFrame resultFrame;
std::uint64_t shownSequence{};
float resultAge{};
bool resultActive{}, resultWidget{};

bool Integer(const Value& value, std::uint32_t& result)
{
    const auto number = value.IsNumber() ? value.GetNumber() : value.IsUInt() ? value.GetUInt() :
        value.IsInt() ? value.GetInt() : -1.0;
    if (!std::isfinite(number) || number < 0 || number > UINT32_MAX || std::floor(number) != number) return false;
    result = static_cast<std::uint32_t>(number);
    return true;
}

bool Token(const Value& object, const char* name, std::uint64_t& result)
{
    Value member;
    if (!object.IsObject() || !object.GetMember(name, &member) || !member.IsString()) return false;
    const std::string_view token{member.GetString()};
    const auto parsed = std::from_chars(token.data(), token.data() + token.size(), result);
    return parsed.ec == std::errc{} && parsed.ptr == token.data() + token.size();
}

class Menu final : public RE::IMenu {
public:
    Menu()
    {
        { std::lock_guard lock(mutex); generation_ = frame.generation; }
        menuName = kName;
        menuFlags.set(RE::UI_MENU_FLAGS::kPausesGame, RE::UI_MENU_FLAGS::kUsesCursor,
            RE::UI_MENU_FLAGS::kUsesMenuContext, RE::UI_MENU_FLAGS::kModal, RE::UI_MENU_FLAGS::kRequiresUpdate);
        inputContext = RE::UserEvents::INPUT_CONTEXT_ID::kBasicMenuNav;
        depthPriority = RE::UI_DEPTH_PRIORITY::kGameMessage;
        auto* manager = RE::BSScaleformManager::GetSingleton();
        if (!manager || !b21tfa::scaleformmenu::Load(*manager, *this, "Interface/B21/TalesFromAppalachia/Casino/casinomenu.swf")) Hide();
        else Bind();
    }
    static RE::IMenu* Create(const RE::UIMessage&) { return new Menu(); }
    bool ShouldHandleEvent(const RE::InputEvent*) override
    {
        return inputEventHandlingEnabled && OnStack() && IsMenuDisplayEnabled();
    }
    void Call(const Params& args) override
    {
        if (!handler || args.argCount != 2 || !args.args[0].IsString() || !args.args[1].IsObject()) return;
        std::uint64_t generation{}, revision{};
        if (!Token(args.args[1], "generation", generation) || !Token(args.args[1], "revision", revision)) return;
        Value member;
        std::uint32_t game{UINT32_MAX}, bet{UINT32_MAX};
        if (args.args[1].GetMember("casinoGameType", &member) && !Integer(member, game)) return;
        if (args.args[1].GetMember("chosenBet", &member) && !Integer(member, bet)) return;
        F4SE::GetTaskInterface()->AddTask([generation, revision, game, bet,
            event = std::string(args.args[0].GetString())] { handler(generation, revision, event, game, bet); });
    }
    void OnRemovedFromMenuStack() override
    {
        if (menuObj.IsObject()) menuObj.SetMember("BGSCodeObj", Value());
        const auto generation = generation_;
        if (handler) F4SE::GetTaskInterface()->AddTask([generation] { handler(generation, 0, "closed", UINT32_MAX, UINT32_MAX); });
        RE::IMenu::OnRemovedFromMenuStack();
    }
    void OnButtonEvent(const RE::ButtonEvent* event) override
    {
        if (!menuObj.IsObject() || !event || !event->QJustPressed()) return;
        const char* action{};
        if (hotkeys::Matches(*event, "CasinoX")) action = "XButton";
        else switch (event->GetBSButtonCode()) {
        case RE::BS_BUTTON_CODE::kUp: case RE::BS_BUTTON_CODE::kW: case RE::BS_BUTTON_CODE::kDPAD_Up: action = "Up"; break;
        case RE::BS_BUTTON_CODE::kDown: case RE::BS_BUTTON_CODE::kS: case RE::BS_BUTTON_CODE::kDPAD_Down: action = "Down"; break;
        case RE::BS_BUTTON_CODE::kLeft: case RE::BS_BUTTON_CODE::kA: case RE::BS_BUTTON_CODE::kDPAD_Left: action = "Left"; break;
        case RE::BS_BUTTON_CODE::kRight: case RE::BS_BUTTON_CODE::kD: case RE::BS_BUTTON_CODE::kDPAD_Right: action = "Right"; break;
        case RE::BS_BUTTON_CODE::kEnter: case RE::BS_BUTTON_CODE::kE: case RE::BS_BUTTON_CODE::kAButton: action = "Accept"; break;
        case RE::BS_BUTTON_CODE::kEscape: case RE::BS_BUTTON_CODE::kTab: case RE::BS_BUTTON_CODE::kBButton: action = "Cancel"; break;
        default: return;
        }
        Value arguments[]{Value(action), Value(true)};
        if (!menuObj.Invoke("ProcessUserEvent", nullptr, arguments, 2)) Hide();
    }
    void AdvanceMovie(float delta, std::uint64_t time) override
    {
        RE::IMenu::AdvanceMovie(delta, time);
        if (!menuObj.IsObject() && !Bind()) {
            if (++bindAttempts_ == 3) Hide();
            return;
        }
        Frame next;
        { std::lock_guard lock(mutex); next = frame; }
        if (!uiMovie || next.generation != generation_ || next.revision == revision_) return;
        Value data;
        uiMovie->CreateObject(&data);
        const auto generation = std::to_string(next.generation);
        const auto revision = std::to_string(next.revision);
        data.SetMember("generation", Value(generation.c_str()));
        data.SetMember("revision", Value(revision.c_str()));
        data.SetMember("casinoGameType", Value(next.game));
        data.SetMember("availableChips", Value(next.balance));
        data.SetMember("possiblePayout", Value(next.possiblePayout));
        Value arguments[]{data, Value(false)};
        if (menuObj.Invoke("B21SetData", nullptr, arguments, 2)) revision_ = next.revision;
        else Hide();
    }
private:
    bool Bind()
    {
        if (!uiMovie) return false;
        for (const auto* root : {"root1", "root"}) {
            Value value;
            if (!uiMovie->GetVariable(&value, root) || !value.IsObject() ||
                !value.HasMember("B21SetData") || !value.HasMember("B21CasinoBridgeVersion")) continue;
            Value code, callback;
            uiMovie->CreateObject(&code);
            uiMovie->CreateFunction(&callback, this);
            code.SetMember("CasinoAction", callback);
            if (!value.SetMember("BGSCodeObj", code)) continue;
            menuObj = value;
            static constexpr hotkeys::HintKey kHintKeys[]{{"R", "Xenon_X", "CasinoX"}};
            hotkeys::SendHintKeys(*uiMovie, menuObj, kHintKeys);
            RefreshPlatform();
            return true;
        }
        return false;
    }
    std::uint64_t generation_{}, revision_{};
    unsigned bindAttempts_{};
};

}

void Register(Action action)
{
    handler = action;
    if (auto* ui = RE::UI::GetSingleton()) {
        ui->RegisterMenu(kName, Menu::Create);
    }
}
void Show() { if (auto* queue = RE::UIMessageQueue::GetSingleton()) queue->AddMessage(kName, RE::UI_MESSAGE_TYPE::kShow); }
void Hide() { if (auto* queue = RE::UIMessageQueue::GetSingleton()) queue->AddMessage(kName, RE::UI_MESSAGE_TYPE::kHide); }
void Publish(Frame next) { std::lock_guard lock(mutex); frame = next; }
void ShowResult(ResultFrame next, bool hudWidget)
{
    std::lock_guard lock(resultMutex);
    next.sequence = resultFrame.sequence + 1;
    resultFrame = next;
    resultWidget = hudWidget;
    resultActive = true;
}
void HideResults()
{
    std::lock_guard lock(resultMutex);
    resultActive = false;
}
HUDResult AdvanceHUD(float delta, bool gameplay)
{
    namespace hud = fusionui::screens::hud;
    std::lock_guard lock(resultMutex);
    if (!resultActive) return {};
    if (shownSequence != resultFrame.sequence) {
        shownSequence = resultFrame.sequence;
        resultAge = 0;
    } else if (gameplay) {
        resultAge += std::clamp(delta, 0.0F, 0.1F);
    }
    HUDResult result;
    const bool won = resultFrame.payout > 0;
    if (resultWidget) {
        if (resultAge >= hud::kCasinoLife) resultActive = false;
        const auto text = [](const char* key, const char* english) { return translations::TranslateOr(key, english); };
        hud::CasinoResult view{.game = resultFrame.game == 2 ? hud::CasinoResult::Game::Dice : hud::CasinoResult::Game::Roulette,
            .verdict = won ? text("$WINNER", "WINNER") : text("$TRYAGAIN", "TRY AGAIN"),
            .number = static_cast<int>(resultFrame.winningNumber),
            .bet = hudoverlays::Format(text("$CASINO_YOUR_BET:", "YOUR BET: {1}"), hudoverlays::CasinoBet(resultFrame.game, resultFrame.bet, text)),
            .age = resultAge};
        if (resultFrame.game == 0) {
            view.color = hudoverlays::RouletteColor(resultFrame.winningColor);
            constexpr std::array<std::pair<const char*, const char*>, 3> kColors{{
                {"$CASINO_COLOR_RED", "RED"}, {"$CASINO_COLOR_BLACK", "BLACK"}, {"$CASINO_COLOR_GREEN", "GREEN"}}};
            if (resultFrame.winningColor < kColors.size())
                view.colorName = text(kColors[resultFrame.winningColor].first, kColors[resultFrame.winningColor].second);
        }
        result.widget = std::move(view);
    } else {
        if (resultAge >= hud::kFanfareLife) resultActive = false;
        result.fanfare = hud::CasinoFanfare{hudoverlays::FanfareKind(resultFrame.game, won), resultAge};
    }
    return result;
}
}
