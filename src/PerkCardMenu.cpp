#include "pch.h"
#include "HotkeyCatalog.h"
#include "ScaleformMenu.h"
#include "PerkCardMenu.h"
#include "LegendaryPerks.h"
#include "ScaleformTranslations.h"

#include <cmath>

namespace b21tfa::perkcards::menu {
namespace {
using Value = Scaleform::GFx::Value;
using Json = nlohmann::json;

Value MovieValue(Scaleform::GFx::Movie& movie, const Json& json)
{
    Value value;
    if (json.is_object()) {
        movie.CreateObject(&value);
        for (const auto& [key, member] : json.items()) value.SetMember(key.c_str(), MovieValue(movie, member));
    } else if (json.is_array()) {
        movie.CreateArray(&value);
        for (const auto& member : json) value.PushBack(MovieValue(movie, member));
    } else if (json.is_string()) value = Value(json.get_ref<const std::string&>().c_str());
    else if (json.is_boolean()) value = Value(json.get<bool>());
    else if (json.is_number()) value = Value(json.get<double>());
    else value = nullptr;
    return value;
}

std::optional<Json> Intent(const Value& source)
{
    Json payload = Json::object();
    for (const auto* key : {"generation", "revision"}) {
        Value value;
        if (!source.GetMember(key, &value) || !value.IsString()) return std::nullopt;
        const std::string token(value.GetString());
        if (token.empty() || token.size() > 20 || token.find_first_not_of("0123456789") != std::string::npos)
            return std::nullopt;
        payload[key] = token;
    }
    for (const auto* key : {"uniqueID", "rankUpID", "consumeID", "basePerkID", "SPECIALToLevel",
             "SPECIALToDeduct", "SPECIALToAdd", "itemServerHandleID", "count"}) {
        Value value;
        if (!source.GetMember(key, &value)) continue;
        if (value.GetType() == Value::ValueType::kNull || value.IsUndefined()) { payload[key] = nullptr; continue; }
        const double number = value.IsUInt() ? value.GetUInt() : value.IsInt() ? value.GetInt() :
            value.IsNumber() ? value.GetNumber() : -1;
        if (!std::isfinite(number) || number < 0 || number > UINT32_MAX || std::floor(number) != number)
            return std::nullopt;
        payload[key] = static_cast<std::uint32_t>(number);
    }
    return payload;
}

class Menu final : public RE::IMenu {
public:
    Menu() : generation_(Begin())
    {
        menuName = kName;
        menuFlags.set(RE::UI_MENU_FLAGS::kPausesGame, RE::UI_MENU_FLAGS::kUsesCursor,
            RE::UI_MENU_FLAGS::kUsesMenuContext, RE::UI_MENU_FLAGS::kModal, RE::UI_MENU_FLAGS::kRequiresUpdate);
        inputContext = RE::UserEvents::INPUT_CONTEXT_ID::kBasicMenuNav;
        depthPriority = RE::UI_DEPTH_PRIORITY::kButtonBarSupressingMenu;
        auto* manager = RE::BSScaleformManager::GetSingleton();
        b21tfa::translations::Load();
        if (!generation_ || !manager || !b21tfa::scaleformmenu::Load(*manager, *this,
                "Interface/B21/TalesFromAppalachia/PerkCards/perksmenu.swf")) {
            spdlog::error("perk cards: menu unavailable; requires an enabled loaded player, catalog and converted movie");
            RestoreChart();
            Close();
            return;
        }
        Bind();
    }

    static RE::IMenu* Create(const RE::UIMessage&) { return new Menu(); }

    bool ShouldHandleEvent(const RE::InputEvent*) override
    {
        return inputEventHandlingEnabled && OnStack() && IsMenuDisplayEnabled();
    }

    RE::UI_MESSAGE_RESULTS ProcessMessage(RE::UIMessage& message) override
    {
        if (message.type == RE::UI_MESSAGE_TYPE::kUpdateController) {
            sequence_ = 0;
            return RE::UI_MESSAGE_RESULTS::kHandled;
        }
        return RE::IMenu::ProcessMessage(message);
    }

