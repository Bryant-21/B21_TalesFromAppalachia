#include "pch.h"
#include "HotkeyCatalog.h"
#include "MenuRefs.h"
#include "WorkbenchModes.h"
#include "WorkbenchModesRules.h"
#include "GameIDs.h"
#include "ScaleformTranslations.h"

#include <RE/W/WorkbenchMenuBase.h>
#include "fusionframework/Hooks.h"
#include "fusionframework/Task.h"
#include "fusionframework/InputHandlers.h"

#include <atomic>
#include <chrono>
#include <cstring>
#include <optional>
#include <utility>
#include <vector>

namespace b21tfa::workbenchmodes {
namespace {
using Value = Scaleform::GFx::Value;
constexpr auto kCookingMenu = "CookingMenu";
constexpr auto kExamineMenu = "ExamineMenu";
constexpr auto kConfirmMenu = "ExamineConfirmMenu";

using ShowFn = void (*)(RE::TESObjectREFR*);
using RequiredFn = bool (*)(RE::TESObjectREFR*);
using ValidFn = bool (*)(RE::ExamineMenu*, const RE::BGSInventoryItem&, std::uint32_t);
using FilterFn = void (*)(RE::ExamineMenu*);
using DestroyFn = void* (*)(RE::IMenu*, std::uint32_t);

ShowFn originalShow{};
RequiredFn originalRequired{};
ValidFn originalValid{};
FilterFn originalFilter{};
DestroyFn originalDestroyExamine{};
DestroyFn originalDestroyCooking{};

Catalog catalog;
bool ready{};

struct Swap {
    const RE::IMenu* closing{};
    RE::ObjectRefHandle bench;
    Mode target{};
};
std::optional<Swap> swap;

struct Bench {
    std::uint8_t type{};
    std::vector<std::uint32_t> keywords;
    Modes modes;
};

const char* MenuName(Mode mode) { return mode == Mode::kCraft ? kCookingMenu : kExamineMenu; }

ItemKind KindOf(const RE::TESForm* form)
{
    if (!form) return ItemKind::kOther;
    if (form->Is(RE::ENUM_FORM_ID::kWEAP)) return ItemKind::kWeapon;
    if (form->Is(RE::ENUM_FORM_ID::kARMO)) return ItemKind::kArmor;
    return ItemKind::kOther;
}

bool Moddable(RE::TESForm* form)
{
    if (auto* weapon = form ? form->As<RE::TESObjectWEAP>() : nullptr) return weapon->attachParents.size != 0;
    if (auto* armor = form ? form->As<RE::TESObjectARMO>() : nullptr) return armor->attachParents.size != 0;
    return false;
}

bool Unplayable(RE::TESForm* form)
{
    const auto* weapon = form ? form->As<RE::TESObjectWEAP>() : nullptr;
    return weapon && weapon->weaponData.flags.all(RE::WEAPON_FLAGS::kNotPlayable);
}

BenchForm FormOf(const RE::TESFurniture& furniture)
{
    BenchForm form{static_cast<std::uint8_t>(furniture.wbData.type.underlying())};
    for (std::uint32_t i = 0; i < furniture.numKeywords; ++i) {
        if (const auto* keyword = furniture.keywords[i]) form.keywords.push_back(keyword->formID);
    }
    return form;
}

// CookingMenu lists a recipe only when the bench itself has the recipe's BNAM keyword.
void ShareBenchKeywords()
{
    const auto& furniture = RE::TESDataHandler::GetSingleton()->GetFormArray<RE::TESFurniture>();
    std::vector<BenchForm> benches;
    for (const auto* form : furniture) {
        if (form) benches.push_back(FormOf(*form));
    }
    const auto byType = BenchKeywordsByType(benches, catalog);
    unsigned added{};
    for (auto* form : furniture) {
        const auto owed = form ? byType.find(static_cast<std::uint8_t>(form->wbData.type.underlying())) : byType.end();
        if (owed == byType.end()) continue;
        auto* keywords = static_cast<RE::BGSKeywordForm*>(form);
        for (const auto id : owed->second) {
            auto* keyword = RE::TESForm::GetFormByID<RE::BGSKeyword>(id);
            if (keyword && !keywords->HasKeywordID(id)) {
                keywords->AddKeyword(keyword);
                ++added;
            }
        }
    }
    spdlog::info("workbench modes: {} FO76 bench keywords added to FO4-owned weapons/armor benches", added);
}

void LoadCatalog()
{
    std::vector<Recipe> recipes;
    for (auto* recipe : RE::TESDataHandler::GetSingleton()->GetFormArray<RE::BGSConstructibleObject>()) {
        if (!recipe || !recipe->benchKeyword || !recipe->createdItem) continue;
        auto* created = recipe->createdItem;
        recipes.push_back({recipe->benchKeyword->formID, created->formID, KindOf(created), Moddable(created),
            recipe->filterKeywords.size != 0});
    }
    catalog = BuildCatalog(recipes);
    spdlog::info("workbench modes: {} crafted weapons/armor, {} craft benches, {} modify benches",
        catalog.creationBenches.size(), catalog.craftKeywords.size(), catalog.modifyKeywords.size());
    ShareBenchKeywords();
}

std::optional<Bench> ReadBench(RE::TESObjectREFR* ref)
{
    auto* base = ref ? ref->GetObjectReference() : nullptr;
    auto* furniture = base ? base->As<RE::TESFurniture>() : nullptr;
    if (!furniture) return std::nullopt;
    auto form = FormOf(*furniture);
    Bench bench{form.type, std::move(form.keywords)};
    bench.modes = Available(bench.type, bench.keywords, catalog);
    return bench;
}

// The item filter asks once per inventory item; a bench's modes depend only on its base form.
const std::optional<Bench>& CachedBench(RE::TESObjectREFR* ref)
{
    thread_local const RE::TESBoundObject* base{};
    thread_local std::optional<Bench> bench;
    auto* current = ref ? ref->GetObjectReference() : nullptr;
    if (current != base) base = current, bench = ReadBench(ref);
    return bench;
}

// The engine's own verdict comes first: FO4 lists no unplayable weapon, but FO76 modifies its
// unplayable fishing rod at the bench that crafts it.
bool Lists(RE::TESBoundObject* object, bool engineValid, const Bench& bench)
{
    if (!engineValid) return Unplayable(object) && Moddable(object) && CraftedHere(object->formID, bench.keywords, catalog);
    // A type-5 bench has inventory filter flag 0, the flag ExamineMenu gives hidden slotless entries,
    // and its initial selection picks the first entry matching the bench flag. Keep those out.
    if (NativeMode(bench.type) == Mode::kCraft && !Moddable(object)) return false;
    return ModifyLists(object->formID, KindOf(object), bench.type, bench.keywords, catalog);
}

bool AnythingToModify(const Bench& bench)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* inventory = player ? player->inventoryList : nullptr;
    if (!inventory) return false;
    RE::BSAutoReadLock lock{inventory->rwLock};
    for (const auto& item : inventory->data) {
        if (item.object && Moddable(item.object) && Lists(item.object, !Unplayable(item.object), bench)) return true;
    }
    return false;
}

bool Open(RE::TESObjectREFR* ref, Mode mode)
{
    using Construct = RE::WorkbenchMenuBase::InitParams* (*)(RE::WorkbenchMenuBase::InitParams*);
    using Send = void (*)(const RE::BSFixedString&, RE::UI_MESSAGE_TYPE, void*);
    static REL::Relocation<Construct> construct{ids::WorkbenchModes::InitParamsCtor};
    static REL::Relocation<Send> send{RE::ID::BSUIMessageData::SendUIPtrMessage};
    // Game heap, like ShowCraftingMenu's own: the menu takes the pointer from the message.
    auto* params = static_cast<RE::WorkbenchMenuBase::InitParams*>(RE::malloc(sizeof(RE::WorkbenchMenuBase::InitParams)));
    if (!params) return false;
    // The ctor leaves botCompanion (+0x20) unset.
    std::memset(params, 0, sizeof(RE::WorkbenchMenuBase::InitParams));
    construct(params);
    params->workbenchFurniture = ref->GetHandle();
    send(RE::BSFixedString{MenuName(mode)}, RE::UI_MESSAGE_TYPE::kShow, params);
    return true;
}

// Some benches keep the player in kWaitingForSitAnim for as long as their menu is open (seen at 1E7DB1).
bool AtBench(RE::SIT_SLEEP_STATE state)
{
    return state == RE::SIT_SLEEP_STATE::kWaitingForSitAnim || state == RE::SIT_SLEEP_STATE::kIsSitting;
}

void FinishSwap()
{
    const auto pending = std::exchange(swap, std::nullopt);
    if (!pending) return;
    const auto ref = pending->bench.get();
    auto* player = RE::PlayerCharacter::GetSingleton();
    const auto state = player ? player->DoGetSitSleepState() : RE::SIT_SLEEP_STATE::kNormal;
    const bool atBench = AtBench(state);
    if (ref && atBench && Open(ref.get(), pending->target)) {
        spdlog::info("workbench modes: switched bench {:08X} to {}", ref->formID, MenuName(pending->target));
        return;
    }
    spdlog::warn("workbench modes: switch to {} abandoned (bench {}, sit state {})", MenuName(pending->target),
        static_cast<bool>(ref), static_cast<int>(state));
    // The closed menu skipped the stand-up because its bench ref was cleared; nobody stays at a bench without a menu.
    if (ref && atBench) ref->ActivateRef(player, nullptr, 1, false, false, false);
}

void* Destroy(DestroyFn original, RE::IMenu* menu, std::uint32_t flags)
{
    const bool swapping = swap && swap->closing == menu;
    auto* result = original(menu, flags);
    // The destructor releases the shared 3D renderer, hides the vignette and pops the HUD mode,
    // so the next menu is shown only once the old one is gone.
    if (swapping) F4SE::GetTaskInterface()->AddTask([] { FinishSwap(); });
    return result;
}

// Diagnostic for an intermittent "gun can't aim up or down" after leaving a bench: a snapshot of
// the stand-up shows which state stayed stuck. FirstPersonState fields from +0x60 (AE writes the
// same +0x81 in Set1stPersonCameraPitchOverride).
struct FirstPersonPitch {
    float sittingRotation;     // 60
    float sittingPitch;        // 64
    float currPitchOffsetMult; // 68
    float prevPitchOffsetMult; // 6C
    float currentPitchOffset;  // 70
    float targetPitchOffset;   // 74
    float ironSightsAnim;      // 78
    float dampeningWeight;     // 7C
    bool cameraOverride;       // 80
    bool cameraPitchOverride;  // 81
    bool isOffsettingPitch;    // 82
};
using Clock = std::chrono::steady_clock;

// Game thread only, except the flag the ticker's gate reads. A task that re-queues itself runs again in the same
// F4SE task pass and freezes the game, so the wait runs on a ticker instead.
std::atomic<bool> standUpPending{};
Clock::time_point benchClosedAt;
std::optional<Clock::time_point> standingSince;

void StartStandUpWatch()
{
    benchClosedAt = Clock::now();
    standingSince.reset();
    standUpPending = true;
}

void TickStandUp()
{
    if (swap || menurefs::IsOpen(kExamineMenu) || menurefs::IsOpen(kCookingMenu)) { standUpPending = false; return; }
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player) return;
    const auto now = Clock::now();
    const auto sit = player->DoGetSitSleepState();
    if (!standingSince) {
        if (sit == RE::SIT_SLEEP_STATE::kNormal || now >= benchClosedAt + std::chrono::seconds{10}) standingSince = now;
        return;
    }
    if (now < *standingSince + std::chrono::seconds{1}) return;
    standUpPending = false;
    auto* camera = RE::PlayerCamera::GetSingleton();
    const int cameraState = camera && camera->currentState ? static_cast<int>(std::to_underlying(camera->currentState->id.get())) : -1;
    const auto* state = camera ? camera->cameraStates[RE::CameraStates::kFirstPerson].get() : nullptr;
    if (!state) {
        spdlog::info("workbench modes: stand-up sit={} camera={} pitch={:.3f} (no first-person state)",
            static_cast<int>(sit), cameraState, player->data.angle.x);
        return;
    }
    const auto& fp = *reinterpret_cast<const FirstPersonPitch*>(reinterpret_cast<std::uintptr_t>(state) + 0x60);
    spdlog::info("workbench modes: stand-up sit={} camera={} pitch={:.3f} yaw={:.3f} fp: cameraOverride={} "
                 "pitchOverride={} offsettingPitch={} sittingPitch={:.3f} sittingRotation={:.3f} pitchOffset={:.3f}->{:.3f} "
                 "offsetMult={:.3f}",
        static_cast<int>(sit), cameraState, player->data.angle.x, player->data.angle.z, fp.cameraOverride,
        fp.cameraPitchOverride, fp.isOffsettingPitch, fp.sittingPitch, fp.sittingRotation, fp.currentPitchOffset,
        fp.targetPitchOffset, fp.currPitchOffsetMult);
    // Leaving a bench or chair before its sit-down finishes skips the CameraOverrideStop annotation, and the
    // first-person camera then ignores look pitch until the next sit.
    if (fp.cameraOverride && sit == RE::SIT_SLEEP_STATE::kNormal) {
        using SetCameraOverride = void (*)(RE::PlayerCamera*, bool);
        static REL::Relocation<SetCameraOverride> setCameraOverride{ids::PlayerCamera::SetCameraOverride};
        setCameraOverride(camera, false);
        spdlog::info("workbench modes: cleared the camera override the furniture left on");
    }
}

