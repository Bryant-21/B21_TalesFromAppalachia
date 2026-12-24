#include "pch.h"
#include "ScaleformMenu.h"
#include "RaidRewards.h"
#include "HudProvider/Provider.h"
#include "LegendaryBox.h"
#include <RE/F/FlatScreenModel.h>
#include <RE/I/Interface3D.h>
#include <RE/N/NiCloningProcess.h>
#include <Scaleform/G/GFx_Viewport.h>

#include <atomic>
#include <cmath>
#include <format>
#include <mutex>
#include <string_view>
#include <utility>

namespace b21tfa::raid_rewards {
namespace {
using Value = Scaleform::GFx::Value;
constexpr auto kMenu = "B21_TFARaidRewardsMenu";
constexpr auto kMovie = "Interface/B21/TalesFromAppalachia/Raids/universalrewardsmenu.swf";
constexpr auto kControllerEditorID = "B21_TFA_RaidController";
constexpr auto kControllerScript = "B21:B21_TFA_RaidController";
constexpr auto kClosedFunction = "OnRaidRewardsClosed";
constexpr std::size_t kMaxRows = 64;

// Reward type codes the menu picks its icons by.
enum class Icon : std::uint32_t {
    kWeapon = 5,
    kArmor = 7,
    kAmmo = 9,
    kComponents = 11,
    kChems = 15,
    kRecipe = 16,
    kCaps = 17,
};

struct DisplayRow {
    std::string name;
    std::uint32_t count{};
    std::uint32_t icon{};
    std::int32_t value{};
    float weight{};
    std::uint32_t formID{};
    RE::BSTSmartPointer<RE::ExtraDataList> extra;
};

struct Report {
    std::string title;
    std::vector<DisplayRow> rows;
    std::uint32_t xp{};
    std::uint32_t caps{};
    std::uint32_t scrip{};
};

std::mutex reportMutex;
Report report;
std::atomic_uint32_t generation{GetTickCount()};
std::atomic_bool pending{false};
std::atomic<RE::TESQuest*> controller{nullptr};

Icon IconFor(const RE::TESForm& form)
{
    if (form.GetFormID() == 0x0000000F) return Icon::kCaps;
    switch (form.GetFormType()) {
    case RE::ENUM_FORM_ID::kWEAP: return Icon::kWeapon;
    case RE::ENUM_FORM_ID::kARMO: return Icon::kArmor;
    case RE::ENUM_FORM_ID::kAMMO: return Icon::kAmmo;
    case RE::ENUM_FORM_ID::kALCH: return Icon::kChems;
    case RE::ENUM_FORM_ID::kBOOK: return Icon::kRecipe;
    default: return Icon::kComponents;
    }
}

DisplayRow Describe(const Row& row)
{
    DisplayRow display{row.name, static_cast<std::uint32_t>(row.count), static_cast<std::uint32_t>(Icon::kComponents)};
    auto* form = RE::TESForm::GetFormByID(row.formID);
    if (!form) return display;
    display.formID = row.formID;
    display.icon = static_cast<std::uint32_t>(IconFor(*form));
    if (display.name.empty()) display.name = std::string(RE::TESFullName::GetFullName(*form));
    if (const auto* value = form->As<RE::TESValueForm>()) display.value = value->GetFormValue();
    if (const auto* weight = form->As<RE::TESWeightForm>()) display.weight = weight->GetFormWeight();
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (auto* inventory = player ? player->inventoryList : nullptr) {
        RE::BSAutoReadLock lock{inventory->rwLock};
        for (const auto& item : inventory->data) {
            if (item.object != form) continue;
            for (auto* stack = item.stackData.get(); stack; stack = stack->nextStack.get()) {
                const auto* name = item.GetDisplayFullName(stack->extra.get());
                if (stack->count && name && display.name == name) {
                    display.extra = stack->extra;
                    return display;
                }
            }
        }
    }
    return display;
}

std::optional<double> Number(const Value& object, const char* member)
{
    Value value;
    if (!object.GetMember(member, &value)) return std::nullopt;
    if (value.IsInt()) return value.GetInt();
    if (value.IsUInt()) return value.GetUInt();
    if (value.IsNumber() && std::isfinite(value.GetNumber())) return value.GetNumber();
    return std::nullopt;
}

std::optional<RE::NiPoint2> PreviewPosition(Scaleform::GFx::Movie& movie, double x, double y)
{
    const auto frame = movie.GetVisibleFrameRect();
    Scaleform::GFx::Viewport viewport{};
    movie.GetViewport(&viewport);
    const double width = frame.x2 - frame.x1, height = frame.y2 - frame.y1;
    if (width <= 0 || height <= 0 || viewport.width <= 0 || viewport.height <= 0 ||
        viewport.bufferWidth <= 0 || viewport.bufferHeight <= 0) return std::nullopt;
    const auto screenX = (viewport.left + (x - frame.x1) * viewport.width / width) / viewport.bufferWidth;
    const auto screenY = (viewport.top + (y - frame.y1) * viewport.height / height) / viewport.bufferHeight;
    if (!std::isfinite(screenX) || !std::isfinite(screenY) || screenX < 0 || screenX > 1 || screenY < 0 || screenY > 1)
        return std::nullopt;
    return RE::NiPoint2{static_cast<float>(screenX), static_cast<float>(screenY)};
}

RE::TESQuest* Controller()
{
    if (auto* quest = controller.load()) return quest;
    auto* quest = RE::TESForm::GetFormByEditorID<RE::TESQuest>(kControllerEditorID);
    if (quest) controller = quest;
    return quest;
}

void DispatchClosed()
{
    auto* game = RE::GameVM::GetSingleton();
    const auto vm = game ? game->GetVM() : nullptr;
    auto* quest = Controller();
    if (!vm || !quest) {
        spdlog::warn("Raid rewards: controller quest unavailable; {} not dispatched", kClosedFunction);
        return;
    }
    auto& handles = vm->GetObjectHandlePolicy();
    const auto handle = handles.GetHandleForObject(RE::BSScript::GetVMTypeID<RE::TESQuest>(), quest);
    if (handle == handles.EmptyHandle()) {
        spdlog::warn("Raid rewards: controller quest has no VM handle; {} not dispatched", kClosedFunction);
        return;
    }
    const RE::BSTThreadScrapFunction<bool(RE::BSScrapArray<RE::BSScript::Variable>&)> arguments{
        [](RE::BSScrapArray<RE::BSScript::Variable>& out) {
            out = RE::BSScrapArray<RE::BSScript::Variable>{};
            return true;
        }};
    if (!vm->DispatchMethodCall(handle, kControllerScript, kClosedFunction, arguments,
            RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor>{}))
        spdlog::warn("Raid rewards: {} rejected; is {} attached to the controller quest?", kClosedFunction, kControllerScript);
}

// Idempotent: every close path (input, failed load, menu teardown) funnels here.
void NotifyClosed()
{
    if (!pending.exchange(false)) return;
    const auto epoch = generation.load();
    F4SE::GetTaskInterface()->AddTask([epoch] {
        if (epoch == generation) DispatchClosed();
    });
}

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
        if (!CreateRenderer() || !manager || !b21tfa::scaleformmenu::Load(*manager, *this, kMovie)) {
            spdlog::error("Raid rewards: converted movie unavailable ({})", kMovie);
            Close();
            NotifyClosed();
        }
    }

