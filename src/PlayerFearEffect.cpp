#include "pch.h"
#include "FormLookup.h"

#include "PlayerFearEffect.h"
#include "GameIDs.h"
#include "Idles.h"

#include <RE/A/ActiveEffect.h>
#include <RE/E/EffectArchetypes.h>
#include <RE/E/EffectItem.h>
#include <RE/M/MiddleHighProcessData.h>
#include <RE/P/PlayerCamera.h>
#include <RE/P/PowerArmor.h>
#include <RE/S/SIT_SLEEP_STATE.h>
#include <atomic>
#include <cmath>
#include <unordered_map>
#include <variant>

namespace b21tfa::playerfear {
    namespace {
        using EffectFn = void (*)(RE::ActiveEffect*);
        using UpdateFn = void (*)(RE::ActiveEffect*, float);
        using GetPackageFn = RE::TESPackage* (*)(RE::AIProcess*);
        using ClearPackageFn = void (*)(RE::AIProcess*, RE::Actor&);

        EffectFn originalStart{};
        EffectFn originalFinish{};
        UpdateFn originalUpdate{};
        RE::EffectSetting* fearEffect{};
        RE::TESIdleForm* humanFearIdle{};
        RE::TESIdleForm* powerArmorFearIdle{};
        RE::TESIdleForm* ownedIdle{};
        RE::TESPackage* ownedPackage{};
        std::uint32_t ownedPackageID{};
        bool restoreFirstPerson{};
        std::unordered_map<RE::ActiveEffect*, bool> effects;
        std::atomic_uint32_t generation{};
        std::atomic_bool loading{};

        struct alignas(16) SpawnExplosionData {
            RE::BGSExplosion* explosionBase{};
            RE::TESObjectCELL* cell{};
            RE::TESObjectREFR* owner{};
            RE::TESObjectREFR* explodedRef{};
            RE::TESObjectREFR* spawnRef{};
            RE::MagicItem* spell{};
            RE::EffectItem* effect{};
            RE::MagicCaster* caster{};
            RE::NiPoint3 origin{};
            RE::NiMatrix3 rotation{};
            float scale{ 1.0f };
        };
        static_assert(sizeof(SpawnExplosionData) == 0x90);
        static_assert(offsetof(SpawnExplosionData, owner) == 0x10);
        static_assert(offsetof(SpawnExplosionData, origin) == 0x40);
        static_assert(offsetof(SpawnExplosionData, rotation) == 0x50);
        static_assert(offsetof(SpawnExplosionData, scale) == 0x80);

        void SpawnColossusFear(std::monostate, RE::Actor* actor)
        {
            if (!actor || loading) {
                return;
            }
            const auto ticket = generation.load();
            auto handle = RE::BSPointerHandleManagerInterface<RE::Actor>::GetHandle(actor);
            F4SE::GetTaskInterface()->AddTask([handle, ticket] {
                auto colossus = handle.get();
                if (loading || ticket != generation || !fearEffect || !colossus ||
                    colossus->IsDead(false) || !colossus->Get3D() || !colossus->GetParentCell()) {
                    return;
                }
                auto* race = b21tfa::forms::LookupForm<RE::TESRace>(0x547992, "SeventySix.esm");
                auto* explosion = b21tfa::forms::LookupForm<RE::BGSExplosion>(0x573F23, "SeventySix.esm");
                if (!race || colossus->race != race || !explosion) {
                    return;
                }
                SpawnExplosionData spawnData{};
                spawnData.explosionBase = explosion;
                spawnData.cell = colossus->GetParentCell();
                spawnData.owner = colossus.get();
                spawnData.origin = colossus->GetPosition();
                spawnData.rotation.MakeIdentity();
                // PlaceAtMe omits owner before construction, losing the explosion's actor magic caster.
                using SpawnFn = RE::Explosion* (*)(SpawnExplosionData&);
                static REL::Relocation<SpawnFn> spawn{ ids::Explosion::SpawnExplosion };
                auto* placed = spawn(spawnData);
                spdlog::info("B21_PlayerFear explosion actor=[{:08X}] base=[{:08X}] placed=[{:08X}]",
                    colossus->GetFormID(), explosion->GetFormID(), placed ? placed->GetFormID() : 0);
                auto* player = RE::PlayerCharacter::GetSingleton();
                if (placed && player) {
                    const auto delta = player->GetPosition() - spawnData.origin;
                    auto owner = placed->owner.get();
                    spdlog::info("B21_PlayerFear delivery owner=[{:08X}] radius={:.1f}/{:.1f} distance={:.1f} origin=({:.1f},{:.1f},{:.1f}) playerCell=[{:08X}] explosionCell=[{:08X}] playerCondition={} casterCondition={}",
                        owner ? owner->GetFormID() : 0, placed->innerRadius, placed->outerRadius,
                        std::sqrt(delta.x * delta.x + delta.y * delta.y + delta.z * delta.z),
                        spawnData.origin.x, spawnData.origin.y, spawnData.origin.z,
                        player->GetParentCell() ? player->GetParentCell()->GetFormID() : 0,
                        placed->GetParentCell() ? placed->GetParentCell()->GetFormID() : 0,
                        fearEffect->conditions.IsTrue(player, colossus.get()),
                        fearEffect->conditions.IsTrue(colossus.get(), player));
                    spdlog::info("B21_PlayerFear explosion initialization has3D={} modelLoad={} initialized={} age={:.3f}",
                        placed->Get3D() != nullptr, placed->explosionDBHandle != nullptr,
                        placed->flags.any(RE::Explosion::Flags::kInitialized), placed->age);
                }
            });
        }

