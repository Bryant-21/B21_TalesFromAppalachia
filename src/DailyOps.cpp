#include "pch.h"
#include "UiText.h"
#include "TalesUiClient.h"
#include "fusionui/fo4/Hud.h"
#include "FormLookup.h"
#include "HudOverlayRules.h"
#include "ScaleformTranslations.h"
#include "fusionui/FusionUI.h"
#include "fusionui/Icons.h"
#include "fusionui/fo4/HudGame.h"
#include "DailyOps.h"
#include "DailyOpsState.h"
#include "DailyOpsPresentation.h"
#include "ContextualLoot.h"
#include "GameIDs.h"
#include "PluginCatalog.h"
#include "PluginCatalogRules.h"
#include "QuestAreaGeometry.h"
#include "fusionframework/InputHandlers.h"

#include <array>
#include <atomic>
#include <chrono>
#include <map>
#include <mutex>
#include <nlohmann/json.hpp>
#include <unordered_map>

namespace b21tfa::dailyops {
namespace {
constexpr auto kScript = "B21:B21_TFA_DailyOpsNative";
using Report = hudoverlays::DailyOpsRun;
Report report;
std::mutex reportMutex;
std::atomic_uint32_t reportRevision{};
std::atomic_uint32_t generation{GetTickCount()};
std::unordered_map<RE::TESFormID, std::vector<RE::TESFormID>> referenceLists;
std::unordered_map<RE::TESFormID, RE::NiPoint3> entranceBounds;

void LoadReferences()
{
    referenceLists.clear();
    entranceBounds.clear();
    try {
        namespace catalog = b21tfa::catalog;
        const auto formKey = [](const nlohmann::json& text) {
            const auto key = text.is_string() ? catalog::ParseFormKey(text.get_ref<const std::string&>()) : std::nullopt;
            if (!key) throw std::runtime_error("Invalid form key in the Daily Ops catalog");
            return *key;
        };
        const auto keyOf = [](const nlohmann::json& entry, const std::string&) -> std::optional<std::string> {
            const auto found = entry.find("form");
            const auto key = found != entry.end() && found->is_string() ? catalog::ParseFormKey(found->get_ref<const std::string&>()) : std::nullopt;
            return key ? std::optional{key->plugin + ":" + std::to_string(key->id)} : std::nullopt;
        };
        std::map<std::string, nlohmann::json> lists, entrances;
        for (const auto& document : catalog::LoadDocuments("DailyOps")) {
            const auto version = document.json.find("version");
            if (version == document.json.end() || !version->is_number_integer() || version->get<int>() != 1) {
                spdlog::warn("Daily Ops: {}.json has unsupported version; skipped", document.plugin);
                continue;
            }
            if (const auto found = document.json.find("refs"); found != document.json.end()) catalog::MergeSection(lists, *found, keyOf);
            if (const auto found = document.json.find("entrances"); found != document.json.end()) catalog::MergeSection(entrances, *found, keyOf);
        }
        if (lists.empty()) throw std::runtime_error("No reference lists in DailyOps catalogs");
        // A missing list, member or entrance is skipped on its own.
        std::size_t skipped{};
        for (const auto& [name, list] : lists) {
            try {
                const auto owner = formKey(list.at("form"));
                auto* form = b21tfa::forms::LookupForm<RE::BGSListForm>(owner.id, owner.plugin);
                if (!form) throw std::runtime_error("reference list is not loaded");
                std::vector<std::uint32_t> members;
                for (const auto& member : list.at("members")) {
                    const auto key = member.is_string() ? catalog::ParseFormKey(member.get_ref<const std::string&>()) : std::nullopt;
                    const auto target = key ? b21tfa::forms::LookupFormID(key->id, key->plugin) : 0;
                    if (target) members.push_back(target);
                    else ++skipped;
                }
                referenceLists[form->formID] = std::move(members);
            } catch (const std::exception& error) {
                spdlog::warn("Daily Ops: reference list {} skipped: {}", name, error.what());
            }
        }
        if (skipped) spdlog::warn("Daily Ops: skipped {} reference list members that are not loaded", skipped);
        for (const auto& [name, entrance] : entrances) {
            try {
                const auto key = formKey(entrance.at("form"));
                const auto id = b21tfa::forms::LookupFormID(key.id, key.plugin);
                const auto bounds = entrance.at("bounds").get<std::array<float, 3>>();
                if (!id || std::ranges::any_of(bounds, [](float n) { return !std::isfinite(n) || n <= 0; }))
                    throw std::runtime_error("entrance is not loaded or has invalid bounds");
                entranceBounds.emplace(id, RE::NiPoint3{bounds[0], bounds[1], bounds[2]});
            } catch (const std::exception& error) {
                spdlog::warn("Daily Ops: entrance {} skipped: {}", name, error.what());
            }
        }
        spdlog::info("Daily Ops: loaded {} reference lists", referenceLists.size());
    } catch (const std::exception& error) {
        referenceLists.clear();
        entranceBounds.clear();
        spdlog::error("Daily Ops reference catalog: {}", error.what());
    }
}

bool ReferencesReady(std::monostate) { return !referenceLists.empty(); }
std::int32_t Count(std::monostate, RE::BGSListForm* list)
{
    const auto found = list ? referenceLists.find(list->formID) : referenceLists.end();
    return found != referenceLists.end() ? static_cast<std::int32_t>(found->second.size()) : 0;
}
RE::TESForm* Member(std::monostate, RE::BGSListForm* list, std::int32_t index)
{
    const auto found = list ? referenceLists.find(list->formID) : referenceLists.end();
    if (found == referenceLists.end() || index < 0 || static_cast<std::size_t>(index) >= found->second.size()) return nullptr;
    return RE::TESForm::GetFormByID(found->second[index]);
}

RE::TESObjectREFR* ReferenceAt(std::monostate, RE::BGSListForm* list, std::int32_t index)
{
    auto* form = Member({}, list, index);
    return form ? form->As<RE::TESObjectREFR>() : nullptr;
}

bool InStartArea(std::monostate, RE::TESObjectREFR* entrance)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    const auto found = entrance ? entranceBounds.find(entrance->formID) : entranceBounds.end();
    auto* node = entrance ? entrance->Get3D() : nullptr;
    if (!player || !node || found == entranceBounds.end() || player->GetParentCell() != entrance->GetParentCell()) return false;
    const auto local = node->world.rotate.Transpose() * (player->GetPosition() - node->world.translate);
    const auto bounds = found->second * std::abs(node->world.scale);
    return std::abs(local.x) <= bounds.x && std::abs(local.y) <= bounds.y && std::abs(local.z) <= bounds.z;
}

bool InUplinkArea(std::monostate, RE::TESObjectREFR* uplink)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player || !uplink) return false;
    return areas::Inside({player->GetPositionX(), player->GetPositionY(), player->GetPositionZ()},
        {uplink->GetPositionX(), uplink->GetPositionY(), uplink->GetPositionZ()}, 1024,
        player->GetParentCell() && player->GetParentCell() == uplink->GetParentCell());
}

