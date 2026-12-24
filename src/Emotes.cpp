#include "pch.h"
#include "fusionframework/PlayerUpdate.h"
#include "MenuRefs.h"
#include "CatalogReaderSupport.h"
#include "FormLookup.h"
#include "ScaleformMenu.h"
#include "Emotes.h"
#include "GameplayInput.h"
#include "RadialInput.h"
#include "EmoteRules.h"
#include "EmoteSounds.h"
#include "GameIDs.h"
#include "Idles.h"
#include "HotkeyCatalog.h"
#include "TalesSettings.h"
#include "ScaleformEmbeddedImages.h"

#include <RE/C/ControlMap.h>
#include <RE/B/BSAnimationGraphEvent.h>
#include <RE/B/BSAnimationGraphManager.h>
#include <Scaleform/G/GFx_MovieDef.h>
#include <RE/H/HUDMenuUtils.h>
#include <RE/M/MiddleHighProcessData.h>
#include <RE/P/PlayerCamera.h>
#include <RE/P/PowerArmor.h>
#include <RE/S/SIT_SLEEP_STATE.h>
#include <RE/T/ThirdPersonState.h>
#include <RE/T/ThumbstickEvent.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cmath>
#include <fstream>
#include <format>
#include <mutex>
#include <optional>
#include <random>
#include <ranges>
#include <set>
#include <vector>

namespace b21tfa::emotes {
namespace {
using Value = Scaleform::GFx::Value;
using MenuInput = void (*)(RE::MenuControls*, const RE::InputEvent*);
using GraphProcess = RE::BSEventNotifyControl (*)(RE::BSAnimationGraphManager*, const RE::BSAnimationGraphEvent&,
    RE::BSTEventSource<RE::BSAnimationGraphEvent>*);
constexpr auto kWheel = "B21_TFAEmoteMenu";
constexpr auto kIndicator = "B21_TFAEmoteIndicator";
constexpr auto kMovie = "Interface/B21/TalesFromAppalachia/Emotes/menu.swf";
constexpr auto kEvent = "B21EmoteV1";
constexpr auto kPlugin = "SeventySix.esm";

struct Entry : Row {
    RE::TESIdleForm* idle{};
};
struct Category {
    std::uint32_t id{};
    std::string name;
    std::string icon;
};
std::vector<Category> categories;
std::vector<Entry> entries;
std::string routeEvent;
std::string powerArmorEvent;
bool powerArmorWheel{};
Lifecycle lifecycle;
bool updateRegistered{};
MenuInput originalInput{};
GraphProcess originalGraph{};
SoundPlayback emoteSounds;
RE::BSTSmartPointer<RE::BSInputEnableLayer> inputLayer;
Entry* playing{};
std::string playingClip;
std::string bubbleValue;
ThirdPersonWait thirdPersonWait;
bool idleRequested{};
bool bubbleActive{};
float confirmedAt{};
float elapsed{};
float openingElapsed{};
float closingElapsed{};
bool restoreFirstPerson{};
bool loaded{};
std::atomic_bool wheelVisible{};
std::uint32_t selected_{};
bool selectionPending{};
OpeningButton openingButton;
TapHold keyOpener;
TapHold holdOpener;
std::uint32_t lastEmote{};

void DisarmOpeners() {
    keyOpener = {};
    holdOpener = {};
}

void Hide(const char* name) {
    if (auto* queue = RE::UIMessageQueue::GetSingleton()) queue->AddMessage(name, RE::UI_MESSAGE_TYPE::kHide);
}
void Show(const char* name) {
    if (auto* queue = RE::UIMessageQueue::GetSingleton()) queue->AddMessage(name, RE::UI_MESSAGE_TYPE::kShow);
}

bool CaptureInput(bool capture) {
    if (!capture) { inputLayer.reset(); return true; }
    if (inputLayer) return true;
    auto* manager = RE::BSInputEnableManager::GetSingleton();
    if (!manager || !manager->AllocateNewLayer(inputLayer, "B21_TFA_EmoteWheel") || !inputLayer) return false;
    for (const auto flag : {RE::UserEvents::USER_EVENT_FLAG::kMovement,
            RE::UserEvents::USER_EVENT_FLAG::kLooking, RE::UserEvents::USER_EVENT_FLAG::kFighting,
            RE::UserEvents::USER_EVENT_FLAG::kActivate, RE::UserEvents::USER_EVENT_FLAG::kPOVSwitch,
            RE::UserEvents::USER_EVENT_FLAG::kJumping, RE::UserEvents::USER_EVENT_FLAG::kWheelZoom})
        // CommonLib declares bool, but the game returns void (OG 1432984) and leaves rax unspecified
        // on AE (2268263, 1.11.240 0x166a620), so there is no result to test.
        manager->EnableUserEvent(inputLayer->layerID, flag, false, RE::UserEvents::SENDER_ID::kMenu);
    return true;
}

Context ReadContext(RE::PlayerCharacter* player, bool ignoreWheel = false) {
    auto* main = RE::Main::GetSingleton();
    auto* map = RE::ControlMap::GetSingleton();
    auto* camera = RE::PlayerCamera::GetSingleton();
    Context context;
    context.gameActive = loaded && main && main->gameActive && !main->freezeTime;
    context.menuBlocked = !gameplayinput::Available(ignoreWheel && wheelVisible ? kWheel : nullptr,
        ignoreWheel && inputLayer);
    context.textEntry = !map || map->byTextEntryCount;
    context.alive = player && !player->IsDead(false) && player->lifeState == 0;
    context.hasBody = player && player->Get3D() && player->currentProcess;
    context.onFoot = player && (!RE::PowerArmor::ActorInPowerArmor(*player) || powerArmorWheel);
    context.standing = player && player->DoGetSitSleepState() == RE::SIT_SLEEP_STATE::kNormal;
    context.dry = player && !player->IsSwimming();
    context.peaceful = player && !player->IsInCombat();
    context.playerControlled = player && !player->aiControlledPackage;
    context.ordinaryCamera = camera && (camera->QCameraEquals(RE::CameraStates::kFirstPerson) ||
        camera->QCameraEquals(RE::CameraStates::k3rdPerson));
    return context;
}

struct ClipVisitor {
    const void* vtable;
    void* character;
    std::int32_t childFlags{1};
    const char* animation;
    bool found{};
};
void* RetainVisitor(void* visitor, std::uint32_t) { return visitor; }
std::uint32_t VisitClip(void* self, void* node) {
    auto& visitor = *static_cast<ClipVisitor*>(self);
    const auto* bytes = static_cast<const std::byte*>(node);
    if (*reinterpret_cast<const std::uint8_t*>(bytes + 0x43) == 4) {
        const auto raw = *reinterpret_cast<const std::uintptr_t*>(bytes + 0x90);
        const auto* animation = reinterpret_cast<const char*>(raw & ~std::uintptr_t{1});
        visitor.found = animation && _stricmp(animation, visitor.animation) == 0;
    }
    return visitor.found ? 1 : 0;
}
bool ClipPlaying(RE::PlayerCharacter* player, const char* animation) {
    if (!player || !animation) return false;
    RE::BSTSmartPointer<RE::BSAnimationGraphManager> manager;
    const auto* holder = static_cast<const RE::IAnimationGraphManagerHolder*>(player);
    if (!holder->GetAnimationGraphManagerImpl(manager) || !manager) return false;
    using Traverse = std::uint32_t (*)(void*, void*);
    using AnyFn = void (*)();
    static REL::Relocation<std::uintptr_t> engineVtable{RE::VTABLE::BSAnimGraphVisit__BShkbVisitor[0]};
    static const auto traverse = *reinterpret_cast<Traverse*>(engineVtable.address() + sizeof(void*));
    static const AnyFn vtable[]{reinterpret_cast<AnyFn>(&RetainVisitor),
        reinterpret_cast<AnyFn>(traverse), reinterpret_cast<AnyFn>(&VisitClip)};
    const RE::BSAutoLock lock{manager->updateLock};
    for (const auto& graph : manager->graph) {
        if (!graph) continue;
        const auto base = reinterpret_cast<std::uintptr_t>(graph.get());
        auto* root = *reinterpret_cast<void**>(base + 0x378);
        if (!root) continue;
        ClipVisitor visitor{vtable, reinterpret_cast<void*>(base + 0x1C8), 1, animation};
        traverse(&visitor, root);
        if (visitor.found) return true;
    }
    return false;
}

// PlayerCamera::UpdateCamera re-applies SetFreeRotationMode every frame from freeRotationReady
// (weapon holstered) and a zero desired speed; emote clips carry root motion, so FO4 keeps
// switching orbiting off. While an emote plays Tales owns that decision instead.
using SetFreeRotationModeFn = void (*)(RE::ThirdPersonState*, bool, bool);
SetFreeRotationModeFn originalSetFreeRotationMode{};
bool orbitCamera{};

void SetFreeRotationMode(RE::ThirdPersonState* state, bool enable, bool modifyRotation) {
    if (orbitCamera && !state->animatorMode) {
        if (!state->freeRotationEnabled) {
            state->freeRotation = {};
            state->freeRotationEnabled = true;
        }
        return;
    }
    originalSetFreeRotationMode(state, enable, modifyRotation);
}

void ReleaseOrbitCamera() {
    if (!orbitCamera) return;
    orbitCamera = false;
    auto* camera = RE::PlayerCamera::GetSingleton();
    if (auto state = camera ? camera->GetState<RE::ThirdPersonState>() : nullptr) state->freeRotation = {};
}

void StopSound(std::uintptr_t owner, const std::string& name) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player || owner != reinterpret_cast<std::uintptr_t>(player)) return;
    auto& sink = static_cast<RE::BSTEventSink<RE::BSAnimationGraphEvent>&>(*player);
    const RE::BSAnimationGraphEvent event{owner, RE::BSFixedString{"SoundStop"}, RE::BSFixedString{name.c_str()}};
    sink.ProcessEvent(event, nullptr);
}

