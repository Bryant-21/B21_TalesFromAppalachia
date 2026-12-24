#include "pch.h"
#include "MenuRefs.h"
#include "GameplayInput.h"

#include <RE/C/ControlMap.h>
#include <algorithm>

namespace b21tfa::gameplayinput {
bool Available(const char* ownedMenu, bool ownsCapture)
{
    const auto* main = RE::Main::GetSingleton();
    const auto* ui = RE::UI::GetSingleton();
    const auto* map = RE::ControlMap::GetSingleton();
    const auto* controls = RE::PlayerControls::GetSingleton();
    auto* input = RE::BSInputEnableManager::GetSingleton();
    if (!main || !main->gameActive || main->freezeTime || !ui || !map || !controls || !input ||
        ui->menuMode > 0 || ui->itemMenuMode.load_unchecked() > 0 || menurefs::IsOpen("WorkshopMenu") ||
        map->byTextEntryCount || controls->blockPlayerInput) return false;
    {
        const RE::BSAutoReadLock lock{RE::UI::GetMenuMapRWLock()};
        for (const auto& [name, entry] : ui->menuMap) {
            const auto& menu = entry.menu;
            if (!menu || !menu->OnStack() || name == "HUDMenu" || name == "CursorMenu" ||
                name == "ButtonBarMenu" || (ownedMenu && name == ownedMenu)) continue;
            if (menu->menuFlags.any(RE::UI_MENU_FLAGS::kPausesGame, RE::UI_MENU_FLAGS::kModal,
                RE::UI_MENU_FLAGS::kUsesMenuContext, RE::UI_MENU_FLAGS::kInventoryItemMenu, RE::UI_MENU_FLAGS::kUsesCursor)) return false;
        }
    }
    if (std::ranges::any_of(map->contextPriorityStack, [ownedMenu](const auto& active) {
        using ID = RE::UserEvents::INPUT_CONTEXT_ID;
        switch (active.get()) {
        case ID::kBasicMenuNav:
        case ID::kThumbNav: return !ownedMenu;
        case ID::kWorkshop:
        case ID::kWorkshopAddendum:
        case ID::kQuickContainerMenu:
        case ID::kQuickContainerMenuPerk:
        case ID::kMultiActivate:
        case ID::kLockpick:
        case ID::kVATS:
        case ID::kVATSPlayback:
        case ID::kSitWait:
        case ID::kLooksMenu: return true;
        default: return false;
        }
    })) return false;
    using Flag = RE::UserEvents::USER_EVENT_FLAG;
    std::uint32_t required = std::to_underlying(Flag::kMenu);
    if (!ownsCapture) required |= std::to_underlying(Flag::kMovement) | std::to_underlying(Flag::kLooking) |
        std::to_underlying(Flag::kActivate) | std::to_underlying(Flag::kFighting);
    const RE::BSAutoLock lock{input->cacheLock};
    return ((input->cachedInputUserEventsFlags.underlying() |
        input->forceEnableInputUserEventsFlags.underlying()) & required) == required;
}
}