    ~Menu() override
    {
        preview_.Close();
        if (renderer_) { renderer_->Disable(); renderer_->Release(); }
        NotifyClosed();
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
        if (delivered_ && !previewShown_ && !snapshot_.rows.empty())
            spdlog::warn("Raid rewards: no item model was shown: {}", previewMissing_);
        preview_.Close();
        if (renderer_) renderer_->Disable();
        if (menuObj.IsObject()) menuObj.SetMember("BGSCodeObj", Value());
        RE::IMenu::OnRemovedFromMenuStack();
        NotifyClosed();
    }

    void PreDisplay() override { preview_.Display(); }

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
        case RE::BS_BUTTON_CODE::kUp:
        case RE::BS_BUTTON_CODE::kW:
        case RE::BS_BUTTON_CODE::kDPAD_Up: action = "Up"; break;
        case RE::BS_BUTTON_CODE::kDown:
        case RE::BS_BUTTON_CODE::kS:
        case RE::BS_BUTTON_CODE::kDPAD_Down: action = "Down"; break;
        default: return;
        }
        Value argument(action);
        if (!menuObj.Invoke("Navigate", nullptr, &argument, 1)) Close();
    }

    void AdvanceMovie(float delta, std::uint64_t time) override
    {
        RE::IMenu::AdvanceMovie(delta, time);
        if (!menuObj.IsObject() && !BindMovie() && ++bindAttempts_ == 3) {
            spdlog::error("Raid rewards: movie root did not expose its bridge");
            Close();
            return;
        }
        if (menuObj.IsObject() && !delivered_) Deliver();
        if (delivered_) UpdatePreview();
    }

