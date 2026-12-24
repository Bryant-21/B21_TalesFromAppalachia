#include "pch.h"
#include "QuestTrace.h"
#include "TalesSettings.h"

#include <RE/B/BGSRefAliasInstanceData.h>
#include <RE/E/ExtraAliasInstanceArray.h>

#include <format>
#include <mutex>
#include <string>
#include <unordered_set>

namespace b21tfa::questtrace {
namespace {
std::string Refs(const RE::TESQuest& quest)
{
    std::string out;
    for (const auto* alias : quest.aliases) {
        if (!alias || alias->QType() == "Loc") continue;
        const auto ref = quest.GetAliasedRef(alias->aliasID).get();
        if (!ref) continue;
        const auto* base = ref->GetObjectReference();
        out += std::format(" {}={:08X}({:08X})", alias->aliasName.c_str(), ref->GetFormID(), base ? base->GetFormID() : 0);
    }
    return out;
}

struct Sink final : RE::BSTEventSink<RE::TESQuestStartStopEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESQuestStartStopEvent& event, RE::BSTEventSource<RE::TESQuestStartStopEvent>*) override
    {
        const auto* quest = RE::TESForm::GetFormByID<RE::TESQuest>(event.questFormID);
        if (!quest) return RE::BSEventNotifyControl::kContinue;
        auto* player = RE::PlayerCharacter::GetSingleton();
        const auto* location = player ? player->GetCurrentLocation() : nullptr;
        spdlog::info("quest trace: {} {:08X} {} player_location={:08X}{}", event.started ? "started" : "stopped", quest->GetFormID(),
            quest->GetFormEditorID(), location ? location->GetFormID() : 0, event.started ? Refs(*quest) : "");
        return RE::BSEventNotifyControl::kContinue;
    }
} sink;

// A quest's collection aliases can't be listed, so each runtime-created actor names its quests when it loads.
struct Loads final : RE::BSTEventSink<RE::TESObjectLoadedEvent> {
    std::mutex mutex;
    std::unordered_set<RE::TESFormID> seen;

    RE::BSEventNotifyControl ProcessEvent(const RE::TESObjectLoadedEvent& event, RE::BSTEventSource<RE::TESObjectLoadedEvent>*) override
    {
        if (!event.loaded || event.formID >> 24 != 0xFF) return RE::BSEventNotifyControl::kContinue;
        auto* actor = RE::TESForm::GetFormByID<RE::Actor>(event.formID);
        if (!actor) return RE::BSEventNotifyControl::kContinue;
        {
            std::lock_guard lock(mutex);
            if (!seen.insert(event.formID).second) return RE::BSEventNotifyControl::kContinue;
        }
        std::string quests;
        if (auto* aliases = actor->extraList ? actor->extraList->GetByType<RE::ExtraAliasInstanceArray>() : nullptr) {
            RE::BSAutoReadLock lock(aliases->aliasArrayLock);
            for (const auto& entry : aliases->aliasArray)
                if (entry.quest)
                    quests += std::format(" {:08X} {}/{}", entry.quest->GetFormID(), entry.quest->GetFormEditorID(),
                        entry.alias ? entry.alias->aliasName.c_str() : "?");
        }
        const auto* base = actor->GetObjectReference();
        const auto* location = actor->GetCurrentLocation();
        spdlog::info("quest trace: actor {:08X} base={:08X} level={} location={:08X} quests:{}", event.formID,
            base ? base->GetFormID() : 0, actor->GetLevel(), location ? location->GetFormID() : 0, quests.empty() ? " none" : quests);
        return RE::BSEventNotifyControl::kContinue;
    }
} loads;
}

void Install()
{
    if (!settings::Load().GetBool("Debug", "bQuestTrace", false)) return;
    if (auto* source = RE::TESQuestStartStopEvent::GetEventSource()) {
        source->RegisterSink(&sink);
        spdlog::info("quest trace: on");
    }
    if (auto* source = RE::TESObjectLoadedEvent::GetEventSource()) source->RegisterSink(&loads);
}
}
