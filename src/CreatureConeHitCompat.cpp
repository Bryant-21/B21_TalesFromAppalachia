#include "pch.h"
#include "FormLookup.h"

#include "CreatureConeHitCompat.h"
#include "GameIDs.h"

#include <RE/B/BGSProjectile.h>
#include <RE/B/bhkNPCollisionObject.h>
#include <RE/C/ConeProjectile.h>
#include <RE/H/HitData.h>
#include <RE/H/hknpBody.h>
#include <RE/S/STAGGER_MAGNITUDE.h>
#include <REL/Trampoline.h>

#include <cstring>
#include <atomic>
#include <unordered_map>

namespace b21tfa::conecompat {
    namespace {
        using HandleHitsFn = bool (*)(RE::Projectile*, const RE::hknpAllHitsCollector&,
            const RE::NiPoint3&, const RE::NiPoint3&);
        using InitHavokFn = void (*)(RE::Projectile*);
        using InitializeHitFn = void (*)(RE::HitData*, RE::Actor*, RE::Actor*, RE::Projectile*);
        using CalculateStaggerFn = RE::STAGGER_MAGNITUDE (*)(RE::HitData*, RE::Actor*, RE::Actor*);

        HandleHitsFn g_original{ nullptr };
        InitHavokFn g_originalInitHavok{ nullptr };
        InitializeHitFn g_originalInitializeHit{ nullptr };
        REL::Trampoline g_hitTrampoline{ "B21_CreatureConeHitCompat" };
        std::unordered_map<RE::TESForm*, RE::TESObjectWEAP*> g_attacks;
        std::atomic_bool g_seenQuery{ false };

        bool MatchesAttack(RE::Projectile* a_projectile)
        {
            if (!a_projectile || a_projectile->spell) {
                return false;
            }
            const auto found = g_attacks.find(a_projectile->GetObjectReference());
            return found != g_attacks.end() && a_projectile->weaponSource.object == found->second;
        }

        void InitializeHit(RE::HitData* a_hit, RE::Actor* a_aggressor,
            RE::Actor* a_target, RE::Projectile* a_projectile)
        {
            g_originalInitializeHit(a_hit, a_aggressor, a_target, a_projectile);
            if (!a_aggressor || !a_target || !MatchesAttack(a_projectile) ||
                a_hit->weapon.object != a_projectile->weaponSource.object || a_hit->healthDamage <= 0.0f ||
                a_hit->stagger != RE::STAGGER_MAGNITUDE::kNone) {
                return;
            }
            // FO4's projectile initializer omits the native calculation used by weapon hits.
            static REL::Relocation<CalculateStaggerFn> calculate{ ids::HitData::CalculateStagger };
            a_hit->stagger = calculate(a_hit, a_aggressor, a_target);
            spdlog::info("B21_ConeStagger projectile=[{:08X}] target=[{:08X}] damage={:.1f} nativeStagger={} pushBack={:.3f}",
                a_projectile->GetFormID(), a_target->GetFormID(), a_hit->healthDamage,
                a_hit->stagger.underlying(), a_hit->pushBack);
        }

        void InitHavok(RE::Projectile* a_projectile)
        {
            g_originalInitHavok(a_projectile);
            if (!MatchesAttack(a_projectile)) {
                return;
            }
            auto collision = a_projectile->collisionObject;
            const auto* body = collision ? collision->GetBody() : nullptr;
            if (!body) {
                spdlog::info("B21_ConeQueryBody projectile=[{:08X}] initialization has no body",
                    a_projectile->GetFormID());
                return;
            }
            const auto beforeBroadPhase = body->m_broadPhaseId;
            // Removal retains the body/shape for Projectile::Move's explicit cast,
            // while excluding this expanding shape from other bodies' world queries.
            collision->RemoveFromWorld();
            body = collision->GetBody();
            spdlog::info("B21_ConeQueryBody projectile=[{:08X}] retained={} broadPhase={:08X}->{:08X} flags={:08X} filter={:08X}",
                a_projectile->GetFormID(), body != nullptr, beforeBroadPhase,
                body ? body->m_broadPhaseId : 0, body ? body->m_flags.underlying() : 0,
                body ? body->m_collisionFilterInfo : 0);
        }