private:
    bool CreateRenderer()
    {
        auto* flat = RE::FlatScreenModel::GetSingleton();
        auto* source = flat ? RE::Interface3D::Renderer::GetByName(flat->customRendererName) : nullptr;
        if (!source || !source->screenAttachedElementRoot) return false;
        RE::NiCloningProcess cloning{};
        cloning.copyType = RE::NiCloningProcess::CopyType::kCopyExact;
        cloning.scale = {1, 1, 1};
        RE::NiPointer<RE::NiObject> screen{source->screenAttachedElementRoot->CreateClone(cloning)};
        source->screenAttachedElementRoot->ProcessClone(cloning);
        if (!screen) return false;
        renderer_ = RE::Interface3D::Renderer::Create(kMenu, depthPriority, 0, true);
        if (!renderer_) return false;
        renderer_->MainScreen_SetBackgroundMode(RE::Interface3D::BackgroundMode::kLive);
        renderer_->MainScreen_SetScreenAttached3D(static_cast<RE::NiAVObject*>(screen.get()));
        renderer_->MainScreen_RegisterGeometryRequiringFullViewport(static_cast<RE::NiAVObject*>(screen.get()));
        renderer_->MainScreen_SetPostAA(true);
        renderer_->Offscreen_SetRenderTargetSize(RE::Interface3D::OffscreenMenuSize::kFullFrame);
        renderer_->Offscreen_SetDisplayMode(RE::Interface3D::ScreenMode::kScreenAttached,
            source->screenGeomName.c_str(), source->screenMaterialName.c_str());
        renderer_->Offscreen_SetPostEffect(RE::Interface3D::PostEffect::kNone);
        renderer_->Enable(true);
        // Screen-space movies render after every Interface3D layer, hiding even higher-depth models.
        customRendererName = kMenu;
        menuFlags.set(RE::UI_MENU_FLAGS::kCustomRendering);
        return true;
    }

    void UpdatePreview()
    {
        Value state;
        if (!menuObj.Invoke("B21GetPreview", &state) || !state.IsObject()) { preview_.Close(); return; }
        const auto index = Number(state, "index"), x = Number(state, "x"), y = Number(state, "y");
        if (!index || *index < 0 || *index >= snapshot_.rows.size() || std::floor(*index) != *index || !x || !y) {
            preview_.Close();
            return;
        }
        const auto position = PreviewPosition(*uiMovie, *x, *y);
        const auto& row = snapshot_.rows[static_cast<std::size_t>(*index)];
        auto* item = RE::TESForm::GetFormByID<RE::TESBoundObject>(row.formID);
        if (!position || !item) {
            previewMissing_ = item ? std::format("position {:.0f}, {:.0f} is off the screen", *x, *y)
                                   : std::format("{:08X} is no item form", row.formID);
            preview_.Close();
            return;
        }
        // Above the opaque menu backing, with a name distinct from the paused reward HUD renderer.
        // Legendary boxes show smaller, as FO76's reward fanfare does.
        if (!preview_.Show(item, row.extra.get(), position->x, position->y, "B21_TFARaidRewardPreview", RE::UI_DEPTH_PRIORITY::kPauseMenu,
                           legendarybox::Tier(item) > 0 ? 0.16F : 0.30F, true))
            previewMissing_ = std::format("the model of {:08X} did not load", row.formID);
        else if (!std::exchange(previewShown_, true))
            spdlog::info("Raid rewards: item model {:08X} shown at {:.2f}, {:.2f}", row.formID, position->x, position->y);
    }

    bool BindMovie()
    {
        if (!uiMovie) return false;
        for (const auto* root : {"root1", "root"}) {
            Value candidate;
            if (!uiMovie->GetVariable(&candidate, root) || !candidate.IsObject() ||
                !candidate.HasMember("B21SetData") || !candidate.HasMember("Navigate") ||
                !candidate.HasMember("B21GetPreview") ||
                !candidate.HasMember("RaidRewardsVersion")) continue;
            Value code, callback;
            uiMovie->CreateObject(&code);
            uiMovie->CreateFunction(&callback, this);
            code.SetMember("RaidRewardsAction", callback);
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
        Value data, rewards;
        uiMovie->CreateObject(&data);
        uiMovie->CreateArray(&rewards);
        for (const auto& row : snapshot_.rows) {
            Value reward, card, weight, value;
            uiMovie->CreateObject(&reward);
            uiMovie->CreateArray(&card);
            uiMovie->CreateObject(&weight);
            weight.SetMember("text", Value("$wt"));
            weight.SetMember("value", Value(static_cast<double>(row.weight)));
            card.PushBack(weight);
            uiMovie->CreateObject(&value);
            value.SetMember("text", Value("$val"));
            value.SetMember("value", Value(static_cast<double>(row.value)));
            card.PushBack(value);
            reward.SetMember("name", Value(row.name.c_str()));
            reward.SetMember("count", Value(row.count));
            reward.SetMember("iconIndex", Value(row.icon));
            reward.SetMember("card", card);
            rewards.PushBack(reward);
        }
        data.SetMember("title", Value(snapshot_.title.c_str()));
        data.SetMember("xp", Value(snapshot_.xp));
        data.SetMember("caps", Value(snapshot_.caps));
        data.SetMember("scrip", Value(snapshot_.scrip));
        data.SetMember("rewards", rewards);
        Value accepted;
        if (menuObj.Invoke("B21SetData", &accepted, &data, 1) && accepted.IsBoolean() && accepted.GetBoolean()) {
            delivered_ = true;
            spdlog::info("Raid rewards: delivered {} item rows", snapshot_.rows.size());
        } else if (++deliverAttempts_ == 3) {
            spdlog::error("Raid rewards: movie rejected reward data");
            Close();
        }
    }

    Report snapshot_;
    fusionhudprovider::ItemPreview preview_;
    RE::Interface3D::Renderer* renderer_{};
    unsigned bindAttempts_{};
    unsigned deliverAttempts_{};
    bool delivered_{};
    std::string previewMissing_{"the movie reported no item"};
    bool previewShown_{};
};
}

