#pragma once

#include "ItemRules.h"
#include "fusionframework/ConditionCatalog.h"
#include <map>
#include <limits>

namespace b21tfa::perkprocs {
inline constexpr std::string_view kBulletShield = "320162:SeventySix.esm";
inline constexpr std::string_view kOverlyGenerous = "006DC3:SeventySix.esm";
inline constexpr std::string_view kSuppressor = "3E2201:SeventySix.esm";
inline constexpr std::string_view kTenderizer = "3E2202:SeventySix.esm";

struct Condition {
    std::uint8_t flags{}, tab{};
    std::uint16_t function{};
    float comparison{};
    std::uint32_t parameter{};
};
struct Entry {
    std::uint8_t entryPoint{};
    std::uint32_t spell{};
    std::vector<Condition> conditions;
};
struct Effect {
    float magnitude{}, duration{};
    std::uint32_t setting{};
    std::vector<Condition> conditions;
};
struct Profile {
    std::vector<std::uint32_t> perks;
    std::vector<Entry> entries;
    std::vector<Effect> effects;
    float outgoingDamageFactor{};
};
using Profiles = std::map<std::string, Profile>;

inline itemrules::SourceField Field(const nlohmann::json& row)
{
    itemrules::SourceField field{row.at("signature").get<std::string>(), {}};
    const auto hex = row.at("hex").get<std::string>();
    if (hex.size() % 2) throw std::runtime_error("invalid proc field hex");
    for (std::size_t i = 0; i < hex.size(); i += 2)
        field.bytes.push_back(static_cast<std::uint8_t>(itemrules::ParseHex(std::string_view(hex).substr(i, 2))));
    return field;
}
inline std::string Key(std::uint32_t id)
{
    constexpr char digits[] = "0123456789ABCDEF";
    std::string key = "000000:SeventySix.esm";
    for (unsigned i = 0; i < 6; ++i) key[5 - i] = digits[(id >> (i * 4)) & 15];
    return key;
}
inline Condition ReadCondition(const itemrules::SourceField& field, std::uint8_t tab)
{
    const auto flags = field.Unsigned(0, 1);
    const auto function = field.Unsigned(8, 2);
    if (field.bytes.size() != 32 || (flags & 0x1E) || field.Unsigned(16) || field.Unsigned(24) ||
        field.Unsigned(20) > 1 || (function != 14 && function != 77 && function != 448 && function != 560))
        throw std::runtime_error("unsupported proc condition");
    return {static_cast<std::uint8_t>(flags), tab, static_cast<std::uint16_t>(function), field.Float(4), field.Unsigned(12)};
}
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
template<class Value> bool Matches(const std::vector<Condition>& conditions, Value value)
{
    bool group{};
    for (const auto& condition : conditions) {
        const auto observed = value(condition);
        group |= observed && Compare(*observed, condition);
        if (!(condition.flags & 1)) {
            if (!group) return false;
            group = false;
        }
    }
    return conditions.empty() || !(conditions.back().flags & 1) || group;
}
inline std::optional<Effect> SelectedEffect(const Profile& profile, unsigned rank)
{
    if (!rank || rank > profile.perks.size()) return {};
    std::optional<Effect> selected;
    for (const auto& effect : profile.effects) {
        if (!Matches(effect.conditions, [&](const Condition& c) -> std::optional<float> {
            if (c.function != 448) return {};
            return c.parameter == profile.perks[rank - 1] ? 1.0F : 0.0F;
        })) continue;
        if (!selected || effect.magnitude > selected->magnitude) selected = effect;
    }
    return selected;
}
inline Profiles ReadProfiles(const nlohmann::json& source)
{
    if (source.at("schema_version") != 1 || source.at("source_plugin") != "SeventySix.esm")
        throw std::runtime_error("unsupported proc catalog");
    Profiles result;
    const auto& records = source.at("effect_records");
    for (const auto& card : source.at("cards")) {
        const auto key = card.at("key").get<std::string>();
        if (key != kBulletShield && key != kOverlyGenerous && key != kSuppressor && key != kTenderizer) continue;
        try {
            Profile profile;
            for (const auto& rank : card.at("ranks"))
                profile.perks.push_back(itemrules::ParseHex(std::string_view(rank.at("source_perk").get_ref<const std::string&>()).substr(0, 6)));
            if (profile.perks.empty()) throw std::runtime_error("proc has no ranks");
            std::optional<Entry> pending;
            std::uint8_t tab{};
            unsigned type{};
            for (const auto& saved : records.at(Key(profile.perks.front())).at("fields")) {
                const auto field = Field(saved);
                if (field.signature == "PRKE") { pending.reset(); tab = 0; type = 0; if (field.Unsigned(0, 1) == 2) pending = Entry{}; }
                else if (pending && field.signature == "DATA") {
                    if (field.bytes.size() != 4 || field.Unsigned(1, 1) != 10) throw std::runtime_error("unsupported proc entry");
                    pending->entryPoint = static_cast<std::uint8_t>(field.Unsigned(0, 1));
                } else if (pending && field.signature == "PRKC") tab = static_cast<std::uint8_t>(field.Unsigned(0, 1));
                else if (pending && field.signature == "CTDA") pending->conditions.push_back(ReadCondition(field, tab));
                else if (pending && field.signature == "EPFT") type = field.Unsigned(0, 1);
                else if (pending && field.signature == "EPFD") { if (type != 5) throw std::runtime_error("proc has no selected spell"); pending->spell = field.Unsigned(); }
                else if (field.signature == "PRKF" && pending) { profile.entries.push_back(std::move(*pending)); pending.reset(); }
            }
            if (pending || profile.entries.empty()) throw std::runtime_error("incomplete proc entries");
            const auto expected = key == kBulletShield ? 170 : key == kOverlyGenerous ? 173 : 51;
            const auto spell = profile.entries.front().spell;
            for (const auto& entry : profile.entries)
                if (entry.entryPoint != expected || entry.spell != spell) throw std::runtime_error("mixed proc entries");
            Effect effect;
            const auto flush = [&] { if (effect.setting) profile.effects.push_back(effect); effect = {}; };
            const auto& spellRecord = records.at(Key(spell));
            if (spellRecord.at("signature") != "SPEL") throw std::runtime_error("invalid proc spell");
            for (const auto& saved : spellRecord.at("fields")) {
                const auto field = Field(saved);
                if (field.signature == "EFID") { flush(); effect.setting = field.Unsigned(); }
                else if (field.signature == "EFIT") {
                    if (field.bytes.size() != 16 || field.Unsigned(8)) throw std::runtime_error("unsupported proc effect");
                    effect.magnitude = field.Float(4); effect.duration = static_cast<float>(field.Unsigned(12));
                } else if (field.signature == "CTDA") effect.conditions.push_back(ReadCondition(field, 0));
                else if (field.signature == "MAGG" || field.signature == "MAGA" || field.signature == "CVT0")
                    throw std::runtime_error("unsupported dynamic proc effect");
                else if (field.signature == "MAGF" && field.Unsigned()) throw std::runtime_error("unsupported proc magnitude flags");
                else if (field.signature == "VMAD") throw std::runtime_error("unsupported scripted proc");
            }
            flush();
            if (key == kTenderizer) {
                if (profile.perks.size() != 1 || profile.effects.size() != 1 || profile.effects.front().duration != 0 ||
                    !profile.effects.front().conditions.empty()) throw std::runtime_error("unsupported tenderizer ranks");
                bool validSetting{};
                for (const auto& saved : records.at(Key(profile.effects.front().setting)).at("fields")) {
                    const auto field = Field(saved);
                    if (field.signature != "DATA") continue;
                    if (field.bytes.size() != 152 && field.bytes.size() != 156 && field.bytes.size() != 160)
                        throw std::runtime_error("unsupported tenderizer effect layout");
                    const auto shift = field.bytes.size() == 160 ? 4 : 0;
                    validSetting = field.Unsigned(64 + shift) == 0 && field.Unsigned(68 + shift) == 0x397 &&
                        (field.Unsigned() & 0x202) == 0x200;
                }
                if (!validSetting) throw std::runtime_error("unsupported tenderizer actor value");
            }
            if (key == kOverlyGenerous) for (const auto& radiation : profile.effects) {
                bool validSetting{};
                for (const auto& saved : records.at(Key(radiation.setting)).at("fields")) {
                    const auto field = Field(saved);
                    if (field.signature != "DATA") continue;
                    if (field.bytes.size() != 152 && field.bytes.size() != 156 && field.bytes.size() != 160)
                        throw std::runtime_error("unsupported radiation effect layout");
                    const auto shift = field.bytes.size() == 160 ? 4 : 0;
                    validSetting = field.Unsigned(64 + shift) == 45 && field.Unsigned(8 + shift) == 0x060A85 &&
                        field.Unsigned(16 + shift) == 0x2EA && radiation.duration == 0;
                }
                if (!validSetting) throw std::runtime_error("unsupported radiation damage effect");
            }
            if (key == kSuppressor) {
                bool nativeEntry{}, validEntry{}, value{}, actorValue{}, actorValueAndValue{};
                for (const auto& saved : records.at("3DE597:SeventySix.esm").at("fields")) {
                    const auto field = Field(saved);
                    if (field.signature == "PRKE") {
                        if (nativeEntry) throw std::runtime_error("multiple suppressor damage entries");
                        nativeEntry = field.Unsigned(0, 1) == 2;
                    } else if (nativeEntry && field.signature == "DATA")
                        validEntry = field.bytes.size() == 4 && field.Unsigned(0, 1) == 35 && field.Unsigned(1, 1) == 14;
                    else if (nativeEntry && field.signature == "EPFT") actorValueAndValue = field.Unsigned(0, 1) == 3;
                    else if (nativeEntry && field.signature == "EPFD") { profile.outgoingDamageFactor = field.Float(); value = true; }
                    else if (nativeEntry && field.signature == "EPF3") actorValue = field.Unsigned() == 0x43A391;
                    else if (field.signature == "CTDA") throw std::runtime_error("unsupported suppressor damage condition");
                }
                if (!validEntry || !value || !actorValue || !actorValueAndValue || !std::isfinite(profile.outgoingDamageFactor) ||
                    profile.outgoingDamageFactor >= 0 || profile.outgoingDamageFactor < -1)
                    throw std::runtime_error("invalid suppressor damage factor");
            }
            for (unsigned rank = 1; rank <= profile.perks.size(); ++rank) {
                const auto selected = SelectedEffect(profile, rank);
                if (!selected || !std::isfinite(selected->magnitude) || selected->magnitude <= 0 || selected->magnitude > 100 ||
                    selected->duration < 0 || selected->duration > 600) throw std::runtime_error("invalid proc rank effect");
            }
            result.emplace(key, std::move(profile));
        } catch (const std::exception&) {}
    }
    return result;
}
struct TimedValue {
    float amount{}, remaining{};
    void Refresh(float value, float seconds) { amount = value; remaining = seconds; }
    void Advance(float seconds) { if (std::isfinite(seconds) && seconds > 0) remaining = std::max(0.0F, remaining - seconds); }
    float Value() const { return remaining > 0 ? amount : 0; }
};
inline float SuppressionMultiplier(float magnitude, float factor) { return std::clamp(1 + magnitude * factor, 0.0F, 1.0F); }
inline float AddTenderizer(float currentPercent, float sourceMagnitude)
{
    // Tenderizer's bonus is capped at 100%.
    return std::min(100.0F, currentPercent + sourceMagnitude);
}
inline float TenderizerMultiplier(float percent) { return 1 + std::clamp(percent, 0.0F, 100.0F) / 100; }
}
