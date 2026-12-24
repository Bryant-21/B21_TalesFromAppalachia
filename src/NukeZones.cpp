#include "pch.h"
#include "fusionframework/PlayerUpdate.h"
#include "MenuRefs.h"
#include "FormLookup.h"
#include "NukeZones.h"
#include "NukeZoneState.h"
#include "NukeZoneJournal.h"
#include "NukePopulation.h"
#include "GameIDs.h"
#include "LeveledLists.h"
#include "PapyrusCompat.h"
#include "QuestNotifications.h"

#include <RE/E/ExtraAliasInstanceArray.h>
#include <RE/E/ExtraLeveledCreature.h>
#include <RE/T/TESLevCharacter.h>
#include <atomic>
#include <mutex>
#include <nlohmann/json.hpp>
#include <unordered_map>
#include <unordered_set>

namespace b21tfa::nukes {
namespace {
using Json = nlohmann::json;
struct Change {
    std::uint32_t original{}, replacement{}, world{};
    float x{}, y{};
    bool initiallyDisabled{};
    bool died{};
    int repick{kRepickNone};
};
std::unordered_map<std::uint32_t, Change> changes;
std::unordered_set<std::uint32_t> replacements;
std::mutex stateMutex;
std::vector<Zone> respawnZones;
// The live zones for leveled-list rolls. Its own lock: rolls run inside Refresh, which holds stateMutex.
std::mutex zonesMutex;
std::vector<Zone> liveZones;
std::unordered_set<std::uint32_t> zoneRolls;  // refs whose own leveled pick ran inside a live zone
std::atomic_uint32_t generation{};
std::atomic_bool pending{};
std::atomic_bool restoring{};  // re-rolled refs wait, unloaded, to roll back outside the zone
bool ready{};
bool loaded{}, active{}, eventClockActive{};
double clockRemainder{};
std::unordered_map<std::uint32_t, std::vector<SpawnPoint>> spawnPoints;
struct Announcement { RE::TESQuest* quest{}; std::uint32_t instance{}; float delay{1.0F}; };
std::vector<Announcement> announcements;

bool DispatchWildlife(RE::Actor* actor, const char* method)
{
    auto* game = RE::GameVM::GetSingleton();
    const auto vm = game ? game->GetVM() : nullptr;
    auto* data = RE::TESDataHandler::GetSingleton();
    auto* quest = data ? b21tfa::forms::LookupForm<RE::TESQuest>(0xFFF112, "B21_TalesFromAppalachia.esm") : nullptr;
    if (!vm || !quest) return false;
    auto& policy = vm->GetObjectHandlePolicy();
    const auto handle = policy.GetHandleForObject(RE::BSScript::GetVMTypeID<RE::TESQuest>(), quest);
    const RE::BSTThreadScrapFunction<bool(RE::BSScrapArray<RE::BSScript::Variable>&)> args{
        [id = actor->GetFormID()](RE::BSScrapArray<RE::BSScript::Variable>& out) {
            out.resize(1);
            out[0] = static_cast<std::int32_t>(id);
            return true;
        }};
    return handle != policy.EmptyHandle() && vm->DispatchMethodCall(handle,
        "B21:B21_TFA_NukeWildlife", method, args, RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor>{});
}

class Deaths final : public RE::BSTEventSink<RE::TESDeathEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESDeathEvent& event, RE::BSTEventSource<RE::TESDeathEvent>*) override
    {
        if (!event.dead || !event.actorDying || event.actorDying.get() == RE::PlayerCharacter::GetSingleton())
            return RE::BSEventNotifyControl::kContinue;
        {
            std::lock_guard lock(stateMutex);
            if (!loaded || !active) return RE::BSEventNotifyControl::kContinue;
        }
        const auto epoch = generation.load();
        const RE::NiPointer<RE::Actor> victim(event.actorDying->As<RE::Actor>());
        if (!victim) return RE::BSEventNotifyControl::kContinue;
        F4SE::GetTaskInterface()->AddTask([victim, epoch] {
            if (epoch != generation) return;
            const bool accepted = DispatchWildlife(victim.get(), "HandleDeathID");
            if (!accepted) spdlog::warn("nuke zones: corpse resource callback rejected actor={:08X}", victim->GetFormID());
        });
        return RE::BSEventNotifyControl::kContinue;
    }
};
Deaths deaths;