RE::BSEventNotifyControl Graph(RE::BSAnimationGraphManager* manager, const RE::BSAnimationGraphEvent& event,
    RE::BSTEventSource<RE::BSAnimationGraphEvent>* source) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* process = player ? player->currentProcess : nullptr;
    const auto* idle = process && process->middleHigh ? process->middleHigh->currentIdle : nullptr;
    const auto started = emoteSounds.Capture(event.holderID, reinterpret_cast<std::uintptr_t>(idle),
        event.tag.c_str(), event.payload.c_str());
    const auto result = originalGraph(manager, event, source);
    if (started) emoteSounds.Complete(*started, StopSound);
    return result;
}

bool TrackSounds(RE::PlayerCharacter* player) {
    if (originalGraph) return true;
    RE::BSTSmartPointer<RE::BSAnimationGraphManager> manager;
    if (!player->GetAnimationGraphManagerImpl(manager) || !manager) return false;
    REL::Relocation<std::uintptr_t> table{*reinterpret_cast<std::uintptr_t*>(manager.get())};
    originalGraph = reinterpret_cast<GraphProcess>(table.write_vfunc(1, &Graph));
    return true;
}

// A restart keeps the camera where it is; the next emote inherits the first-person restore.
void StopPlayback(bool restoreCamera = true) {
    ReleaseOrbitCamera();
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* process = player ? player->currentProcess : nullptr;
    if (playing && idleRequested && playing->idle && process && process->middleHigh &&
        process->middleHigh->currentIdle == playing->idle && ClipPlaying(player, playingClip.c_str()))
        idles::Stop(*process, player, true, false);
    emoteSounds.Stop(StopSound);
    Hide(kIndicator);
    bubbleActive = false;
    idleRequested = false;
    if (restoreFirstPerson && restoreCamera) {
        auto* camera = RE::PlayerCamera::GetSingleton();
        if (player && !player->IsDead(false) && !player->aiControlledPackage && camera &&
            camera->QCameraEquals(RE::CameraStates::k3rdPerson)) {
            using CameraFn = void (*)(RE::PlayerCamera*);
            static REL::Relocation<CameraFn> first{ids::PlayerCamera::ForceFirstPerson};
            first(camera);
        }
    }
    playing = nullptr;
    if (restoreCamera) restoreFirstPerson = false;
    elapsed = 0;
    selectionPending = false;
    lifecycle.Reset();
}

