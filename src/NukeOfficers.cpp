#include "NukeOfficers.h"
#include "fusionframework/PlayerUpdate.h"

#include "FormLookup.h"
#include "TalesSettings.h"
#include "NukeOfficersRules.h"

#include <format>
#include <functional>
#include <mutex>
#include <random>
#include <unordered_map>

namespace b21tfa::nukeofficers {
namespace {
constexpr std::string_view kSeventySix{"SeventySix.esm"};
constexpr std::string_view kFallout4{"Fallout4.esm"};
constexpr RE::TESFormID kNukeCodesID = 0x3DA647;   // Nuke_Codes
constexpr RE::TESFormID kNukeMasterID = 0x3CD064;  // Nuke_Master
constexpr RE::TESFormID kAppalachiaID = 0x01558C;  // AppalachiaLocation
// Sugar Grove, Spruce Knob and Monongah silo interiors, the Whitespring bunker and Forest Floodlands:
// the GetInCurrentLocation == 0 rows of every ScorchedSpawnLocation alias.
constexpr std::array<RE::TESFormID, 5> kExcludedIDs{0x0921AE, 0x092214, 0x092213, 0x129906, 0x095004};
constexpr RE::TESFormID kLocTypeSettlementID = 0x022611;   // Fallout4.esm
constexpr RE::TESFormID kLocationEdgeMarkerID = 0x038C13;  // Fallout4.esm
constexpr auto kNativeScript = "B21:B21_TFA_NukeOfficersNative";
constexpr auto kFallbackScript = "B21:B21_TFA_NukeOfficerFallback";
constexpr float kCheckSeconds = 60.0F;  // BACUP's Nuke_MasterScript retries the story event on the same period
constexpr float kDispatchTimeoutSeconds = 180.0F;
constexpr std::uint32_t kPersistentFlag = 1u << 10;
constexpr std::uint32_t kTemporaryFlag = 1u << 14;

// SpecialRefData, 0x18 bytes: { BGSLocationRefType*, UnloadedRefData { refID, parentSpaceID,
// cellKey } }. CommonLib only forward-declares it.
struct SpecialRef {
    RE::BGSLocationRefType* type;
    std::uint32_t refID;
    std::uint32_t parentSpaceID;
    std::uint32_t cellKey;
};
static_assert(sizeof(SpecialRef) == 0x18);

struct Candidate {
    RE::TESFormID location{};
    std::vector<RE::TESFormID> markers;
};

struct ForcedStart {
    bool active{};
    std::uint32_t eventID{};
    bool alreadyRun{};
    std::vector<std::pair<RE::BGSBaseAlias*, std::uint32_t>> flags;
};

std::mutex mutex;
RE::TESQuest* codes{};
RE::TESQuest* master{};
std::array<std::uint32_t, kSlots> officerAliases{};
std::array<std::uint32_t, kSlots> spawnAliases{};
std::vector<Candidate> pool;
std::unordered_map<RE::TESFormID, std::size_t> poolByMarker;
std::array<RE::TESFormID, kSlots> plan{};
Tracker tracker;
Settings config;
ForcedStart forced;
bool installed{};
bool loaded{};
float clock{};
float dispatchAge{-1.0F};  // >= 0 while a Papyrus fallback call has not reported back
std::mt19937 rng{std::random_device{}()};


bool Running(const RE::TESQuest* quest)
{
    return quest && (quest->data.flags & static_cast<std::uint16_t>(RE::QuestFlag::kEnabled)) != 0;
}

RE::NiPointer<RE::TESObjectREFR> AliasRef(std::uint32_t aliasID)
{
    const auto handle = codes->GetAliasedRef(aliasID);
    return handle.get();
}

// An unloaded, non-persistent edge marker fills its alias with a temporary stand-in that has no cell
// (TESQuest::FindRefsForAlias); PlaceActorAtMe cannot place an officer there.
bool Usable(RE::TESObjectREFR* ref)
{
    if (!ref || (ref->formFlags & kTemporaryFlag) != 0 || ref->IsDeleted()) return false;
    return (ref->formFlags & kPersistentFlag) != 0 || ref->GetParentCell();
}

RE::TESObjectREFR* ResolveMarker(RE::TESFormID id)
{
    auto* ref = id ? RE::TESForm::GetFormByID<RE::TESObjectREFR>(id) : nullptr;
    if (!ref || (ref->formFlags & kPersistentFlag) == 0 || ref->IsDisabled()) return nullptr;
    return Usable(ref) ? ref : nullptr;
}

RE::TESObjectREFR* FirstResolvable(const Candidate& candidate)
{
    for (const auto id : candidate.markers)
        if (auto* ref = ResolveMarker(id)) return ref;
    return nullptr;
}

bool FindAliases()
{
    std::array<bool, kSlots> officerFound{}, spawnFound{};
    for (auto* alias : codes->aliases) {
        if (!alias) continue;
        const std::string_view name{alias->aliasName.c_str()};
        for (std::size_t slot = 0; slot < kSlots; ++slot) {
            if (_stricmp(name.data(), std::format("Officer{:02}", slot).c_str()) == 0) {
                officerAliases[slot] = alias->aliasID;
                officerFound[slot] = true;
            } else if (_stricmp(name.data(), std::format("ScorchedSpawnMarker{:02}", slot).c_str()) == 0) {
                spawnAliases[slot] = alias->aliasID;
                spawnFound[slot] = true;
            }
        }
    }
    return std::ranges::all_of(officerFound, std::identity{}) && std::ranges::all_of(spawnFound, std::identity{});
}

void BuildPool()
{
    auto* data = RE::TESDataHandler::GetSingleton();
    auto* settlement = forms::LookupForm<RE::BGSKeyword>(kLocTypeSettlementID, kFallout4);
    auto* edgeMarker = forms::LookupForm<RE::BGSLocationRefType>(kLocationEdgeMarkerID, kFallout4);
    PoolRules rules{forms::LookupFormID(kAppalachiaID, kSeventySix), {}};
    for (const auto id : kExcludedIDs) rules.excluded.push_back(forms::LookupFormID(id, kSeventySix));
    if (!data || !edgeMarker || !rules.root) return;
    for (auto* location : data->GetFormArray<RE::BGSLocation>()) {
        if (!location) continue;
        Location view{location->GetFormID(), {}, false, {}};
        for (auto* step = location; step && view.lineage.size() < 64; step = step->parentLoc)
            view.lineage.push_back(step->GetFormID());
        view.settlement = settlement && location->GetKeywordIndex(settlement).has_value();
        const auto& rows = reinterpret_cast<const RE::BSTArray<SpecialRef>&>(location->specialRefs);
        for (const auto& row : rows)
            if (row.type == edgeMarker && row.refID) view.edgeMarkers.push_back(row.refID);
        if (!Eligible(view, rules)) continue;
        for (const auto marker : view.edgeMarkers) poolByMarker.emplace(marker, pool.size());
        pool.push_back({view.id, std::move(view.edgeMarkers)});
    }
}

Observation Observe()
{
    Observation seen{Running(master), Running(codes), {}};
    if (!seen.questRunning) return seen;
    for (std::size_t slot = 0; slot < kSlots; ++slot) {
        const auto marker = AliasRef(spawnAliases[slot]);
        seen.slots[slot] = {AliasRef(officerAliases[slot]) != nullptr, Usable(marker.get())};
    }
    return seen;
}

void Restore()
{
    for (auto& [alias, raw] : forced.flags) alias->flags = static_cast<RE::BGSBaseAlias::FLAGS>(raw);
    codes->eventID = forced.eventID;
    forced = {};
}

void ReloadSettings()
{
    const auto ini = settings::Load();
    Settings next;
    next.enabled = ini.GetBool("World", "bNukeOfficerFallback", true);
    next.checksBeforeFallback = std::clamp(static_cast<int>(ini.GetInt("World", "iNukeOfficerFallbackChecks", 3)), 0, 30);
    std::lock_guard lock(mutex);
    config = next;
}

bool Dispatch(const char* function)
{
    auto* game = RE::GameVM::GetSingleton();
    const auto vm = game ? game->GetVM() : nullptr;
    return vm && static_cast<RE::BSScript::IVirtualMachine*>(vm.get())->DispatchStaticCall(kFallbackScript, function,
        RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor>{});
}

void Update(RE::PlayerCharacter*, float)
{
    const auto* main = RE::Main::GetSingleton();
    const auto* ui = RE::UI::GetSingleton();
    const auto* timer = RE::BSTimer::GetSingleton();
    if (!main || !main->gameActive || main->freezeTime || !ui || ui->menuMode != 0 || !timer) return;
    const float seconds = timer->realTimeDelta;
    {
        std::lock_guard lock(mutex);
        if (!loaded) return;
        if (dispatchAge >= 0) {
            if ((dispatchAge += seconds) < kDispatchTimeoutSeconds) return;
            spdlog::warn("nuke officers: fallback script never reported back; checking again");
            dispatchAge = -1;
        }
        if ((clock += seconds) < kCheckSeconds) return;
        clock = 0;
    }
    ReloadSettings();
    std::unique_lock lock(mutex);
    const auto seen = Observe();
    const auto action = Step(tracker, config, seen);
    if (action == Action::None) return;
    const auto officers = std::ranges::count_if(seen.slots, &SlotView::officer);
    const auto* function = action == Action::ForceStart ? "ForceStart" : "RepairSlots";
    dispatchAge = 0;
    lock.unlock();
    if (!Dispatch(function)) {
        std::lock_guard relock(mutex);
        dispatchAge = -1;
        spdlog::error("nuke officers: could not call {}.{}", kFallbackScript, function);
        return;
    }
    spdlog::info("nuke officers: {} (Nuke_Codes running={} officers={}/{} after {} check(s) patience)", function,
        seen.questRunning, officers, kSlots, config.checksBeforeFallback);
}

bool BeginForcedStart(std::monostate)
{
    std::lock_guard lock(mutex);
    if (!installed || forced.active || Running(codes)) return false;
    forced.active = true;
    forced.eventID = codes->eventID;
    forced.alreadyRun = codes->alreadyRun;
    for (auto* alias : codes->aliases) {
        if (!alias || alias->flags.all(RE::BGSBaseAlias::FLAGS::kOptional)) continue;
        forced.flags.emplace_back(alias, alias->flags.underlying());
        alias->flags.set(RE::BGSBaseAlias::FLAGS::kOptional);
    }
    // Quest.Start refuses event-scoped quests, and a run-once quest that ran before cannot start again.
    codes->eventID = static_cast<std::uint32_t>(-1);
    if (codes->data.flags & static_cast<std::uint16_t>(RE::QuestFlag::kRunOnce)) codes->alreadyRun = false;
    spdlog::info("nuke officers: forcing Nuke_Codes start ({} required aliases made optional, alreadyRun was {})",
        forced.flags.size(), forced.alreadyRun);
    return true;
}

void EndForcedStart(std::monostate, bool started)
{
    std::lock_guard lock(mutex);
    if (!forced.active) return;
    const bool running = Running(codes);
    if (!running) codes->alreadyRun = forced.alreadyRun;
    Restore();
    if (running) spdlog::info("nuke officers: Nuke_Codes started by Tales (Start returned {})", started);
    else spdlog::warn("nuke officers: forced Nuke_Codes start failed (Start returned {})", started);
}

std::int32_t PreparePlan(std::monostate)
{
    std::lock_guard lock(mutex);
    plan.fill(0);
    if (!installed || !Running(codes)) return 0;
    std::vector<std::size_t> needing;
    std::vector<std::size_t> taken;
    for (std::size_t slot = 0; slot < kSlots; ++slot) {
        const auto marker = AliasRef(spawnAliases[slot]);
        const SlotView view{AliasRef(officerAliases[slot]) != nullptr, Usable(marker.get())};
        if (view.usableMarker)
            if (const auto it = poolByMarker.find(marker->GetFormID()); it != poolByMarker.end()) taken.push_back(it->second);
        if (NeedsMarker(view)) needing.push_back(slot);
    }
    std::vector<std::size_t> live;
    for (std::size_t i = 0; i < pool.size(); ++i)
        if (std::ranges::find(taken, i) == taken.end() && FirstResolvable(pool[i])) live.push_back(i);
    const auto picks = PickLocations(live.size(), {}, needing.size(), rng);
    for (std::size_t k = 0; k < picks.size(); ++k) {
        const auto& candidate = pool[live[picks[k]]];
        plan[needing[k]] = FirstResolvable(candidate)->GetFormID();
        spdlog::info("nuke officers: slot {} -> edge marker {:08X} in location {:08X}", needing[k], plan[needing[k]],
            candidate.location);
    }
    if (picks.size() < needing.size())
        spdlog::warn("nuke officers: {} slot(s) need a marker but only {} pool location(s) resolve", needing.size(),
            live.size());
    return static_cast<std::int32_t>(picks.size());
}

RE::TESObjectREFR* PlannedMarker(std::monostate, std::int32_t slot)
{
    std::lock_guard lock(mutex);
    return slot >= 0 && slot < static_cast<std::int32_t>(kSlots) ? ResolveMarker(plan[slot]) : nullptr;
}

std::int32_t SpawnPointAlias(std::monostate, std::int32_t slot)
{
    std::lock_guard lock(mutex);
    return installed && slot >= 0 && slot < static_cast<std::int32_t>(kSlots) ? static_cast<std::int32_t>(spawnAliases[slot]) : -1;
}

void Finished(std::monostate)
{
    std::lock_guard lock(mutex);
    dispatchAge = -1;
}

bool Bind(RE::BSScript::IVirtualMachine* vm)
{
    vm->BindNativeMethod(kNativeScript, "BeginForcedStart", BeginForcedStart);
    vm->BindNativeMethod(kNativeScript, "EndForcedStart", EndForcedStart);
    vm->BindNativeMethod(kNativeScript, "PreparePlan", PreparePlan);
    vm->BindNativeMethod(kNativeScript, "PlannedMarker", PlannedMarker);
    vm->BindNativeMethod(kNativeScript, "SpawnPointAlias", SpawnPointAlias);
    vm->BindNativeMethod(kNativeScript, "Finished", Finished);
    return true;
}
}  // namespace

void Install()
{
    std::lock_guard lock(mutex);
    if (installed) return;
    codes = forms::LookupForm<RE::TESQuest>(kNukeCodesID, kSeventySix);
    master = forms::LookupForm<RE::TESQuest>(kNukeMasterID, kSeventySix);
    if (!codes || !master) {
        spdlog::warn("nuke officers: Nuke_Codes or Nuke_Master missing from SeventySix.esm; fallback off");
        return;
    }
    if (!FindAliases()) {
        spdlog::warn("nuke officers: Nuke_Codes lacks the Officer00-07/ScorchedSpawnMarker00-07 aliases; fallback off");
        return;
    }
    BuildPool();
    std::size_t markers = 0;
    for (const auto& candidate : pool) markers += candidate.markers.size();
    if (pool.size() < kSlots) {
        spdlog::warn("nuke officers: only {} eligible edge-marker locations; fallback off", pool.size());
        return;
    }
    fusionframework::player::OnUpdate(310, Update);
    installed = true;
    spdlog::info("nuke officers: fallback ready, {} Appalachia locations with {} edge markers", pool.size(), markers);
}

void BeforeLoad()
{
    std::lock_guard lock(mutex);
    loaded = false;
    dispatchAge = -1;
    if (forced.active) {
        codes->alreadyRun = forced.alreadyRun;
        Restore();
    }
}

void OnGameLoaded()
{
    {
        std::lock_guard lock(mutex);
        if (!installed) return;
        loaded = true;
        clock = 0;
        tracker = {};
        dispatchAge = -1;
    }
    ReloadSettings();
}

bool RegisterPapyrus()
{
    auto* papyrus = F4SE::GetPapyrusInterface();
    return papyrus && papyrus->Register(Bind);
}
}  // namespace b21tfa::nukeofficers
