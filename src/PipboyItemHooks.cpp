#include "pch.h"
#include "PipboyItemHooks.h"
#include "GameIDs.h"
#include <RE/P/PowerArmorGeometry.h>
#include <REL/Trampoline.h>

#include <cstring>

namespace b21tfa::pipboyitemhooks {
namespace {
using Advance = void (*)(RE::IMenu*, float, std::uint64_t);
using HUDModeUpdate = void (*)(RE::HUDModes*, const RE::BSTArray<RE::HUDModeType>&);
REL::Relocation<Advance> g_advanceHud;
HUDModeUpdate g_hudModesChanged{};
REL::Trampoline g_hudModeTrampoline{"B21_HUDModeSafety"};

void UpdatePowerArmorModes(RE::HUDModes*, const RE::BSTArray<RE::HUDModeType>& modes) {
    // The stock call passes singleton + 0x140 even when the singleton is null.
    if (auto* geometry = RE::PowerArmorGeometry::GetSingleton()) {
        g_hudModesChanged(&geometry->validHUDModes, modes);
    }
}

void InstallHUDModeGuard() {
    if (g_hudModesChanged) return;
    const REL::Relocation<std::uintptr_t> handler{b21tfa::ids::HUDModeSafety::OnHUDModeChanged};
    const REL::Relocation<std::uintptr_t> update{b21tfa::ids::HUDModeSafety::OnHUDModesChanged};
    const auto site = handler.address() + (REX::FModule::IsRuntimeOG() ? 0x2F : 0x29);
    std::int32_t displacement{};
    std::memcpy(&displacement, reinterpret_cast<const void*>(site + 1), sizeof(displacement));
    if (*reinterpret_cast<const std::uint8_t*>(site) != 0xE8 || site + 5 + displacement != update.address()) {
        spdlog::error("HUD mode safety skipped: power-armor mode call differs from the verified runtime");
        return;
    }
    g_hudModeTrampoline.create(32);
    g_hudModesChanged = reinterpret_cast<HUDModeUpdate>(
        g_hudModeTrampoline.write_call<5>(site, &UpdatePowerArmorModes));
    spdlog::info("HUD mode safety: null power-armor geometry guard installed");
}

// Save loads can leave HUDMenu advancing without its required power-armor geometry.
void AdvanceHUD(RE::IMenu* menu, float delta, std::uint64_t time) {
    if (!RE::PowerArmorGeometry::GetSingleton()) return;
    g_advanceHud(menu, delta, time);
}
}

void Install() {
    InstallHUDModeGuard();
    g_advanceHud = REL::Relocation<std::uintptr_t>{RE::VTABLE::HUDMenu[0]}.write_vfunc(0x04, AdvanceHUD);
    spdlog::info("HUD power-armor guard installed");
}
}
