#include "pch.h"
#include "HotkeyCatalog.h"
#include "FormLookup.h"
#include "ScaleformMenu.h"
#include "PunchCardMenu.h"
#include "PerkCardMenu.h"
#include "PerkCards.h"
#include "ScaleformTranslations.h"
#include "UiText.h"

#include <format>
#include <cmath>
#include <algorithm>
#include <array>

namespace b21tfa::perkcards::punchcards {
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
    for (const auto* key : {"id", "strength", "perception", "endurance", "charisma", "intelligence", "agility", "luck"}) {
        Value value;
        if (!source.GetMember(key, &value)) continue;
        const double number = value.IsUInt() ? value.GetUInt() : value.IsInt() ? value.GetInt() :
            value.IsNumber() ? value.GetNumber() : -1;
        if (!std::isfinite(number) || number < 0 || number > UINT32_MAX || std::floor(number) != number)
            return std::nullopt;
        payload[key] = static_cast<std::uint32_t>(number);
    }
    Value name;
    if (source.GetMember("name", &name)) {
        if (!name.IsString() || std::char_traits<char>::length(name.GetString()) > 160) return std::nullopt;
        payload["name"] = name.GetString();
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
        translations::Load();
        auto* manager = RE::BSScaleformManager::GetSingleton();
        if (!generation_ || !manager || !b21tfa::scaleformmenu::Load(*manager, *this,
                "Interface/B21/TalesFromAppalachia/SpecialBuilds/specialbuildsmenu.swf")) {
            spdlog::error("punch cards: menu unavailable; requires the converted SpecialBuilds bundle and active perk cards");
            Close();
        } else Bind();
    }

    static RE::IMenu* Create(const RE::UIMessage&) { return new Menu(); }

    bool ShouldHandleEvent(const RE::InputEvent*) override
    {
        return !closing_ && inputEventHandlingEnabled && OnStack() && IsMenuDisplayEnabled();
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
        if (!event || closing_ || !inputEventHandlingEnabled) return;
        const char* action{};
        switch (event->GetBSButtonCode()) {
        case RE::BS_BUTTON_CODE::kEnter:
        case RE::BS_BUTTON_CODE::kAButton: action = "Accept"; break;
        case RE::BS_BUTTON_CODE::kSpace: if (!textEntry_) action = "Accept"; break;
        case RE::BS_BUTTON_CODE::kTab:
        case RE::BS_BUTTON_CODE::kEscape:
        case RE::BS_BUTTON_CODE::kBButton: action = "Cancel"; break;
        default: break;
        }
        if (!textEntry_ && !action) {
            switch (event->GetBSButtonCode()) {
            case RE::BS_BUTTON_CODE::kUp:
            case RE::BS_BUTTON_CODE::kDPAD_Up: action = "Up"; break;
            case RE::BS_BUTTON_CODE::kDown:
            case RE::BS_BUTTON_CODE::kDPAD_Down: action = "Down"; break;
            case RE::BS_BUTTON_CODE::kLeft:
            case RE::BS_BUTTON_CODE::kDPAD_Left: action = "Left"; break;
            case RE::BS_BUTTON_CODE::kRight:
            case RE::BS_BUTTON_CODE::kDPAD_Right: action = "Right"; break;
            default:
                if (hotkeys::Matches(*event, "PunchCardX")) action = "XButton";
                else if (hotkeys::Matches(*event, "PunchCardY")) action = "YButton";
                break;
            }
        }
        if (!action) {
            if (!textEntry_) RE::IMenu::OnButtonEvent(event);
            return;
        }
        if (event->QReleased() && menuObj.IsObject()) {
            Value value(action);
            menuObj.Invoke("B21Input", nullptr, &value, 1);
        }
    }

    void Call(const Params& args) override
    {
        if (closing_ || args.argCount != 2 || !args.args[0].IsString() || !args.args[1].IsObject()) return;
        const std::string action(args.args[0].GetString());
        const auto& source = args.args[1];
        if (action == "SpecialBuilds::CloseMenu") { Close(); return; }
        if (action == "SpecialBuilds::EditActivePerks") {
            Close();
            ShowMenu();
            return;
        }
        if (action == "B21TextEntry") {
            Value enabled;
            if (source.GetMember("enabled", &enabled) && enabled.IsBoolean()) SetTextEntry(enabled.GetBoolean());
            return;
        }
        if (action == "GlobalFunc::playMenuSound") {
            Value sound;
            if (source.GetMember("soundID", &sound) && sound.IsString()) {
                const std::string_view name(sound.GetString());
                if (!name.empty() && name.size() <= 128) RE::UIUtils::PlayMenuSound(name.data());
            }
            return;
        }
        const auto payload = Intent(source);
        if (!payload) return;
        const auto epoch = generation_;
        F4SE::GetTaskInterface()->AddTask([epoch, action, payload = *payload] { Dispatch(epoch, action, payload); });
    }

