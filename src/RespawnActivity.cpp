#include "pch.h"
#include "RespawnActivity.h"
#include "DailyOpsState.h"

namespace b21tfa::respawn {
namespace {
using namespace RE::BSScript;
using Script = RE::BSTSmartPointer<Object>;
constexpr auto kPlugin = "B21_TalesFromAppalachia.esm";

bool Running(const RE::TESQuest* quest)
{
    return quest && (quest->data.flags & static_cast<unsigned>(RE::QuestFlag::kEnabled)) &&
        !(quest->data.flags & (static_cast<unsigned>(RE::QuestFlag::kCompleted) | static_cast<unsigned>(RE::QuestFlag::kFailed)));
}

Script Bound(RE::TESQuest* quest, const char* name)
{
    Script script;
    auto* vm = Internal::VirtualMachine::GetSingleton();
    if (vm && Running(quest)) {
        const auto handle = vm->GetObjectHandlePolicy().GetHandleForObject(GetVMTypeID<RE::TESQuest>(), quest);
        vm->FindBoundObject(handle, name, false, script, false);
    }
    return script && script->IsInitialized() ? script : Script{};
}

const Variable* VariableNamed(const Script& script, const char* name)
{
    if (!script) return nullptr;
    for (auto* type = script->GetTypeInfo(); type && type->Valid(); type = type->GetParent()) {
        const auto* variables = type->GetVariableIter();
        const auto* parent = type->GetParent();
        const auto offset = parent ? parent->GetVariableCount() : 0;
        for (std::uint32_t i = 0; i < type->GetNumVariables(); ++i)
            if (variables[i].name == name) return &script->variables[offset + i];
    }
    return nullptr;
}

template <class T> T* Form(const Variable& variable)
{
    if (!variable.is<Object>()) return nullptr;
    const auto object = get<Object>(variable);
    return object ? static_cast<T*>(object->Resolve(GetVMTypeID<T>())) : nullptr;
}

bool Within(RE::BGSLocation* current, const RE::BGSLocation* area)
{
    for (unsigned depth = 0; area && current && depth < 64; ++depth, current = current->parentLoc)
        if (current == area) return true;
    return false;
}

bool PublicEvent(RE::TESDataHandler& data)
{
    const auto* roster = data.LookupForm<RE::BGSListForm>(0xFFF055, kPlugin);
    bool participating{};
    if (roster) roster->ForEachForm([&](RE::TESForm* form) {
        const auto script = Bound(form ? form->As<RE::TESQuest>() : nullptr, "DefaultEventQuest");
        const auto* flag = VariableNamed(script, "B21PlayerParticipating");
        participating = flag && flag->is<bool>() && get<bool>(*flag);
        return participating ? RE::BSContainer::ForEachResult::kStop : RE::BSContainer::ForEachResult::kContinue;
    });
    return participating;
}

RE::TESQuest* RunningDailyOp(RE::TESDataHandler& data)
{
    auto* quest = data.LookupForm<RE::TESQuest>(0xFFC000, kPlugin);
    const auto script = Bound(quest, "B21:B21_TFA_DailyOps");
    const auto* snapshot = VariableNamed(script, "Snapshot");
    if (!snapshot || !snapshot->is<Array>()) return nullptr;
    const auto array = get<Array>(*snapshot);
    if (!array) return nullptr;
    std::vector<float> values;
    {
        RE::BSAutoLock<RE::BSSpinLock> lock(array->elementsLock);
        if (array->size() != 10) return nullptr;
        for (const auto& value : *array) {
            if (!value.is<float>()) return nullptr;
            values.push_back(get<float>(value));
        }
    }
    const auto state = dailyops::State::Decode(values);
    if (!state || state->phase == dailyops::Phase::Idle || state->phase == dailyops::Phase::Report) return nullptr;
    return quest;
}

bool DailyOp(RE::TESDataHandler& data, RE::BGSLocation* location)
{
    auto* quest = RunningDailyOp(data);
    if (!quest) return false;
    RE::BSAutoReadLock lock(quest->aliasAccessLock);
    const auto destination = quest->aliasedLocMap.find(0);  // FFC000's Destination LocationAlias.
    return destination != quest->aliasedLocMap.end() && Within(location, destination->second);
}

bool Expedition(RE::TESDataHandler& data, RE::BGSLocation* location)
{
    const auto script = Bound(data.LookupForm<RE::TESQuest>(0xFFF018, kPlugin), "B21:B21_TFA_ExpeditionController");
    if (!script) return false;
    const auto* missions = script->GetProperty("Missions");
    const auto* locations = script->GetProperty("MissionLocations");
    if (!missions || !missions->is<Array>() || !locations || !locations->is<Array>()) return false;
    const auto quests = get<Array>(*missions), areas = get<Array>(*locations);
    if (!quests || !areas) return false;
    unsigned running{};
    {
        RE::BSAutoLock<RE::BSSpinLock> lock(quests->elementsLock);
        for (const auto& value : *quests) running += Running(Form<RE::TESQuest>(value));
    }
    if (running != 1) return false;
    RE::BSAutoLock<RE::BSSpinLock> lock(areas->elementsLock);
    for (const auto& value : *areas)
        if (Within(location, Form<RE::BGSLocation>(value))) return true;
    return false;
}
}

bool InFO76Activity(RE::PlayerCharacter& player)
{
    auto* data = RE::TESDataHandler::GetSingleton();
    if (!data) return false;
    auto* location = player.GetCurrentLocation();
    return PublicEvent(*data) || DailyOp(*data, location) || Expedition(*data, location);
}

bool InDailyOp(RE::PlayerCharacter& player)
{
    auto* data = RE::TESDataHandler::GetSingleton();
    return data && DailyOp(*data, player.GetCurrentLocation());
}

bool DailyOpRunning()
{
    auto* data = RE::TESDataHandler::GetSingleton();
    return data && RunningDailyOp(*data);
}
}
