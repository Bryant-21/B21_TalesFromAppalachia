#include "pch.h"
#include "FormLookup.h"
#include "TalesSettings.h"
#include "TravellingMerchant.h"

#include <algorithm>

// Grahm's route lives in BACUP's GQ_SuperMutantMerchantScript patch. Tales only feeds it the stop length
// and wakes it after a load.
namespace b21tfa::merchant {
namespace {
constexpr auto kSource = "SeventySix.esm";
constexpr auto kPlugin = "B21_TalesFromAppalachia.esm";
constexpr std::uint32_t kMerchantQuest = 0x16AECD;  // GQ_SuperMutantMerchant
constexpr std::uint32_t kStopHoursGlobal = 0xFFF3B0;
constexpr auto kScript = "GQ_SuperMutantMerchantScript";
}

// A save that started the quest before the route existed never runs OnQuestInit again, so the route
// starts here; on later loads ResumeRoute only re-arms the timer the save already recorded.
void OnGameLoaded()
{
    if (auto* stopHours = forms::LookupForm<RE::TESGlobal>(kStopHoursGlobal, kPlugin))
        stopHours->value = std::clamp(static_cast<float>(settings::Load().GetFloat("Vendors", "fMerchantStopHours", 1.0F)), 0.25F, 72.0F);

    auto* quest = forms::LookupForm<RE::TESQuest>(kMerchantQuest, kSource);
    auto* game = RE::GameVM::GetSingleton();
    const auto vm = game ? game->GetVM() : nullptr;
    if (!quest || !vm) {
        spdlog::warn("travelling merchant: GQ_SuperMutantMerchant or the Papyrus VM is missing; Grahm's route not resumed");
        return;
    }
    auto& policy = vm->GetObjectHandlePolicy();
    const auto handle = policy.GetHandleForObject(RE::BSScript::GetVMTypeID<RE::TESQuest>(), quest);
    const RE::BSTThreadScrapFunction<bool(RE::BSScrapArray<RE::BSScript::Variable>&)> noArguments{
        [](RE::BSScrapArray<RE::BSScript::Variable>&) { return true; }};
    if (handle == policy.EmptyHandle() || !vm->DispatchMethodCall(handle, kScript, "ResumeRoute", noArguments,
                                              RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor>{}))
        spdlog::warn("travelling merchant: ResumeRoute was rejected; SeventySix needs the regenerated merchant script");
}
}
