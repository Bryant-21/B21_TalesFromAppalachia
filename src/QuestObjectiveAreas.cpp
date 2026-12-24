#include "pch.h"
#include "fusionframework/PlayerUpdate.h"
#include "FormLookup.h"
#include "PluginCatalog.h"
#include "PluginCatalogRules.h"
#include "PipboyQuestCategories.h"
#include "QuestObjectiveAreas.h"
#include "QuestAreaGeometry.h"
#include "QuestAreas.h"

#include <RE/Q/QuestTargetArray.h>
#include <RE/T/TESConditionItem.h>
#include <bit>
#include <map>
#include <optional>
#include <tuple>
#include <fstream>
#include <mutex>
#include <nlohmann/json.hpp>
#include <unordered_set>
#include <utility>

namespace b21tfa::areas {
namespace {
using Json = nlohmann::json;
struct Declaration {
    RE::TESQuest* quest{};
    RE::TESGlobal* global{};
    RE::BGSKeyword* keyword{};
    Json fingerprint;
    std::string key;
    double radius{}, revealDistance{};
    std::uint32_t objective{}, ordinal{}, targetCount{}, alias{}, flags{}, areaFlags{};
    std::string status;
};
std::vector<Declaration> declarations;
std::mutex snapshotMutex;
Frame frame;
std::string serialized = "{\"version\":1,\"areas\":[]}";
bool serializedStale{};  // frame.areas changed since `serialized` was built; the dump waits for a reader
bool loaded{};
bool updateRegistered{};
float elapsed{};

std::uint32_t HandleValue(const RE::ObjectRefHandle& handle)
{
    std::uint32_t value;
    static_assert(sizeof(handle) == sizeof(value));
    std::memcpy(&value, &handle, sizeof(value));
    return value;
}

RE::TESForm* Resolve(const Json& key)
{
    if (!key.is_string()) return nullptr;
    const auto parsed = catalog::ParseFormKey(key.get<std::string>());
    auto* data = RE::TESDataHandler::GetSingleton();
    return data && parsed ? b21tfa::forms::LookupForm(parsed->id, parsed->plugin) : nullptr;
}

bool Matches(const Declaration& declaration, const RE::BGSQuestObjective& objective, const RE::TESQuestTarget& target)
{
    if (objective.numTargets != declaration.targetCount || target.targetAlias != declaration.alias ||
        target.flags != declaration.flags || target.keyword != declaration.keyword) return false;
    auto* condition = target.conditions.head;
    for (const auto& expected : declaration.fingerprint) {
        if (!condition) return false;
        const auto& actual = condition->data;
        const auto flags = actual.compareOr | actual.aliasParams << 1 | actual.valueIsGlobal << 2 |
            actual.packDataParams << 3 | actual.swapsSubjectAndTarget << 4 | actual.condition << 5;
        if (flags != expected.at("flags") || std::to_underlying(*actual.functionData.function) != expected.at("function") ||
            std::to_underlying(*actual.object) != expected.at("run_on")) return false;
        if (actual.valueIsGlobal) {
            if (actual.global != Resolve(expected.at("global"))) return false;
        } else if (std::bit_cast<std::uint32_t>(actual.value) != expected.at("comparison_bits")) return false;
        for (unsigned index = 0; index < 2; ++index) {
            const auto& parameter = expected.at("parameters")[index];
            if (parameter.at("kind") == "form") {
                if (actual.functionData.param[index] != Resolve(parameter.at("form"))) return false;
            } else if (static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(actual.functionData.param[index])) != parameter.at("value")) return false;
        }
        const auto& runOn = expected.at("run_on_data");
        if (runOn.at("kind") == "form") {
            if (actual.runOnRef.get().get() != Resolve(runOn.at("form"))) return false;
        } else if (actual.dataID != runOn.at("value")) return false;
        condition = condition->next;
    }
    return condition == nullptr;
}

// Logged only when a displayed objective's area state changes, so a silent failure names its gate.
void Report(Declaration& declaration, std::string status)
{
    if (status == declaration.status) return;
    spdlog::info("objective area {}: {}", declaration.key, status.empty() ? "no longer displayed" : status);
    declaration.status = std::move(status);
}

std::string Serialize(const std::vector<Area>& list)
{
    Json areas = Json::array();
    for (const auto& area : list) areas.push_back({{"id", area.id}, {"quest", area.quest},
        {"objective", area.objective}, {"target", area.target}, {"instance", area.instance},
        {"handle", area.handle}, {"world", area.world}, {"cell", area.cell},
        {"x", area.center.x}, {"y", area.center.y}, {"z", area.center.z}, {"radius", area.radius},
        {"hostile", area.hostile}, {"inside", area.inside}, {"suppress_point", area.suppressPoint}});
    return Json{{"version", 1}, {"areas", std::move(areas)}}.dump();
}

void Publish(Frame next)
{
    std::scoped_lock lock(snapshotMutex);
    if (next.areas != frame.areas) serializedStale = true;
    frame = std::move(next);
}

void Refresh(RE::PlayerCharacter& player)
{
    Frame next;
    next.player = {player.GetPositionX(), player.GetPositionY(), player.GetPositionZ()};
    auto* playerCell = player.GetParentCell();
    if (!playerCell) { Publish(std::move(next)); return; }
    next.world = playerCell->worldSpace ? playerCell->worldSpace->GetFormID() : 0;
    next.mapWorld = player.cachedWorldspace ? player.cachedWorldspace->GetFormID() : next.world;
    next.cell = playerCell->GetFormID();
    std::unordered_set<const RE::TESQuestTarget*> areaTargets;
    std::unordered_set<std::uint32_t> ordinaryHandles;
    RE::BSAutoLock<RE::BSSpinLock> lock(player.questTargetLock);
    for (auto& declaration : declarations) {
        auto* quest = declaration.quest;
        if (!(quest->data.flags & 1) || (quest->data.flags & 0x42)) { Report(declaration, {}); continue; }
        const auto instance = std::find_if(player.objectives.begin(), player.objectives.end(), [&](const auto& item) {
            return item.objective && item.objective->ownerQuest == quest && item.objective->index == declaration.objective &&
                item.instanceID == quest->currentInstanceID && item.enstanceState == RE::QUEST_OBJECTIVE_STATE::kDisplayed;
        });
        if (instance == player.objectives.end()) { Report(declaration, {}); continue; }
        if (!quest->GetActive()) { Report(declaration, "quest not tracked"); continue; }
        auto* objective = instance->objective;
        if (!objective->targets || declaration.ordinal >= objective->numTargets) {
            Report(declaration, std::format("objective has {} targets", objective->numTargets));
            continue;
        }
        auto* target = objective->targets[declaration.ordinal];
        if (!target || !Matches(declaration, *objective, *target)) {
            Report(declaration, "skipped: target override differs from catalog");
            continue;
        }
        const auto active = player.questTargets.find(quest);
        if (active == player.questTargets.end() || !active->second) { Report(declaration, "quest has no active targets"); continue; }
        if (std::find(active->second->begin(), active->second->end(), target) == active->second->end()) {
            Report(declaration, std::format("target not among {} active quest targets", active->second->size()));
            continue;
        }
        const auto radius = declaration.global ? declaration.global->GetValue() : declaration.radius;
        if (!std::isfinite(radius) || radius <= 0 || declaration.areaFlags & ~3U) { Report(declaration, "no positive radius"); continue; }
        areaTargets.insert(target);
        const auto published = next.areas.size();
        for (const auto* member : target->target) {
            const auto ref = member ? member->reference.get() : nullptr;
            auto* cell = ref ? ref->GetParentCell() : nullptr;
            if (!cell) continue;
            const auto* file = ref->GetFile(0);
            const auto refKey = file ? std::string(file->GetFilename()) + ":" + std::to_string(ref->GetLocalFormID()) :
                "dynamic:" + std::to_string(ref->GetFormID());
            const auto id = declaration.key + ":" + std::to_string(instance->instanceID) + ":" + refKey;
            const Point position{ref->GetPositionX(), ref->GetPositionY(), ref->GetPositionZ()};
            const auto world = cell->worldSpace ? cell->worldSpace->GetFormID() : 0;
            const bool sameSpace = world ? world == next.world : cell->GetFormID() == next.cell;
            if (Inside(next.player, position, declaration.revealDistance, sameSpace)) {
                ordinaryHandles.insert(HandleValue(member->reference));
                continue;
            }
            const auto center = Center(position, radius, declaration.areaFlags & 2, id);
            const auto inside = Inside(next.player, center, radius, sameSpace);
            next.areas.push_back({id, quest->GetFormID(), declaration.objective, declaration.ordinal,
                instance->instanceID, HandleValue(member->reference), world, cell->GetFormID(),
                center, radius, bool(declaration.flags & 2), inside, true});
        }
        Report(declaration, std::format("{} area(s) from {} target reference(s)", next.areas.size() - published, target->target.size()));
    }
    for (const auto& [quest, targets] : player.questTargets) {
        if (!targets || !quest || !quest->GetActive()) continue;
        const bool main = pipboyquests::Category(quest->GetFormID(), quest->data.questType) == 0;
        for (const auto* target : *targets) if (target)
            for (const auto* member : target->target) if (member) {
                if (!areaTargets.contains(target)) ordinaryHandles.insert(HandleValue(member->reference));
                if (main) next.mainQuestTargets.insert(HandleValue(member->reference));
            }
    }
    for (auto& area : next.areas) area.suppressPoint = !ordinaryHandles.contains(area.handle);
    Publish(std::move(next));
}

void Tick(RE::PlayerCharacter* player, float seconds)
{
    if (!loaded || !player || player != RE::PlayerCharacter::GetSingleton()) return;
    elapsed += seconds;
    if (elapsed < 0.1f) return;
    elapsed = 0;
    Refresh(*player);
}
}

