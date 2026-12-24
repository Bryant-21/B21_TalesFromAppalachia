#include "pch.h"
#include "AlternateStart.h"
#include "GameIDs.h"
#include "Idles.h"
#include "fusionframework/AlternateStart.h"
#include "TalesSettings.h"
#include "PhotoMode.h"
#include <RE/A/ActorValue.h>
#include <RE/M/MiddleHighProcessData.h>
#include <atomic>

namespace b21tfa::alternatestart {
namespace {
constexpr auto kScript = "B21:B21_TFA_AlternateStartNative";
constexpr auto kStartId = "tales.vault76";
constexpr std::uint32_t kPresets[2][15] = {
    {0x18B5F8, 0x18B5F9, 0x18B5FB, 0x0576D1, 0x05A7A1,
     0x05A79F, 0x05A795, 0x05A793, 0x05A791, 0x05A772,
     0x1E73F4, 0x23228B, 0x23228C, 0x23228D, 0x23228E},
    {0x18B5F7, 0x18B5F6, 0x18B5F5, 0x18B5F4, 0x18B5F3,
     0x225B6A, 0x225B69, 0x225B68, 0x225B67, 0x231346,
     0x231348, 0x231349, 0x23134A, 0x23134B, 0x23134C}
};
RE::BSTArray<RE::TESNPC*> convertedPresets[2];
RE::BSTArray<RE::TESNPC*>* originalPresets[2]{};
RE::TESRace* presetRace{};
std::atomic_int photoRequest{};

void LogMovement(const char* phase)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* controls = RE::PlayerControls::GetSingleton();
    auto* map = RE::ControlMap::GetSingleton();
    auto* values = RE::ActorValue::GetSingleton();
    if (!player || !controls || !map || !values || !values->speedMult) return;
    int movementHandler = -1;
    for (const auto* handler : controls->handlers)
        if (static_cast<const void*>(handler) == controls->movementHandler)
            movementHandler = handler->inputEventHandlingEnabled;
    const auto* process = player->currentProcess;
    const auto* idle = process && process->middleHigh ? process->middleHigh->currentIdle : nullptr;
    std::string contexts;
    for (const auto context : map->contextPriorityStack) contexts += std::format("{} ", std::to_underlying(context.get()));
    spdlog::info("alternate start: {} movement handler={} blocked={} textEntry={} ignoreKBM={} contexts=[{}] "
        "speedMult={}/{} moveSpeed={} animSpeed={} idle={:08X} sit={} AI={}/{}/{}",
        phase, movementHandler, controls->blockPlayerInput, int(map->byTextEntryCount), map->ignoreKeyboardMouse, contexts,
        player->GetActorValue(*values->speedMult), player->GetBaseActorValue(*values->speedMult),
        player->DoGetMovementSpeed(), player->DoGetAnimationSpeed(), idle ? idle->GetFormID() : 0,
        std::to_underlying(player->DoGetSitSleepState()), bool(player->aiControlledToPos),
        bool(player->aiControlledFromPos), bool(player->aiControlledPackage));
}

void StopCreatorIdle()
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* process = player ? player->currentProcess : nullptr;
    const auto* idle = process && process->middleHigh ? process->middleHigh->currentIdle : nullptr;
    if (idle && (idle->GetFormID() == 0x01A9EE || idle->GetFormID() == 0x01B491)) {
        idles::Stop(*process, player, true, true);
        spdlog::info("alternate start: released character camera idle {:08X}", idle->GetFormID());
    }
}

class MenuSink final : public RE::BSTEventSink<RE::MenuOpenCloseEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent& event,
        RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
    {
        if (event.menuName == "LooksMenu") {
            if (!event.opening) {
                if (presetRace) {
                    if (auto* tasks = F4SE::GetTaskInterface()) tasks->AddTask(StopCreatorIdle);
                }
                BeforeLoad();
            }
        }
        return RE::BSEventNotifyControl::kContinue;
    }
} menuSink;

bool OpenPhotoMode(std::monostate)
{
    auto* tasks = F4SE::GetTaskInterface();
    if (!tasks || !settings::Load().GetBool("PhotoMode", "bEnabled", true)) return false;
    photoRequest = 0;
    tasks->AddTask([] {
        LogMovement("before ID photo");
        photomode::Open(true);
        photoRequest = photomode::IsActive() ? 1 : 3;
        spdlog::info("alternate start: ID photo mode active={}", photomode::IsActive());
    });
    return true;
}

bool IsPhotoModeActive(std::monostate)
{
    return photomode::IsActive();
}