        bool BindPapyrus(RE::BSScript::IVirtualMachine* vm)
        {
            vm->BindNativeMethod("B21_PlayerFear", "SpawnColossusFear", SpawnColossusFear);
            return true;
        }

        static_assert(offsetof(RE::ActiveEffect, effect) == 0x50);
        static_assert(offsetof(RE::ActiveEffect, target) == 0x58);
        static_assert(offsetof(RE::ActiveEffect, flags) == 0x84);

        RE::TESPackage* RunOnce(RE::AIProcess* process)
        {
            static REL::Relocation<GetPackageFn> get{ ids::AIProcess::GetRunOncePackage };
            return process ? get(process) : nullptr;
        }

        bool Owns(RE::TESPackage* package)
        {
            return package && package == ownedPackage && package->GetFormID() == ownedPackageID;
        }

        bool Matches(RE::ActiveEffect* effect)
        {
            return effect && effect->effect && effect->effect->effectSetting == fearEffect &&
                effect->target && effect->target->GetTargetStatsObject() == RE::PlayerCharacter::GetSingleton();
        }

        struct FearClipVisitor {
            const void* vtable;
            void* character;
            std::int32_t childFlags{ 1 };
            const char* animation;
            bool found{};
        };
        static_assert(offsetof(FearClipVisitor, character) == 0x08);
        static_assert(offsetof(FearClipVisitor, childFlags) == 0x10);

        void* RetainVisitor(void* visitor, std::uint32_t) { return visitor; }

        std::uint32_t VisitFearClip(void* self, void* node)
        {
            auto& visitor = *static_cast<FearClipVisitor*>(self);
            const auto* bytes = static_cast<const std::byte*>(node);
            if (*reinterpret_cast<const std::uint8_t*>(bytes + 0x43) == 4) {
                const auto raw = *reinterpret_cast<const std::uintptr_t*>(bytes + 0x90);
                const auto* animation = reinterpret_cast<const char*>(raw & ~std::uintptr_t{ 1 });
                visitor.found = animation && _stricmp(animation, visitor.animation) == 0;
            }
            return visitor.found ? 1 : 0;
        }

        bool IsFearAnimationPlaying(RE::PlayerCharacter* player)
        {
            RE::BSTSmartPointer<RE::BSAnimationGraphManager> manager;
            const auto* holder = static_cast<const RE::IAnimationGraphManagerHolder*>(player);
            if (!ownedIdle || !holder->GetAnimationGraphManagerImpl(manager) || !manager) {
                return false;
            }
            // Mirrors BShkbAnimationGraph::VisitGraph; these offsets match on OG 1.10.163 and AE.
            using TraverseFn = std::uint32_t (*)(void*, void*);
            using AnyFn = void (*)();
            static REL::Relocation<std::uintptr_t> engineVtable{ RE::VTABLE::BSAnimGraphVisit__BShkbVisitor[0] };
            static const auto traverse = *reinterpret_cast<TraverseFn*>(engineVtable.address() + sizeof(void*));
            static const AnyFn vtable[] = {
                reinterpret_cast<AnyFn>(&RetainVisitor),
                reinterpret_cast<AnyFn>(traverse),
                reinterpret_cast<AnyFn>(&VisitFearClip),
            };
            const RE::BSAutoLock lock{ manager->updateLock };
            for (const auto& graph : manager->graph) {
                if (!graph) {
                    continue;
                }
                const auto base = reinterpret_cast<std::uintptr_t>(graph.get());
                auto* root = *reinterpret_cast<void**>(base + 0x378);
                if (root) {
                    FearClipVisitor visitor{ vtable, reinterpret_cast<void*>(base + 0x1C8),
                        1, ownedIdle->animFileName.c_str() };
                    traverse(&visitor, root);
                    if (visitor.found) {
                        return true;
                    }
                }
            }
            return false;
        }