void Tick(RE::PlayerCharacter*, float)
{
    const auto* ui = RE::UI::GetSingleton();
    const auto* main = RE::Main::GetSingleton();
    const auto* timer = RE::BSTimer::GetSingleton();
    std::vector<RE::TESQuest*> announce;
    float elapsed{};
    {
        std::lock_guard lock(stateMutex);
        const bool playing = loaded && (active || eventClockActive) && ui && main && main->gameActive && !main->freezeTime &&
            ui->menuMode == 0 && ui->itemMenuMode.load_unchecked() == 0;
        if (loaded && ui && main && main->gameActive && !main->freezeTime &&
            ui->menuMode == 0 && ui->itemMenuMode.load_unchecked() == 0 && menurefs::IsOpen("HUDMenu")) {
            for (auto it = announcements.begin(); it != announcements.end();) {
                if (it->quest->currentInstanceID != it->instance || !(it->quest->data.flags & 1)) {
                    it = announcements.erase(it);
                } else if ((it->delay -= timer ? timer->realTimeDelta : 0) <= 0) {
                    announce.push_back(it->quest);
                    it = announcements.erase(it);
                } else ++it;
            }
        }
        // Papyrus timers use the global speed multiplier; the zone must count real play time through VATS.
        elapsed = AdvanceClock(clockRemainder, timer ? timer->realTimeDelta : 0, playing);
    }
    for (auto* quest : announce) {
        using DisplayStarted = void (*)(RE::TESQuest*);
        static REL::Relocation<DisplayStarted> display{ids::NukeEvents::DisplayQuestStarted};
        display(quest);
        spdlog::info("nuke quest announcement: sent quest={:08X} instance={} name={} art={}",
            quest->GetFormID(), quest->currentInstanceID, quest->fullName.c_str(), quest->swfFile.c_str());
    }
    if (!elapsed) return;
    auto* game = RE::GameVM::GetSingleton();
    const auto vm = game ? game->GetVM() : nullptr;
    auto* data = RE::TESDataHandler::GetSingleton();
    auto* quest = data ? b21tfa::forms::LookupForm<RE::TESQuest>(0xFFF112, "B21_TalesFromAppalachia.esm") : nullptr;
    bool accepted = false;
    if (vm && quest) {
        auto& policy = vm->GetObjectHandlePolicy();
        const auto handle = policy.GetHandleForObject(RE::BSScript::GetVMTypeID<RE::TESQuest>(), quest);
        const RE::BSTThreadScrapFunction<bool(RE::BSScrapArray<RE::BSScript::Variable>&)> args{
            [elapsed](RE::BSScrapArray<RE::BSScript::Variable>& out) {
                out.resize(1);
                out[0] = elapsed;
                return true;
            }};
        if (handle != policy.EmptyHandle()) accepted = vm->DispatchMethodCall(handle,
            "B21:B21_TFA_NukeRuntime", "AdvanceZones", args, RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor>{});
    }
    if (!accepted) {
        std::lock_guard lock(stateMutex);
        clockRemainder += elapsed;
    }
}

void RemoveReplacement(RE::TESObjectREFR* ref)
{
    if (!ref) return;
    ref->Disable();
    ref->SetWantsDelete(true);
    ref->MarkAsDeleted();
}

bool Restore(Change& change)
{
    auto* replacement = change.replacement ? RE::TESForm::GetFormByID<RE::TESObjectREFR>(change.replacement) : nullptr;
    auto* spawnedActor = replacement ? replacement->As<RE::Actor>() : nullptr;
    change.died = change.died || (spawnedActor && spawnedActor->IsDead(false));
    if (replacement) {
        RemoveReplacement(replacement);
        replacements.erase(change.replacement);
        change.replacement = 0;
    }
    auto* original = RE::TESForm::GetFormByID<RE::TESObjectREFR>(change.original);
    if (!original) return false;
    if (change.initiallyDisabled) original->Disable();
    else {
        original->Enable(false);
        auto* actor = original->As<RE::Actor>();
        if (change.died && actor && !actor->IsDead(false)) actor->KillImpl(nullptr, 1000000.0F, false, true);
    }
    return true;
}

bool Replaceable(RE::TESObjectREFR* ref)
{
    auto* actor = ref->As<RE::Actor>();
    if (!actor) return true;
    auto* npc = ref->GetObjectReference()->As<RE::TESNPC>();
    using Flag = RE::ACTOR_BASE_DATA::Flag;
    return actor != RE::PlayerCharacter::GetSingleton() && npc &&
        actor->boolFlags.none(RE::Actor::BOOL_FLAGS::kEssential, RE::Actor::BOOL_FLAGS::kProtected,
            RE::Actor::BOOL_FLAGS::kIsCommandedActor, RE::Actor::BOOL_FLAGS::kScenePackage) &&
        npc->actorData.actorBaseFlags.none(Flag::kUnique, Flag::kEssential, Flag::kProtected, Flag::kInvulnerable);
}