    void OnButtonEvent(const RE::ButtonEvent* event) override
    {
        if (!event || !inputEventHandlingEnabled || (!event->QJustPressed() && !event->QReleased())) return;
        if (!inputSeen_) {
            inputSeen_ = true;
            spdlog::info("perk cards: native input received: {}", event->QRawUserEvent().c_str());
        }
        const char* action{};
        bool promptOnly{};
        constexpr std::pair<const char*, const char*> kHotkeys[]{{"PerkRankUp", "RankUp"}, {"PerkPick", "PickAPerk"},
            {"PerkInspect", "Inspect"}, {"PerkShare", "Share"}, {"PerkOpenPack", "OpenPerksCardPack"}, {"PerkStart", "Start"},
            {"PerkLeftTrigger", "LTrigger"}, {"PerkBoost", "Boost"}};
        for (const auto& [id, name] : kHotkeys)
            if (hotkeys::Matches(*event, id)) { action = name; break; }
        if (!action) switch (event->GetBSButtonCode()) {
        case RE::BS_BUTTON_CODE::kUp:
        case RE::BS_BUTTON_CODE::kDPAD_Up: action = "Up"; promptOnly = true; break;
        case RE::BS_BUTTON_CODE::kDown:
        case RE::BS_BUTTON_CODE::kDPAD_Down: action = "Down"; promptOnly = true; break;
        case RE::BS_BUTTON_CODE::kLeft:
        case RE::BS_BUTTON_CODE::kDPAD_Left: action = "Left"; promptOnly = true; break;
        case RE::BS_BUTTON_CODE::kRight:
        case RE::BS_BUTTON_CODE::kDPAD_Right: action = "Right"; promptOnly = true; break;
        case RE::BS_BUTTON_CODE::kEnter:
        case RE::BS_BUTTON_CODE::kAButton: action = "Accept"; break;
        case RE::BS_BUTTON_CODE::kTab:
        case RE::BS_BUTTON_CODE::kEscape:
        case RE::BS_BUTTON_CODE::kBButton: action = "Cancel"; promptOnly = true; break;
        case RE::BS_BUTTON_CODE::kZ:
        case RE::BS_BUTTON_CODE::kLShoulder: action = "FilterPrev"; break;
        case RE::BS_BUTTON_CODE::kC:
        case RE::BS_BUTTON_CODE::kRShoulder: action = "FilterNext"; break;
        case RE::BS_BUTTON_CODE::kSpace: action = "Accept"; break;
        default: break;
        }
        if (promptOnly) {
            Value active;
            if (!menuObj.IsObject() || !menuObj.GetMember("B21PromptActive", &active) ||
                    !active.IsBoolean() || !active.GetBoolean()) action = nullptr;
        }
        if (!action) { RE::IMenu::OnButtonEvent(event); return; }
        if (menuObj.IsObject()) {
            Value args[]{Value(action), Value(event->QJustPressed())};
            menuObj.Invoke("B21ProcessUserEvent", nullptr, args, 2);
        }
    }

    void Call(const Params& args) override
    {
        if (args.argCount != 2 || !args.args[0].IsString() || !args.args[1].IsObject()) return;
        const std::string action(args.args[0].GetString());
        if (!callbackSeen_) {
            callbackSeen_ = true;
            spdlog::info("perk cards: movie callback received: {}", action);
        }
        if (action == "CloseMenu") { Close(); return; }
        if (closing_) return;
        if (action == "QueryOpenCardPack") {
            queryPending_ = true;
            return;
        }
        if (action == "OpenLegendaryPerks") {
            if (legendary::Available()) {
                Close();
                RE::UIMessageQueue::GetSingleton()->AddMessage("B21LegendaryPerksMenu", RE::UI_MESSAGE_TYPE::kShow);
            }
            return;
        }
        if (action == "GlobalFunc::playMenuSound") {
            Value sound;
            if (args.args[1].GetMember("soundID", &sound) && sound.IsString()) {
                const std::string_view name(sound.GetString());
                if (!name.empty() && name.size() <= 128) {
                    RE::UIUtils::PlayMenuSound(name.data());
                    if (name.starts_with("UIPerkMenuCardsPack"))
                        spdlog::info("perk cards: pack sound requested {}", name);
                }
            }
            return;
        }
        const auto payload = Intent(args.args[1]).value_or(Json::object());
        const auto epoch = generation_;
        F4SE::GetTaskInterface()->AddTask([epoch, action, payload] { Dispatch(epoch, action, payload); });
    }