void* DestroyExamine(RE::IMenu* menu, std::uint32_t flags) { return Destroy(originalDestroyExamine, menu, flags); }
void* DestroyCooking(RE::IMenu* menu, std::uint32_t flags) { return Destroy(originalDestroyCooking, menu, flags); }

void Toggle()
{
    auto* ui = RE::UI::GetSingleton();
    if (!ready || swap || !ui || menurefs::IsOpen(kConfirmMenu)) return;
    auto current = Mode::kCraft;
    auto menu = menurefs::Get(kCookingMenu);
    if (!menu || !menu->OnStack()) {
        current = Mode::kModify;
        menu = menurefs::Get(kExamineMenu);
    }
    if (!menu || !menu->OnStack()) return;
    // CookingMenu derives from ExamineMenu. The movie's list mode is private to ExamineMenu.swf,
    // so native code can't tell the lists apart; only a rename in progress blocks the switch.
    auto* examine = static_cast<RE::ExamineMenu*>(menu.get());
    if (examine->textEntry || examine->virtualKeyboardPendingEvt) return;
    auto* workbench = static_cast<RE::WorkbenchMenuBase*>(menu.get());
    if (workbench->queueHide || workbench->hiding) return;
    const auto ref = workbench->workbenchRef;
    const auto bench = ReadBench(ref.get());
    if (!bench || !DualMode(bench->modes)) return;
    const auto target = current == Mode::kCraft ? Mode::kModify : Mode::kCraft;
    if (target == Mode::kModify && !AnythingToModify(*bench)) {
        static const auto message = translations::Translate("$B21_TFA_NothingToModify");
        RE::SendHUDMessage::ShowHUDMessage(message.c_str(), nullptr, true, false);
        return;
    }
    swap = Swap{menu.get(), ref->GetHandle(), target};
    // ShutdownMenu stands the player up only through this ref.
    workbench->workbenchRef.reset();
    RE::UIMessageQueue::GetSingleton()->AddMessage(MenuName(current), RE::UI_MESSAGE_TYPE::kHide);
}