std::string Text(const nlohmann::json& row, const char* key) {
    const auto it = row.find(key);
    return it != row.end() && it->is_string() ? it->get<std::string>() : std::string{};
}

bool Female(RE::PlayerCharacter* player) { return player && player->GetSex() == RE::SEX::kFemale; }
bool InPowerArmor(RE::PlayerCharacter* player) { return player && RE::PowerArmor::ActorInPowerArmor(*player); }

bool Available(const Entry& entry, RE::PlayerCharacter* player) {
    return Offered(entry, Female(player), InPowerArmor(player), !powerArmorEvent.empty());
}

Entry* Playable(std::uint32_t id) {
    const auto it = std::ranges::find(entries, id, &Entry::sourceID);
    return it != entries.end() && Available(*it, RE::PlayerCharacter::GetSingleton()) ? &*it : nullptr;
}

void RouteIdle(const Entry& entry, std::string_view event, std::string_view clip) {
    entry.idle->animEventName = RE::BSFixedString{std::string{event}.c_str()};
    entry.idle->animFileName = RE::BSFixedString{std::string{clip}.c_str()};
}

// Emote ids resolve inside SeventySix.esm (idle forms, Papyrus event, UI ids); other plugins' forms cannot be played yet.
std::optional<std::string> LocalHex(const nlohmann::json& value) {
    if (!value.is_string()) return std::nullopt;
    const auto key = b21tfa::catalog::ParseFormKey(value.get_ref<const std::string&>());
    if (!key || key->plugin != "seventysix.esm") return std::nullopt;
    return std::format("{:06X}", key->id);
}

// Merges every active plugin's Emotes document (later wins, first-appearance order) into the shape below.
nlohmann::json MergedManifest() {
    const auto documents = b21tfa::catalog::KnownDocuments("Emotes", 1);
    if (documents.empty()) throw std::runtime_error("converted emote catalog is missing");
    auto manifest = b21tfa::catalog::MergedSettings(documents);
    manifest["categories"] = nlohmann::json::array();
    for (auto row : b21tfa::catalog::MergedArray(documents, "categories", {"id"})) {
        const auto id = LocalHex(row["id"]);
        if (!id) { spdlog::warn("emotes: category {} is not a SeventySix.esm form; ignored", row["id"].dump()); continue; }
        row["id"] = *id;
        manifest["categories"].push_back(std::move(row));
    }
    manifest["entries"] = nlohmann::json::array();
    for (auto row : b21tfa::catalog::MergedArray(documents, "entries", {"form"})) {
        const auto optionalHex = [&](const char* field) -> std::optional<std::string> {  // pet rows have no category or idle
            const auto value = row.value(field, nlohmann::json{});
            return value.is_string() && value.get<std::string>().empty() ? std::optional<std::string>{""} : LocalHex(value);
        };
        const auto source = LocalHex(row["form"]);
        const auto category = optionalHex("category_id");
        const auto idle = optionalHex("idle_id");
        if (!source || !category || !idle) {
            spdlog::warn("emotes: entry {} is not a SeventySix.esm form; ignored", row["form"].dump());
            continue;
        }
        row["source_id"] = *source;
        row["category_id"] = *category;
        row["idle_id"] = *idle;
        manifest["entries"].push_back(std::move(row));
    }
    return manifest;
}