        bool HandleHits(RE::Projectile* a_projectile, const RE::hknpAllHitsCollector& a_hits,
            const RE::NiPoint3& a_from, const RE::NiPoint3& a_to)
        {
            if (!MatchesAttack(a_projectile)) {
                return g_original(a_projectile, a_hits, a_from, a_to);
            }
            if (!g_seenQuery.exchange(true, std::memory_order_relaxed)) {
                const auto* weapon = a_projectile->weaponSource.object;
                spdlog::info("B21_ConeWeaponHit query LIVE projectile=[{:08X}] weapon=[{:08X}] spell={} force={:.1f}",
                    a_projectile->GetFormID(), weapon ? weapon->GetFormID() : 0,
                    a_projectile->spell != nullptr,
                    a_projectile->GetObjectReference()->As<RE::BGSProjectile>()->data.force);
                auto collision = a_projectile->collisionObject;
                const auto* body = collision ? collision->GetBody() : nullptr;
                spdlog::info("B21_ConeQueryBody query projectile=[{:08X}] retained={} broadPhase={:08X}",
                    a_projectile->GetFormID(), body != nullptr, body ? body->m_broadPhaseId : 0);
            }
            const auto previousCount = a_projectile->impacts.size();
            const bool result = g_original(a_projectile, a_hits, a_from, a_to);
            const auto count = a_projectile->impacts.size();
            for (auto index = previousCount; index < count; ++index) {
                auto& impact = a_projectile->impacts[index];
                if (!impact.processed || impact.spellCast) {
                    continue;
                }
                auto target = impact.collidee.get();
                if (!target || !target->As<RE::Actor>()) {
                    continue;
                }
                // FO4's cone marks LOS-confirmed actor hits processed before its spell-only path.
                // Reopen only new impacts; reopening old ones would damage the actor every update.
                impact.processed = false;
                spdlog::info("B21_ConeWeaponHit projectile=[{:08X}] target=[{:08X}] layer={} impact={} queued for weapon processing",
                    a_projectile->GetFormID(), target->GetFormID(),
                    static_cast<std::uint32_t>(impact.collisionLayer), index);
            }
            return result;
        }
    }

    void Install()
    {
        if (g_original) {
            return;
        }
        auto* data = RE::TESDataHandler::GetSingleton();
        if (!data) {
            return;
        }
        constexpr std::pair<std::uint32_t, std::uint32_t> sourceAttacks[] = {
            { 0x3B7F6F, 0x3B7F70 },
            { 0x72828F, 0x728290 },
            { 0x75C1FF, 0x75C201 },
            { 0x852EA2, 0x852EA3 }
        };
        const auto* queryLayer = b21tfa::forms::LookupForm<RE::BGSCollisionLayer>(0x088768, "Fallout4.esm");
        for (const auto& [projectileID, weaponID] : sourceAttacks) {
            auto* projectile = b21tfa::forms::LookupForm<RE::BGSProjectile>(projectileID, "SeventySix.esm");
            auto* weapon = b21tfa::forms::LookupForm<RE::TESObjectWEAP>(weaponID, "SeventySix.esm");
            if (projectile && weapon && queryLayer && projectile->data.force == 0.0f &&
                projectile->data.collisionLayer == queryLayer &&
                (projectile->data.flags & 0x7F0000) == 0x100000) {
                g_attacks.emplace(projectile, weapon);
                spdlog::info("B21_ConeWeaponHit armed projectile=[{:08X}] weapon=[{:08X}]",
                    projectile->GetFormID(), weapon->GetFormID());
            }
        }
        if (g_attacks.empty()) {
            spdlog::info("B21_ConeWeaponHit not armed: requires converted force-zero creature cone records");
            return;
        }
        REL::Relocation<std::uintptr_t> combatHit{ ids::Actor::CombatHit };
        REL::Relocation<std::uintptr_t> initializeHit{ ids::HitData::InitializeProjectileHit };
        const auto callSite = combatHit.address() + (REX::FModule::IsRuntimeOG() ? 0x201 : 0x240);
        std::int32_t displacement = 0;
        std::memcpy(&displacement, reinterpret_cast<const void*>(callSite + 1), sizeof(displacement));
        if (*reinterpret_cast<const std::uint8_t*>(callSite) != 0xE8 ||
            callSite + 5 + displacement != initializeHit.address()) {
            spdlog::error("B21_ConeStagger not installed: projectile hit call does not match the verified target");
            return;
        }
        g_hitTrampoline.create(32);
        g_originalInitializeHit = reinterpret_cast<InitializeHitFn>(
            g_hitTrampoline.write_call<5>(callSite, &InitializeHit));
        REL::Relocation<std::uintptr_t> vtable{ RE::VTABLE::ConeProjectile[0] };
        g_originalInitHavok = reinterpret_cast<InitHavokFn>(vtable.write_vfunc(0x85, &InitHavok));
        g_original = reinterpret_cast<HandleHitsFn>(vtable.write_vfunc(0xE5, &HandleHits));
        spdlog::info("B21_ConeWeaponHit installed for {} creature attacks; query body excluded from world contacts; new actor impacts use normal weapon damage and native stagger calculation",
            g_attacks.size());
    }
}