bool CanReplace(RE::TESObjectREFR* ref) { return !ref->IsDisabled() && Replaceable(ref); }

bool DisabledByOthers(RE::TESObjectREFR* ref) { return ref->IsDisabled() && !leveled::DisabledForEmptyRoll(ref); }

// The list an actor's own template rolls: its original base's TPLT chain.
RE::TESForm* TemplateList(RE::Actor* actor)
{
    auto* leveled = actor->extraList ? actor->extraList->GetByType<RE::ExtraLeveledCreature>() : nullptr;
    RE::TESForm* form = leveled ? leveled->originalBase : nullptr;
    for (int depth = 0; form && depth < 8; ++depth) {
        if (form->Is(RE::ENUM_FORM_ID::kLVLN)) return form;
        auto* npc = form->As<RE::TESNPC>();
        form = npc ? npc->baseTemplateForm : nullptr;
    }
    return nullptr;
}

// CommonLibF4 has no XLIB class: BSExtraData, then TESLevItem* pLevItem.
struct ExtraLeveledItemBase : RE::BSExtraData {
    RE::TESLevItem* list;
};
static_assert(sizeof(ExtraLeveledItemBase) == 0x20);

// Converted FO76 flora and veins keep their placed leveled list as XLIB.
RE::TESForm* PlacedLeveledItem(RE::TESObjectREFR* ref)
{
    auto* extra = ref->extraList ? ref->extraList->GetByType(RE::EXTRA_DATA_TYPE::kLeveledItemBase) : nullptr;
    return extra ? static_cast<ExtraLeveledItemBase*>(extra)->list : nullptr;
}

// A ref re-rolls in a zone when its template or placed list reaches 849 on a nuke region.
int RepickKind(RE::TESObjectREFR* ref)
{
    if (DisabledByOthers(ref)) return kRepickNone;
    if (auto* actor = ref->As<RE::Actor>())
        return Replaceable(ref) && leveled::ReachesNukeZone(TemplateList(actor)) ? kRepickActor : kRepickNone;
    return leveled::ReachesNukeZone(PlacedLeveledItem(ref)) ? kRepickItem : kRepickNone;
}

// Enable on a disabled ref re-runs its leveled pick: a placed item's XLIB list, or with
// reset-inventory an actor's template (RecalcLeveledActor), inventory and outfit.
void Repick(RE::TESObjectREFR* ref)
{
    auto* actor = ref->As<RE::Actor>();
    if (!ref->IsDisabled()) ref->Disable();
    ref->Enable(actor != nullptr);
}

bool TakeZoneRoll(std::uint32_t ref)
{
    std::lock_guard lock(zonesMutex);
    return zoneRolls.erase(ref) != 0;
}

// CommonLibF4 leaves TESObjectCELL::navMeshes opaque; it is this single array.
struct CellNavMeshes {
    RE::BSTArray<RE::BSTSmartPointer<RE::NavMesh>> meshes;
};
static_assert(sizeof(CellNavMeshes) == 0x18);

