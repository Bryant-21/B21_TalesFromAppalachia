#pragma once

#include "PluginCatalogRules.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>

namespace b21tfa::perkghoul {
struct Condition {
    std::uint16_t function{};
    std::uint8_t flags{};
    std::uint32_t parameter{}, runOn{};
    float comparison{};
};
struct Effect {
    std::uint32_t base{};
    float magnitude{}, duration{}, area{};
    std::vector<Condition> conditions;
};
struct Entry {
    unsigned point{}, operation{}, spell{}, recipient{};
    std::string type;
    float value{};
    std::map<unsigned, std::vector<Condition>> conditions;
};
struct Record {
    std::string signature, editorID, binding, stat;
    std::uint32_t associated{};
    std::vector<Condition> conditions;
    std::vector<Effect> effects;
    unsigned flags{}, archetype{};
};
struct Profile {
    std::string kind;
    std::vector<std::uint32_t> perks;
    std::vector<std::vector<Entry>> ranks;
};
struct Rules {
    std::map<std::string, Profile> cards;
    std::map<std::uint32_t, Record> records;

    static std::vector<Condition> Conditions(const nlohmann::json& rows)
    {
        std::vector<Condition> result;
        for (const auto& row : rows) {
            // BACUP writes a null parameter for functions that take none (GetIsPlayerGhoul).
            const auto& parameter = row.at("parameter");
            Condition condition{row.at("function"), row.at("flags"), parameter.is_null() ? 0u : parameter.get<std::uint32_t>(),
                row.at("run_on"), row.at("comparison")};
            if (!std::isfinite(condition.comparison) || (condition.flags & 0x1E) || condition.flags >> 5 > 5 || condition.runOn > 1)
                throw std::runtime_error("unsupported ghoul source condition");
            result.push_back(condition);
        }
        return result;
    }

    // A record or card that cannot be read is left out and named in `skipped`; a card whose spell record is
    // missing goes with it.
    static Rules Read(const nlohmann::json& input, std::vector<std::string>* skipped = nullptr)
    {
        const auto attempt = [&](const std::string& what, auto&& read) {
            try {
                read();
            } catch (const std::exception& error) {
                if (skipped) skipped->push_back(what + ": " + error.what());
            }
        };
        if (input.at("version") != 1) throw std::runtime_error("unsupported native ghoul rules");
        Rules result;
        for (const auto& [key, row] : input.at("records").items()) attempt("record " + key, [&] {
            Record record{row.at("signature"), row.at("editor_id"), row.at("form").is_string() ? row.at("form").get<std::string>() : "", catalog::ValueOr(row, "stat", ""), catalog::ValueOr(row, "associated", 0u)};
            record.flags = catalog::ValueOr(row, "flags", 0u);
            record.archetype = catalog::ValueOr(row, "archetype", 0u);
            record.conditions = Conditions(catalog::ValueOr(row, "conditions", nlohmann::json::array()));
            for (const auto& effect : catalog::ValueOr(row, "effects", nlohmann::json::array())) {
                Effect next{effect.at("base"), effect.at("magnitude"), effect.at("duration"), effect.at("area"), Conditions(effect.at("conditions"))};
                if (!std::isfinite(next.magnitude) || !std::isfinite(next.duration) || next.duration < 0 || !std::isfinite(next.area) || next.area < 0)
                    throw std::runtime_error("invalid native ghoul effect");
                record.effects.push_back(std::move(next));
            }
            result.records.emplace(static_cast<std::uint32_t>(std::stoul(key)), std::move(record));
        });
        for (const auto& [key, row] : input.at("cards").items()) attempt("card " + key, [&] {
            Profile profile{row.at("kind"), row.at("perks")};
            for (const auto& rank : row.at("ranks")) {
                std::vector<Entry> entries;
                for (const auto& entry : rank) {
                    Entry next{catalog::ValueOr(entry, "point", 0u), catalog::ValueOr(entry, "operation", 0u), catalog::ValueOr(entry, "spell", 0u), catalog::ValueOr(entry, "recipient", 0u), entry.at("type"), catalog::ValueOr(entry, "value", 0.0F)};
                    for (const auto& [tab, conditions] : entry.at("conditions").items()) next.conditions.emplace(static_cast<unsigned>(std::stoul(tab)), Conditions(conditions));
                    if (next.spell && !result.records.contains(next.spell)) throw std::runtime_error("missing native ghoul spell");
                    entries.push_back(std::move(next));
                }
                profile.ranks.push_back(std::move(entries));
            }
            if (profile.perks.empty() || profile.perks.size() != profile.ranks.size()) throw std::runtime_error("invalid native ghoul rank profile");
            result.cards.emplace(key, std::move(profile));
        });
        return result;
    }
};

inline bool Compare(float value, const Condition& condition)
{
    if (!std::isfinite(value)) return false;
    switch (condition.flags >> 5) {
    case 0: return value == condition.comparison;
    case 1: return value != condition.comparison;
    case 2: return value > condition.comparison;
    case 3: return value >= condition.comparison;
    case 4: return value < condition.comparison;
    case 5: return value <= condition.comparison;
    default: return false;
    }
}

template<class Value>
bool Match(const Rules& rules, const std::vector<Condition>& conditions, Value value, unsigned depth = 0)
{
    if (depth >= 16) return false;
    bool group{};
    for (const auto& condition : conditions) {
        std::optional<float> evaluated;
        if (condition.function == 875) {
            const auto found = rules.records.find(condition.parameter);
            if (found != rules.records.end() && found->second.signature == "CNDF")
                evaluated = Match(rules, found->second.conditions, value, depth + 1) ? 1.0F : 0.0F;
        } else evaluated = value(condition);
        group = group || (evaluated && Compare(*evaluated, condition));
        if (!(condition.flags & 1)) {
            if (!group) return false;
            group = false;
        }
    }
    return conditions.empty() || !(conditions.back().flags & 1) || group;
}

template<class Work>
void Entries(const Profile& profile, unsigned rank, Work work)
{
    if (!rank || rank > profile.ranks.size()) return;
    for (unsigned i = 0; i < rank; ++i) for (const auto& entry : profile.ranks[i]) work(entry);
}

struct TimedEffect {
    float percent{}, remaining{};
    void Set(float nextPercent, float duration)
    {
        if (std::isfinite(nextPercent) && nextPercent > 0 && std::isfinite(duration) && duration > 0)
            *this = {nextPercent, duration};
    }
    void Advance(float seconds)
    {
        if (std::isfinite(seconds) && seconds > 0) remaining = std::max(0.0F, remaining - seconds);
        if (!remaining) percent = 0;
    }
    float Multiplier() const { return remaining > 0 ? 1 + percent / 100 : 1; }
};
}