void ReadCatalog() {
    const auto manifest = MergedManifest();
    if (manifest.at("event_name") != kEvent ||
        manifest.at("source_plugin") != kPlugin || manifest.at("ui").at("bridge_version") != 3)
        throw std::runtime_error("converted emote catalog contract changed");
    const auto& route = manifest.at("playback_route");
    const auto event = route.at("event").get<std::string>();
    if (event.empty()) throw std::runtime_error("emote catalog has no playback route");
    std::string armorEvent;
    if (const auto armor = route.find("power_armor"); armor != route.end() && armor->is_object())
        armorEvent = Text(*armor, "event");

    std::vector<Category> readCategories;
    std::set<std::uint32_t> categoryIDs;
    for (const auto& row : manifest.at("categories")) {
        const auto id = row.is_object() ? ParseLocalID(Text(row, "id")) : std::nullopt;
        Category category{id.value_or(0), row.is_object() ? Text(row, "name") : "", row.is_object() ? Text(row, "icon") : ""};
        if (!id || category.name.empty() || category.icon.empty() || !categoryIDs.insert(*id).second) {
            spdlog::warn("emotes: dropped category row {}: invalid or duplicate", row.dump().substr(0, 80));
            continue;
        }
        readCategories.push_back(std::move(category));
    }

    std::vector<Entry> available;
    std::set<std::uint32_t> seen;
    unsigned dropped{}, pets{};
    for (const auto& row : manifest.at("entries")) {
        const auto label = row.is_object() ? Text(row, "source_id") + " " + Text(row, "editor_id") : row.dump().substr(0, 40);
        std::string reason;
        std::optional<Row> valid;
        try {
            if (!row.is_object()) throw std::runtime_error("not an object");
            valid = ValidateRow({.sourceID = Text(row, "source_id"), .categoryID = Text(row, "category_id"),
                .idleID = Text(row, "idle_id"), .name = Text(row, "name"), .kind = Text(row, "kind"),
                .icon = Text(row, "icon"), .animation = Text(row, "animation"),
                .animationFemale = Text(row, "animation_female"),
                .animationPowerArmor = Text(row, "animation_power_armor"),
                .duration = row.value("duration", 0.0), .diceFaces = row.value("dice_faces", 0)}, categoryIDs, reason);
        } catch (const std::exception& error) {
            reason = error.what();
        }
        if (valid && valid->kind == Kind::pet) { ++pets; continue; }
        if (valid && !seen.insert(valid->sourceID).second) { valid.reset(); reason = "duplicate source_id"; }
        Entry entry;
        if (valid) {
            static_cast<Row&>(entry) = std::move(*valid);
            if (entry.kind == Kind::human) {
                entry.idle = b21tfa::forms::LookupForm<RE::TESIdleForm>(entry.idleID, kPlugin);
                if (!entry.idle) { valid.reset(); reason = std::format("IDLE {:06X} not found", entry.idleID); }
            }
        }
        if (!valid) {
            ++dropped;
            spdlog::warn("emotes: dropped entry {}: {}", label, reason);
            continue;
        }
        available.push_back(std::move(entry));
    }

    for (auto& entry : available) {
        if (entry.kind != Kind::human) continue;
        const auto human = ChooseClip(entry, false, false, false);
        if (!human.empty()) RouteIdle(entry, event, human);
        else if (!armorEvent.empty()) RouteIdle(entry, armorEvent, entry.animationPowerArmor);
    }
    categories = std::move(readCategories);
    entries = std::move(available);
    routeEvent = event;
    powerArmorEvent = armorEvent;
    // In power armor the sex is irrelevant: only icon rows and PA clips qualify.
    powerArmorWheel = std::ranges::any_of(entries, [](const Entry& e) { return Offered(e, false, true, !powerArmorEvent.empty()); });
    spdlog::info("emotes: catalog v2 {} categories, {} entries ({} human, {} icon), {} dropped, {} pet rows withheld; "
        "route {} / PA {}", categories.size(), entries.size(),
        std::ranges::count_if(entries, [](const Entry& e) { return e.kind == Kind::human; }),
        std::ranges::count_if(entries, [](const Entry& e) { return e.kind == Kind::icon; }), dropped, pets,
        routeEvent, powerArmorEvent.empty() ? "unavailable" : powerArmorEvent);
}

void Publish(const Entry& entry) {
    auto* game = RE::GameVM::GetSingleton();
    const auto vm = game ? game->GetVM() : nullptr;
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* handler = RE::TESDataHandler::GetSingleton();
    auto* quest = handler ? b21tfa::forms::LookupForm<RE::TESQuest>(0xFFF017, "B21_TalesFromAppalachia.esm") : nullptr;
    if (!vm || !player || !quest) return;
    auto& handles = vm->GetObjectHandlePolicy();
    const auto handle = handles.GetHandleForObject(RE::BSScript::GetVMTypeID<RE::TESQuest>(), quest);
    if (handle == handles.EmptyHandle()) return;
    const RE::BSTThreadScrapFunction<bool(RE::BSScrapArray<RE::BSScript::Variable>&)> arguments{
        [vm, player, &entry](RE::BSScrapArray<RE::BSScript::Variable>& out) {
            RE::BSScrapArray<RE::BSScript::Variable> values{5};
            values[0] = std::int32_t{1};
            if (!papyrus::PackForm(*vm, RE::BSScript::GetVMTypeID<RE::Actor>(), player, values[1])) return false;
            values[2] = RE::BSFixedString{kPlugin};
            values[3] = entry.sourceID;
            values[4] = entry.categoryID;
            out = std::move(values);
            return true;
        }};
    if (!vm->DispatchMethodCall(handle, "B21:B21_TFA_PublicEventController", "PublishEmote", arguments,
            RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor>{}))
        spdlog::warn("emotes: local event could not be published to its quest bus");
}

void StartBubble(const Entry& entry) {
    static std::mt19937 random{std::random_device{}()};
    bubbleValue = DiceText(entry.diceFaces, random());
    bubbleActive = true;
    Show(kIndicator);
}

int CameraStateID() {
    auto* camera = RE::PlayerCamera::GetSingleton();
    return camera && camera->currentState ? static_cast<int>(std::to_underlying(camera->currentState->id.get())) : -1;
}

bool StartIdle(RE::PlayerCharacter* player) {
    if (!TrackSounds(player)) return false;
    const bool armor = InPowerArmor(player);
    RouteIdle(*playing, armor ? powerArmorEvent : routeEvent, playingClip);
    emoteSounds.Begin(reinterpret_cast<std::uintptr_t>(player), reinterpret_cast<std::uintptr_t>(playing->idle));
    if (!player->currentProcess || !idles::Play(*player->currentProcess, *player, playing->idle)) {
        spdlog::warn("emotes: PlayIdle refused {} ({})", playing->name, playingClip);
        return false;
    }
    idleRequested = true;
    elapsed = 0;
    auto* process = player->currentProcess;
    const auto* current = process->middleHigh ? process->middleHigh->currentIdle : nullptr;
    spdlog::info("emotes: PlayIdle {} IDLE {:08X} clip {} event {}; camera state {}, 3rd-person visible {}, "
        "currentIdle {:08X}", playing->name, playing->idle->GetFormID(), playingClip,
        playing->idle->animEventName.c_str(), CameraStateID(), player->Is3rdPersonVisible(),
        current ? current->GetFormID() : 0);
    StartBubble(*playing);
    return true;
}