void CollectSpawnPoints(const std::vector<Zone>& zones)
{
    spawnPoints.clear();
    auto* tes = RE::TES::GetSingleton();
    auto* grid = tes && !tes->interiorCell && !zones.empty() ? tes->gridCells : nullptr;
    if (!grid) return;
    std::unordered_map<std::uint32_t, SpawnGrid> squares;
    std::size_t meshes = 0, triangles = 0;
    std::array<std::size_t, 5> verdicts{};
    for (std::uint32_t x = 0; x < grid->dimension; ++x) {
        for (std::uint32_t y = 0; y < grid->dimension; ++y) {
            auto* cell = grid->GetCell(x, y);
            if (!cell || !cell->IsAttached() || !cell->worldSpace || !cell->navMeshes) continue;
            const auto world = cell->worldSpace->GetFormID();
            if (std::ranges::none_of(zones, [world](const Zone& zone) { return zone.world == world; })) continue;
            auto& worldSquares = squares[world];
            for (const auto& mesh : reinterpret_cast<CellNavMeshes*>(cell->navMeshes)->meshes) {
                if (!mesh || mesh->IsDeleted()) continue;
                ++meshes;
                const auto& vertices = mesh->vertices;
                const auto at = [&](std::uint16_t index) {
                    const auto& location = vertices[index].location;
                    return SpawnPoint{location.x, location.y, location.z};
                };
                for (const auto& triangle : mesh->triangles) {
                    if (std::ranges::any_of(triangle.vertices, [&](std::uint16_t index) { return index >= vertices.size(); })) continue;
                    ++triangles;
                    const auto verdict = AddNavmeshTriangle(worldSquares, at(triangle.vertices[0]), at(triangle.vertices[1]), at(triangle.vertices[2]), triangle.triangleFlags);
                    ++verdicts[static_cast<std::size_t>(verdict)];
                }
            }
        }
    }
    std::size_t total = 0;
    for (const auto& [world, worldSquares] : squares) {
        auto& points = spawnPoints[world];
        for (const auto& [square, entry] : worldSquares) {
            if (Covered(zones, world, entry.second[0], entry.second[1])) points.push_back(entry.second);
        }
        total += points.size();
    }
    spdlog::info("nuke population: loaded navigation points={} meshes={} triangles={} walkable={} special={} nonFinite={} steep={} cramped={}",
        total, meshes, triangles, verdicts[0], verdicts[1], verdicts[2], verdicts[3], verdicts[4]);
}

void Refresh(const std::vector<Zone>& zones)
{
    {
        std::lock_guard lock(zonesMutex);
        liveZones = zones;
        if (zones.empty()) zoneRolls.clear();
    }
    // Re-rolls wait for the lock's release: Enable and Reset roll lists, which call NoteRoll and InNukeRegion.
    std::vector<RE::NiPointer<RE::TESObjectREFR>> repicks;
    std::vector<RE::NiPointer<RE::Actor>> resets;
    {
        std::lock_guard lock(stateMutex);
        respawnZones = zones;
        CollectSpawnPoints(zones);
        active = !zones.empty();
        if (!active && !eventClockActive) clockRemainder = 0;
        unsigned restored = 0, rerolled = 0, revived = 0, rolledInZone = 0, aliased = 0, waiting = 0;
        auto* allies = b21tfa::forms::LookupForm<RE::TESFaction>(0xFFF128, "B21_TalesFromAppalachia.esm");
        auto* scorched = b21tfa::forms::LookupForm<RE::TESFaction>(0xFFF129, "B21_TalesFromAppalachia.esm");
        for (auto it = changes.begin(); it != changes.end();) {
            auto& change = it->second;
            const bool covered = Covered(zones, change.world, change.x, change.y);
            if (change.repick != kRepickNone) {
                if (covered) {
                    ++it;
                    continue;
                }
                // A ref out of memory keeps its zone pick until it loads again.
                auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(change.original);
                if (!ref) {
                    ++waiting;
                    ++it;
                    continue;
                }
                auto* actor = ref->As<RE::Actor>();
                if (!ref->IsDeleted() && !DisabledByOthers(ref) && !(actor && actor->IsDead(false))) repicks.emplace_back(ref);
                it = changes.erase(it);
                ++restored;
                continue;
            }
            if (!covered && Restore(change)) {
                replacements.erase(change.replacement);
                it = changes.erase(it);
                ++restored;
            } else {
                if (allies && covered) {
                    auto* actor = RE::TESForm::GetFormByID<RE::Actor>(change.replacement);
                    if (actor && !actor->IsDeleted() && !actor->IsDead(false) &&
                        ((!actor->IsInFaction(allies) && !(scorched && actor->IsInFaction(scorched))) || actor->IsDisabled()))
                        DispatchWildlife(actor, "EnableReplacementID");
                }
                ++it;
            }
        }
        std::vector<std::pair<RE::NiPointer<RE::TESObjectREFR>, int>> candidates;
        unsigned scanned = 0;
        auto* world = RE::TES::GetSingleton();
        if (!zones.empty() && world) {
            // Exterior references live in the loaded grid, not the data handler's CELL form array.
            world->ForEachReference([&](RE::TESObjectREFR* ref) {
                ++scanned;
                auto* cell = ref ? ref->GetParentCell() : nullptr;
                if (cell && cell->worldSpace && !ref->IsDeleted() && !changes.contains(ref->GetFormID()) &&
                    !replacements.contains(ref->GetFormID()) &&
                    Covered(zones, cell->worldSpace->GetFormID(), ref->GetPositionX(), ref->GetPositionY()))
                    if (const auto kind = RepickKind(ref)) candidates.emplace_back(ref, kind);
                return RE::BSContainer::ForEachResult::kContinue;
            });
        }
        for (const auto& [ref, kind] : candidates) {
            auto* aliases = ref->extraList ? ref->extraList->GetByType<RE::ExtraAliasInstanceArray>() : nullptr;
            if (aliases) {
                RE::BSAutoReadLock aliasLock(aliases->aliasArrayLock);
                if (!aliases->aliasArray.empty()) {
                    ++aliased;
                    continue;
                }
            }
            Change change{ref->GetFormID(), 0, ref->GetParentCell()->worldSpace->GetFormID(),
                ref->GetPositionX(), ref->GetPositionY(), false, false, kind};
            changes.emplace(change.original, change);
            // Its own pick already ran inside the zone, with 849 seeing it.
            if (TakeZoneRoll(change.original)) {
                ++rolledInZone;
                continue;
            }
            auto* actor = ref->As<RE::Actor>();
            if (actor && actor->IsDead(false)) {
                // Reset resurrects at the editor spot and re-rolls the template.
                resets.emplace_back(actor);
                ++revived;
            } else {
                repicks.emplace_back(ref);
                ++rerolled;
            }
        }
        pending = std::ranges::any_of(changes, [](const auto& entry) { return entry.second.repick == kRepickNone; });
        restoring = waiting != 0;
        spdlog::info("nuke zones: zones={}, scanned={}, candidates={}, aliased={}, rerolled={}, revived={}, rolledInZone={}, restored={}, waiting={}, tracked={}",
            zones.size(), scanned, candidates.size(), aliased, rerolled, revived, rolledInZone, restored, waiting, changes.size());
    }
    for (const auto& ref : repicks) Repick(ref.get());
    for (const auto& actor : resets)
        if (!DispatchWildlife(actor.get(), "ResetForZoneID"))
            spdlog::warn("nuke zones: reset rejected actor={:08X}", actor->GetFormID());
}

