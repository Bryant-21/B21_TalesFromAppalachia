#include "pch.h"
#include "PetProgression.h"
#include "Pets.h"
#include "ScaleformMenu.h"
#include <RE/B/BSResourceNiBinaryStream.h>
#include <atomic>
#include <mutex>

namespace b21tfa::pets::progression {
namespace {
using Value = Scaleform::GFx::Value;
constexpr auto kMenu = "B21_TFAPetProgression";
constexpr auto kMovie = "Interface/B21/TalesFromAppalachia/Pets/petprogressiontrackmenu.swf";
std::atomic_bool available{};
std::mutex mutex;
nlohmann::json report;
std::uint64_t revision{};

Value Convert(Scaleform::GFx::Movie& movie, const nlohmann::json& input)
{
    Value value;
    if (input.is_object()) {
        movie.CreateObject(&value);
        for (const auto& [key, child] : input.items()) value.SetMember(key.c_str(), Convert(movie, child));
    } else if (input.is_array()) {
        movie.CreateArray(&value);
        for (const auto& child : input) value.PushBack(Convert(movie, child));
    } else if (input.is_string()) value = Value(input.get_ref<const std::string&>().c_str());
    else if (input.is_boolean()) value = Value(input.get<bool>());
    else if (input.is_number()) value = Value(input.get<double>());
    return value;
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
        { std::lock_guard lock(mutex); data_ = report; revision_ = revision; }
        auto* manager = RE::BSScaleformManager::GetSingleton();
        if (!available || !manager || !scaleformmenu::Load(*manager, *this, kMovie)) Fail();
    }
    static RE::IMenu* Create(const RE::UIMessage&) { return new Menu(); }
    bool ShouldHandleEvent(const RE::InputEvent*) override
    { return inputEventHandlingEnabled && OnStack() && IsMenuDisplayEnabled(); }
    void Call(const Params& args) override
    {
        if (args.argCount && args.args[0].IsString() && std::string_view(args.args[0].GetString()) == "close") Close();
        else if (args.argCount && args.args[0].IsString() && std::string_view(args.args[0].GetString()) == "unavailable") Fail();
        else if (ready_ && args.argCount == 3 && args.args[0].IsString() &&
            std::string_view(args.args[0].GetString()) == "claim" &&
            (args.args[1].IsUInt() || args.args[1].IsInt() || args.args[1].IsNumber()) && args.args[2].IsString()) {
            const double species = args.args[1].IsUInt() ? args.args[1].GetUInt() : args.args[1].IsInt() ? args.args[1].GetInt() : args.args[1].GetNumber();
            if (species >= 0 && species < 4 && species == static_cast<unsigned>(species))
                pets::Request("claim", static_cast<unsigned>(species), args.args[2].GetString());
        }
    }
    void OnRemovedFromMenuStack() override
    {
        if (menuObj.IsObject()) menuObj.SetMember("BGSCodeObj", Value());
        RE::IMenu::OnRemovedFromMenuStack();
    }
    void AdvanceMovie(float delta, std::uint64_t time) override
    {
        RE::IMenu::AdvanceMovie(delta, time);
        if (!uiMovie) return;
        if (ready_) {
            std::lock_guard lock(mutex);
            if (revision_ != revision) {
                auto data = Convert(*uiMovie, report);
                if (!menuObj.Invoke("B21RefreshData", nullptr, &data, 1)) { Fail(); return; }
                revision_ = revision;
            }
            return;
        }
        if (delivered_) {
            Value ready;
            ready_ = menuObj.GetMember("BoardReady", &ready) && ready.IsBoolean() && ready.GetBoolean();
            if (!ready_ && ++attempts_ >= 120) Fail();
            return;
        }
        for (const auto* path : {"root1", "root"}) {
            Value root, version;
            if (!uiMovie->GetVariable(&root, path) || !root.IsObject() ||
                !root.HasMember("B21SetData") || !root.HasMember("B21RefreshData") || !root.HasMember("Navigate") ||
                !root.GetMember("PetProgressionVersion", &version)) continue;
            if (!(version.IsUInt() && version.GetUInt() == 2) && !(version.IsInt() && version.GetInt() == 2)) continue;
            Value code, callback;
            uiMovie->CreateObject(&code);
            uiMovie->CreateFunction(&callback, this);
            code.SetMember("PetProgressionAction", callback);
            if (!root.SetMember("BGSCodeObj", code)) continue;
            menuObj = root;
            auto data = Convert(*uiMovie, data_);
            delivered_ = menuObj.Invoke("B21SetData", nullptr, &data, 1);
            attempts_ = 0;
            if (!delivered_) Fail();
            return;
        }
        if (++attempts_ >= 3) Fail();
    }
    void OnButtonEvent(const RE::ButtonEvent* event) override
    {
        if (!event || !event->QJustPressed()) return;
        const char* action{};
        switch (event->GetBSButtonCode()) {
        case RE::BS_BUTTON_CODE::kEscape:
        case RE::BS_BUTTON_CODE::kTab:
        case RE::BS_BUTTON_CODE::kBButton: Close(); return;
        case RE::BS_BUTTON_CODE::kEnter:
        case RE::BS_BUTTON_CODE::kAButton: action = "Accept"; break;
        case RE::BS_BUTTON_CODE::kLeft:
        case RE::BS_BUTTON_CODE::kDPAD_Left: action = "Left"; break;
        case RE::BS_BUTTON_CODE::kRight:
        case RE::BS_BUTTON_CODE::kDPAD_Right: action = "Right"; break;
        case RE::BS_BUTTON_CODE::kUp:
        case RE::BS_BUTTON_CODE::kDPAD_Up: action = "Up"; break;
        case RE::BS_BUTTON_CODE::kDown:
        case RE::BS_BUTTON_CODE::kDPAD_Down: action = "Down"; break;
        case RE::BS_BUTTON_CODE::kZ:
        case RE::BS_BUTTON_CODE::kLShoulder: action = "Previous"; break;
        case RE::BS_BUTTON_CODE::kC:
        case RE::BS_BUTTON_CODE::kRShoulder: action = "Next"; break;
        default: return;
        }
        Value argument(action);
        if (menuObj.IsObject()) menuObj.Invoke("Navigate", nullptr, &argument, 1);
    }
private:
    void Fail()
    {
        available = false;
        spdlog::warn("pets: progression board failed to load; hiding progression");
        Close();
    }
    nlohmann::json data_;
    unsigned attempts_{};
    std::uint64_t revision_{};
    bool delivered_{};
    bool ready_{};
};
}

