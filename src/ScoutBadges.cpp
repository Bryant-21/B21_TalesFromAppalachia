#include "pch.h"
#include "FormLookup.h"
#include "ScoutBadges.h"
#include "GoldBullion.h"

#include <array>
#include <atomic>
#include <mutex>

namespace b21tfa::scouts {
namespace {
std::array<RE::TESQuest*, 2> quests{};
std::array<std::uint8_t, 2> armed{};
std::atomic_uint64_t generation{};
std::mutex mutex;
bool ready{}, restored{}, valid{true}, installed{};

class StageSink final : public RE::BSTEventSink<RE::TESQuestStageEvent> {
public:
    RE::BSEventNotifyControl ProcessEvent(const RE::TESQuestStageEvent& event, RE::BSTEventSource<RE::TESQuestStageEvent>*) override
    {
        std::lock_guard lock(mutex);
        if (!ready || !valid) return RE::BSEventNotifyControl::kContinue;
        auto* tasks = F4SE::GetTaskInterface();
        if (!tasks) return RE::BSEventNotifyControl::kContinue;
        for (std::size_t index = 0; index < quests.size(); ++index) {
            auto* quest = quests[index];
            if (!quest || quest->formID != event.questFormID) continue;
            const auto epoch = generation.load();
            const auto instance = quest->currentInstanceID;
            tasks->AddTask([index, epoch, instance, stage = event.stageID] {
                std::lock_guard lock(mutex);
                if (!ready || !valid || epoch != generation.load() || quests[index]->currentInstanceID != instance) return;
                if (stage == 100) armed[index] = 1;
                else if (stage == 900 || stage == 10000) armed[index] = 0;
                else if (stage == 1000 && armed[index]) {
                    armed[index] = 0;
                    bullion::RewardScoutBadges();
                }
            });
            break;
        }
        return RE::BSEventNotifyControl::kContinue;
    }
};
}

void Install()
{
    if (installed) return;
    auto* data = RE::TESDataHandler::GetSingleton();
    auto* source = RE::TESQuestStageEvent::GetEventSource();
    if (!data || !source) return;
    quests = {b21tfa::forms::LookupForm<RE::TESQuest>(0x45E3D2, "SeventySix.esm"),
        b21tfa::forms::LookupForm<RE::TESQuest>(0x45E3D3, "SeventySix.esm")};
    static StageSink sink;
    source->RegisterSink(&sink);
    installed = true;
}

void BeforeLoad()
{
    std::lock_guard lock(mutex);
    ++generation;
    ready = false;
}

void OnGameLoaded()
{
    Install();
    std::lock_guard lock(mutex);
    if (!restored) {
        for (std::size_t i = 0; i < quests.size(); ++i)
            armed[i] = quests[i] && quests[i]->currentStage > 0 && quests[i]->currentStage < 900;
    }
    ready = installed;
}

void Revert()
{
    BeforeLoad();
    std::lock_guard lock(mutex);
    armed = {};
    restored = false;
    valid = true;
}

void Save(const F4SE::SerializationInterface* serial)
{
    std::lock_guard lock(mutex);
    if (valid && (!serial->OpenRecord(kSaveTag, 1) || !serial->WriteRecordData(armed.data(), 2)))
        spdlog::error("Scout badges: could not save reward claims");
}

bool LoadRecord(const F4SE::SerializationInterface* serial, unsigned type, unsigned version, unsigned length)
{
    if (type != kSaveTag && (type != kLegacySaveTag || version != 1 || length != 2)) return false;
    std::lock_guard lock(mutex);
    if (version != 1) { valid = false; restored = true; return false; }
    std::array<std::uint8_t, 2> bytes{};
    if (restored || length != 2 || serial->ReadRecordData(bytes.data(), 2) != 2 || bytes[0] > 1 || bytes[1] > 1) {
        valid = false;
        spdlog::error("Scout badges: invalid reward claims; rewards disabled for this save");
    } else armed = bytes;
    restored = true;
    return true;
}
}