void ApplyBlast(std::monostate, RE::TESObjectREFR* center, float radius, RE::TESWorldSpace* world)
{
    if (!center || !world || !std::isfinite(radius) || radius <= 0) return;
    const Zone zone{world->GetFormID(), center->GetPositionX(), center->GetPositionY(), radius};
    const auto epoch = generation.load();
    F4SE::GetTaskInterface()->AddTask([zone, epoch] {
        if (epoch != generation) return;
        std::vector<RE::NiPointer<RE::Actor>> targets;
        if (auto* tes = RE::TES::GetSingleton()) tes->ForEachReference([&](RE::TESObjectREFR* ref) {
            auto* cell = ref ? ref->GetParentCell() : nullptr;
            auto* actor = ref ? ref->As<RE::Actor>() : nullptr;
            if (actor && cell && cell->worldSpace && !ref->IsDeleted() && !actor->IsDead(false) && CanReplace(ref) &&
                Covered(std::span(&zone, 1), cell->worldSpace->GetFormID(), ref->GetPositionX(), ref->GetPositionY())) targets.emplace_back(actor);
            return RE::BSContainer::ForEachResult::kContinue;
        });
        for (const auto& actor : targets) {
            actor->KillImpl(RE::PlayerCharacter::GetSingleton(), 1000000.0F, false, false);
            spdlog::info("nuke zones: blast actor {:08X} dead={} name={}", actor->GetFormID(), actor->IsDead(false), actor->GetDisplayFullName());
        }
        spdlog::info("nuke zones: blast targets={} world={:08X} center=({}, {}) radius={}", targets.size(), zone.world, zone.x, zone.y, zone.radius);
    });
}

bool UpdateZones(std::monostate, std::vector<RE::TESObjectREFR*> centers, float radius, std::vector<RE::TESWorldSpace*> worlds,
    std::vector<RE::TESForm*> regions, bool eventsActive)
{
    if (!ready || !std::isfinite(radius) || radius <= 0 || centers.size() > 3 || centers.size() != worlds.size() ||
        centers.size() != regions.size()) {
        spdlog::error("nuke zones: update rejected ready={} radius={} centers={} regions={}", ready, radius, centers.size(), regions.size());
        return false;
    }
    std::vector<Zone> zones;
    for (std::size_t i = 0; i < centers.size(); ++i) {
        // Persistent centers can outlive their exterior cell's attachment.
        if (auto* center = centers[i]) {
            if (!worlds[i]) return false;
            zones.push_back({worlds[i]->GetFormID(), center->GetPositionX(), center->GetPositionY(), radius,
                regions[i] ? regions[i]->GetFormID() : 0});
        }
    }
    {
        std::lock_guard lock(stateMutex);
        eventClockActive = eventsActive;
    }
    const bool keepPolling = !zones.empty() || pending || restoring || eventsActive;
    const auto epoch = generation.load();
    F4SE::GetTaskInterface()->AddTask([zones = std::move(zones), epoch] {
        if (epoch == generation) Refresh(zones);
    });
    return keepPolling;
}

