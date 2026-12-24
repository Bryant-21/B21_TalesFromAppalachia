#include "pch.h"
#include "FormLookup.h"
#include "BowBehavior.h"
#include "GameIDs.h"

#include <F4SE/F4SE.h>
#include <RE/B/BGSObjectInstance.h>
#include <RE/B/BSAnimationGraphEvent.h>
#include <RE/B/BSAnimationGraphManager.h>
#include <RE/D/DEFAULT_OBJECT.h>
#include <RE/P/PlayerCharacter.h>
#include <RE/P/PlayerControls.h>
#include <RE/T/TESDataHandler.h>
#include <REL/Relocation.h>

#include "fusionframework/Hooks.h"

#include <atomic>
#include <string_view>

namespace
{
    using Notify = bool (*)(RE::IAnimationGraphManagerHolder*, const RE::BSFixedString&);
    using Process = RE::BSEventNotifyControl (*)(RE::BSAnimationGraphManager*, const RE::BSAnimationGraphEvent&, RE::BSTEventSource<RE::BSAnimationGraphEvent>*);
    using GraphBool = bool (*)(const RE::IAnimationGraphManagerHolder*, std::uint32_t, bool&);
    Notify originalNotify{};
    Process originalProcess{};
    GraphBool originalGraphBool{};
    RE::TESForm* compoundBow{};
    RE::TESForm* regularBow{};
    enum class Draw { Idle, Drawing, Ready, Fired, Nocked };
    std::atomic<Draw> draw{Draw::Idle};
    std::atomic_bool shotRecovered{};
    std::atomic_bool attackHeld{};
    std::atomic_bool nockComplete{};
    std::atomic_uint32_t generation{};
    thread_local bool automaticRelease{};

    bool IsBow(RE::PlayerCharacter* player)
    {
        if (!player) {
            return false;
        }
        RE::BGSObjectInstance equipped{nullptr, nullptr};
        player->GetEquippedItem(&equipped, RE::BGSEquipIndex{0});
        return (compoundBow && equipped.object == compoundBow) ||
            (regularBow && equipped.object == regularBow);
    }

    using CrosshairMode = std::uint32_t (*)(void*);
    CrosshairMode originalCrosshairMode{};

    // FO76 bows keep the reticle while aimed; FO4 maps sighted modes 5/6 to "None" in first person.
    std::uint32_t CrosshairModeHook(void* closure)
    {
        const auto mode = originalCrosshairMode(closure);
        return (mode == 5 || mode == 6) && IsBow(RE::PlayerCharacter::GetSingleton()) ? 4 : mode;
    }

    void InstallCrosshairHook()
    {
        fusionframework::hooks::Install(
            {b21tfa::ids::Bow::CrosshairMode, reinterpret_cast<void*>(&CrosshairModeHook), reinterpret_cast<void**>(&originalCrosshairMode)},
            "BOW_CROSSHAIR");
    }

    bool GraphBoolHook(const RE::IAnimationGraphManagerHolder* holder, std::uint32_t variable, bool& value)
    {
        const bool found = originalGraphBool(holder, variable, value);
        auto* player = RE::PlayerCharacter::GetSingleton();
        // Cache entry 18 is bBlockPOVSwitch; other camera restrictions still run.
        if (found && value && variable == 18 && draw == Draw::Ready &&
            holder == static_cast<RE::IAnimationGraphManagerHolder*>(player) && IsBow(player)) {
            value = false;
        }
        return found;
    }

    // No automatic redraw: the next draw waits for a press after the shot ends.
    void FinishShot()
    {
        auto fired = Draw::Fired;
        draw.compare_exchange_strong(fired, Draw::Idle);
    }

    // The source clip nocks then draws; relaxing after the nock leaves the arrow visible
    // and lets the engine leave its charge state, which otherwise blocks sprinting.
    void QueueLetDown()
    {
        const auto ticket = generation.load();
        F4SE::GetTaskInterface()->AddTask([ticket] {
            auto* player = RE::PlayerCharacter::GetSingleton();
            if (ticket != generation || !IsBow(player) || draw != Draw::Drawing || attackHeld) {
                return;
            }
            automaticRelease = true;
            const bool accepted = RE::PlayerControls::GetSingleton()->DoAction(
                RE::DEFAULT_OBJECT::kActionRightRelease, RE::ActionInput::ACTIONPRIORITY::kTry);
            automaticRelease = false;
            if (draw == Draw::Drawing) {
                draw = Draw::Nocked;
                originalNotify(static_cast<RE::IAnimationGraphManagerHolder*>(player), RE::BSFixedString("attackReleaseChargingHold"));
            }
            spdlog::info("BOW_LET_DOWN accepted={} state={}", accepted, static_cast<int>(draw.load()));
        });
    }

