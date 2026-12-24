#include "pch.h"
#include "fusionframework/PlayerUpdate.h"
#include "EncounterSpawns.h"

#include <algorithm>
#include <array>
#include <mutex>
#include <optional>
#include <random>
#include <span>
#include <unordered_map>
#include <vector>

#include "EncounterSpawnRules.h"
#include "LeveledListCatalog.h"
#include "LeveledListConditions.h"
#include "LeveledListSave.h"
#include "LeveledLists.h"

namespace b21tfa::encounters {
namespace {
using leveled::kAxisNames;
using leveled::ResolveForm;
namespace save = leveled::save;

struct LocationState {
    RE::BGSLocation* location{};
    const leveled::EssLocation* source{};
    std::array<std::vector<RE::BGSKeyword*>, kAxisNames.size()> keywordOf;  // parallel to source->weights
    std::array<RE::BGSKeyword*, kAxisNames.size()> keywords{};
    std::optional<double> rolledAtHours;
};


std::mutex mutex;  // guards states and engine
std::unordered_map<RE::TESFormID, LocationState> states;
std::mt19937 engine{std::random_device{}()};
RE::BGSKeyword* ignored{};
RE::BGSKeyword* allowLoaded{};
float rerollSeconds{1200};
float recheckSeconds{60};
float sinceCheck{};
bool installed{};

double NowHours()
{
    auto* calendar = RE::Calendar::GetSingleton();
    return calendar ? calendar->GetHoursPassed() : 0.0;
}

void Roll(LocationState& state, double now)
{
    for (std::size_t axis = 0; axis < kAxisNames.size(); ++axis) {
        const auto pick = leveled::ess::WeightedPick(state.source->weights[axis],
            std::uniform_real_distribution<float>(0.0f, 1.0f)(engine));
        state.keywords[axis] = pick ? state.keywordOf[axis][*pick] : nullptr;
    }
    state.rolledAtHours = now;
}

void Recheck()
{
    auto* calendar = RE::Calendar::GetSingleton();
    if (!calendar) return;
    const double now = calendar->GetHoursPassed();
    const double timescale = calendar->timeScale ? calendar->timeScale->GetValue() : 0.0;
    std::size_t rerolled{};
    std::lock_guard lock(mutex);
    for (auto& [_, state] : states) {
        const leveled::ess::RerollState due{
            .ignored = ignored && state.location->HasKeyword(ignored),
            .loaded = state.location->loadedCount > 0,
            .allowLoadedReroll = allowLoaded && state.location->HasKeyword(allowLoaded),
            .rolledAtHours = state.rolledAtHours,
        };
        if (!leveled::ess::RerollDue(due, now, timescale, rerollSeconds)) continue;
        Roll(state, now);
        ++rerolled;
    }
    if (rerolled) spdlog::info("encounter spawns: re-rolled {} locations at hour {:.2f}", rerolled, now);
}

void Update(RE::PlayerCharacter* player, float delta)
{
    if (!installed || player != RE::PlayerCharacter::GetSingleton()) return;
    sinceCheck += std::max(0.0f, delta);
    if (sinceCheck < recheckSeconds) return;
    sinceCheck = 0;
    Recheck();
}
}

void Install()
{
    const auto* catalog = leveled::LoadedCatalog();
    if (!catalog || catalog->ess.locations.empty()) {
        spdlog::info("encounter spawns: no ESS data in the catalog; location keywords stay as authored");
        return;
    }
    const auto& ess = catalog->ess;
    ignored = ResolveForm<RE::BGSKeyword>(ess.ignoredKeyword);
    allowLoaded = ResolveForm<RE::BGSKeyword>(ess.allowLoadedRerollKeyword);
    rerollSeconds = ess.rerollSeconds;
    recheckSeconds = ess.recheckSeconds;
    std::size_t missingLocations{}, missingKeywords{};
    for (const auto& source : ess.locations) {
        auto* location = ResolveForm<RE::BGSLocation>(source.location);
        if (!location) {
            ++missingLocations;
            continue;
        }
        LocationState state{location, &source};
        for (std::size_t axis = 0; axis < kAxisNames.size(); ++axis) {
            for (const auto& [keyword, _] : source.weights[axis]) {
                auto* resolved = ResolveForm<RE::BGSKeyword>(keyword);
                missingKeywords += resolved == nullptr;
                state.keywordOf[axis].push_back(resolved);
            }
        }
        states.emplace(location->GetFormID(), std::move(state));
    }
    fusionframework::player::OnUpdate(320, &Update);
    installed = true;
    spdlog::info("encounter spawns: {} locations ({} not loaded, {} weight keywords not loaded); re-roll {}s, check {}s",
        states.size(), missingLocations, missingKeywords, rerollSeconds, recheckSeconds);
}

bool LocationHasRolledKeyword(const RE::BGSLocation* location, const RE::BGSKeyword* keyword)
{
    if (!installed || !location || !keyword) return false;
    std::lock_guard lock(mutex);
    const auto found = states.find(location->GetFormID());
    if (found == states.end()) return false;
    auto& state = found->second;
    // A roll can query a location before OnGameLoaded rolls the rest.
    if (!state.rolledAtHours) Roll(state, NowHours());
    return std::ranges::find(state.keywords, keyword) != state.keywords.end();
}

RE::BGSKeyword* RolledKeyword(const RE::BGSLocation* location, std::size_t axis)
{
    if (!installed || !location || axis >= kAxisNames.size()) return nullptr;
    std::lock_guard lock(mutex);
    const auto found = states.find(location->GetFormID());
    if (found == states.end()) return nullptr;
    auto& state = found->second;
    if (!state.rolledAtHours) Roll(state, NowHours());
    return state.keywords[axis];
}

void OnGameLoaded()
{
    if (!installed) return;
    const auto now = NowHours();
    std::size_t rolled{};
    std::lock_guard lock(mutex);
    for (auto& [_, state] : states) {
        if (state.rolledAtHours) continue;
        Roll(state, now);
        ++rolled;
    }
    spdlog::info("encounter spawns: rolled {} of {} locations after load", rolled, states.size());
}

void Revert()
{
    std::lock_guard lock(mutex);
    for (auto& [_, state] : states) {
        state.keywords = {};
        state.rolledAtHours.reset();
    }
    sinceCheck = 0;
}

void Save(const F4SE::SerializationInterface* serial)
{
    std::vector<save::SavedRoll> rolls;
    {
        std::lock_guard lock(mutex);
        for (const auto& [id, state] : states) {
            if (!state.rolledAtHours) continue;
            save::SavedRoll roll{id, *state.rolledAtHours};
            for (std::size_t axis = 0; axis < kAxisNames.size(); ++axis)
                roll.keywords[axis] = state.keywords[axis] ? state.keywords[axis]->GetFormID() : 0;
            rolls.push_back(roll);
        }
    }
    const auto words = save::EncodeRolls(rolls);
    if (!serial->OpenRecord(save::kRollsTag, save::kVersion) ||
        !serial->WriteRecordData(words.data(), static_cast<std::uint32_t>(words.size() * sizeof(std::uint32_t))))
        spdlog::error("encounter spawns: could not save {} location rolls", rolls.size());
}

bool LoadRecord(const F4SE::SerializationInterface* serial, std::uint32_t type, std::uint32_t version, std::uint32_t length)
{
    if (type != save::kRollsTag) return false;
    std::vector<std::uint32_t> words(length / sizeof(std::uint32_t) + 1);
    const auto read = serial->ReadRecordData(words.data(), length);
    const auto decoded = read == length && length % sizeof(std::uint32_t) == 0 && version == save::kVersion
                             ? save::DecodeRolls(std::span{words}.first(length / sizeof(std::uint32_t)))
                             : std::nullopt;
    if (!decoded) {
        spdlog::error("encounter spawns: damaged TFAE record (version {}, {} bytes); locations re-roll", version, length);
        return true;
    }
    std::size_t restored{}, skipped{};
    std::lock_guard lock(mutex);
    for (const auto& roll : *decoded) {
        const auto location = serial->ResolveFormID(roll.location);
        const auto found = location ? states.find(*location) : states.end();
        if (found == states.end()) {
            ++skipped;
            continue;
        }
        std::array<RE::BGSKeyword*, kAxisNames.size()> keywords{};
        bool valid = true;
        for (std::size_t axis = 0; axis < kAxisNames.size() && valid; ++axis) {
            if (!roll.keywords[axis]) continue;
            const auto id = serial->ResolveFormID(roll.keywords[axis]);
            auto* keyword = id ? RE::TESForm::GetFormByID<RE::BGSKeyword>(*id) : nullptr;
            const auto& choices = found->second.keywordOf[axis];
            valid = keyword && std::ranges::find(choices, keyword) != choices.end();
            keywords[axis] = keyword;
        }
        if (!valid) {
            ++skipped;  // the catalog changed under this save; the location re-rolls
            continue;
        }
        found->second.keywords = keywords;
        found->second.rolledAtHours = roll.rolledAtHours;
        ++restored;
    }
    spdlog::info("encounter spawns: restored {} location rolls ({} skipped)", restored, skipped);
    return true;
}

}