RE::TESObjectREFR* FindSpawnAnchor(std::monostate, RE::TESObjectREFR* center, float radius, RE::TESWorldSpace* world)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* cell = player ? player->GetParentCell() : nullptr;
    auto* tes = RE::TES::GetSingleton();
    if (!center || !world || !tes || !cell || cell->worldSpace != world || !std::isfinite(radius) || radius <= 0) return nullptr;
    const std::vector<Zone> zone{{world->GetFormID(), center->GetPositionX(), center->GetPositionY(), radius}};
    if (!Covered(zone, world->GetFormID(), player->GetPositionX(), player->GetPositionY())) return nullptr;
    RE::TESObjectREFR* chosen = player;
    float bestDistance = 0;
    tes->ForEachReference([&](RE::TESObjectREFR* ref) {
        auto* parent = ref ? ref->GetParentCell() : nullptr;
        if (!ref || !ref->As<RE::Actor>() || ref == player || !parent || parent->worldSpace != world ||
            ref->IsDeleted() || ref->IsDisabled() || !ref->Get3D() ||
            !Covered(zone, world->GetFormID(), ref->GetPositionX(), ref->GetPositionY())) return RE::BSContainer::ForEachResult::kContinue;
        const auto delta = ref->GetPosition() - player->GetPosition();
        const float distance = delta.SqrLength();
        if (distance > bestDistance && distance <= 4096.0F * 4096.0F && std::abs(delta.z) < 512.0F) {
            chosen = ref;
            bestDistance = distance;
        }
        return RE::BSContainer::ForEachResult::kContinue;
    });
    return chosen;
}

RE::TESNPC* ChoosePopulationBase(std::monostate, RE::TESForm* form, RE::TESObjectREFR* center)
{
    auto* list = form ? form->As<RE::TESLevCharacter>() : nullptr;
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!list || !player || !center) return nullptr;
    // The roll stands at the zone's center, so 849 sees its nuke region.
    const b21tfa::leveled::ScopedSubject subject{{center, center->GetParentCell()}};
    RE::BSScrapArray<RE::CALCED_OBJECT> choices;
    const auto level = static_cast<std::uint16_t>(std::max<std::int16_t>(1, player->GetLevel()));
    list->CalculateCurrentFormList(level, 1, choices);
    for (const auto& choice : choices) {
        if (auto* base = choice.object ? choice.object->As<RE::TESNPC>() : nullptr) {
            spdlog::info("nuke population: list={:08X} playerLevel={} selected={:08X}", form->GetFormID(), level, base->GetFormID());
            return base;
        }
    }
    spdlog::warn("nuke population: list={:08X} has no actor at playerLevel={}", form->GetFormID(), level);
    return nullptr;
}

std::vector<float> FindSpawnPosition(std::monostate, RE::TESObjectREFR* center, float radius, RE::TESWorldSpace* world, std::int32_t slot)
{
    if (!center || !world) return {};
    std::lock_guard lock(stateMutex);
    const auto found = spawnPoints.find(world->GetFormID());
    if (found == spawnPoints.end()) return {};
    const Zone zone{world->GetFormID(), center->GetPositionX(), center->GetPositionY(), radius};
    const auto* point = SelectSpawnPoint(found->second, zone, slot);
    return point ? std::vector<float>{(*point)[0], (*point)[1], (*point)[2]} : std::vector<float>{};
}

void AnnounceQuestStart(std::monostate, RE::TESQuest* quest)
{
    if (!quest) return;
    std::lock_guard lock(stateMutex);
    // Suppress the early automatic notification; send the normal HUD event once gameplay is visible.
    quest->data.flags |= 0x20;
    if (std::ranges::none_of(announcements, [quest](const auto& pending) {
        return pending.quest == quest && pending.instance == quest->currentInstanceID;
    })) announcements.push_back({quest, quest->currentInstanceID});
    spdlog::info("nuke quest announcement: queued quest={:08X} instance={} flags={:04X}",
        quest->GetFormID(), quest->currentInstanceID, quest->data.flags);
}