        void ReleaseControl()
        {
            if (!ownedPackage) {
                return;
            }
            auto* player = RE::PlayerCharacter::GetSingleton();
            auto* process = player ? player->currentProcess : nullptr;
            auto* current = RunOnce(process);
            const bool animationActive = ownedIdle && player && IsFearAnimationPlaying(player);
            if (ownedIdle) {
                spdlog::info("B21_PlayerFear animation ending idle=[{:08X}] active={} packageOwned={}",
                    ownedIdle->GetFormID(), animationActive, Owns(current));
            }
            if (animationActive && process && Owns(current)) {
                idles::Stop(*process, player, true, false);
                spdlog::info("B21_PlayerFear stopped animation idle=[{:08X}]", ownedIdle->GetFormID());
            }
            ownedIdle = nullptr;
            const bool canRelease = process && (!current || Owns(current));
            if (canRelease) {
                if (Owns(current)) {
                    static REL::Relocation<ClearPackageFn> clear{ ids::AIProcess::ClearRunOncePackage };
                    clear(process, *player);
                }
                player->SetAIControlledPackage(false);
                spdlog::info("B21_PlayerFear ended; player control restored");
            } else {
                spdlog::info("B21_PlayerFear ended; replacement package retained");
            }
            if (restoreFirstPerson) {
                auto* camera = RE::PlayerCamera::GetSingleton();
                const bool canRestore = player && !player->IsDead(false) &&
                    canRelease && camera &&
                    camera->QCameraEquals(RE::CameraStates::k3rdPerson);
                if (canRestore) {
                    using CameraFn = void (*)(RE::PlayerCamera*);
                    static REL::Relocation<CameraFn> forceFirst{ ids::PlayerCamera::ForceFirstPerson };
                    forceFirst(camera);
                }
                spdlog::info("B21_PlayerFear camera restore requested={} firstPerson={}",
                    canRestore, camera && camera->QCameraEquals(RE::CameraStates::kFirstPerson));
                restoreFirstPerson = false;
            }
            ownedPackage = nullptr;
            ownedPackageID = 0;
        }

        void Begin(RE::ActiveEffect* effect)
        {
            if (!Matches(effect) || effects.contains(effect) ||
                effect->flags.any(RE::ActiveEffect::Flags::kInactive,
                    RE::ActiveEffect::Flags::kDispelled, RE::ActiveEffect::Flags::kWornOff)) {
                return;
            }
            auto& applied = effects.emplace(effect, false).first->second;
            auto* player = RE::PlayerCharacter::GetSingleton();
            auto caster = effect->caster.get();
            auto* process = player->currentProcess;
            if (Owns(RunOnce(process))) {
                applied = true;
                return;
            }
            if (!caster || caster.get() == player || !process || player->IsDead(false) ||
                player->aiControlledPackage || RunOnce(process) ||
                player->DoGetSitSleepState() != RE::SIT_SLEEP_STATE::kNormal) {
                spdlog::info("B21_PlayerFear skipped: caster, player state, or AI ownership conflict");
                return;
            }
            static REL::Relocation<GetPackageFn> running{ ids::AIProcess::GetPackageThatIsRunning };
            const auto* current = running(process);
            if (current && current->data.packType == 0x16) {
                spdlog::info("B21_PlayerFear skipped: player already has a flee package");
                return;
            }

            auto* camera = RE::PlayerCamera::GetSingleton();
            const bool startedFirstPerson = camera &&
                (camera->QCameraEquals(RE::CameraStates::kFirstPerson) ||
                 camera->QCameraEquals(RE::CameraStates::kIronSights));
            player->SetAIControlledPackage(true);
            player->InitiateFlee(caster.get(), true, true, false, nullptr, nullptr, 0.0f, 0.0f);
            auto* created = RunOnce(process);
            if (!created || created->data.packType != 0x16) {
                player->SetAIControlledPackage(false);
                spdlog::info("B21_PlayerFear failed to create a run-once flee package; control restored");
                return;
            }
            ownedPackage = created;
            ownedPackageID = created->GetFormID();
            applied = true;
            if (startedFirstPerson) {
                // Native Force3rdPerson initializes the transition; raw SetState does not.
                using CameraFn = void (*)(RE::PlayerCamera*);
                static REL::Relocation<CameraFn> forceThird{ ids::PlayerCamera::ForceThirdPerson };
                forceThird(camera);
                restoreFirstPerson = camera->QCameraEquals(RE::CameraStates::k3rdPerson);
                spdlog::info("B21_PlayerFear camera third-person requested; accepted={}", restoreFirstPerson);
            }
            auto* idle = RE::PowerArmor::PlayerInPowerArmor() ? powerArmorFearIdle : humanFearIdle;
            const bool animationStarted = idle && idles::Play(*process, *player, idle);
            if (animationStarted) {
                ownedIdle = idle;
            }
            const auto* currentIdle = process->middleHigh ? process->middleHigh->currentIdle : nullptr;
            spdlog::info("B21_PlayerFear animation requested idle=[{:08X}] accepted={} current=[{:08X}] file='{}'",
                idle ? idle->GetFormID() : 0, animationStarted,
                currentIdle ? currentIdle->GetFormID() : 0, idle ? idle->animFileName.c_str() : "");
            spdlog::info("B21_PlayerFear started caster=[{:08X}] spell=[{:08X}] duration={:.2f} elapsed={:.2f}",
                caster->GetFormID(), effect->spell ? effect->spell->GetFormID() : 0,
                effect->duration, effect->elapsedSeconds);
        }