class ActiveClock : public RE::BSTEventSink<RE::MenuOpenCloseEvent> {
public:
    float Read()
    {
        std::lock_guard lock(mutex);
        const auto now = std::chrono::steady_clock::now();
        if (!paused) seconds += std::chrono::duration<double>(now - previous).count();
        previous = now;
        const auto* ui = RE::UI::GetSingleton();
        paused = !ui || ui->menuMode > 0;
        return static_cast<float>(seconds);
    }
    RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent&,
        RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
    {
        Read();
        return RE::BSEventNotifyControl::kContinue;
    }
private:
    std::mutex mutex;
    std::chrono::steady_clock::time_point previous = std::chrono::steady_clock::now();
    double seconds = 0;
    bool paused = true;
};
ActiveClock activeClock;


float ActiveSeconds(std::monostate) { return activeClock.Read(); }
std::int32_t ClockEpoch(std::monostate) { return static_cast<std::int32_t>(generation.load()); }
std::int32_t Day(std::monostate)
{
    // A local rotation with a fixed 17:00 UTC reset.
    return static_cast<std::int32_t>(std::chrono::floor<std::chrono::days>(
        std::chrono::system_clock::now() - std::chrono::hours(17)).time_since_epoch().count());
}
std::int64_t RewardSeconds()
{
    return std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count() - DailyClaims::unixEpoch;
}
std::vector<std::int32_t> InitialRewardCooldowns(std::monostate, std::int32_t previousDay, std::int32_t tiers)
{
    if (previousDay < -1 || tiers < 0 || tiers > 7) return {};
    const auto claims = DailyClaims::FromLegacy(RewardSeconds(), previousDay, static_cast<std::uint8_t>(tiers));
    return {static_cast<std::int32_t>(claims.readyAt[0]), static_cast<std::int32_t>(claims.readyAt[1]),
        static_cast<std::int32_t>(claims.readyAt[2])};
}
std::vector<std::int32_t> ClaimRewards(std::monostate, std::vector<std::int32_t> readyAt, std::int32_t rank)
{
    if (readyAt.size() != 3 || rank < 0 || rank > 3 ||
        std::ranges::any_of(readyAt, [](auto seconds) { return seconds < 0; })) return {};
    DailyClaims claims{{readyAt[0], readyAt[1], readyAt[2]}};
    const auto now = RewardSeconds();
    const auto prior = claims.CoolingTiers(now);
    const auto fresh = claims.Claim(now, static_cast<std::uint8_t>(rank));
    return {static_cast<std::int32_t>(claims.readyAt[0]), static_cast<std::int32_t>(claims.readyAt[1]),
        static_cast<std::int32_t>(claims.readyAt[2]), fresh, prior};
}