class Watch :
    public RE::BSInputEventUser,
    public RE::BSTEventSink<RE::MenuOpenCloseEvent>,
    public RE::BSTEventSink<RE::TESFurnitureEvent> {
    bool ShouldHandleEvent(const RE::InputEvent* event) override
    {
        return event && event->eventType == RE::INPUT_EVENT_TYPE::kButton;
    }
    void OnButtonEvent(const RE::ButtonEvent* event) override
    {
        if (!event || !event->QJustPressed()) return;
        // The menus disable unmapped keys; this binding reads the raw event like Repair's K.
        if (hotkeys::Matches(*event, "WorkbenchMode")) Toggle();
    }
    RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent& event,
        RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
    {
        for (const auto* name : {kCookingMenu, kExamineMenu}) {
            if (event.menuName != std::string_view{name}) continue;
            if (!event.opening) F4SE::GetTaskInterface()->AddTask(StartStandUpWatch);
        }
        return RE::BSEventNotifyControl::kContinue;
    }
    // Chairs skip CameraOverrideStop the same way when the player gets up mid sit-down.
    RE::BSEventNotifyControl ProcessEvent(const RE::TESFurnitureEvent& event,
        RE::BSTEventSource<RE::TESFurnitureEvent>*) override
    {
        if (event.type == RE::TESFurnitureEvent::FurnitureEventType::kExit && event.actor &&
            event.actor.get() == RE::PlayerCharacter::GetSingleton())
            F4SE::GetTaskInterface()->AddTask(StartStandUpWatch);
        return RE::BSEventNotifyControl::kContinue;
    }
};