        void QueueBegin(RE::ActiveEffect* effect)
        {
            if (loading || !Matches(effect)) {
                return;
            }
            const auto ticket = generation.load();
            RE::BSTSmartPointer<RE::ActiveEffect> retained{ effect };
            F4SE::GetTaskInterface()->AddTask([retained, ticket] {
                if (!loading && ticket == generation) {
                    Begin(retained.get());
                }
            });
        }

        void Start(RE::ActiveEffect* effect)
        {
            if (effect && effect->effect && effect->effect->effectSetting == fearEffect) {
                const auto* target = effect->target ? effect->target->GetTargetStatsObject() : nullptr;
                auto caster = effect->caster.get();
                spdlog::info("B21_PlayerFear effect Start target=[{:08X}] caster=[{:08X}] duration={:.2f}",
                    target ? target->GetFormID() : 0, caster ? caster->GetFormID() : 0, effect->duration);
            }
            originalStart(effect);
            QueueBegin(effect);
        }

        void Update(RE::ActiveEffect* effect, float delta)
        {
            originalUpdate(effect, delta);
            // Loaded effects resume Update without another Start callback.
            QueueBegin(effect);
        }

        void Finish(RE::ActiveEffect* effect)
        {
            if (Matches(effect)) {
                const auto ticket = generation.load();
                RE::BSTSmartPointer<RE::ActiveEffect> retained{ effect };
                F4SE::GetTaskInterface()->AddTask([retained, ticket] {
                    if (ticket != generation) {
                        return;
                    }
                    effects.erase(retained.get());
                    for (const auto& [active, applied] : effects) {
                        if (applied) {
                            return;
                        }
                    }
                    ReleaseControl();
                });
            }
            originalFinish(effect);
        }
    }

    bool RegisterPapyrus()
    {
        auto* papyrus = F4SE::GetPapyrusInterface();
        return papyrus && papyrus->Register(BindPapyrus);
    }

    void BeforeLoad()
    {
        loading = true;
        ++generation;
        ReleaseControl();
        effects.clear();
    }

    void AfterLoad()
    {
        ownedPackage = nullptr;
        ownedPackageID = 0;
        ownedIdle = nullptr;
        restoreFirstPerson = false;
        effects.clear();
        loading = false;
    }

    void BeforeSave()
    {
        // Dynamic packages otherwise survive loading with a new identity and AI control disabled.
        BeforeLoad();
    }

    void AfterSave()
    {
        loading = false;
    }

    void Install()
    {
        if (originalStart) {
            return;
        }
        auto* data = RE::TESDataHandler::GetSingleton();
        fearEffect = data ? b21tfa::forms::LookupForm<RE::EffectSetting>(0x56A0DD, "SeventySix.esm") : nullptr;
        if (!fearEffect || fearEffect->data.archetype != RE::EffectArchetypes::ArchetypeID::kScript) {
            spdlog::info("B21_PlayerFear not armed: requires PlayerFearEffect converted to Script");
            return;
        }
        humanFearIdle = b21tfa::forms::LookupForm<RE::TESIdleForm>(0x574BAE, "SeventySix.esm");
        powerArmorFearIdle = b21tfa::forms::LookupForm<RE::TESIdleForm>(0x5CB511, "SeventySix.esm");
        REL::Relocation<std::uintptr_t> vtable{ RE::VTABLE::ScriptEffect[0] };
        originalStart = reinterpret_cast<EffectFn>(vtable.write_vfunc(22, &Start));
        originalFinish = reinterpret_cast<EffectFn>(vtable.write_vfunc(23, &Finish));
        originalUpdate = reinterpret_cast<UpdateFn>(vtable.write_vfunc(5, &Update));
        spdlog::info("B21_PlayerFear installed for effect=[{:08X}]; native fleeing follows active-effect lifetime",
            fearEffect->GetFormID());
    }
}