// Papyrus cannot take a struct back, so the roll is read through the Rolled* calls that follow it.
contextual_loot::DailyOpsRewards rolled;
std::mutex rolledMutex;

std::vector<RE::TESForm*> RollRewards(std::monostate, std::int32_t prior, std::int32_t rank, bool doubleMutation)
{
    if (prior < 0 || prior > 7 || rank < 0 || rank > 3) return {};
    auto next = contextual_loot::RollDailyOpsRewards(static_cast<std::uint8_t>(prior), static_cast<std::uint8_t>(rank), doubleMutation);
    const std::lock_guard lock{rolledMutex};
    rolled = std::move(next);
    return rolled.forms;
}
std::vector<std::int32_t> RolledCounts(std::monostate)
{
    const std::lock_guard lock{rolledMutex};
    return rolled.counts;
}
std::vector<std::int32_t> RolledRows(std::monostate)
{
    const std::lock_guard lock{rolledMutex};
    return rolled.rows;
}
std::int32_t RolledXP(std::monostate)
{
    const std::lock_guard lock{rolledMutex};
    return rolled.xp;
}

// The operation report, drawn natively over the paused game: the ranking page,
// then the rewards page on VIEW REWARDS; EXIT, Esc, Tab or B closes it.
class ReportMenu final : public b21tfa::talesui::Client {
public:
    void OnContextCreated(const fusionui::FrameContext& context) override
    {
        fusionui::fo4::InitContext();
        fusionui::icons::Load(context.d3d);
    }
    void Draw(const fusionui::FrameContext& context) override
    {
        if (const auto revision = reportRevision.load(); revision != shown_) {
            shown_ = revision;
            Report run;
            {
                std::lock_guard lock(reportMutex);
                run = report;
            }
            run.rankSeconds = Rules{}.rankSeconds;
            view_ = hudoverlays::DailyOpsView(run, [](const char* key, const char* english) { return translations::TranslateOr(key, english); });
        }
        fusionui::icons::Load(context.d3d);
        view_.age += ImGui::GetIO().DeltaTime;
        fusionui::screens::hud::Palette palette;
        palette.hud = fusionui::common::HudColor();
        fusionui::fo4::BeginMenu("##dailyops-report", 0.0F, fusionui::fo4::kFo76Stage);
        const int clicked = fusionui::screens::hud::DailyOpsReportScreen(view_, palette, 1.0F);
        fusionui::fo4::EndMenu();
        const bool accept = ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter) ||
            ImGui::IsKeyPressed(ImGuiKey_GamepadFaceDown) || clicked == 0;
        const bool cancel = ImGui::IsKeyPressed(ImGuiKey_Escape) || ImGui::IsKeyPressed(ImGuiKey_Tab) ||
            ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight) || ImGui::IsKeyPressed(ImGuiKey_GamepadStart) || clicked == 1;
        if (cancel) {
            RE::UIUtils::PlayMenuSound("UIMenuCancel");
            fusionui::Close(*this);
        } else if (accept && !view_.rewardsPage) {
            RE::UIUtils::PlayMenuSound("UIMenuOK");
            view_.rewardsPage = true;
            view_.age = 0;
        }
    }

