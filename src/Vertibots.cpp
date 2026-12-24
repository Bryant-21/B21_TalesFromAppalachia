#include "Vertibots.h"

#include "FormLookup.h"
#include "TalesSettings.h"
#include "VertibotRules.h"

#include <mutex>
#include <random>
#include <unordered_map>

namespace b21tfa::vertibots {
namespace {
constexpr std::string_view kSeventySix{"SeventySix.esm"};
constexpr RE::TESFormID kAirDropMarkerID = 0x017F68;      // SQ_AirDropMarker (ACTI, MustPersist)
constexpr RE::TESFormID kGovernmentDropID = 0x00FFE7;     // GQ_DropGovtMaster
constexpr RE::TESFormID kLaunchCardPatrolID = 0x3E133F;   // Nuke_LaunchCardPatrol
constexpr auto kScript = "B21:B21_TFA_VertibotNative";

struct Marker {
    RE::TESFormID id;
    Point position;
};

std::mutex mutex;
std::unordered_map<RE::TESFormID, std::vector<Marker>> markersByWorld;

Settings LoadSettings()
{
    const auto ini = settings::Load();
    Settings result;
    result.patrols = ini.GetBool("World", "bVertibotPatrols", result.patrols);
    result.patrolMinutes = std::clamp(static_cast<float>(ini.GetFloat("World", "fVertibotPatrolMinutes", result.patrolMinutes)), 5.0F, 240.0F);
    result.patrolChance = std::clamp(static_cast<int>(ini.GetInt("World", "iVertibotPatrolChance", result.patrolChance)), 0, 100);
    result.launchCard = ini.GetBool("World", "bLaunchCardPatrol", result.launchCard);
    result.launchCardMinutes = std::clamp(static_cast<float>(ini.GetFloat("World", "fLaunchCardPatrolMinutes", result.launchCardMinutes)), 1.0F, 240.0F);
    result.airDrops = ini.GetBool("World", "bRandomAirDrops", result.airDrops);
    result.airDropMinutes = std::clamp(static_cast<float>(ini.GetFloat("World", "fRandomAirDropMinutes", result.airDropMinutes)), 5.0F, 480.0F);
    result.airDropChance = std::clamp(static_cast<int>(ini.GetInt("World", "iRandomAirDropChance", result.airDropChance)), 0, 100);
    return result;
}

std::mt19937& Rng()
{
    static std::mt19937 rng{std::random_device{}()};
    return rng;
}

// The air drop markers are persistent, so every one sits in its worldspace's persistent cell even
// while its own cell is unloaded. Their positions never change; read them once per worldspace.
const std::vector<Marker>& Markers(RE::TESWorldSpace& world)
{
    const auto found = markersByWorld.find(world.GetFormID());
    if (found != markersByWorld.end()) return found->second;
    auto& markers = markersByWorld[world.GetFormID()];
    auto* base = forms::LookupForm(kAirDropMarkerID, kSeventySix);
    if (!base || !world.persistentCell) return markers;
    for (const auto& ref : world.persistentCell->references) {
        if (!ref || ref->GetObjectReference() != base || ref->IsDeleted() || ref->IsDisabled()) continue;
        markers.push_back({ref->GetFormID(), {ref->GetPositionX(), ref->GetPositionY(), ref->GetPositionZ()}});
    }
    spdlog::info("vertibots: {} air drop markers in worldspace {:08X}", markers.size(), world.GetFormID());
    return markers;
}

RE::TESObjectREFR* FindAirDropMarker(std::monostate, RE::TESObjectREFR* from, float minDistance, float maxDistance,
    bool random)
{
    auto* cell = from ? from->GetParentCell() : nullptr;
    auto* world = cell ? cell->worldSpace : nullptr;
    if (!world || !std::isfinite(minDistance) || !std::isfinite(maxDistance)) return nullptr;
    std::lock_guard lock(mutex);
    const auto& markers = Markers(*world);
    std::vector<Point> points;
    points.reserve(markers.size());
    for (const auto& marker : markers) points.push_back(marker.position);
    std::optional<double> roll;
    if (random) roll = std::uniform_real_distribution<double>{0.0, 1.0}(Rng());
    const auto pick = PickMarker(points, {from->GetPositionX(), from->GetPositionY(), from->GetPositionZ()}, minDistance,
        maxDistance, roll);
    if (!pick) {
        spdlog::info("vertibots: no air drop marker {:.0f}-{:.0f} units from {:08X}", minDistance, maxDistance, from->GetFormID());
        return nullptr;
    }
    return RE::TESForm::GetFormByID<RE::TESObjectREFR>(markers[*pick].id);
}

std::vector<float> Pulse(std::monostate, std::vector<float> state, float seconds, bool patrolBusy, bool launchCardBusy,
    bool airDropBusy)
{
    std::uniform_int_distribution<int> percent{0, 99};
    Rolls rolls{};
    {
        std::lock_guard lock(mutex);
        rolls = {percent(Rng()), percent(Rng())};
    }
    const auto step = Advance(Decode(state), seconds, {patrolBusy, launchCardBusy, airDropBusy}, rolls, LoadSettings());
    if (step.action != Action::None)
        spdlog::info("vertibots: pulse action={} clocks patrol={:.0f}s launchCard={:.0f}s airDrop={:.0f}s",
            static_cast<int>(step.action), step.clocks.patrol, step.clocks.launchCard, step.clocks.airDrop);
    const auto encoded = Encode(step);
    return {encoded.begin(), encoded.end()};
}

bool Bind(RE::BSScript::IVirtualMachine* vm)
{
    // Not tasklet-callable: the first call per worldspace walks the persistent cell's reference
    // array, which the main thread can grow while the VM runs.
    vm->BindNativeMethod(kScript, "FindAirDropMarker", FindAirDropMarker, false);
    vm->BindNativeMethod(kScript, "Pulse", Pulse, true);
    return true;
}
}

void Install()
{
    // FO4 refuses to restart a RunOnce quest, and both have to run again. The converter clears the
    // flag on newer masters, this covers the installed one.
    for (const auto id : {kGovernmentDropID, kLaunchCardPatrolID}) {
        auto* quest = forms::LookupForm<RE::TESQuest>(id, kSeventySix);
        if (!quest) {
            spdlog::warn("vertibots: SeventySix quest {:06X} not found", id);
            continue;
        }
        constexpr auto runOnce = static_cast<std::uint16_t>(RE::QuestFlag::kRunOnce);
        if (quest->data.flags & runOnce) {
            quest->data.flags = static_cast<std::uint16_t>(quest->data.flags & ~runOnce);
            spdlog::info("vertibots: {} ({:08X}) may run again", quest->GetFormEditorID(), quest->GetFormID());
        }
    }
}

bool RegisterPapyrus()
{
    auto* papyrus = F4SE::GetPapyrusInterface();
    return papyrus && papyrus->Register(Bind);
}
}