Frame Snapshot()
{
    std::scoped_lock lock(snapshotMutex);
    return frame;
}

void Install()
{
    if (updateRegistered) return;
    try {
        const auto documents = catalog::LoadDocuments("ObjectiveAreas");
        if (documents.empty()) { spdlog::info("objective areas: no catalog installed"); return; }
        using AreaKey = std::tuple<std::string, std::uint32_t, std::uint32_t>;
        std::map<AreaKey, Json> merged;
        for (const auto& document : documents) {
            if (catalog::ValueOr(document.json, "version", 0) != 1) { spdlog::warn("objective areas: {} has an unsupported version; skipped", document.plugin); continue; }
            const auto areas = document.json.find("areas");
            if (areas == document.json.end()) continue;
            catalog::MergeSection(merged, *areas, [](const Json& area, const std::string&) -> std::optional<AreaKey> {
                const auto quest = area.find("quest");
                const auto objective = area.find("objective"), target = area.find("target");
                if (quest == area.end() || !quest->is_string() || objective == area.end() || !objective->is_number_unsigned() ||
                    target == area.end() || !target->is_number_unsigned()) return std::nullopt;
                const auto key = catalog::ParseFormKey(quest->get<std::string>());
                if (!key) return std::nullopt;
                return AreaKey{key->plugin + ":" + std::to_string(key->id), area.at("objective").get<std::uint32_t>(), area.at("target").get<std::uint32_t>()};
            });
        }
        std::vector<Declaration> pending;
        {
            // One unreadable area is skipped; the others still load.
            for (const auto& [areaKey, area] : merged) try {
                auto* form = Resolve(area.at("quest"));
                auto* quest = form ? form->As<RE::TESQuest>() : nullptr;
                if (!quest) continue;
                Declaration declaration;
                declaration.quest = quest;
                declaration.objective = area.at("objective"); declaration.ordinal = area.at("target");
                declaration.targetCount = area.at("target_count"); declaration.alias = area.at("alias");
                declaration.flags = area.at("flags"); declaration.areaFlags = area.at("area_flags");
                declaration.revealDistance = catalog::ValueOr(area, "reveal_distance", 0.0);
                declaration.fingerprint = area.at("conditions");
                for (const auto& condition : declaration.fingerprint) {
                    for (const auto* field : {"flags", "function", "comparison_bits", "run_on"})
                        (void)condition.at(field).get<std::uint32_t>();
                    (void)Resolve(condition.at("global"));
                    const auto& parameters = condition.at("parameters");
                    if (!parameters.is_array() || parameters.size() != 2) throw std::runtime_error("invalid condition fingerprint");
                    for (const auto& parameter : {parameters[0], parameters[1], condition.at("run_on_data")}) {
                        if (parameter.at("kind") == "form") (void)Resolve(parameter.at("form"));
                        else (void)parameter.at("value").get<std::uint32_t>();
                    }
                }
                declaration.key = std::get<0>(areaKey) + ":" + std::to_string(declaration.objective) + ":" + std::to_string(declaration.ordinal);
                if (declaration.areaFlags & ~3U) {
                    spdlog::warn("objective area skipped: unknown area flags {} {}", declaration.key, declaration.areaFlags);
                    continue;
                }
                if (const auto keywordForm = catalog::ValueOr(area, "keyword", Json{}); !keywordForm.is_null()) {
                    auto* keyword = Resolve(keywordForm);
                    declaration.keyword = keyword ? keyword->As<RE::BGSKeyword>() : nullptr;
                    if (!declaration.keyword) continue;
                }
                const auto& radius = area.at("radius");
                if (radius.at("kind") == "global") {
                    auto* global = Resolve(radius.at("form"));
                    declaration.global = global ? global->As<RE::TESGlobal>() : nullptr;
                    if (!declaration.global) continue;
                } else declaration.radius = radius.at("value");
                pending.push_back(std::move(declaration));
            } catch (const std::exception& error) {
                spdlog::warn("objective area {}:{}:{} skipped: {}", std::get<0>(areaKey), std::get<1>(areaKey), std::get<2>(areaKey), error.what());
            }
        }
        declarations = std::move(pending);
        InstallMarkerHooks();
        fusionframework::player::OnUpdate(430, &Tick);
        updateRegistered = true;
        spdlog::info("objective areas: {} declarations loaded", declarations.size());
    } catch (const std::exception& error) { spdlog::error("objective areas unavailable: {}", error.what()); }
}

void BeforeLoad()
{
    loaded = false;
    elapsed = 0;
    for (auto& declaration : declarations) declaration.status.clear();
    Publish({});
}
void OnGameLoaded() { Install(); loaded = true; elapsed = 0.1f; }

extern "C" __declspec(dllexport) std::size_t B21_GetQuestAreasV1(char* destination, std::size_t capacity)
{
    std::scoped_lock lock(snapshotMutex);
    if (std::exchange(serializedStale, false)) serialized = Serialize(frame.areas);
    const auto required = serialized.size() + 1;
    if (destination && capacity >= required) std::memcpy(destination, serialized.c_str(), required);
    return required;
}
}