private:
    fusionui::screens::hud::DailyOpsReport view_;
    std::uint32_t shown_{};
} reportMenu;

void Close() { fusionui::Close(reportMenu); }

std::atomic_bool operationActive{false};

// The converted Daily Ops music tracks pick Uplink or Decryption by DailyOps_GameMode_Index.
// Leave() resets the snapshot in Papyrus and only publishes it.
void SyncOperation(const State& state)
{
    const bool active = state.phase != Phase::Idle && state.phase != Phase::Report;
    operationActive = active;
    if (!active) return;
    if (auto* modeIndex = forms::LookupForm<RE::TESGlobal>(0x5C65E4, "SeventySix.esm"))
        modeIndex->value = static_cast<float>(state.mode);
}

std::vector<float> Transition(std::monostate, std::vector<float> encoded, std::int32_t action,
    std::int32_t argument, float seconds, bool occupied, std::vector<float> settings)
{
    auto decoded = State::Resume(encoded);
    if (!decoded || settings.size() != 9) return {};
    Rules rules;
    std::copy_n(settings.begin(), 3, rules.rankSeconds.begin());
    for (unsigned i = 0; i < 3; ++i) {
        if (!std::isfinite(settings[i + 3]) || settings[i + 3] < 1 || settings[i + 3] > 1000 ||
            std::floor(settings[i + 3]) != settings[i + 3]) return {};
        rules.kills[i] = static_cast<std::uint32_t>(settings[i + 3]);
    }
    rules.uplinkOccupied = settings[6];
    rules.uplinkEmpty = settings[7];
    rules.lootingSeconds = settings[8];
    if (!rules.Valid()) return {};
    auto& state = *decoded;
    const auto previous = state;
    switch (action) {
    case 0:
        if (argument >= 0 && argument <= 1) state.Begin(static_cast<Mode>(argument));
        break;
    case 1: state.Start(); break;
    case 2:
        if (argument >= 0 && state.Activate(argument) && state.mode == Mode::Decryption && state.round == 3)
            state.Complete(rules);
        break;
    case 3: state.Kill(argument != 0, rules); break;
    case 4: state.Tick(seconds, occupied, false, rules); break;
    default: return {};
    }
    presentation::Transition(previous, state);
    SyncOperation(state);
    return state.Encode();
}

void PublishHUD(std::monostate, std::vector<float> encoded, std::string location, bool occupied, std::int32_t target)
{
    const auto state = State::Decode(encoded);
    if (state) SyncOperation(*state);
    if (!state || target < 0 || target > 1000 || state->elapsed >= static_cast<float>(UINT32_MAX) ||
        state->lootRemaining >= static_cast<float>(UINT32_MAX)) return;
    presentation::Publish(*state, std::move(location), occupied, static_cast<std::uint32_t>(target));
}