bool Available() { return available; }
void Close()
{ if (auto* queue = RE::UIMessageQueue::GetSingleton()) queue->AddMessage(kMenu, RE::UI_MESSAGE_TYPE::kHide); }
void Open(nlohmann::json data)
{
    if (!available) return;
    Update(std::move(data));
    if (auto* queue = RE::UIMessageQueue::GetSingleton()) queue->AddMessage(kMenu, RE::UI_MESSAGE_TYPE::kShow);
}
void Update(nlohmann::json data)
{
    std::lock_guard lock(mutex); report = std::move(data); ++revision;
}
void Install(const nlohmann::json& catalog)
{
    available = false;
    if (!catalog.value("available", false) || catalog.value("version", 0) != 2 ||
        catalog.value("menu", std::string{}) != kMovie || !catalog.contains("tracks") || catalog["tracks"].empty()) return;
    bool hasMovie{};
    if (!catalog.contains("files") || catalog["files"].empty()) return;
    for (const auto& file : catalog["files"]) {
        const auto path = file.value("path", std::string{});
        if (!path.starts_with("Interface/B21/TalesFromAppalachia/Pets/") || path.find("..") != std::string::npos || !path.ends_with(".swf")) return;
        RE::BSResourceNiBinaryStream stream(path.c_str());
        std::array<char, 8> header{};
        if (!stream || !stream.read(header.data(), header.size()) || header[1] != 'W' || header[2] != 'S' ||
            (header[0] != 'F' && header[0] != 'C' && header[0] != 'Z')) {
            spdlog::warn("pets: progression dependency missing or invalid: {}", path);
            return;
        }
        hasMovie |= path == kMovie;
    }
    auto* ui = RE::UI::GetSingleton();
    if (!hasMovie || !ui) return;
    ui->RegisterMenu(kMenu, Menu::Create);
    available = true;
}
}
