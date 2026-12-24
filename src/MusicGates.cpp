#include "pch.h"

#include "MusicGates.h"
#include "DailyOps.h"
#include "FormLookup.h"
#include "MusicGatesRules.h"

#include <RE/B/BGSMusicTrackFormWrapper.h>
#include <RE/B/BGSMusicType.h>

#include <algorithm>
#include <atomic>
#include <ranges>
#include <unordered_map>
#include <vector>

namespace b21tfa::musicgates {
    namespace {
        constexpr RE::TESFormID kDailyOpsDungeonMusic{ 0x6137FC };  // MUS76DungeonDailyOps
        // The battle music default object (DOBJ slot 8, BTMS). Not read through
        // BGSDefaultObjectManager: its accessor is inlined on NG/AE, CommonLib's id there is 0,
        // and GetSingleton() is a fatal Address Library error at startup.
        constexpr RE::TESFormID kBattleMusic{ 0x01ED18 };  // MUSzCombat

        using TestCanPlayFn = bool (*)(const RE::BSIMusicTrack*);

        TestCanPlayFn g_original{ nullptr };
        std::uint32_t g_seventySixIndex{ 0xFF };
        std::unordered_map<const RE::BSIMusicTrack*, TrackRole> g_roles;
        std::vector<const RE::BSIMusicTrack*> g_fallout76BattleTracks;
        std::atomic_bool g_loggedFallback{ false };

        bool FromSeventySix(const RE::TESForm* a_form)
        {
            return a_form && (a_form->GetFormID() >> 24) == g_seventySixIndex;
        }

        bool PlayerInFallout76World()
        {
            auto* player = RE::PlayerCharacter::GetSingleton();
            auto* cell = player ? player->GetParentCell() : nullptr;
            return cell && InFallout76World(cell->IsExterior(), FromSeventySix(cell), FromSeventySix(cell->worldSpace));
        }

        bool AnyFallout76BattleTrackPlayable()
        {
            return std::ranges::any_of(g_fallout76BattleTracks,
                [](const RE::BSIMusicTrack* a_track) { return g_original(a_track); });
        }

        bool TestCanPlay(const RE::BSIMusicTrack* a_track)
        {
            const auto role = g_roles.find(a_track);
            if (role == g_roles.end()) {
                return g_original(a_track);
            }
            const bool inFallout76World = PlayerInFallout76World();
            if (!TrackAllowed(role->second, inFallout76World, dailyops::OperationActive(), AnyFallout76BattleTrackPlayable)) {
                return false;
            }
            if (role->second == TrackRole::kBattleFallout4 && inFallout76World && !g_loggedFallback.exchange(true)) {
                spdlog::info("B21_MusicGates: no FO76 combat track fits the enemy; Fallout 4 combat music stands in");
            }
            return g_original(a_track);
        }

        // Pointer identity between a type's track list and the MUST forms is checked, not assumed:
        // a track that is not a known wrapper is left ungated.
        std::unordered_map<const RE::BSIMusicTrack*, const RE::BGSMusicTrackFormWrapper*> MusicTrackForms()
        {
            std::unordered_map<const RE::BSIMusicTrack*, const RE::BGSMusicTrackFormWrapper*> forms;
            if (auto* data = RE::TESDataHandler::GetSingleton()) {
                for (const auto* wrapper : data->GetFormArray<RE::BGSMusicTrackFormWrapper>()) {
                    if (wrapper) {
                        forms.emplace(static_cast<const RE::BSIMusicTrack*>(wrapper), wrapper);
                    }
                }
            }
            return forms;
        }
    }

    void Install()
    {
        const auto* seventySix = forms::LoadedFile("SeventySix.esm");
        if (!seventySix || seventySix->compileIndex == 0xFF) {
            spdlog::warn("B21_MusicGates: SeventySix.esm is not loaded; music is not gated");
            return;
        }
        g_seventySixIndex = seventySix->compileIndex;

        const auto* battle = forms::LookupForm<RE::BGSMusicType>(kBattleMusic, "Fallout4.esm");
        const auto* dailyOps = forms::LookupForm<RE::BGSMusicType>(kDailyOpsDungeonMusic, "SeventySix.esm");
        const auto trackForms = MusicTrackForms();
        const auto isMember = [](const RE::BGSMusicType* a_type, const RE::BSIMusicTrack* a_track) {
            return a_type && std::ranges::find(a_type->tracks, a_track) != a_type->tracks.end();
        };
        const auto isDailyOpsTrack = [&](const RE::BSIMusicTrack* a_track) { return isMember(dailyOps, a_track); };

        std::size_t unknown = 0;
        const auto classify = [&](const RE::BSIMusicTrack* a_track, bool a_sharesTypeWithDailyOps) {
            const auto form = trackForms.find(a_track);
            if (form == trackForms.end()) {
                ++unknown;
                return;
            }
            const auto role = ClassifyTrack(isMember(battle, a_track), FromSeventySix(form->second),
                isDailyOpsTrack(a_track), a_sharesTypeWithDailyOps);
            if (role && g_roles.emplace(a_track, *role).second && *role == TrackRole::kBattleFallout76) {
                g_fallout76BattleTracks.push_back(a_track);
            }
        };
        if (battle) {
            for (const auto* track : battle->tracks) {
                classify(track, false);
            }
        }
        if (dailyOps) {
            for (const auto* type : RE::TESDataHandler::GetSingleton()->GetFormArray<RE::BGSMusicType>()) {
                if (type && std::ranges::any_of(type->tracks, isDailyOpsTrack)) {
                    for (const auto* track : type->tracks) {
                        classify(track, true);
                    }
                }
            }
        }
        if (g_roles.empty()) {
            spdlog::warn("B21_MusicGates: no battle or Daily Ops music tracks found ({} unresolved); music is not gated", unknown);
            return;
        }

        REL::Relocation<std::uintptr_t> vtable{ RE::VTABLE::BGSMusicTrackFormWrapper[1] };
        g_original = reinterpret_cast<TestCanPlayFn>(vtable.write_vfunc(7, &TestCanPlay));
        const auto count = [](TrackRole a_role) { return std::ranges::count(g_roles | std::views::values, a_role); };
        spdlog::info("B21_MusicGates installed: battle music [{:08X}] has {} FO76 and {} Fallout 4 tracks; {} Daily Ops "
                     "and {} ordinary dungeon tracks; {} unresolved",
            battle ? battle->GetFormID() : 0, count(TrackRole::kBattleFallout76), count(TrackRole::kBattleFallout4),
            count(TrackRole::kDailyOps), count(TrackRole::kOutsideDailyOps), unknown);
    }
}