// FO76 stations need a three-second hold, which FO4 activator records cannot express. ActivateHandler
// activates on release, so a press that starts on a usable station is withheld from it until release
// and the station is activated once the hold completes.
constexpr float kHoldSeconds = 3;
bool activateHooked{};
std::mutex holdMutex;
std::array<RE::TESFormID, 3> holdable{};
RE::TESFormID holding{}, completed{};
bool pressed{};

RE::NiPointer<RE::TESObjectREFR> HoldablePick()
{
    static REL::Relocation<void**> caster{ids::ViewCaster::Singleton};
    static REL::Relocation<RE::ObjectRefHandle* (*)(void*, RE::ObjectRefHandle*)> pick{ids::ViewCaster::QActivatePickRef};
    if (!*caster) return {};
    RE::ObjectRefHandle handle;
    auto ref = pick(*caster, &handle)->get();
    if (ref && std::ranges::find(holdable, ref->formID) != holdable.end()) return ref;
    return {};
}

bool ActivationEnabled()
{
    using enum RE::OtherInputEvents::OTHER_EVENT_FLAG;
    auto* input = RE::BSInputEnableManager::GetSingleton();
    if (!input) return false;
    RE::BSAutoLock lock(input->cacheLock);
    return input->forceOtherInputEventsFlags.any(kActivation) || input->cachedOtherInputEventsFlags.all(kActivation);
}

// A hold on a station is ours: the engine never sees it.
bool OnActivateButton(void*, RE::ButtonEvent& buttonEvent)
{
    const auto* event = &buttonEvent;
    std::unique_lock lock(holdMutex);
    auto station = HoldablePick();
    // The release is lost when a menu takes input mid-hold, so every new press restarts tracking.
    if (event->QJustPressed()) {
        pressed = station && ActivationEnabled();
        holding = pressed ? station->formID : 0;
    }
    if (!pressed) {
        lock.unlock();
        presentation::SetHoldProgress(-1);
        return false;
    }
    pressed = event->QPressed();
    if (!pressed || !station || station->formID != holding) holding = 0;
    const bool done = holding && event->QHeldDownSecs() >= kHoldSeconds;
    if (done) completed = std::exchange(holding, 0);
    const auto progress = holding ? event->QHeldDownSecs() / kHoldSeconds : -1.0F;
    lock.unlock();
    presentation::SetHoldProgress(done ? 1.0F : progress);
    if (done) station->ActivateRef(RE::PlayerCharacter::GetSingleton(), nullptr, 1, false, false, false);
    return true;
}

std::int32_t HoldStations(std::monostate, std::vector<float> encoded, std::vector<RE::TESObjectREFR*> stations)
{
    const auto state = State::Decode(encoded);
    std::int32_t mask = 0;
    std::lock_guard lock(holdMutex);
    holdable = {};
    for (std::uint32_t i = 0; state && i < stations.size() && i < holdable.size(); ++i) {
        if (stations[i] && state->CanActivate(i)) {
            holdable[i] = stations[i]->formID;
            mask |= 1 << i;
        }
    }
    return mask;
}

bool ConsumeHold(std::monostate, RE::TESObjectREFR* station)
{
    std::lock_guard lock(holdMutex);
    if (!activateHooked) return true;
    if (!station || completed != station->formID) return false;
    completed = 0;
    return true;
}