int GetPhotoModeState(std::monostate)
{
    auto state = photoRequest.load();
    if (state == 1 && !photomode::IsActive()) {
        if (photoRequest.compare_exchange_strong(state, 2)) {
            if (auto* tasks = F4SE::GetTaskInterface()) tasks->AddTask([] { LogMovement("after ID photo"); });
        }
        return 2;
    }
    return state;
}

void ReleaseCreatorIdle(std::monostate)
{
    if (auto* tasks = F4SE::GetTaskInterface()) tasks->AddTask([] {
        StopCreatorIdle();
        if (auto* player = RE::PlayerCharacter::GetSingleton())
            spdlog::info("alternate start: creator released; AI to/from/package={}/{}/{}",
                bool(player->aiControlledToPos), bool(player->aiControlledFromPos), bool(player->aiControlledPackage));
    });
}

RE::TESQuest* CharGenQuest()
{
    auto* data = RE::TESDataHandler::GetSingleton();
    return data ? data->LookupForm<RE::TESQuest>(0x2AF217, "SeventySix.esm") : nullptr;
}

bool Bind(RE::BSScript::IVirtualMachine* vm)
{
    vm->BindNativeMethod(kScript, "OpenPhotoMode", OpenPhotoMode);
    vm->BindNativeMethod(kScript, "IsPhotoModeActive", IsPhotoModeActive);
    vm->BindNativeMethod(kScript, "GetPhotoModeState", GetPhotoModeState);
    vm->BindNativeMethod(kScript, "ReleaseCreatorIdle", ReleaseCreatorIdle);
    return true;
}
}

bool WantsFO76Start()
{
    return fusionframework::alternatestart::IsSelected(kStartId);
}

bool IsCreatingCharacter()
{
    auto* data = RE::TESDataHandler::GetSingleton();
    const auto* active = data ? data->LookupForm<RE::TESGlobal>(0xFFF151, "B21_TalesFromAppalachia.esm") : nullptr;
    const auto* quest = data ? data->LookupForm<RE::TESQuest>(0x2AF217, "SeventySix.esm") : nullptr;
    return active && active->value == 1.0F && quest && quest->currentStage < 200;
}

void BeforeLoad()
{
    if (!presetRace) return;
    for (unsigned sex = 0; sex < 2; ++sex)
        presetRace->faceRelatedData[sex]->presetNPCs = originalPresets[sex];
    presetRace = nullptr;
}

bool PrepareCharacterPresets()
{
    if (presetRace) return true;
    auto* data = RE::TESDataHandler::GetSingleton();
    auto* race = data ? data->LookupForm<RE::TESRace>(0x013746, "Fallout4.esm") : nullptr;
    if (!race || !race->faceRelatedData[0] || !race->faceRelatedData[1]) return false;
    for (unsigned sex = 0; sex < 2; ++sex) {
        convertedPresets[sex].clear();
        for (const auto id : kPresets[sex]) {
            auto* npc = data->LookupForm<RE::TESNPC>(id, "SeventySix.esm");
            if (!npc || !npc->IsPreset()) {
                spdlog::error("alternate start: converted FO76 face preset {:06X} missing; regenerate SeventySix", id);
                return false;
            }
            convertedPresets[sex].push_back(npc);
        }
    }
    for (unsigned sex = 0; sex < 2; ++sex) {
        originalPresets[sex] = race->faceRelatedData[sex]->presetNPCs;
        race->faceRelatedData[sex]->presetNPCs = &convertedPresets[sex];
    }
    presetRace = race;
    spdlog::info("alternate start: using 15 male and 15 female FO76 face presets");
    return true;
}

// A loaded save or a new game started from the pause menu reverts the quest to its record's event, which made
// Quest.Start refuse it as event-scoped.
void AfterLoad()
{
    auto* quest = CharGenQuest();
    if (!quest || quest->eventID == UINT32_MAX) return;
    spdlog::info("alternate start: the load restored the Vault 76 character quest's event {:08X}; cleared again", quest->eventID);
    quest->eventID = UINT32_MAX;
}

void Install()
{
    auto* quest = CharGenQuest();
    if (!quest) return;
    // All aliases use fixed locations/references; none consume Story Manager event data.
    // Quest.Start requires the no-event sentinel UINT32_MAX; zero is still event-scoped.
    quest->eventID = UINT32_MAX;
    if (auto* ui = RE::UI::GetSingleton()) ui->RegisterSink(&menuSink);
    spdlog::info("alternate start: Vault 76 character quest prepared for direct local startup (eventID={:08X})", quest->eventID);
}

bool RegisterPapyrus()
{
    fusionframework::alternatestart::Register(kStartId, "Tales from Appalachia: Vault 76 Reclamation Day");
    auto* vm = F4SE::GetPapyrusInterface();
    return vm && vm->Register(Bind);
}
}