    void AdvanceMovie(float delta, std::uint64_t time) override
    {
        RE::IMenu::AdvanceMovie(delta, time);
        if (closing_ || !generation_) return;
        if (!menuObj.IsObject() && !Bind()) {
            if (++bindAttempts_ == 3) {
                spdlog::error("perk cards: converted B21SetData root did not initialize");
                RestoreChart();
                Close();
            }
            return;
        }
        const auto color = RE::HUDMenuUtils::GetGameplayHUDColor();
        const auto channel = [](float value) {
            return static_cast<std::uint32_t>(std::clamp(value, 0.0f, 1.0f) * 255.0f + 0.5f);
        };
        const auto tint = channel(color.r) << 16 | channel(color.g) << 8 | channel(color.b);
        if (tint != tint_) {
            Value argument(tint);
            if (menuObj.Invoke("B21SetHUDColor", nullptr, &argument, 1)) tint_ = tint;
        }
        auto sequence = sequence_;
        auto coins = coins_;
        const bool gamepad = scaleformmenu::GamepadInUse();
        const auto frame = Frame(generation_, sequence, coins);
        if (frame) {
            Value args[]{MovieValue(*uiMovie, *frame), Value(gamepad)};
            Value applied;
            if (!menuObj.Invoke("B21SetData", &applied, args, 2) || !applied.IsBoolean() || !applied.GetBoolean()) {
                Value error;
                menuObj.GetMember("B21LastError", &error);
                spdlog::error("perk cards: B21SetData did not complete: {}",
                    error.IsString() ? error.GetString() : "no ActionScript result");
                RestoreChart();
                Close();
                return;
            }
            if (!sequence_) spdlog::info("perk cards: first frame delivered; editable={}",
                (*frame)["perks"]["allowEditsToCardsAndDecks"].get<bool>());
            sequence_ = sequence;
            coins_ = coins;
        }
        if (sequence_) promptButtons_.Show(*uiMovie, menuObj, gamepad, gamepad, frame.has_value(),
            {"ButtonHintBar_mc", "FloatingButtonHintBar_mc", "QuantityModal_mc"});
        if (sequence_ && queryPending_) {
            queryPending_ = false;
            Value answer(CanOpenPack(generation_));
            if (!menuObj.Invoke("B21QueryOpenCardPack", nullptr, &answer, 1)) Close();
        }
    }

    void OnRemovedFromMenuStack() override
    {
        End(generation_);
        if (menuObj.IsObject()) menuObj.SetMember("BGSCodeObj", Value());
        RE::IMenu::OnRemovedFromMenuStack();
    }

private:
    void Close()
    {
        closing_ = true;
        End(generation_);
        Hide();
    }

    bool Bind()
    {
        if (!uiMovie) return false;
        for (const auto* path : {"root1", "root"}) {
            Value root, version;
            if (!uiMovie->GetVariable(&root, path) || !root.IsObject() || !root.HasMember("B21SetData")) continue;
            if (!root.GetMember("B21BridgeVersion", &version)) continue;
            const auto bridgeVersion = version.IsUInt() ? version.GetUInt() : version.IsInt() ? version.GetInt() :
                version.IsNumber() ? version.GetNumber() : 0;
            if (bridgeVersion != 2) continue;
            Value code, callback;
            uiMovie->CreateObject(&code);
            uiMovie->CreateFunction(&callback, this);
            code.SetMember("PerkCardEvent", callback);
            if (!root.SetMember("BGSCodeObj", code)) continue;
            menuObj = root;
            static constexpr hotkeys::HintKey kHintKeys[]{{"R", "Xenon_X", "PerkRankUp"}, {"Q", "Xenon_L3", "PerkPick"},
                {"X", "Xenon_R3", "PerkInspect"}, {"T", "Xenon_Y", "PerkShare"}, {"V", "Xenon_Select", "PerkOpenPack"},
                {"F", "Xenon_Start", "PerkStart"}, {"M", "Xenon_L2", "PerkLeftTrigger"}, {"G", "Xenon_R2", "PerkBoost"}};
            hotkeys::SendHintKeys(*uiMovie, menuObj, kHintKeys);
            spdlog::info("perk cards: movie connected at {}", path);
            return true;
        }
        return false;
    }

    std::uint64_t generation_{}, sequence_{};
    std::uint32_t coins_{};
    unsigned bindAttempts_{};
    std::uint32_t tint_{UINT32_MAX};
    scaleformmenu::PromptButtons promptButtons_;
    bool inputSeen_{}, callbackSeen_{}, closing_{}, queryPending_{};
};
}

void Register()
{
    if (auto* ui = RE::UI::GetSingleton()) {
        ui->RegisterMenu(kName, Menu::Create);
        RegisterRoute();
    }
}

void Hide()
{
    if (auto* queue = RE::UIMessageQueue::GetSingleton()) queue->AddMessage(kName, RE::UI_MESSAGE_TYPE::kHide);
}
}