bool MoveTarget(RE::BSScript::IVirtualMachine& vm, std::uint32_t stack, std::monostate,
    RE::TESObjectREFR* target, RE::TESWorldSpace* world, float x, float y, float z)
{
    const auto handle = target ? target->GetHandle() : RE::ObjectRefHandle{};
    const auto worldID = world ? world->GetFormID() : 0;
    const auto epoch = generation.load();
    F4SE::GetTaskInterface()->AddTask([&vm, stack, handle, worldID, epoch, x, y, z] {
        if (!vm.IsWaitingOnLatent(stack)) return;
        const auto ref = handle.get();
        auto* destination = RE::TESForm::GetFormByID<RE::TESWorldSpace>(worldID);
        const bool valid = epoch == generation && ref && !ref->IsDeleted() && destination &&
            std::isfinite(x) && std::isfinite(y) && std::isfinite(z) && ref->CanBeMoved();
        if (valid) {
            ref->SetLocationOnReference({x, y, z});
            ref->MoveRefToNewSpace(nullptr, destination);
        }
        RE::BSScript::Variable result;
        RE::BSScript::PackVariable(result, valid);
        vm.ReturnFromLatent(stack, result);
    });
    return true;
}

void PrepareCloud(std::monostate, RE::TESObjectREFR* cloud, RE::TESWorldSpace* world)
{
    if (!cloud || !world) return;
    const auto epoch = generation.load();
    F4SE::GetTaskInterface()->AddTask([ref = RE::NiPointer<RE::TESObjectREFR>(cloud), world, epoch] {
        if (epoch != generation || ref->IsDeleted()) return;
        ref->SetFullLODRef(true);
        auto* skyCell = world->GetSkyCell();
        if (skyCell && ref->GetParentCell() != skyCell) {
            using AddToSky = void (*)(RE::TESWorldSpace*, RE::TESObjectREFR*);
            static REL::Relocation<AddToSky> addToSky{ids::TESWorldSpace::AddToSky};
            addToSky(world, ref.get());
        }
        spdlog::info("nuke zones: fallout cloud {:08X} fullLOD={} skyCell={} loaded={}",
            ref->GetFormID(), ref->GetFullLODRef(), skyCell && ref->GetParentCell() == skyCell, ref->Get3D() != nullptr);
    });
}

bool Bind(RE::BSScript::IVirtualMachine* vm)
{
    vm->BindNativeMethod("B21_NukeZones", "IsReady", +[](std::monostate) { return ready; }, false, false);
    vm->BindNativeMethod("B21_NukeZones", "UpdateZones", UpdateZones, false, false);
    vm->BindNativeMethod("B21_NukeZones", "FindSpawnAnchor", FindSpawnAnchor, false, false);
    vm->BindNativeMethod("B21_NukeZones", "FindSpawnPosition", FindSpawnPosition, false, false);
    vm->BindNativeMethod("B21_NukeZones", "ChoosePopulationBase", ChoosePopulationBase, false, false);
    vm->BindNativeMethod("B21_NukeZones", "AnnounceQuestStart", AnnounceQuestStart, false, false);
    vm->BindNativeMethod("B21_NukeZones", "PrepareCloud", PrepareCloud, false, false);
    vm->BindNativeMethod("B21_NukeZones", "ApplyBlast", ApplyBlast, false, false);
    vm->BindNativeMethod("B21_NukeZones", "MoveTarget", MoveTarget, false, true);
    return true;
}
}

bool RegisterPapyrus()
{
    auto* papyrus = F4SE::GetPapyrusInterface();
    return papyrus && papyrus->Register(Bind);
}

void Install()
{
    questnotifications::Install();
    if (ready) return;
    fusionframework::player::OnUpdate(300, &Tick);
    RE::TESDeathEvent::GetEventSource()->RegisterSink(&deaths);
    spdlog::info("nuke zones: corpse resource callback registered");
    ready = true;
}

void BeforeLoad()
{
    ++generation;
    std::lock_guard lock(stateMutex);
    loaded = false;
    announcements.clear();
}

void OnGameLoaded()
{
    std::lock_guard lock(stateMutex);
    loaded = true;
}

bool UnsafeRespawn(std::uint32_t world, float x, float y)
{
    std::lock_guard lock(stateMutex);
    return world && (pending || (active && respawnZones.empty()) || Covered(respawnZones, world, x, y));
}

bool OverlapsZone(std::uint32_t world, float x, float y, float radius)
{
    std::lock_guard lock(stateMutex);
    auto grown = respawnZones;
    for (auto& zone : grown) zone.radius += std::max(0.0F, radius);
    return world && Covered(grown, world, x, y);
}

