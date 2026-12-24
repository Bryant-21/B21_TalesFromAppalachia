#pragma once

#include "ItemRules.h"
#include <array>
#include <bit>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <nlohmann/json.hpp>

namespace b21tfa::perkdefense {
struct Condition {
    std::uint8_t flags{};
    std::uint16_t function{};
    std::uint32_t parameter{};
    float comparison{};
};
struct Profile {
    std::string card, perk, spell;
    std::uint32_t input{};
    std::vector<itemrules::CurvePoint> curve;
    std::vector<Condition> conditions;
};
struct Context {
    bool powerArmor{}, overEncumbered{}, ranged{}, melee{}, explosion{};
    unsigned heavyArmorPieces{};
    float healthRatio{1};
};
struct Result {
    bool evaded{}, deflected{};
    float damageMultiplier{1}, reflectedMultiplier{};
};

struct VATSShot {
    bool wasFired{}, fired{}, executed{}, predictedHit{}, critical{};
};

inline float MissedCriticalReward(const VATSShot& shot, float reward, float fraction)
{
    if (shot.wasFired || !shot.fired || !shot.executed || shot.predictedHit || shot.critical ||
        !std::isfinite(reward) || !std::isfinite(fraction)) return 0;
    return std::max(0.0F, reward) * std::clamp(fraction, 0.0F, 1.0F);
}

inline float ResistanceMultiplier(float resistance)
{
    return std::isfinite(resistance) ? 1 - std::clamp(resistance, 0.0F, 100.0F) / 100 : 1;
}

inline std::vector<itemrules::CurvePoint> ReadEvasionCooldownCurve(const nlohmann::json& catalog)
{
    const auto& records = catalog.at("effect_records");
    const auto& object = records.at("7BA77E:SeventySix.esm");
    if (object.at("signature") != "DFOB" ||
        std::ranges::find(object.at("references"), "7BA77D:SeventySix.esm") == object.at("references").end())
        throw std::runtime_error("source evasion cooldown default object changed");
    const auto& curve = records.at("7BA77D:SeventySix.esm");
    if (curve.at("signature") != "CURV") throw std::runtime_error("source evasion cooldown curve missing");
    std::vector<itemrules::CurvePoint> result;
    for (const auto& point : curve.at("curve").at("curve")) result.push_back({point.at("x"), point.at("y")});
    if (!itemrules::SampleCurve(result, 1)) throw std::runtime_error("invalid source evasion cooldown curve");
    for (const auto& point : result)
        if (point.input < 0 || point.input > 1 || point.value < 0 || point.value > 100)
            throw std::runtime_error("source evasion cooldown curve outside range");
    return result;
}

inline float EvasionCooldown(std::span<const itemrules::CurvePoint> curve, float base, float avoidedDamage,
    float maximumHealth, float equippedArmorWeight)
{
    if (!std::isfinite(base) || !std::isfinite(avoidedDamage) || !std::isfinite(maximumHealth) ||
        !std::isfinite(equippedArmorWeight) || maximumHealth <= 0 || avoidedDamage <= 0) return 0;
    const auto multiplier = itemrules::SampleCurve(curve, avoidedDamage / maximumHealth).value_or(0);
    return std::max(0.0F, base) * multiplier * (1 + std::clamp(equippedArmorWeight, 0.0F, 100.0F) / 100);
}

inline std::uint32_t Word(std::string_view hex, std::size_t offset = 0)
{
    if (hex.size() < (offset + 4) * 2) throw std::runtime_error("truncated source defense field");
    const auto digit = [](char c) -> unsigned {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        throw std::runtime_error("invalid source defense field");
    };
    std::uint32_t result{};
    for (std::size_t i = 0; i < 4; ++i)
        result |= (digit(hex[(offset + i) * 2]) * 16 + digit(hex[(offset + i) * 2 + 1])) << (i * 8);
    return result;
}

inline std::string SourceKey(std::uint32_t id)
{
    constexpr char digits[] = "0123456789ABCDEF";
    std::string result = "000000:SeventySix.esm";
    for (unsigned i = 0; i < 6; ++i) result[5 - i] = digits[(id >> (4 * i)) & 15];
    return result;
}

inline Profile ReadProfile(const nlohmann::json& catalog, std::string_view key, std::string_view stat)
{
    Profile profile;
    const auto& records = catalog.at("effect_records");
    for (const auto& card : catalog.at("cards")) {
        if (card.at("key").get<std::string>() != key) continue;
        if (card.at("ranks").size() != 1) throw std::runtime_error("source defense card rank layout changed");
        profile.card = key;
        profile.perk = card.at("ranks")[0].at("source_perk");
    }
    if (profile.card.empty()) throw std::runtime_error("source defense card missing");
    const auto& perk = records.at(profile.perk);
    if (perk.at("signature") != "PERK") throw std::runtime_error("source defense perk type changed");
    bool ability{};
    unsigned count{};
    for (const auto& field : perk.at("fields")) {
        const auto tag = field.at("signature").get<std::string>();
        const auto hex = field.at("hex").get<std::string>();
        if (tag == "PRKE") {
            if (hex != "0100") throw std::runtime_error("source defense perk entry changed");
            ability = true;
        } else if (tag == "PRKF") ability = false;
        else if (tag == "DATA" && ability) { profile.spell = SourceKey(Word(hex)); ++count; }
    }
    if (count != 1) throw std::runtime_error("source defense ability layout changed");
    const auto& spell = records.at(profile.spell);
    if (spell.at("signature") != "SPEL") throw std::runtime_error("source defense spell type changed");
    unsigned effects{}, curves{}, inputs{}, operations{};
    for (const auto& field : spell.at("fields")) {
        const auto tag = field.at("signature").get<std::string>();
        const auto hex = field.at("hex").get<std::string>();
        if (tag == "EFID") {
            ++effects;
            const auto& effect = records.at(SourceKey(Word(hex)));
            if (effect.at("signature") != "MGEF") throw std::runtime_error("source defense effect type changed");
            unsigned outputs{};
            for (const auto& ref : effect.at("references")) {
                const auto found = records.find(ref.get<std::string>());
                if (found != records.end() && found->value("signature", "") == "AVIF") {
                    if (found->value("editor_id", "") != stat) throw std::runtime_error("source defense output changed");
                    ++outputs;
                }
            }
            if (outputs != 1) throw std::runtime_error("source defense output missing");
        } else if (tag == "MAGA") { profile.input = Word(hex); ++inputs; }
        else if (tag == "MAGF") {
            if (Word(hex) != 1) throw std::runtime_error("source defense magnitude operation changed");
            ++operations;
        }
        else if (tag == "CVT0") {
            const auto& curve = records.at(SourceKey(Word(hex)));
            if (curve.at("signature") != "CURV") throw std::runtime_error("source defense curve missing");
            for (const auto& point : curve.at("curve").at("curve")) profile.curve.push_back({point.at("x"), point.at("y")});
            ++curves;
        } else if (tag == "CTDA") {
            const auto flags = static_cast<std::uint8_t>(Word(hex));
            const auto fn = static_cast<std::uint16_t>(Word(hex, 8));
            const auto parameter = Word(hex, 12);
            const auto comparison = std::bit_cast<float>(Word(hex, 4));
            if ((flags & 0x1E) || (flags >> 5) > 5 || !std::isfinite(comparison) ||
                Word(hex, 16) || Word(hex, 20) || Word(hex, 24) ||
                ((fn == 769 || fn == 430) && parameter) ||
                (fn != 769 && fn != 430 && (fn != 682 || parameter != 0x4D8A1)))
                throw std::runtime_error("unsupported source defense condition");
            profile.conditions.push_back({flags, fn, parameter, comparison});
        }
    }
    if (effects != 1 || inputs != 1 || curves != 1 || operations != 1 || profile.input < 0x2C3 || profile.input > 0x2C8 ||
        !itemrules::SampleCurve(profile.curve, 1)) throw std::runtime_error("source defense curve layout changed");
    for (const auto& point : profile.curve)
        if (point.value < 0 || point.value > (stat == "STAT_VATSCritFillOnMiss" ? 1 : 100))
            throw std::runtime_error("source defense curve outside range");
    return profile;
}

template<class Value>
float Magnitude(const Profile& profile, const Context& context, Value value)
{
    bool group{}, enabled{true};
    for (const auto& check : profile.conditions) {
        const auto observed = check.function == 769 ? (context.overEncumbered ? 1.0F : 0.0F) :
            check.function == 682 ? (context.powerArmor ? 1.0F : 0.0F) : context.healthRatio;
        bool matches{};
        switch (check.flags >> 5) {
        case 0: matches = observed == check.comparison; break;
        case 1: matches = observed != check.comparison; break;
        case 2: matches = observed > check.comparison; break;
        case 3: matches = observed >= check.comparison; break;
        case 4: matches = observed < check.comparison; break;
        case 5: matches = observed <= check.comparison; break;
        }
        group = group || matches;
        if (!(check.flags & 1)) { enabled = enabled && group; group = false; }
    }
    if (!profile.conditions.empty() && (profile.conditions.back().flags & 1)) enabled = enabled && group;
    return enabled ? itemrules::SampleCurve(profile.curve, value(profile.input)).value_or(0) : 0;
}

inline Result Decide(float evade, float deflect, float deflectBonus, const Context& context,
    float evadeRoll, float deflectRoll, float reduction, float reflect)
{
    Result result;
    if (context.explosion || (!context.ranged && !context.melee)) return result;
    if (!context.powerArmor && !context.overEncumbered && evadeRoll >= 0 && evadeRoll < std::clamp(evade, 0.0F, 100.0F)) {
        result.evaded = true;
        result.damageMultiplier = 0;
        return result;
    }
    const auto bonus = context.powerArmor || context.heavyArmorPieces >= 5 ? 1.5F : 1;
    const auto chance = std::clamp((deflect + deflectBonus) * bonus, 0.0F, 100.0F);
    if (context.ranged && deflectRoll >= 0 && deflectRoll < chance) {
        result.deflected = true;
        result.damageMultiplier = 1 - std::clamp(reduction, 0.0F, .95F);
        result.reflectedMultiplier = std::max(0.0F, reflect) * (context.powerArmor ? 2 : 1);
    }
    return result;
}

class Cooldown {
public:
    bool Ready() const { return remaining_ <= 0; }
    void Evaded(float seconds) { if (std::isfinite(seconds)) remaining_ = std::max(0.0F, seconds); }
    void Advance(float seconds) { if (std::isfinite(seconds) && seconds > 0) remaining_ = std::max(0.0F, remaining_ - seconds); }
    void Reset() { remaining_ = 0; }
private:
    float remaining_{};
};
}