    void AdvanceMovie(float delta, std::uint64_t time) override
    {
        RE::IMenu::AdvanceMovie(delta, time);
        if (closing_ || !generation_) return;
        if (!menuObj.IsObject() && !Bind()) {
            if (++bindAttempts_ >= 3) { spdlog::error("punch cards: converted root did not initialize"); Close(); }
            return;
        }
        auto sequence = sequence_;
        const bool gamepad = scaleformmenu::GamepadInUse();
        const auto frame = Frame(generation_, sequence);
        if (frame) {
            Value args[]{MovieValue(*uiMovie, *frame), Value(gamepad)};
            Value applied;
            if (!menuObj.Invoke("B21SetData", &applied, args, 2) || !applied.IsBoolean() || !applied.GetBoolean()) {
                Value error;
                menuObj.GetMember("B21LastError", &error);
                spdlog::error("punch cards: frame rejected: {}", error.IsString() ? error.GetString() : "no AS3 result");
                Close();
                return;
            }
            if (!sequence_) spdlog::info("punch cards: first frame delivered; total allocation budget={}", (*frame)["totalPoints"].get<unsigned>());
            sequence_ = sequence;
        }
        if (sequence_ && promptButtons_.Show(*uiMovie, menuObj, gamepad, gamepad, frame.has_value(),
                {"ButtonHintBar_mc", "EditSpecialModal_mc.Internal_mc.ButtonHintBar_mc"})) {
            // The points editor shows one d-pad hint on a controller and a left and a right key on the keyboard.
            Value editor;
            const Value prompts(scaleformmenu::GamepadPrompts(gamepad));
            if (menuObj.GetMember("EditSpecialModal_mc", &editor) && editor.IsObject())
                editor.Invoke("B21SetPlatform", nullptr, &prompts, 1);
        }
    }

    void OnRemovedFromMenuStack() override
    {
        SetTextEntry(false);
        menu::End(generation_);
        if (menuObj.IsObject()) menuObj.SetMember("BGSCodeObj", Value());
        RE::IMenu::OnRemovedFromMenuStack();
    }

private:
    void SetTextEntry(bool enabled)
    {
        if (textEntry_ == enabled) return;
        if (auto* controls = RE::ControlMap::GetSingleton()) controls->SetTextEntryMode(enabled);
        textEntry_ = enabled;
    }

    void Close()
    {
        closing_ = true;
        SetTextEntry(false);
        menu::End(generation_);
        Hide();
    }

    bool Bind()
    {
        if (!uiMovie) return false;
        for (const auto* path : {"root1.SpecialBuildsMenu_mc", "root.SpecialBuildsMenu_mc"}) {
            Value root, version;
            if (!uiMovie->GetVariable(&root, path) || !root.IsObject() || !root.HasMember("B21SetData") ||
                !root.GetMember("B21BridgeVersion", &version)) continue;
            const auto number = version.IsUInt() ? version.GetUInt() : version.IsInt() ? version.GetInt() :
                version.IsNumber() ? version.GetNumber() : 0;
            if (number != 2) continue;
            Value code, callback;
            uiMovie->CreateObject(&code);
            uiMovie->CreateFunction(&callback, this);
            code.SetMember("PunchCardEvent", callback);
            if (!root.SetMember("BGSCodeObj", code)) continue;
            menuObj = root;
            static constexpr hotkeys::HintKey kHintKeys[]{{"R", "Xenon_X", "PunchCardX"}, {"T", "Xenon_Y", "PunchCardY"}};
            hotkeys::SendHintKeys(*uiMovie, menuObj, kHintKeys);
            spdlog::info("punch cards: movie connected at {}", path);
            return true;
        }
        return false;
    }

    std::uint64_t generation_{}, sequence_{};
    unsigned bindAttempts_{};
    scaleformmenu::PromptButtons promptButtons_;
    bool closing_{}, textEntry_{};
};

class ActivateSink final : public RE::BSTEventSink<RE::TESActivateEvent> {
public:
    RE::BSEventNotifyControl ProcessEvent(const RE::TESActivateEvent& event,
        RE::BSTEventSource<RE::TESActivateEvent>*) override
    {
        auto* reference = event.objectActivated.get();
        if (event.actionRef.get() != RE::PlayerCharacter::GetSingleton() || !reference) return RE::BSEventNotifyControl::kContinue;
        auto* data = RE::TESDataHandler::GetSingleton();
        auto* base = reference->GetObjectReference();
        if (!data || !base || std::ranges::none_of(std::array{0x5F26C3u, 0x7808BBu, 0x847822u}, [base](auto id) {
                return base == b21tfa::forms::LookupForm<RE::TESObjectACTI>(id, "SeventySix.esm");
            }))
            return RE::BSEventNotifyControl::kContinue;
        F4SE::GetTaskInterface()->AddTask([] {
            auto* player = RE::PlayerCharacter::GetSingleton();
            if (!player || !Available()) return;
            auto* data = RE::TESDataHandler::GetSingleton();
            const auto* requirement = data ? b21tfa::forms::LookupForm<RE::TESGlobal>(0x5F26C5, "SeventySix.esm") : nullptr;
            if (requirement && player->GetLevel() < requirement->value) {
                const auto message = i18n::Format("You must be level {} to use the Punch Card Machine.",
                    static_cast<unsigned>(requirement->value));
                RE::SendHUDMessage::ShowHUDMessage(message.c_str(), nullptr, true, false);
                return;
            }
            if (auto* queue = RE::UIMessageQueue::GetSingleton()) queue->AddMessage(kName, RE::UI_MESSAGE_TYPE::kShow);
        });
        return RE::BSEventNotifyControl::kContinue;
    }
};
}

void Register()
{
    if (auto* ui = RE::UI::GetSingleton()) ui->RegisterMenu(kName, Menu::Create);
    static ActivateSink sink;
    if (auto* source = RE::TESActivateEvent::GetEventSource()) source->RegisterSink(&sink);
}

void Hide()
{
    if (auto* queue = RE::UIMessageQueue::GetSingleton()) queue->AddMessage(kName, RE::UI_MESSAGE_TYPE::kHide);
}
}