void PlaySelected(std::uint64_t token, std::uint32_t sourceID) {
    auto* player = RE::PlayerCharacter::GetSingleton();
    // StopPlayback, not a bare Reset: a refused restart must still hand back the first-person camera.
    if (!lifecycle.Play(token, ReadContext(player))) { StopPlayback(); return; }
    auto* it = Playable(sourceID);
    if (!it || !player || !player->currentProcess) {
        StopPlayback();
        return;
    }
    playing = it;
    lastEmote = sourceID;
    elapsed = 0;
    confirmedAt = 0;
    idleRequested = false;
    if (it->kind == Kind::icon) {
        (void)lifecycle.Confirm(token);
        StartBubble(*it);
        Publish(*it);
        spdlog::info("emotes: icon emote {:06X} {} started; local event sent", it->sourceID, it->name);
        return;
    }
    playingClip = ChooseClip(*it, Female(player), InPowerArmor(player), !powerArmorEvent.empty());
    auto* camera = RE::PlayerCamera::GetSingleton();
    const bool forced = camera && camera->QCameraEquals(RE::CameraStates::kFirstPerson);
    if (forced) {
        using CameraFn = void (*)(RE::PlayerCamera*);
        static REL::Relocation<CameraFn> third{ids::PlayerCamera::ForceThirdPerson};
        third(camera);
        restoreFirstPerson = true;
    }
    thirdPersonWait.Begin(forced);
    spdlog::info("emotes: selected {} ({}); forced third person {}, camera state {}, 3rd-person visible {}",
        it->name, playingClip, forced, CameraStateID(), player->Is3rdPersonVisible());
}

// FO4 creates embedded images only while a pause menu is open (else the fill turns solid green).
// Scaleform binds later frames on its loader thread, so finish the whole load inside the permit:
// an image created during live gameplay, after the load, left a null bitmap fill that crashed
// ShapeMeshProvider::GetFillData on the render thread.
bool LoadWithImages(RE::BSScaleformManager& manager, RE::IMenu& menu) {
    const scaleformimages::Permit images;
    if (!b21tfa::scaleformmenu::Load(manager, menu, kMovie)) return false;
    if (auto* definition = menu.uiMovie ? menu.uiMovie->GetMovieDef() : nullptr) definition->WaitForLoadFinish();
    return true;
}

class WheelMenu : public RE::IMenu {
public:
    ~WheelMenu() override {
        if (menuObj.IsObject()) menuObj.SetMember("BGSCodeObj", Value());
        menuObj = nullptr;
    }
    WheelMenu() {
        token_ = lifecycle.Generation();
        opener_ = openingButton;
        menuName = kWheel;
        menuFlags.set(RE::UI_MENU_FLAGS::kUsesCursor, RE::UI_MENU_FLAGS::kUsesMenuContext,
            RE::UI_MENU_FLAGS::kModal, RE::UI_MENU_FLAGS::kRequiresUpdate);
        inputContext = RE::UserEvents::INPUT_CONTEXT_ID::kBasicMenuNav;
        depthPriority = RE::UI_DEPTH_PRIORITY::kGameMessage;
        auto* manager = RE::BSScaleformManager::GetSingleton();
        if (!manager || !LoadWithImages(*manager, *this)) { Hide(kWheel); return; }
        Bind();
    }
    static RE::IMenu* Create(const RE::UIMessage&) { return new WheelMenu(); }
    bool ShouldHandleEvent(const RE::InputEvent*) override {
        return inputEventHandlingEnabled && OnStack() && IsMenuDisplayEnabled();
    }
    void Call(const Params& args) override {
        if (args.argCount != 2 || !args.args[0].IsString() || !args.args[1].IsString()) return;
        const std::string_view action{args.args[0].GetString()};
        if (action == "close") { Hide(kWheel); return; }
        if (action != "play") return;
        std::uint32_t id{};
        const std::string_view text{args.args[1].GetString()};
        const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), id, 16);
        if (error != std::errc{} || end != text.data() + text.size() || !Playable(id)) return;
        const auto token = token_;
        F4SE::GetTaskInterface()->AddTask([token, id] {
            if (!lifecycle.Select(token)) return;
            selected_ = id;
            Hide(kWheel);
        });
    }
    void OnRemovedFromMenuStack() override {
        if (menuObj.IsObject()) menuObj.SetMember("BGSCodeObj", Value());
        const auto token = token_;
        F4SE::GetTaskInterface()->AddTask([token] {
            if (lifecycle.State() == Lifecycle::Phase::closing && token == lifecycle.Generation()) {
                selectionPending = true;
                closingElapsed = 0;
            }
            else if (lifecycle.State() == Lifecycle::Phase::wheel && token == lifecycle.Generation())
                lifecycle.Reset();
        });
        RE::IMenu::OnRemovedFromMenuStack();
    }
    void OnButtonEvent(const RE::ButtonEvent* event) override {
        if (event && opener_.Consume(std::to_underlying(event->device.get()),
                std::to_underlying(event->GetBSButtonCode()), event->QReleased())) return;
        if (!event || !event->QReleased() || !menuObj.IsObject()) return;
        const char* action{};
        if (event->device == RE::INPUT_DEVICE::kMouse) {
            if (event->GetBSButtonCode() != RE::BS_BUTTON_CODE::kLeftButton || !(action = ClickAction(RingUnderCursor())))
                return;
        } else switch (event->GetBSButtonCode()) {
        case RE::BS_BUTTON_CODE::kUp: case RE::BS_BUTTON_CODE::kW: case RE::BS_BUTTON_CODE::kDPAD_Up: action = "Up"; break;
        case RE::BS_BUTTON_CODE::kDown: case RE::BS_BUTTON_CODE::kS: case RE::BS_BUTTON_CODE::kDPAD_Down: action = "Down"; break;
        case RE::BS_BUTTON_CODE::kLeft: case RE::BS_BUTTON_CODE::kA: case RE::BS_BUTTON_CODE::kDPAD_Left: action = "Left"; break;
        case RE::BS_BUTTON_CODE::kRight: case RE::BS_BUTTON_CODE::kD: case RE::BS_BUTTON_CODE::kDPAD_Right: action = "Right"; break;
        case RE::BS_BUTTON_CODE::kEnter: case RE::BS_BUTTON_CODE::kE: case RE::BS_BUTTON_CODE::kAButton: action = "Accept"; break;
        case RE::BS_BUTTON_CODE::kQ: case RE::BS_BUTTON_CODE::kRShoulder: action = "Expand"; break;
        case RE::BS_BUTTON_CODE::kEscape: case RE::BS_BUTTON_CODE::kTab: case RE::BS_BUTTON_CODE::kBButton: action = "Cancel"; break;
        default: return;
        }
        Value value(action);
        if (!menuObj.Invoke("Navigate", nullptr, &value, 1)) Hide(kWheel);
    }
    void AdvanceMovie(float delta, std::uint64_t time) override {
        RE::IMenu::AdvanceMovie(delta, time);
        if (!menuObj.IsObject() && !Bind() && ++attempts_ > 3) Hide(kWheel);
    }