bool Show(std::string title, std::vector<Row> items, int xp, int caps, int scrip)
{
    if (title.size() > 128 || items.size() > kMaxRows || xp < 0 || caps < 0 || scrip < 0) return false;
    for (const auto& item : items) {
        if (item.count <= 0 || item.name.size() > 128 || (item.name.empty() && item.formID == 0)) return false;
    }
    if (pending.exchange(true)) return false;
    const auto epoch = generation.load();
    F4SE::GetTaskInterface()->AddTask([epoch, title = std::move(title), items = std::move(items), xp, caps, scrip] {
        if (epoch != generation) return;
        Report next{title, {}, static_cast<std::uint32_t>(xp), static_cast<std::uint32_t>(caps), static_cast<std::uint32_t>(scrip)};
        next.rows.reserve(items.size());
        for (const auto& item : items) next.rows.push_back(Describe(item));
        { std::lock_guard lock(reportMutex); report = std::move(next); }
        auto* queue = RE::UIMessageQueue::GetSingleton();
        if (queue) queue->AddMessage(kMenu, RE::UI_MESSAGE_TYPE::kShow);
        else NotifyClosed();
    });
    return true;
}

void SetController(RE::TESQuest* quest)
{
    controller = quest;
}

void Install()
{
    if (auto* ui = RE::UI::GetSingleton()) ui->RegisterMenu(kMenu, Menu::Create);
}

void BeforeLoad()
{
    ++generation;
    pending = false;
    Close();
    std::lock_guard lock(reportMutex);
    report = {};
}
}
