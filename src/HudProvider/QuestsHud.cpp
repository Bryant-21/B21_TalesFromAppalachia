#include "pch.h"
#include "HudProvider/Adapters.h"
#include "PipboyQuestCategories.h"
#include "fusionhud/Provider.h"

#include <cmath>

namespace b21tfa::fusionhudprovider {
namespace {
const RE::BSScript::Variable* ScriptVariable(const RE::BSScript::Object& object, const char* name)
{
    for (auto* type = object.GetTypeInfo(); type && type->Valid(); type = type->GetParent()) {
        const auto* variables = type->GetVariableIter();
        const auto* parent = type->GetParent();
        const auto offset = parent ? parent->GetVariableCount() : 0;
        for (std::uint32_t i = 0; i < type->GetNumVariables(); ++i)
            if (variables[i].name == name) return &object.variables[offset + i];
    }
    return nullptr;
}

RE::BSTSmartPointer<RE::BSScript::Object> Script(RE::TESQuest* quest, const char* name)
{
    using namespace RE::BSScript;
    auto* vm = Internal::VirtualMachine::GetSingleton();
    if (!vm) return {};
    const auto handle = vm->GetObjectHandlePolicy().GetHandleForObject(GetVMTypeID<RE::TESQuest>(), quest);
    RE::BSTSmartPointer<Object> script;
    if (!vm->FindBoundObject(handle, name, false, script, false) || !script || !script->IsInitialized()) return {};
    return script;
}

float ObjectiveTimer(RE::TESQuest* quest, std::uint16_t index)
{
    using namespace RE::BSScript;
    const auto script = Script(quest, "B21:ObjectiveTimers");
    if (!script) return -1;
    const auto* objectives = script->GetProperty("TimedObjectives");
    const auto* remaining = ScriptVariable(*script, "Remaining");
    const auto* armed = ScriptVariable(*script, "Armed");
    if (!objectives || !remaining || !armed || !objectives->is<Array>() || !remaining->is<Array>() || !armed->is<Array>()) return -1;
    const auto ids = get<Array>(*objectives), times = get<Array>(*remaining), active = get<Array>(*armed);
    if (!ids || !times || !active) return -1;
    RE::BSAutoLock<RE::BSSpinLock> idsLock(ids->elementsLock);
    RE::BSAutoLock<RE::BSSpinLock> timesLock(times->elementsLock);
    RE::BSAutoLock<RE::BSSpinLock> activeLock(active->elementsLock);
    for (std::uint32_t row = 0; row < ids->size(); ++row) {
        if (!(*ids)[row].is<std::int32_t>() || get<std::int32_t>((*ids)[row]) != index) continue;
        if (row >= times->size() || row >= active->size() || !(*active)[row].is<bool>() ||
            !get<bool>((*active)[row]) || !(*times)[row].is<float>()) return -1;
        const auto value = get<float>((*times)[row]);
        return std::isfinite(value) && value >= 0 ? value : -1;
    }
    return -1;
}

// FO76's quest progress bar as conversion rebuilt it: CurrPercentage (0..100) for objective B21ProgressObjective while
// DisplayProgressBar has it shown.
float QuestMeter(RE::TESQuest* quest, std::uint16_t index)
{
    using namespace RE::BSScript;
    const auto script = Script(quest, "Quests:_Default:ProgressBar:MasterScript");
    if (!script) return -1;
    const auto* shown = ScriptVariable(*script, "B21ProgressDisplayed");
    const auto* objective = ScriptVariable(*script, "B21ProgressObjective");
    const auto* percent = script->GetProperty("CurrPercentage");
    if (!shown || !shown->is<bool>() || !get<bool>(*shown) || !objective || !objective->is<std::int32_t>() ||
        get<std::int32_t>(*objective) != index || !percent || !percent->is<float>()) return -1;
    return get<float>(*percent) / 100.0F;
}

// An alias progress bar (DefaultAliasProgressBarScript and the event scripts extending it): the alias's health
// under its ObjectiveIndex.
float AliasMeter(RE::TESQuest* quest, std::uint16_t index)
{
    using namespace RE::BSScript;
    auto* vm = Internal::VirtualMachine::GetSingleton();
    const auto* values = RE::ActorValue::GetSingleton();
    if (!vm || !values || !values->health) return -1;
    auto& policy = vm->GetObjectHandlePolicy();
    for (auto* alias : quest->aliases) {
        if (!alias || alias->GetVMTypeID() != RE::BGSRefAlias::TYPE_ID) continue;
        RE::BSTSmartPointer<Object> script;
        const auto handle = policy.GetHandleForObject(RE::BGSRefAlias::TYPE_ID, alias);
        if (!vm->FindBoundObject(handle, "DefaultAliasProgressBarScript", false, script, false) || !script || !script->IsInitialized()) continue;
        const auto* objective = script->GetProperty("ObjectiveIndex");
        if (!objective || !objective->is<std::int32_t>() || get<std::int32_t>(*objective) != index) continue;
        const auto ref = quest->GetAliasedRef(alias->aliasID).get();
        if (!ref) continue;
        const auto maximum = ref->GetPermanentActorValue(*values->health);
        return maximum > 0 ? ref->GetActorValue(*values->health) / maximum : 0.0F;
    }
    return -1;
}

float QuestTimer(RE::TESQuest* quest)
{
    using namespace RE::BSScript;
    const auto script = Script(quest, "B21:QuestTimer");
    if (!script) return -1;
    const auto* running = ScriptVariable(*script, "TimerRunning");
    const auto* remaining = ScriptVariable(*script, "TimerRemaining");
    if (!running || !running->is<bool>() || !get<bool>(*running) || !remaining || !remaining->is<float>()) return -1;
    const auto value = get<float>(*remaining);
    return std::isfinite(value) && value >= 0 ? value : -1;
}
}

// Pip-Boy categories MAIN, SIDE, MISC, LEADS, EVENTS as the HUD's 0 main, 1 side, 2 misc, 3 event; FO76 has no
// leads, which are miscellaneous.
void QuestInfo(const void* opaque, FUSIONHUD_Quest* out)
{
    auto* quest = const_cast<RE::TESQuest*>(static_cast<const RE::TESQuest*>(opaque));
    if (!quest) return;
    if (const auto category = pipboyquests::Claimed(quest->formID))
        fusionhud::Claim(out, FUSIONHUD_QUEST_CATEGORY, &FUSIONHUD_Quest::category, *category == 0 ? 0 : *category == 1 ? 1 : *category == 4 ? 3 : 2);
    if (const auto timer = QuestTimer(quest); timer >= 0) fusionhud::Claim(out, FUSIONHUD_QUEST_TIMER, &FUSIONHUD_Quest::timer, timer);
}

void ObjectiveInfo(const void* opaque, uint32_t index, FUSIONHUD_Objective* out)
{
    auto* quest = const_cast<RE::TESQuest*>(static_cast<const RE::TESQuest*>(opaque));
    if (!quest) return;
    if (const auto timer = ObjectiveTimer(quest, static_cast<std::uint16_t>(index)); timer >= 0)
        fusionhud::Claim(out, FUSIONHUD_OBJECTIVE_TIMER, &FUSIONHUD_Objective::timer, timer);
    if (out->size < offsetof(FUSIONHUD_Objective, progress) + sizeof(out->progress)) return;
    auto meter = QuestMeter(quest, static_cast<std::uint16_t>(index));
    if (meter < 0) meter = AliasMeter(quest, static_cast<std::uint16_t>(index));
    if (meter >= 0 && std::isfinite(meter))
        fusionhud::Claim(out, FUSIONHUD_OBJECTIVE_PROGRESS, &FUSIONHUD_Objective::progress, std::clamp(meter, 0.0F, 1.0F));
}
}
