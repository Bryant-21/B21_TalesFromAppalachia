#include "pch.h"
#include "RoamingEvents.h"

#include "EncounterSpawns.h"
#include "FormLookup.h"
#include "TalesSettings.h"
#include "RoamingEventRules.h"

#include <array>
#include <mutex>
#include <random>

namespace b21tfa::roaming {
namespace {
constexpr std::string_view kSeventySix{"SeventySix.esm"};
constexpr auto kScript = "B21:B21_TFA_RoamingEventsNative";
constexpr std::uint32_t kSaveVersion = 1;

struct Encounter {
    RE::TESFormID id;
    Kind kind;
};
constexpr std::array kEncounters{
    Encounter{0x00123F, Kind::Horde},  // GQ_Horde
    Encounter{0x186DEE, Kind::Swarm},  // GQ_Swarm
    Encounter{0x19B932, Kind::Boss},   // GQ_WanderingBoss
};

std::mutex mutex;  // guards state, settings and rng
State state;
Settings settings;
std::mt19937 rng{std::random_device{}()};

Settings LoadSettings()
{
    const auto ini = settings::Load();
    Settings result;
    result.enabled = ini.GetBool("World", "bRoamingEncounters", result.enabled);
    result.pulseSeconds = static_cast<float>(ini.GetFloat("World", "fRoamingPulseSeconds", result.pulseSeconds));
    result.chance = static_cast<int>(ini.GetInt("World", "iRoamingChance", result.chance));
    result.minLevel = static_cast<int>(ini.GetInt("World", "iRoamingMinLevel", result.minLevel));
    result.hordes = ini.GetBool("World", "bRoamingHordes", result.hordes);
    result.swarms = ini.GetBool("World", "bRoamingSwarms", result.swarms);
    result.bosses = ini.GetBool("World", "bRoamingBosses", result.bosses);
    result.spawnDistance = static_cast<float>(ini.GetFloat("World", "fRoamingSpawnDistance", result.spawnDistance));
    result.abandonDistance = static_cast<float>(ini.GetFloat("World", "fRoamingAbandonDistance", result.abandonDistance));
    result.swarmWavesMin = static_cast<int>(ini.GetInt("World", "iRoamingSwarmWavesMin", result.swarmWavesMin));
    result.swarmWavesMax = static_cast<int>(ini.GetInt("World", "iRoamingSwarmWavesMax", result.swarmWavesMax));
    return Sanitize(result);
}

bool Running(const RE::TESQuest* quest)
{
    return quest && (quest->data.flags & static_cast<std::uint16_t>(RE::QuestFlag::kEnabled)) != 0;
}

// The tracked encounter if it still runs, else any running roaming quest.
const Encounter* RunningEncounter(RE::TESFormID tracked, RE::TESQuest*& quest)
{
    const Encounter* found{};
    for (const auto& encounter : kEncounters) {
        auto* candidate = forms::LookupForm<RE::TESQuest>(encounter.id, kSeventySix);
        if (!Running(candidate)) continue;
        if (!found || candidate->GetFormID() == tracked) {
            found = &encounter;
            quest = candidate;
        }
    }
    return found;
}

int RandomInt(int low, int high)
{
    return std::uniform_int_distribution{low, high}(rng);
}

std::int32_t Pulse(std::monostate, RE::Actor* player, float seconds, bool inAppalachia, bool engaged, RE::TESObjectREFR* anchor)
{
    if (!player) return 0;
    std::lock_guard lock(mutex);
    settings = LoadSettings();
    World world;
    world.inAppalachia = inAppalachia;
    world.engaged = engaged;
    const auto* cell = player->GetParentCell();
    world.interior = !cell || cell->IsInterior();
    world.inCombat = player->IsInCombat();
    world.level = player->GetLevel();
    RE::TESQuest* quest{};
    if (const auto* encounter = RunningEncounter(state.active, quest)) {
        world.running = quest->GetFormID();
        world.runningKind = encounter->kind;
        // Indoors the anchor's coordinates mean nothing, so the abandon clock pauses there.
        if (anchor && !world.interior) world.anchorDistance = player->GetPosition().GetDistance(anchor->GetPosition());
    }
    const auto step = Advance(state, seconds, world, {RandomInt(0, 99), RandomInt(0, 1 << 20)}, settings);
    if (step.state.active != state.active)
        spdlog::info("roaming: tracking {:08X} (was {:08X})", step.state.active, state.active);
    state = step.state;
    if (step.action != 0)
        spdlog::info("roaming: pulse action={} level={} running={:08X} far={:.0f}s", step.action, world.level,
            world.running, state.farSeconds);
    return step.action;
}

RE::TESQuest* ActiveQuest(std::monostate)
{
    std::lock_guard lock(mutex);
    RE::TESQuest* quest{};
    RunningEncounter(state.active, quest);
    return quest;
}

RE::TESQuest* EncounterQuest(std::monostate, std::int32_t kind)
{
    for (const auto& encounter : kEncounters)
        if (static_cast<std::int32_t>(encounter.kind) == kind)
            return forms::LookupForm<RE::TESQuest>(encounter.id, kSeventySix);
    return nullptr;
}

// The ESS main-axis creature rolled for the player's location or the nearest parent that has one.
RE::BGSKeyword* CreatureKeyword(std::monostate, RE::Actor* player)
{
    for (auto* location = player ? player->GetCurrentLocation() : nullptr; location; location = location->parentLoc) {
        if (auto* keyword = encounters::RolledKeyword(location, 0)) return keyword;
    }
    return nullptr;
}

std::int32_t BossRankFor(std::monostate, RE::Actor* player)
{
    return BossRank(player ? player->GetLevel() : 1);
}

std::int32_t RollSwarmWaves(std::monostate)
{
    std::lock_guard lock(mutex);
    return SwarmWaves(settings, RandomInt(0, 1 << 20));
}

float SpawnDistance(std::monostate)
{
    std::lock_guard lock(mutex);
    return settings.spawnDistance;
}

bool Bind(RE::BSScript::IVirtualMachine* vm)
{
    vm->BindNativeMethod(kScript, "Pulse", Pulse, false);
    vm->BindNativeMethod(kScript, "ActiveQuest", ActiveQuest, false);
    vm->BindNativeMethod(kScript, "EncounterQuest", EncounterQuest, false);
    vm->BindNativeMethod(kScript, "CreatureKeyword", CreatureKeyword, false);
    vm->BindNativeMethod(kScript, "BossRank", BossRankFor, false);
    vm->BindNativeMethod(kScript, "SwarmWaves", RollSwarmWaves, false);
    vm->BindNativeMethod(kScript, "SpawnDistance", SpawnDistance, false);
    return true;
}
}

void Install()
{
    std::lock_guard lock(mutex);
    settings = LoadSettings();
    spdlog::info("roaming: enabled={} every {:.0f}s at {}% (hordes={} swarms={} bosses={}) min level {}", settings.enabled,
        settings.pulseSeconds, settings.chance, settings.hordes, settings.swarms, settings.bosses, settings.minLevel);
}

bool RegisterPapyrus()
{
    auto* papyrus = F4SE::GetPapyrusInterface();
    return papyrus && papyrus->Register(Bind);
}

void Revert()
{
    std::lock_guard lock(mutex);
    state = {};
}

void Save(const F4SE::SerializationInterface* serial)
{
    std::lock_guard lock(mutex);
    const auto kind = static_cast<std::int32_t>(state.kind);
    if (!serial->OpenRecord(kSaveTag, kSaveVersion) || !serial->WriteRecordData(state.sincePulse) ||
        !serial->WriteRecordData(state.active) || !serial->WriteRecordData(kind) || !serial->WriteRecordData(state.age) ||
        !serial->WriteRecordData(state.farSeconds))
        spdlog::error("roaming: could not save the encounter clock");
}

bool LoadRecord(const F4SE::SerializationInterface* serial, std::uint32_t type, std::uint32_t version, std::uint32_t length)
{
    if (type != kSaveTag) return false;
    State loaded;
    std::int32_t kind{};
    constexpr std::uint32_t kLength = sizeof(float) * 3 + sizeof(std::uint32_t) + sizeof(std::int32_t);
    if (version != kSaveVersion || length != kLength || !serial->ReadRecordData(loaded.sincePulse) ||
        !serial->ReadRecordData(loaded.active) || !serial->ReadRecordData(kind) || !serial->ReadRecordData(loaded.age) ||
        !serial->ReadRecordData(loaded.farSeconds)) {
        spdlog::error("roaming: unsupported encounter clock; starting fresh");
        return true;
    }
    loaded.active = loaded.active ? serial->ResolveFormID(loaded.active).value_or(0) : 0;
    loaded.kind = loaded.active && kind >= 1 && kind <= 3 ? static_cast<Kind>(kind) : Kind::None;
    std::lock_guard lock(mutex);
    state = loaded;
    return true;
}
}