private:
    // The movie's first child is its RadialMenu; the outer ring is hidden until a category expands.
    WheelRing RingUnderCursor() {
        Value stage, content, zero(0.0), point[3];
        if (!menuObj.GetMember("stage", &stage) || !stage.GetMember("mouseX", &point[0]) ||
            !stage.GetMember("mouseY", &point[1]) || !menuObj.Invoke("getChildAt", &content, &zero, 1) ||
            !content.IsDisplayObject()) return WheelRing::unknown;
        point[2] = Value(true);
        for (const auto& [name, ring] : {std::pair{"InnerRing", WheelRing::inner}, std::pair{"OuterRing", WheelRing::outer}}) {
            Value clip, visible, hit;
            if (!content.GetMember(name, &clip) || !clip.GetMember("visible", &visible) ||
                !clip.Invoke("hitTestPoint", &hit, point, 3)) return WheelRing::unknown;
            if (visible.IsBoolean() && visible.GetBoolean() && hit.IsBoolean() && hit.GetBoolean()) return ring;
        }
        return WheelRing::none;
    }
    bool Bind() {
        if (!uiMovie) return false;
        for (const auto* root : {"root1", "root"}) {
            Value value, version;
            if (!uiMovie->GetVariable(&value, root) || !value.IsObject() ||
                !value.GetMember("EmoteVersion", &version) || !value.HasMember("SetData") ||
                !((version.IsUInt() && version.GetUInt() == 3) || (version.IsInt() && version.GetInt() == 3) ||
                    (version.IsNumber() && version.GetNumber() == 3))) continue;
            Value code, callback, data[2];
            uiMovie->CreateObject(&code);
            uiMovie->CreateFunction(&callback, this);
            code.SetMember("EmoteAction", callback);
            if (!value.SetMember("BGSCodeObj", code)) continue;
            uiMovie->CreateArray(&data[0]);
            for (const auto& category : categories) {
                Value row;
                uiMovie->CreateObject(&row);
                const auto id = std::format("{:06X}", category.id);
                row.SetMember("id", Value(id.c_str()));
                row.SetMember("name", Value(category.name.c_str()));
                row.SetMember("icon", Value(category.icon.c_str()));
                data[0].PushBack(row);
            }
            uiMovie->CreateArray(&data[1]);
            auto* player = RE::PlayerCharacter::GetSingleton();
            for (const auto& entry : entries) {
                if (!Available(entry, player)) continue;
                Value row;
                uiMovie->CreateObject(&row);
                const auto id = std::format("{:06X}", entry.sourceID);
                const auto category = std::format("{:06X}", entry.categoryID);
                row.SetMember("source_id", Value(id.c_str()));
                row.SetMember("category_id", Value(category.c_str()));
                row.SetMember("name", Value(entry.name.c_str()));
                row.SetMember("icon", Value(entry.icon.c_str()));
                data[1].PushBack(row);
            }
            if (!value.Invoke("SetData", nullptr, data, 2)) { Hide(kWheel); return false; }
            menuObj = value;
            const auto color = RE::HUDMenuUtils::GetGameplayHUDColor();
            const auto channel = [](float c) { return static_cast<std::uint32_t>(std::clamp(c, 0.0f, 1.0f) * 255.0f + 0.5f); };
            const Value tint{channel(color.r) << 16 | channel(color.g) << 8 | channel(color.b)};
            menuObj.Invoke("SetHUDColor", nullptr, &tint, 1);
            RefreshPlatform();
            radialinput::Prepare(*this, OnStack());
            return true;
        }
        return false;
    }
    std::uint64_t token_{};
    OpeningButton opener_;
    unsigned attempts_{};
};

class IndicatorMenu : public RE::IMenu {
public:
    ~IndicatorMenu() override { menuObj = nullptr; }
    IndicatorMenu() {
        menuName = kIndicator;
        menuFlags.set(RE::UI_MENU_FLAGS::kRequiresUpdate);
        inputContext = RE::UserEvents::INPUT_CONTEXT_ID::kNone;
        depthPriority = RE::UI_DEPTH_PRIORITY::kHUD;
        auto* manager = RE::BSScaleformManager::GetSingleton();
        if (!manager || !LoadWithImages(*manager, *this)) Hide(kIndicator);
    }
    static RE::IMenu* Create(const RE::UIMessage&) { return new IndicatorMenu(); }
    bool ShouldHandleEvent(const RE::InputEvent*) override { return false; }
    void AdvanceMovie(float delta, std::uint64_t time) override {
        RE::IMenu::AdvanceMovie(delta, time);
        if (!playing || !bubbleActive || !uiMovie) return;
        if (!menuObj.IsObject()) {
            for (const auto* root : {"root1", "root"}) {
                Value value;
                if (uiMovie->GetVariable(&value, root) && value.IsObject() && value.HasMember("Present")) {
                    menuObj = value;
                    break;
                }
            }
            if (!menuObj.IsObject()) { if (++attempts_ > 3) Hide(kIndicator); return; }
        }
        menuObj.SetMember("visible", Value(false));
        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* model = player ? player->Get3D() : nullptr;
        auto* head = model ? model->GetObjectByName(RE::BSFixedString{"HEAD"}) : nullptr;
        if (!head) return;
        auto world = head->GetWorldTranslate();
        world.z += 20.0f;
        const auto screen = RE::HUDMenuUtils::WorldPtToScreenPt3(world);
        if (!std::isfinite(screen.x) || !std::isfinite(screen.y) || screen.x < 0 || screen.x > 1 ||
            screen.y < 0 || screen.y > 1) return;
        Value args[]{Value(playing->icon.c_str()), Value(static_cast<double>(screen.x * 1280)),
            Value(static_cast<double>((1.0f - screen.y) * 720)), Value(bubbleValue.c_str())};
        menuObj.Invoke("Present", nullptr, args, 4);
    }
private:
    unsigned attempts_{};
};

