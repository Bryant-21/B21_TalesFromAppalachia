#include "pch.h"
#include "fusionframework/PlayerUpdate.h"
#include "WorkshopPower.h"
#include "WorkshopPowerRules.h"
#include "FormLookup.h"
#include "GameIDs.h"

#include <mutex>
#include <vector>

namespace b21tfa::workshoppower {
namespace {
std::mutex mutex;
bool installed{}, loaded{};
float refreshSeconds{};
std::uint8_t sourceIndex{0xFF};
RE::BGSKeyword* workshopLink{};
RE::ActorValueInfo* powerRequired{};

void Reconnect()
{
    auto* tes = RE::TES::GetSingleton();
    if (!tes) return;
    std::vector<RE::ObjectRefHandle> candidates;
    tes->ForEachReference([&](RE::TESObjectREFR* ref) {
        const auto* base = ref ? ref->GetObjectReference() : nullptr;
        if (base && (base->formID >> 24) == sourceIndex && ref->Get3D())
            candidates.push_back(ref->GetHandle());
        return RE::BSContainer::ForEachResult::kContinue;
    });

    using ReconnectFn = bool (*)(RE::Workshop::ExtraData*, RE::TESObjectREFR&);
    static REL::Relocation<ReconnectFn> reconnect{ids::WorkshopPower::UpdateWirelessConnection};
    // Native grid edits must run after cell enumeration releases its reference lock.
    for (const auto& handle : candidates) {
        const auto ref = handle.get();
        const auto* base = ref ? ref->GetObjectReference() : nullptr;
        if (!base || !ref->Get3D() || ref->IsDisabled() || ref->IsDeleted()) continue;
        const float demand = ref->GetActorValue(*powerRequired);
        if (!std::isfinite(demand) || demand <= 0) continue;
        auto* workshop = ref->GetLinkedRef(workshopLink);
        const Reference facts{base->formID, true, false, false, demand,
                              RE::PowerUtils::ItemIsPowerReceiver(ref.get()), workshop != nullptr};
        if (!ShouldReconnect(facts, sourceIndex) || !workshop->extraList) continue;
        auto* extra = workshop->extraList->GetByType<RE::Workshop::ExtraData>();
        if (extra && reconnect(extra, *ref))
            spdlog::info("workshop power: connected wireless consumer {:08X} (base {:08X}, demand {})",
                         ref->formID, base->formID, facts.powerRequired);
    }
}

void Update(RE::PlayerCharacter*, float delta)
{
    std::lock_guard lock(mutex);
    const auto* main = RE::Main::GetSingleton();
    if (!loaded || !std::isfinite(delta) || delta <= 0 || delta > 1 || (main && main->freezeTime)) return;
    refreshSeconds -= delta;
    if (refreshSeconds > 0) return;
    refreshSeconds = 2.0f;
    Reconnect();
}
}

void Install()
{
    if (installed) return;
    const auto* source = forms::LoadedFile("SeventySix.esm");
    workshopLink = forms::LookupForm<RE::BGSKeyword>(0x054BA6, "Fallout4.esm");
    const auto* values = RE::ActorValue::GetSingleton();
    powerRequired = values ? values->powerRequired : nullptr;
    if (!source || source->compileIndex >= 0xFE || !workshopLink || !powerRequired) {
        spdlog::warn("workshop power: converted source or workshop forms unavailable");
        return;
    }
    sourceIndex = source->compileIndex;
    fusionframework::player::OnUpdate(440, Update);
    installed = true;
    spdlog::info("workshop power: installed native wireless reconnect");
}

void BeforeLoad()
{
    std::lock_guard lock(mutex);
    loaded = false;
    refreshSeconds = 0;
}

void OnGameLoaded()
{
    std::lock_guard lock(mutex);
    loaded = installed;
    refreshSeconds = 0;
}
}
