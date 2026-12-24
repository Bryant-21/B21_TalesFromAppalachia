#pragma once

#include "PerkCardCatalog.h"
#include "UiText.h"

namespace b21tfa::perkcards {

inline std::string NewLoadoutName(const State& state)
{
    for (unsigned i = 1; ; ++i) {
        auto name = i18n::Format("Loadout {}", i);
        if (!state.loadouts.contains(name)) return name;
    }
}

inline bool PrepareLoadouts(State& state)
{
    if (!state.active) return false;
    if (state.activeLoadout.empty()) {
        for (const auto& [name, loadout] : state.loadouts)
            if (loadout == Loadout{state.allocation, state.equipped}) { state.activeLoadout = name; break; }
        if (state.activeLoadout.empty()) {
            const auto name = NewLoadoutName(state);
            if (!state.SaveLoadout(name)) return false;
            state.activeLoadout = name;
        }
        ++state.revision;
    }
    state.SyncLoadout();
    return true;
}

inline nlohmann::json PunchCardFrame(const GeneratedCatalog& catalog, const State& state, std::uint64_t generation)
{
    using Json = nlohmann::json;
    auto builds = Json::array();
    unsigned id = 0;
    for (const auto& [name, loadout] : state.loadouts) {
        auto specials = Json::array();
        for (unsigned stat = 0; stat < 7; ++stat) {
            auto cards = Json::array();
            for (auto instance : loadout.equipped) {
                const auto* copy = state.Find(instance);
                if (copy && catalog.rules.cards.at(copy->card).special == stat)
                    cards.push_back({{"clipName", catalog.text.at(copy->card).art}, {"isOwned", true}});
            }
            specials.push_back({{"value", loadout.allocation[stat]}, {"perkCards", cards}});
        }
        builds.push_back({{"id", ++id}, {"name", name}, {"isLocked", false},
            {"isCurrentBuild", name == state.activeLoadout}, {"isValid", true}, {"specials", specials}});
    }
    if (state.loadouts.size() < kMaxLoadouts)
        builds.push_back({{"id", 0}, {"name", "$B21_TFA_AddLoadout"}, {"isLocked", true},
            {"isCurrentBuild", false}, {"isValid", true}, {"specials", Json::array()}});
    return {{"generation", std::to_string(generation)}, {"revision", std::to_string(state.revision)},
        {"builds", builds}, {"totalPoints", State::Total(state.allocation) + state.specialPoints}};
}

inline bool ApplyPunchCardAction(State& state, const Catalog& catalog, std::uint32_t level,
    std::uint64_t generation, std::string_view action, const nlohmann::json& payload)
{
    try {
        if (!state.active || payload.at("generation") != std::to_string(generation) ||
            payload.at("revision") != std::to_string(state.revision)) return false;
        if (action == "SpecialBuilds::UnlockSlot") {
            if (state.loadouts.size() >= kMaxLoadouts) return false;
            const auto name = NewLoadoutName(state);
            if (!state.SaveLoadout(name)) return false;
            return state.ApplyLoadout(catalog, name, level);
        }
        const auto id = ReadUnsigned(payload.at("id"), kMaxLoadouts);
        if (!id || id > state.loadouts.size()) return false;
        auto it = state.loadouts.begin();
        std::advance(it, id - 1);
        const auto name = it->first;
        if (action == "SpecialBuilds::LoadBuild") return state.ApplyLoadout(catalog, name, level);
        if (action == "SpecialBuilds::RenameBuild") return state.RenameLoadout(name, payload.at("name").get<std::string>());
        if (action == "SpecialBuilds::RespecSpecial" && name == state.activeLoadout) {
            Special stats{};
            constexpr std::array fields{"strength", "perception", "endurance", "charisma", "intelligence", "agility", "luck"};
            for (unsigned i = 0; i < 7; ++i) stats[i] = static_cast<std::uint8_t>(ReadUnsigned(payload.at(fields[i]), 15));
            return state.Reallocate(catalog, stats, level);
        }
    } catch (const std::exception&) {}
    return false;
}

}