class Watch : public RE::BSTEventSink<RE::MenuOpenCloseEvent> {
public:
    RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent& event,
        RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override {
        if (event.menuName == kWheel) {
            wheelVisible = event.opening;
            if (event.opening) {
                if (!lifecycle.Shown(lifecycle.Generation()) ||
                    !ReadContext(RE::PlayerCharacter::GetSingleton(), true).Allowed() || !CaptureInput(true)) {
                    CaptureInput(false);
                    lifecycle.Reset();
                    Hide(kWheel);
                    return RE::BSEventNotifyControl::kContinue;
                }
                if (auto* ui = RE::UI::GetSingleton())
                    if (auto menu = menurefs::Get(kWheel)) radialinput::Prepare(*menu, true);
            } else {
                CaptureInput(false);
                if (lifecycle.State() == Lifecycle::Phase::wheel) lifecycle.Reset();
            }
        } else if (event.opening) {
            const auto context = ReadContext(RE::PlayerCharacter::GetSingleton(), true);
            if (!context.Allowed()) DisarmOpeners();
            if (lifecycle.CancelBlockedWheel(context)) {
                CaptureInput(false);
                Hide(kWheel);
            }
        }
        return RE::BSEventNotifyControl::kContinue;
    }
};
Watch watch;

std::string MappedEvent() {
    static std::string current;
    static auto next = std::chrono::steady_clock::time_point{};
    const auto now = std::chrono::steady_clock::now();
    if (now >= next) {
        current = settings::Load().GetString("Controls", "sEmoteEvent", "");
        next = now + std::chrono::seconds(1);
    }
    return current;
}
bool MatchesOpen(const RE::ButtonEvent& button, std::string_view mapped) {
    return (!mapped.empty() && mapped == button.QRawUserEvent().c_str()) || hotkeys::Matches(button, "Emote");
}
// Quick emote: false when there is nothing to replay, so the caller opens the wheel instead.
bool ReplayLast() {
    if (!Playable(lastEmote)) return false;
    const auto context = ReadContext(RE::PlayerCharacter::GetSingleton());
    if (!context.Allowed()) return true;
    if (lifecycle.State() == Lifecycle::Phase::playing) StopPlayback(false);
    if (lifecycle.Replay(context)) PlaySelected(lifecycle.Generation(), lastEmote);
    return true;
}
// Jump or attack cancels an emote. The FO4 dynamic-idle graph state only exits on movement, so cancel here
// and leave the press unconsumed for the game.
bool CancelsEmote(const RE::ButtonEvent& button) {
    const auto& action = button.QUserEvent();
    return button.QJustPressed() && !button.disabled && button.handled != RE::InputEvent::HANDLED_RESULT::kStop &&
        (action == "Jump" || action == "PrimaryAttack");
}
void HandleInput(RE::MenuControls* receiver, const RE::InputEvent* head) {
    for (auto* event = head; event; event = event->next) {
        const auto* button = event->As<RE::ButtonEvent>();
        if (button && button->QReleased())
            openingButton.Consume(std::to_underlying(button->device.get()),
                std::to_underlying(button->GetBSButtonCode()), true);
    }
    if (lifecycle.State() == Lifecycle::Phase::playing && playing && playing->kind == Kind::human)
        for (auto* event = head; event; event = event->next)
            if (const auto* button = event->As<RE::ButtonEvent>(); button && CancelsEmote(*button)) {
                StopPlayback();
                break;
            }
    const auto open = [](const RE::ButtonEvent& button) {
        const auto context = ReadContext(RE::PlayerCharacter::GetSingleton());
        if (!context.Allowed()) return;
        if (lifecycle.State() == Lifecycle::Phase::playing) StopPlayback();
        if (!lifecycle.Open(context)) return;
        openingElapsed = 0;
        // A held opener's release must not act inside the new wheel; a tap has already been released.
        if (!button.QReleased())
            openingButton = {std::to_underlying(button.device.get()), std::to_underlying(button.GetBSButtonCode())};
        Show(kWheel);
    };
    if ((lifecycle.State() == Lifecycle::Phase::idle || lifecycle.State() == Lifecycle::Phase::playing) && !entries.empty() &&
        ReadContext(RE::PlayerCharacter::GetSingleton()).Allowed()) {
        const auto mapped = MappedEvent();
        for (auto* event = head; event; event = event->next) {
            const auto* button = event->As<RE::ButtonEvent>();
            if (!button || !MatchesOpen(*button, mapped)) continue;
            if (button->disabled || event->handled == RE::InputEvent::HANDLED_RESULT::kStop) { keyOpener = {}; break; }
            const auto result = keyOpener.Update(button->QJustPressed(), button->QReleased(), button->QHeldDownSecs());
            if (button->QJustPressed() || result != TapHold::Result::none)
                const_cast<RE::ButtonEvent*>(button)->handled = RE::InputEvent::HANDLED_RESULT::kStop;
            if (result == TapHold::Result::hold || (result == TapHold::Result::tap && !ReplayLast())) open(*button);
            break;
        }
        // EmoteHold (D-pad Down) only opens on a hold: its tap stays the button's own action (favorites).
        for (auto* event = head; event; event = event->next) {
            const auto* button = event->As<RE::ButtonEvent>();
            if (!button || !hotkeys::Matches(*button, "EmoteHold")) continue;
            if (button->disabled || event->handled == RE::InputEvent::HANDLED_RESULT::kStop) holdOpener = {};
            else if (holdOpener.Update(button->QJustPressed(), button->QReleased(), button->QHeldDownSecs()) ==
                TapHold::Result::hold) {
                const_cast<RE::ButtonEvent*>(button)->handled = RE::InputEvent::HANDLED_RESULT::kStop;
                open(*button);
            }
            break;
        }
    } else {
        DisarmOpeners();
    }
    originalInput(receiver, head);
}
void Tick(RE::PlayerCharacter* player, float delta) {
    if (player != RE::PlayerCharacter::GetSingleton()) return;
    const auto wheelContext = ReadContext(player, true);
    if (!wheelContext.Allowed()) DisarmOpeners();
    if (lifecycle.CancelBlockedWheel(wheelContext)) {
        CaptureInput(false);
        Hide(kWheel);
    }
    if (lifecycle.State() == Lifecycle::Phase::opening && (openingElapsed += delta) > 1.5f) {
        Hide(kWheel);
        lifecycle.Reset();
    }
    if (selectionPending && lifecycle.State() == Lifecycle::Phase::closing) {
        closingElapsed += std::max(0.0f, delta);
        if (!wheelVisible && ReadContext(player).Allowed()) {
            selectionPending = false;
            PlaySelected(lifecycle.Generation(), selected_);
        } else if (closingElapsed > 1.5f) {
            selectionPending = false;
            lifecycle.Reset();
        }
    }
    if (!playing || lifecycle.State() != Lifecycle::Phase::playing) return;
    elapsed += std::max(0.0f, delta);
    if (playing->kind == Kind::icon) {
        if (!ReadContext(player).Allowed() || elapsed >= playing->duration) StopPlayback();
        return;
    }
    if (!idleRequested) {
        auto context = ReadContext(player);
        context.ordinaryCamera = true;  // the camera may still be tweening into third person
        if (!context.Allowed()) { StopPlayback(); return; }
        switch (thirdPersonWait.Advance(delta, player->Is3rdPersonVisible())) {
        case ThirdPersonWait::Step::wait: return;
        case ThirdPersonWait::Step::fail:
            spdlog::warn("emotes: third-person graph not ready after {:.1f}s (camera state {})",
                kThirdPersonTimeout, CameraStateID());
            StopPlayback();
            return;
        case ThirdPersonWait::Step::play:
            if (!StartIdle(player)) StopPlayback();
            return;
        }
    }
    if (!ReadContext(player).Allowed() ||
        (restoreFirstPerson && !RE::PlayerCamera::GetSingleton()->QCameraEquals(RE::CameraStates::k3rdPerson))) {
        StopPlayback();
        return;
    }
    const bool active = ClipPlaying(player, playingClip.c_str());
    orbitCamera = active && RE::PlayerCamera::GetSingleton()->QCameraEquals(RE::CameraStates::k3rdPerson);
    if (active && lifecycle.Confirm(lifecycle.Generation())) {
        confirmedAt = elapsed;
        Publish(*playing);
        spdlog::info("emotes: clip confirmed after {:.2f}s; local event sent for {:06X}", elapsed, playing->sourceID);
    }
    if (!lifecycle.Confirmed() && elapsed > kConfirmWindow) {
        auto* process = player->currentProcess;
        const auto* current = process && process->middleHigh ? process->middleHigh->currentIdle : nullptr;
        spdlog::warn("emotes: clip {} not observed within {:.1f}s (camera state {}, 3rd-person visible {}, "
            "currentIdle {:08X})", playingClip, kConfirmWindow, CameraStateID(), player->Is3rdPersonVisible(),
            current ? current->GetFormID() : 0);
        StopPlayback();
    } else if (lifecycle.Confirmed() && (!active || elapsed - confirmedAt >= playing->duration + 0.5f)) {
        StopPlayback();
    }
}
}