bool InNukeRegion(std::uint32_t region, std::uint32_t world, float x, float y)
{
    std::lock_guard lock(zonesMutex);
    return InRegionZone(liveZones, region, world, x, y);
}

void NoteRoll(RE::TESObjectREFR* ref)
{
    auto* cell = ref ? ref->GetParentCell() : nullptr;
    auto* world = cell ? cell->worldSpace : nullptr;
    if (!world) return;
    std::lock_guard lock(zonesMutex);
    if (Covered(liveZones, world->GetFormID(), ref->GetPositionX(), ref->GetPositionY())) zoneRolls.insert(ref->GetFormID());
    else zoneRolls.erase(ref->GetFormID());
}

void Revert()
{
    BeforeLoad();
    std::lock_guard lock(stateMutex);
    changes.clear();
    respawnZones.clear();
    replacements.clear();
    pending = false;
    restoring = false;
    active = false;
    eventClockActive = false;
    clockRemainder = 0;
    std::lock_guard zonesLock(zonesMutex);
    liveZones.clear();
    zoneRolls.clear();
}

void Save(const F4SE::SerializationInterface* serial)
{
    std::lock_guard lock(stateMutex);
    Json rows = Json::array();
    for (const auto& [id, c] : changes)
        rows.push_back({c.original, c.replacement, c.world, c.x, c.y, c.initiallyDisabled, c.died, c.repick});
    Json zones = Json::array();
    {
        std::lock_guard zonesLock(zonesMutex);
        for (const auto& z : liveZones) zones.push_back({z.region, z.world, z.x, z.y, z.radius});
    }
    const auto bytes = Json{{"changes", rows}, {"clock", clockRemainder}, {"active", active}, {"zones", zones}}.dump();
    if (!serial->OpenRecord(kSaveTag, 2) || !serial->WriteRecordData(bytes.data(), static_cast<std::uint32_t>(bytes.size())))
        spdlog::error("nuke zones: could not save replacement journal");
}

bool LoadRecord(const F4SE::SerializationInterface* serial, std::uint32_t type, std::uint32_t version, std::uint32_t length)
{
    if (type != kSaveTag) return false;
    if ((version != 1 && version != 2) || length > 16 * 1024 * 1024) {
        spdlog::error("nuke zones: unsupported replacement journal");
        return true;
    }
    std::string bytes(length, '\0');
    if (serial->ReadRecordData(bytes.data(), length) != length) return true;
    try {
        const auto saved = UpgradeLegacyJournal(Json::parse(bytes));
        std::lock_guard lock(stateMutex);
        clockRemainder = saved.at("clock");
        if (!std::isfinite(clockRemainder) || clockRemainder < 0) clockRemainder = 0;
        active = saved.at("active");
        const auto& rows = saved.at("changes");
        for (const auto& row : rows) {
            Change c{row.at(0), row.at(1), row.at(2), row.at(3), row.at(4), row.at(5), row.at(6), row.at(7)};
            const auto original = serial->ResolveFormID(c.original);
            const auto world = serial->ResolveFormID(c.world);
            if (!std::isfinite(c.x) || !std::isfinite(c.y) || !original || !world) continue;
            c.original = *original;
            c.world = *world;
            if (c.replacement) c.replacement = serial->ResolveFormID(c.replacement).value_or(0);
            changes.emplace(c.original, c);
            if (c.replacement) replacements.insert(c.replacement);
        }
        pending = std::ranges::any_of(changes, [](const auto& entry) { return entry.second.repick == kRepickNone; });
        restoring = std::ranges::any_of(changes, [](const auto& entry) { return entry.second.repick != kRepickNone; });
        // Papyrus re-sends the zones a few seconds after load; the rolls before that see the saved ones.
        std::vector<Zone> zones;
        for (const auto& row : saved.at("zones")) {
            Zone z{row.at(1), row.at(2), row.at(3), row.at(4), row.at(0)};
            const auto world = serial->ResolveFormID(z.world);
            if (!world || !std::isfinite(z.x) || !std::isfinite(z.y)) continue;
            z.world = *world;
            z.region = z.region ? serial->ResolveFormID(z.region).value_or(0) : 0;
            zones.push_back(z);
        }
        std::lock_guard zonesLock(zonesMutex);
        liveZones = std::move(zones);
    } catch (const std::exception& error) { spdlog::error("nuke zones: invalid replacement journal: {}", error.what()); }
    return true;
}
}