void ShowCraftingMenu(RE::TESObjectREFR* ref)
{
    const auto bench = ready && ref ? ReadBench(ref) : std::nullopt;
    if (!bench || !DualMode(bench->modes)) return originalShow(ref);
    const auto native = *NativeMode(bench->type);
    const auto mode = InitialMode(native, bench->modes, native == Mode::kModify && AnythingToModify(*bench));
    if (mode == native || !Open(ref, mode)) return originalShow(ref);
    spdlog::info("workbench modes: bench {:08X} opened in {}; nothing to modify here", ref->formID, MenuName(mode));
}

// Without this a weapons bench refuses to seat a player who has no moddable weapon.
bool HasRequiredInventory(RE::TESObjectREFR* ref)
{
    if (originalRequired(ref)) return true;
    const auto bench = ready && ref ? ReadBench(ref) : std::nullopt;
    return bench && DualMode(bench->modes);
}

bool IsValidInventoryItem(RE::ExamineMenu* menu, const RE::BGSInventoryItem& item, std::uint32_t stack)
{
    // Inspect shows one item, yet UpdateItemList builds an entry and item card for every valid item and then
    // selects the one matching modItem/modStack, which hitches with a big inventory. Pip-Boy inspect does
    // not set inspectingSingleItem, so key on inspectMode. Keep the object's stacks: a rename or repair can split them.
    if (menu->inspectMode) {
        const auto* inventory = RE::BGSInventoryInterface::GetSingleton();
        const auto* inspected = inventory ? inventory->RequestInventoryItem(menu->modItem.id) : nullptr;
        if (inspected && inspected->object && item.object != inspected->object) return false;
    }
    const bool valid = originalValid(menu, item, stack);
    if (!ready || menu->inspectMode || !item.object) return valid;
    const auto& bench = CachedBench(menu->workbenchRef.get());
    return bench ? Lists(item.object, valid, *bench) : valid;
}