void Install() {
    if (updateRegistered) return;
    try {
        ReadCatalog();
        auto* ui = RE::UI::GetSingleton();
        auto* controls = RE::MenuControls::GetSingleton();
        if (!ui || !controls || !scaleformimages::Install() || !radialinput::Install())
            throw std::runtime_error("emote menu services unavailable");
        ui->RegisterMenu(kWheel, WheelMenu::Create);
        ui->RegisterMenu(kIndicator, IndicatorMenu::Create);
        ui->GetEventSource<RE::MenuOpenCloseEvent>()->RegisterSink(&watch);
        fusionframework::player::OnUpdate(410, &Tick);
        updateRegistered = true;
        REL::Relocation<std::uintptr_t> menuTable{*reinterpret_cast<std::uintptr_t*>(controls)};
        originalInput = reinterpret_cast<MenuInput>(menuTable.write_vfunc(0, &HandleInput));
        REL::Relocation<std::uintptr_t> thirdPersonTable{RE::VTABLE::ThirdPersonState[0]};
        originalSetFreeRotationMode = reinterpret_cast<SetFreeRotationModeFn>(
            thirdPersonTable.write_vfunc(0x13, &SetFreeRotationMode));
        spdlog::info("emotes: catalog and configurable input installed");
    } catch (const std::exception& error) {
        entries.clear();
        spdlog::warn("emotes unavailable: {}", error.what());
    }
}
void BeforeLoad() {
    loaded = false;
    DisarmOpeners();
    lifecycle.Reset();
    selectionPending = false;
    wheelVisible = false;
    CaptureInput(false);
    Hide(kWheel);
    StopPlayback();
}
void AfterLoad() { loaded = true; }
}