void ShowReport(std::monostate, std::string location, std::string mode, std::string enemy,
    std::string mutation, float elapsed, std::int32_t rank, std::int32_t prior,
    std::vector<std::string> rewards, std::vector<std::int32_t> counts, bool doubleMutation)
{
    constexpr std::size_t rows = 12;
    if (rewards.size() > rows && rewards.size() == counts.size()) {
        // The report holds twelve rows; FO76's full reward bundle can roll more distinct items.
        std::int32_t rest = 0;
        for (auto i = rows - 1; i < counts.size(); ++i) rest += std::max(counts[i], 0);
        rewards.resize(rows - 1);
        counts.resize(rows - 1);
        rewards.emplace_back(i18n::Text("Other rewards"));
        counts.push_back(rest);
    }
    if (!std::isfinite(elapsed) || elapsed < 0 || elapsed >= static_cast<float>(UINT32_MAX) ||
        rank < 0 || rank > 3 || prior < 0 || prior > 7 || rewards.size() != counts.size() ||
        rewards.size() < 3 || rewards.size() > 12 ||
        std::any_of(counts.begin(), counts.end(), [](auto n) { return n < 0; }) ||
        std::any_of(counts.begin() + 3, counts.end(), [](auto n) { return n == 0; })) return;
    const auto epoch = generation.load();
    F4SE::GetTaskInterface()->AddTask([epoch, next = Report{std::move(location), std::move(mode),
        std::move(enemy), std::move(mutation), elapsed, static_cast<unsigned>(rank), static_cast<unsigned>(prior),
        std::move(rewards), std::move(counts), doubleMutation}] {
        if (epoch != generation) return;
        { std::lock_guard lock(reportMutex); report = next; }
        ++reportRevision;
        fusionui::Open(reportMenu);
    });
}

bool Bind(RE::BSScript::IVirtualMachine* vm)
{
    vm->BindNativeMethod(kScript, "Transition", Transition);
    vm->BindNativeMethod(kScript, "ShowReport", ShowReport);
    vm->BindNativeMethod(kScript, "PublishHUD", PublishHUD);
    vm->BindNativeMethod(kScript, "ActiveSeconds", ActiveSeconds);
    vm->BindNativeMethod(kScript, "Day", Day);
    vm->BindNativeMethod(kScript, "InitialRewardCooldowns", InitialRewardCooldowns);
    vm->BindNativeMethod(kScript, "ClaimRewards", ClaimRewards);
    vm->BindNativeMethod(kScript, "RollRewards", RollRewards);
    vm->BindNativeMethod(kScript, "RolledCounts", RolledCounts);
    vm->BindNativeMethod(kScript, "RolledRows", RolledRows);
    vm->BindNativeMethod(kScript, "RolledXP", RolledXP);
    vm->BindNativeMethod(kScript, "ClockEpoch", ClockEpoch);
    vm->BindNativeMethod(kScript, "ReferencesReady", ReferencesReady);
    vm->BindNativeMethod(kScript, "Count", Count);
    vm->BindNativeMethod(kScript, "Member", Member);
    vm->BindNativeMethod(kScript, "ReferenceAt", ReferenceAt);
    vm->BindNativeMethod(kScript, "InStartArea", InStartArea);
    vm->BindNativeMethod(kScript, "InUplinkArea", InUplinkArea);
    vm->BindNativeMethod(kScript, "HoldStations", HoldStations);
    vm->BindNativeMethod(kScript, "ConsumeHold", ConsumeHold);
    return true;
}
}

bool RegisterPapyrus() { return F4SE::GetPapyrusInterface()->Register(Bind); }
bool OperationActive() { return operationActive; }
void Install()
{
    LoadReferences();
    presentation::Install();
    fusionui::Register(reportMenu, {.name = "B21DailyOpsReport", .modal = true, .pausesGame = true});
    if (!activateHooked)
        activateHooked = fusionframework::input::AddButtonHandler(fusionframework::input::Button::kActivate, 100, &OnActivateButton);
    if (auto* ui = RE::UI::GetSingleton()) {
        ui->RegisterSink<RE::MenuOpenCloseEvent>(&activeClock);
    }
}
void BeforeLoad()
{
    ++generation;
    operationActive = false;
    Close();
    presentation::Clear();
    std::lock_guard lock(holdMutex);
    holdable = {};
    holding = completed = 0;
    pressed = false;
}
}