void SetFilter(RE::ExamineMenu* menu)
{
    originalFilter(menu);
    if (!ready || menu->inspectMode) return;
    const auto bench = ReadBench(menu->workbenchRef.get());
    const auto mask = bench ? ModifyInventoryFilter(bench->type, bench->modes) : std::nullopt;
    if (!mask) return;
    // FO4 skips type-5 benches, leaving ListInfoObject's itemFilter undefined; RefreshList turns it into zero.
    Value filter;
    if (menu->itemList.GetMember("filterer", &filter) && filter.IsObject())
        filter.SetMember("itemFilter", Value{*mask});
}

template <class Fn>
bool Detour(REL::VariantID id, Fn detour, Fn& original)
{
    return fusionframework::hooks::Install(
        fusionframework::hooks::Hook{id, reinterpret_cast<void*>(detour), reinterpret_cast<void**>(&original)},
        "workbench modes");
}
}

bool Install()
{
    if (ready) return true;
    auto* ui = RE::UI::GetSingleton();
    auto* controls = RE::MenuControls::GetSingleton();
    if (!ui || !controls || !F4SE::GetTaskInterface()) return false;
    if (!Detour(RE::ID::UIUtils::ShowCraftingMenu, &ShowCraftingMenu, originalShow)) return false;
    if (!Detour(RE::ID::UIUtils::HasRequiredInventoryForCraftingMenu, &HasRequiredInventory, originalRequired))
        return false;
    LoadCatalog();
    REL::Relocation<std::uintptr_t> examine{RE::VTABLE::ExamineMenu[0]};
    REL::Relocation<std::uintptr_t> cooking{RE::VTABLE::CookingMenu[0]};
    originalValid = reinterpret_cast<ValidFn>(examine.write_vfunc(0x35, &IsValidInventoryItem));
    originalFilter = reinterpret_cast<FilterFn>(examine.write_vfunc(0x3B, &SetFilter));
    originalDestroyExamine = reinterpret_cast<DestroyFn>(examine.write_vfunc(0x00, &DestroyExamine));
    originalDestroyCooking = reinterpret_cast<DestroyFn>(cooking.write_vfunc(0x00, &DestroyCooking));
    static Watch watch;
    ui->RegisterSink<RE::MenuOpenCloseEvent>(&watch);
    if (auto* furniture = RE::TESFurnitureEvent::GetEventSource()) furniture->RegisterSink(&watch);
    fusionframework::task::Every(std::chrono::milliseconds{100}, [] { return standUpPending.load(); }, TickStandUp);
    fusionframework::input::Register(&watch);
    ready = true;
    spdlog::info("workbench modes: Craft/Modify switching installed (Q / View)");
    return true;
}

bool OpenScrap(RE::TESObjectREFR* ref) { return ready && ref && Open(ref, Mode::kModify); }
}