    bool NotifyHook(RE::IAnimationGraphManagerHolder* holder, const RE::BSFixedString& event)
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (holder != static_cast<RE::IAnimationGraphManagerHolder*>(player) || !IsBow(player)) {
            return originalNotify(holder, event);
        }
        const std::string_view name{event.c_str()};
        spdlog::info("BOW_INPUT event={} state={}", name, static_cast<int>(draw.load()));
        if (name == "attackStartPreChageHold" || name == "attckStartPreChargingHold") {
            attackHeld = true;
            if (draw == Draw::Ready || draw == Draw::Drawing || draw == Draw::Fired) {
                return true;
            }
            draw = Draw::Drawing;
            nockComplete = false;
            const bool accepted = originalNotify(holder, event);
            if (!accepted) {
                draw = Draw::Idle;
            }
            return accepted;
        } else if (name == "attackReleaseChargingHoldForceFire" || name == "attackReleaseChargingHold") {
            if (!automaticRelease) {
                attackHeld = false;
            }
            if (draw == Draw::Drawing && (automaticRelease || nockComplete)) {
                draw = Draw::Nocked;
                return originalNotify(holder, RE::BSFixedString("attackReleaseChargingHold"));
            }
            if (draw != Draw::Ready) {
                return true;
            }
            draw = Draw::Fired;
        } else if (name == "Unequip" || name == "weaponSheathe" || name == "g_weapForceEquipInstant" || name.ends_with("_weapEquip")) {
            ++generation;
            shotRecovered = false;
            attackHeld = false;
            const bool accepted = originalNotify(holder, event);
            draw = Draw::Idle;
            return accepted;
        }
        return originalNotify(holder, event);
    }

    RE::BSEventNotifyControl ProcessHook(RE::BSAnimationGraphManager* manager,
        const RE::BSAnimationGraphEvent& event, RE::BSTEventSource<RE::BSAnimationGraphEvent>* source)
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (event.holderID == reinterpret_cast<std::uintptr_t>(player) && IsBow(player)) {
            const std::string_view name{event.tag.c_str()};
            const std::string_view payload{event.payload.c_str()};
            if (name == "gunChargedState") {
                draw = payload == "Enter" ? Draw::Ready : Draw::Fired;
                spdlog::info("BOW_CHARGED payload={}", payload);
            } else if (name == "SoundPlay" && payload == "WPNBowCompoundReload3BoltClose" && draw == Draw::Drawing) {
                nockComplete = true;
                if (!attackHeld) {
                    QueueLetDown();
                }
            } else if (name == "weaponDraw") {
                ++generation;
                draw = Draw::Idle;
                shotRecovered = false;
            } else if (name == "initiateStartCharge") {
                shotRecovered = true;
            } else if (name == "DefaultStateEnter" && draw == Draw::Fired) {
                // Leaving aim can end the shot before its initiateStartCharge marker.
                shotRecovered = false;
                FinishShot();
            } else if ((name == "DefaultStateEnter" || name == "sightedStateEnter" || name == "initiateStart") && shotRecovered.exchange(false)) {
                FinishShot();
            } else if (name == "WeaponFire") {
                draw = Draw::Fired;
            }
            spdlog::info("BOW_EVENT event={} payload={} state={}", name, payload, static_cast<int>(draw.load()));
        }
        return originalProcess(manager, event, source);
    }

}

namespace b21tfa::bow
{
    void OnGameLoaded()
    {
        ++generation;
        draw = Draw::Idle;
        shotRecovered = false;
        attackHeld = false;
        compoundBow = b21tfa::forms::LookupForm(0x013CE9, "SeventySix.esm");
        regularBow = b21tfa::forms::LookupForm(0x55C152, "SeventySix.esm");
        if (originalNotify || (!compoundBow && !regularBow)) {
            return;
        }
        if (!originalCrosshairMode) {
            InstallCrosshairHook();
        }
        auto* player = RE::PlayerCharacter::GetSingleton();
        RE::BSTSmartPointer<RE::BSAnimationGraphManager> manager;
        if (!player->GetAnimationGraphManagerImpl(manager) || !manager) {
            return;
        }
        auto* holder = static_cast<RE::IAnimationGraphManagerHolder*>(player);
        auto* table = *reinterpret_cast<std::uintptr_t**>(holder);
        originalNotify = reinterpret_cast<Notify>(table[1]);
        REL::WriteSafeData(reinterpret_cast<std::uintptr_t>(&table[1]), reinterpret_cast<std::uintptr_t>(NotifyHook));
        originalGraphBool = reinterpret_cast<GraphBool>(table[0x11]);
        REL::WriteSafeData(reinterpret_cast<std::uintptr_t>(&table[0x11]), reinterpret_cast<std::uintptr_t>(GraphBoolHook));
        table = *reinterpret_cast<std::uintptr_t**>(manager.get());
        originalProcess = reinterpret_cast<Process>(table[1]);
        REL::WriteSafeData(reinterpret_cast<std::uintptr_t>(&table[1]), reinterpret_cast<std::uintptr_t>(ProcessHook));
        spdlog::info("BOW_HOOKS_INSTALLED compound={:08X} regular={:08X}",
            compoundBow ? compoundBow->GetFormID() : 0,
            regularBow ? regularBow->GetFormID() : 0);
    }
}
