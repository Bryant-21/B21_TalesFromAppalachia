#pragma once

#include "PluginCatalogRules.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>
#include <nlohmann/json.hpp>

namespace b21tfa::perkcombat {

struct Condition {
    std::uint8_t flags{};
    std::uint16_t function{};
    std::uint32_t parameter{};
    float comparison{};
    std::uint32_t parameter2{}, runOn{};
};
struct Effect {
    std::string stat;
    float magnitude{};
    std::uint32_t input{};
    std::vector<std::pair<float, float>> curve;
    std::vector<Condition> conditions;
};
struct Profile {
    std::vector<std::vector<Effect>> ranks;
    std::vector<std::string> perks;
    bool ownsEffects{};
};
struct Rules {
    std::map<std::string, Profile> cards;
    std::map<std::uint32_t, std::string> keywords;
};
using Stats = std::map<std::string, float>;

inline std::uint32_t Word(std::string_view hex, std::size_t offset = 0)
{
    if (hex.size() < (offset + 4) * 2) throw std::runtime_error("truncated source combat field");
    std::uint32_t out{};
    const auto digit = [](char c) -> unsigned {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        throw std::runtime_error("invalid source combat hex");
    };
    for (std::size_t i = 0; i < 4; ++i)
        out |= (digit(hex[(offset + i) * 2]) * 16 + digit(hex[(offset + i) * 2 + 1])) << (i * 8);
    return out;
}

inline std::string SourceKey(std::uint32_t id)
{
    constexpr char digits[] = "0123456789ABCDEF";
    std::string key = "000000:SeventySix.esm";
    for (unsigned i = 0; i < 6; ++i) key[5 - i] = digits[(id >> (i * 4)) & 15];
    return key;
}

inline float Curve(const std::vector<std::pair<float, float>>& points, float value)
{
    if (points.empty() || !std::isfinite(value)) return 0;
    if (value <= points.front().first) return points.front().second;
    for (std::size_t i = 1; i < points.size(); ++i) {
        const auto [x, y] = points[i];
        const auto [previousX, previousY] = points[i - 1];
        if (value <= x) return previousY + (y - previousY) * (value - previousX) / (x - previousX);
    }
    return points.back().second;
}

inline bool Compare(float value, const Condition& condition)
{
    if (!std::isfinite(value) || !std::isfinite(condition.comparison)) return false;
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

template<class Value, class ConditionValue>
Stats Evaluate(const Rules& rules, const std::map<std::string, std::uint8_t>& ranks,
    Value value, ConditionValue conditionValue)
{
    std::set<std::string> markers;
    for (const auto& [key, rank] : ranks) {
        const auto found = rules.cards.find(key);
        if (found == rules.cards.end() || !rank || rank > found->second.perks.size()) continue;
        for (unsigned i = 0; i < rank; ++i) markers.insert(found->second.perks[i]);
    }
    Stats stats;
    for (const auto& [key, rank] : ranks) {
        const auto found = rules.cards.find(key);
        if (found == rules.cards.end() || !rank || rank > found->second.ranks.size()) continue;
        const auto& profile = found->second;
        const auto& effects = profile.ranks[rank - 1].empty() ? profile.ranks.front() : profile.ranks[rank - 1];
        for (const auto& effect : effects) {
            bool enabled = true, group{};
            for (const auto& condition : effect.conditions) {
                const auto observed = condition.function == 448 ? std::optional<float>(markers.contains(SourceKey(condition.parameter)) ? 1.0F : 0.0F) :
                    conditionValue(condition);
                group = group || (observed && Compare(*observed, condition));
                if (!(condition.flags & 1)) { enabled = enabled && group; group = false; }
            }
            if (!effect.conditions.empty() && (effect.conditions.back().flags & 1)) enabled = enabled && group;
            if (!enabled) continue;
            float magnitude = effect.magnitude;
            if (!effect.curve.empty()) {
                const auto input = value(effect.input);
                if (!input) continue;
                magnitude = Curve(effect.curve, *input);
            }
            if (std::isfinite(magnitude)) stats[effect.stat] += magnitude;
        }
    }
    return stats;
}

// A card whose source records cannot be read is left out of the rules (and named in `skipped`); the others load.
inline Rules ParseRules(const nlohmann::json& catalog, bool auxiliary = false, std::vector<std::string>* skipped = nullptr)
{
    Rules rules;
    const auto& records = catalog.at("effect_records");
    const auto record = [&](std::uint32_t id) -> const nlohmann::json& { return records.at(SourceKey(id)); };
    const auto magnitude = [&](std::uint32_t id) {
        for (const auto& field : record(id).at("fields"))
            if (field.at("signature") == "FLTV") return std::bit_cast<float>(Word(field.at("hex").get<std::string>()));
        throw std::runtime_error("source combat global has no value");
    };
    for (const auto& [key, row] : records.items()) {
        if (catalog::ValueOr(row, "signature", "") == "KYWD" && key.size() >= 6) {
            std::uint32_t id{};
            for (unsigned i = 0; i < 6; ++i) id = id * 16 + static_cast<unsigned>(std::string_view("0123456789ABCDEF").find(key[i]));
            rules.keywords[id] = catalog::ValueOr(row, "editor_id", "");
        }
    }
    for (const auto& card : catalog.at("cards")) {
        const auto key = catalog::ValueOr(card, "key", "?");
        try {
            if (key == "31AF17:SeventySix.esm" || key == "31AEF9:SeventySix.esm" || key == "31AF0F:SeventySix.esm") continue;
            Profile profile;
            profile.ownsEffects = true;
            for (const auto& rank : card.at("ranks")) {
                const auto source = rank.at("source_perk").get<std::string>();
                profile.perks.push_back(source);
                std::vector<Effect> effects;
                const auto perk = records.find(source);
                if (perk == records.end() || catalog::ValueOr(*perk, "signature", "") != "PERK") { profile.ownsEffects = false; profile.ranks.emplace_back(); continue; }
                bool ability{};
                for (const auto& field : perk->at("fields")) {
                    const auto signature = field.at("signature").get<std::string>();
                    const auto hex = field.at("hex").get<std::string>();
                    if (signature == "PRKE") { ability = hex.starts_with("01"); if (!ability && (!auxiliary || !hex.starts_with("02"))) profile.ownsEffects = false; }
                    else if (signature == "PRKF") ability = false;
                    else if (signature == "DATA" && ability && hex.size() == 8) {
                        const auto spell = records.find(SourceKey(Word(hex)));
                        if (spell == records.end() || catalog::ValueOr(*spell, "signature", "") != "SPEL") { profile.ownsEffects = false; continue; }
                        Effect current;
                        bool control{}, controlValid{};
                        float controlMagnitude{};
                        float sign{1};
                        const auto flush = [&] {
                            if (!current.stat.empty()) { current.magnitude *= sign; for (auto& point : current.curve) point.second *= sign; effects.push_back(current); }
                            if (control && (!controlValid || controlMagnitude != 1)) profile.ownsEffects = false;
                            current = {}; control = false; controlValid = false; controlMagnitude = 0; sign = 1;
                        };
                        for (const auto& part : spell->at("fields")) {
                            const auto tag = part.at("signature").get<std::string>();
                            const auto raw = part.at("hex").get<std::string>();
                            if (tag == "EFID") {
                                flush();
                                const auto magic = records.find(SourceKey(Word(raw)));
                                if (magic == records.end() || catalog::ValueOr(*magic, "signature", "") != "MGEF") { profile.ownsEffects = false; continue; }
                                if (auxiliary) for (const auto& value : magic->at("fields"))
                                    if (value.at("signature") == "DATA" && (Word(value.at("hex").template get<std::string>()) & 4)) sign = -1;
                                for (const auto& reference : catalog::ValueOr(*magic, "references", std::vector<std::string>{})) {
                                    const auto stat = records.find(reference);
                                    if (stat != records.end() && catalog::ValueOr(*stat, "signature", "") == "AVIF" &&
                                        (auxiliary || catalog::ValueOr(*stat, "editor_id", "").starts_with("STAT_Dmg") || catalog::ValueOr(*stat, "editor_id", "") == "STAT_LimbDamageResistance"))
                                        current.stat = stat->at("editor_id").get<std::string>();
                                    if (stat != records.end() && catalog::ValueOr(*stat, "signature", "") == "AVIF" &&
                                        catalog::ValueOr(*stat, "editor_id", "") == "EnableKillStreak" && key == "397CC5:SeventySix.esm")
                                        control = controlValid = true;
                                }
                                if (current.stat.empty() && !control) profile.ownsEffects = false;
                            } else if (control) {
                                if (tag == "EFIT") controlMagnitude = std::bit_cast<float>(Word(raw, 4));
                                else if (tag == "CTDA" || tag == "CVT0" || tag == "MAGA" || tag == "MAGG") controlValid = false;
                            } else if (current.stat.empty()) continue;
                            else if (tag == "EFIT") current.magnitude = std::bit_cast<float>(Word(raw, 4));
                            else if (tag == "MAGG") current.magnitude = magnitude(Word(raw));
                            else if (tag == "MAGA") current.input = Word(raw);
                            else if (tag == "CVT0") {
                                for (const auto& point : record(Word(raw)).at("curve").at("curve"))
                                    current.curve.emplace_back(point.at("x").get<float>(), point.at("y").get<float>());
                                float previous = -INFINITY;
                                for (const auto& [x, y] : current.curve) {
                                    if (!std::isfinite(x) || !std::isfinite(y) || x <= previous) throw std::runtime_error("invalid source combat curve");
                                    previous = x;
                                }
                            } else if (tag == "CTDA") {
                                auto flags = static_cast<std::uint8_t>(Word(raw));
                                auto comparison = std::bit_cast<float>(Word(raw, 4));
                                if (auxiliary && (flags & 4)) { comparison = magnitude(Word(raw, 4)); flags &= ~4; }
                                const auto function = static_cast<std::uint16_t>(Word(raw, 8));
                                if ((flags & 0x1E) || Word(raw, 24) || (!auxiliary && (Word(raw, 16) || Word(raw, 20))) ||
                                    (!auxiliary && function != 14 && function != 430 && function != 448 && function != 682))
                                    throw std::runtime_error("unsupported source combat condition");
                                current.conditions.push_back({flags, function, Word(raw, 12), comparison, Word(raw, 16), Word(raw, 20)});
                            }
                        }
                        flush();
                    }
                }
                profile.ranks.push_back(std::move(effects));
            }
            if (std::ranges::any_of(profile.ranks, [](const auto& effects) { return !effects.empty(); }))
                rules.cards.emplace(key, std::move(profile));
        } catch (const std::exception& error) {
            if (skipped) skipped->push_back(key + ": " + error.what());
        }
    }
    return rules;
}

struct Context {
    bool ranged{}, meleeUnarmed{}, explosion{}, bash{}, powerAttack{}, weakSpot{}, torso{}, glowing{};
    bool bleeding{}, burning{}, poisoned{}, freezing{};
    bool meleeWeapon{}, singleShotPistol{};
    float distance{}, actionPointCost{};
    unsigned crippledLimbs{};
};
struct Multipliers { float health{1}, limb{1}; };

inline float NativeMultiplier(std::string_view stat, float magnitude)
{
    if (!std::isfinite(magnitude)) return 1;
    if (stat == "STAT_LimbDamageResistance") return 1 - std::clamp(magnitude, 0.0F, 100.0F) / 100;
    return std::max(0.0F, 1 + (stat == "STAT_DmgLimbs" ? magnitude / 100 : magnitude));
}

inline Multipliers Damage(const Stats& stats, const Context& context)
{
    const auto stat = [&](std::string_view key) { const auto found = stats.find(std::string(key)); return found == stats.end() ? 0 : found->second; };
    float percent = stat("STAT_DmgAll");
    if (context.ranged) {
        // fDistanceForCloseDamage (SeventySix 7D2391), in world units.
        percent += stat(context.distance <= 850 ? "STAT_DmgVsClose" : "STAT_DmgVsFar");
        if (context.weakSpot) percent += stat("STAT_DmgVsWeakSpot");
        if (context.torso) percent += stat("STAT_DmgVsTorso");
    }
    if (context.ranged || context.meleeUnarmed) percent += stat("STAT_DmgAP") * std::max(0.0F, context.actionPointCost);
    if (context.meleeUnarmed) percent += stat("STAT_DmgMeleeUnarmed");
    if (context.meleeWeapon) percent += stat("STAT_DmgMelee");
    if (context.singleShotPistol) percent += stat("STAT_DmgPistolsNonAuto");
    if (context.explosion) percent += stat("STAT_DmgExplosive");
    if (context.bash) percent += stat("STAT_DmgBash");
    if (context.powerAttack) percent += stat("STAT_DmgPowerAttack");
    if (context.glowing) percent += stat("STAT_DmgVsGlowing");
    if (context.bleeding) percent += stat("STAT_DmgVsBleeding");
    if (context.burning) percent += stat("STAT_DmgVsBurning");
    if (context.poisoned) percent += stat("STAT_DmgVsPoisoned");
    if (context.freezing) percent += stat("STAT_DmgVsFreezing");
    if (context.crippledLimbs) percent += stat("STAT_DmgVsCrippled") + stat("STAT_DmgPerCrippled") * context.crippledLimbs;
    const float health = std::max(0.0F, 1 + percent / 100);
    return {health, health * std::max(0.0F, 1 + stat("STAT_DmgLimbs") / 100)};
}

class KillStreak {
public:
    void Configure(bool enabled) { enabled_ = enabled; if (!enabled) Reset(); }
    void Reset() { count_ = 0; remaining_ = 0; }
    void Killed() { if (enabled_) { count_ = std::min(10U, count_ + 1); remaining_ = 30; } }
    void Advance(float seconds) {
        if (!std::isfinite(seconds) || seconds <= 0) return;
        remaining_ = std::max(0.0F, remaining_ - seconds);
        if (!remaining_) count_ = 0;
    }
    unsigned Count() const { return count_; }
private:
    bool enabled_{};
    unsigned count_{};
    float remaining_{};
};

}
