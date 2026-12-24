#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// Disease catching outside FO4 Survival, pure rules. Chances are percentages; the clock is
// seconds of unpaused play.
namespace b21tfa::diseases {

struct EnduranceRow {
    int endurance{};
    float mult{1};
};

// END 1 doubles the chance, END 15 takes 15% off. Endurance outside the table uses its nearest end.
inline float EnduranceMultiplier(const std::vector<EnduranceRow>& rows, float endurance)
{
    if (rows.empty() || !std::isfinite(endurance)) return 1;
    const auto value = static_cast<int>(std::floor(endurance));
    const EnduranceRow* below{};
    const EnduranceRow* lowest = &rows.front();
    for (const auto& row : rows) {
        if (row.endurance < lowest->endurance) lowest = &row;
        if (row.endurance <= value && (!below || row.endurance > below->endurance)) below = &row;
    }
    return (below ? below : lowest)->mult;
}

struct Roll {
    float base{};          // the row, vector magnitude or hit chance
    float minimum{};       // an exposure never rounds down to nothing
    float endurance{1};    // EnduranceMultiplier
    // SURV_DiseaseResistance, percent: one sum of every source (fed/hydrated, Vaccinated, Antibiotics,
    // soups and teas, RadAway's penalty, ghoul immunity).
    float resistance{};
    float reduction{};     // SURV_DiseaseChanceMult_Generic + the vector's own AV, percent
    float setting{1};      // [Gameplay] fDiseaseChanceMult
    float cap{100};
};

inline float Chance(const Roll& roll)
{
    const auto finite = [](float value, float fallback) { return std::isfinite(value) ? value : fallback; };
    const float base = finite(roll.base, 0), setting = finite(roll.setting, 0);
    const float resistance = std::max(-100.0F, finite(roll.resistance, 0)), reduction = finite(roll.reduction, 0);
    if (base <= 0 || setting <= 0 || resistance >= 100 || reduction >= 100) return 0;
    float chance = base * std::max(0.0F, finite(roll.endurance, 1)) * (1 - resistance / 100) * (1 - reduction / 100);
    if (chance <= 0) return 0;
    chance = std::max(chance, finite(roll.minimum, 0)) * setting;
    return std::clamp(chance, 0.0F, std::clamp(finite(roll.cap, 100), 0.0F, 100.0F));
}

// `uniform` is a draw in [0, 100).
inline bool Rolled(float chance, float uniform) { return chance > 0 && uniform < chance; }

// Rolls once when exposure starts, then every `interval` seconds while it lasts.
struct Exposure {
    float elapsed{-1};
    bool Tick(bool exposed, float delta, float interval)
    {
        if (!exposed) { elapsed = -1; return false; }
        if (elapsed < 0) { elapsed = 0; return true; }
        elapsed += std::max(0.0F, delta);
        if (!(interval > 0) || elapsed < interval) return false;
        elapsed = 0;
        return true;
    }
};

enum class WaterTier : std::uint8_t { Clean, Dirty, Toxic };
enum class WaterDepth : std::uint8_t { Dry, Standing, Swimming, Underwater };

inline WaterDepth DepthOf(bool inWater, bool swimming, bool underwater)
{
    if (!inWater && !swimming && !underwater) return WaterDepth::Dry;
    return underwater ? WaterDepth::Underwater : swimming ? WaterDepth::Swimming : WaterDepth::Standing;
}

// Creatures roll "Diseased" once, by actor type. The roll is a hash of the reference so it
// is stable across loads without saving a flag per actor.
inline std::uint64_t Mix(std::uint64_t value)
{
    value += 0x9E3779B97F4A7C15ULL;
    value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ULL;
    value = (value ^ (value >> 27)) * 0x94D049BB133111EBULL;
    return value ^ (value >> 31);
}

inline bool IsCarrier(std::uint64_t seed, std::uint32_t formID, float chance)
{
    if (!(chance > 0)) return false;
    return static_cast<float>(Mix(seed ^ formID) % 10000) < chance * 100;
}

// Two immunities: catching any disease blocks every disease for a while, and a disease cannot
// return while it runs or for its specific immunity after it ends.
struct State {
    static constexpr std::uint32_t kVersion = 2;
    static constexpr std::size_t kMaxImmunities = 256;
    static constexpr std::size_t kMaxBytes = 28 + kMaxImmunities * 12 + 4 + kMaxImmunities * 8 + 12;
    double clock{};
    double globalUntil{};
    std::uint64_t seed{};
    std::map<std::uint32_t, double> immuneUntil;
    std::map<std::uint32_t, std::int32_t> severity;  // severity where each carried disease was caught
    double penaltyUntil{};                           // RadAway's disease resistance loss
    float penalty{};

    bool Immune(std::uint32_t disease) const
    {
        if (clock < globalUntil) return true;
        const auto found = immuneUntil.find(disease);
        return found != immuneUntil.end() && clock < found->second;
    }

    void Contract(std::uint32_t disease, double duration, double specific, double global, int level = 0)
    {
        std::erase_if(immuneUntil, [&](const auto& row) { return row.second <= clock; });
        if (immuneUntil.size() < kMaxImmunities) immuneUntil[disease] = clock + std::max(0.0, duration) + std::max(0.0, specific);
        if (severity.size() < kMaxImmunities) severity[disease] = level;
        globalUntil = std::max(globalUntil, clock + std::max(0.0, global));
    }

    // The specific immunity counts from the end of the run, so a cure starts it early.
    void Recovered(std::uint32_t disease, double specific)
    {
        severity.erase(disease);
        if (immuneUntil.size() < kMaxImmunities || immuneUntil.contains(disease)) immuneUntil[disease] = clock + std::max(0.0, specific);
    }

    int SeverityOf(std::uint32_t disease) const
    {
        const auto found = severity.find(disease);
        return found == severity.end() ? 0 : found->second;
    }

    void Penalize(float resistance, double duration)
    {
        if (!std::isfinite(resistance) || !(duration > 0)) return;
        penalty = resistance;
        penaltyUntil = clock + duration;
    }

    float Penalty() const { return clock < penaltyUntil ? penalty : 0.0F; }

    std::vector<std::uint8_t> Encode() const
    {
        std::vector<std::uint8_t> bytes;
        const auto put = [&](const auto& value) {
            const auto* raw = reinterpret_cast<const std::uint8_t*>(&value);
            bytes.insert(bytes.end(), raw, raw + sizeof(value));
        };
        put(clock); put(globalUntil); put(seed);
        put(static_cast<std::uint32_t>(immuneUntil.size()));
        for (const auto& [id, until] : immuneUntil) { put(id); put(until); }
        put(static_cast<std::uint32_t>(severity.size()));
        for (const auto& [id, level] : severity) { put(id); put(level); }
        put(penaltyUntil); put(penalty);
        return bytes;
    }

    // `resolve` maps a saved FormID to this load order (0 drops the entry). Version 1 records stop
    // after the immunities.
    template <class Resolve>
    static std::optional<State> Decode(const std::vector<std::uint8_t>& bytes, Resolve&& resolve, std::uint32_t version = kVersion)
    {
        std::size_t at = 0;
        const auto get = [&](auto& value) {
            if (bytes.size() - at < sizeof(value)) return false;
            std::memcpy(&value, bytes.data() + at, sizeof(value));
            at += sizeof(value);
            return true;
        };
        if (version < 1 || version > kVersion) return std::nullopt;
        State decoded;
        std::uint32_t count{};
        if (!get(decoded.clock) || !get(decoded.globalUntil) || !get(decoded.seed) || !get(count) || count > kMaxImmunities)
            return std::nullopt;
        if (!std::isfinite(decoded.clock) || decoded.clock < 0 || !std::isfinite(decoded.globalUntil)) return std::nullopt;
        for (std::uint32_t i = 0; i < count; ++i) {
            std::uint32_t id{};
            double until{};
            if (!get(id) || !get(until) || !std::isfinite(until)) return std::nullopt;
            if (const auto current = resolve(id)) decoded.immuneUntil[current] = until;
        }
        if (version >= 2) {
            if (!get(count) || count > kMaxImmunities) return std::nullopt;
            for (std::uint32_t i = 0; i < count; ++i) {
                std::uint32_t id{};
                std::int32_t level{};
                if (!get(id) || !get(level)) return std::nullopt;
                if (const auto current = resolve(id)) decoded.severity[current] = level;
            }
            if (!get(decoded.penaltyUntil) || !get(decoded.penalty) || !std::isfinite(decoded.penaltyUntil) ||
                !std::isfinite(decoded.penalty))
                return std::nullopt;
        }
        return at == bytes.size() ? std::optional{decoded} : std::nullopt;
    }
};

// Picks one of `candidates` with a draw in [0, 1).
template <class T>
std::optional<T> Pick(const std::vector<T>& candidates, double uniform)
{
    if (candidates.empty() || !std::isfinite(uniform)) return std::nullopt;
    const auto index = static_cast<std::size_t>(std::clamp(uniform, 0.0, 0.999999) * static_cast<double>(candidates.size()));
    return candidates[std::min(index, candidates.size() - 1)];
}

// Effects the engine applied to the player that nothing consumed explains, matched to the spell
// that applies exactly these effects (e.g. drinking from dirty vs toxic water: same vector effect,
// different chance). Prefers the spell explaining the most applied effects.
struct Carrier {
    std::uint32_t id{};
    std::vector<std::uint32_t> effects;
};

inline std::optional<std::uint32_t> MatchCarrier(const std::vector<Carrier>& carriers, const std::vector<std::uint32_t>& applied,
    std::uint32_t effect)
{
    std::optional<std::uint32_t> best;
    std::size_t bestSize = 0;
    for (const auto& carrier : carriers) {
        if (std::ranges::find(carrier.effects, effect) == carrier.effects.end()) continue;
        const bool all = std::ranges::all_of(carrier.effects, [&](std::uint32_t id) { return std::ranges::find(applied, id) != applied.end(); });
        if (all && carrier.effects.size() > bestSize) { best = carrier.id; bestSize = carrier.effects.size(); }
    }
    return best;
}

// The first row, in table order, whose ActorType keyword the creature has. A converted creature
// has it when it carries it itself or its race came from a race that did: FO4 races lack the
// keywords FO4 does not have, and FO4's FeralGhoulGlowingRace lacks ActorTypeFeralGhoulGlowingOne,
// so a Glowing One reaches its own row (listed first) by race.
template <class Row, class HasKeyword, class HasRace>
const Row* MatchActorType(const std::vector<Row>& rows, HasKeyword&& hasKeyword, HasRace&& hasRace)
{
    for (const auto& row : rows) if (hasKeyword(row) || hasRace(row)) return &row;
    return nullptr;
}

// Players below the level limit catch diseases only this far from Vault 76; the minimum player
// level is a floor for both.
// `distance` is empty when the player is not in Vault 76's worldspace.
inline bool DiseaseAllowed(float level, float minimumLevel, float allowedLevel, std::optional<float> distance, float allowedDistance)
{
    if (!(level >= minimumLevel)) return false;
    if (!(level < allowedLevel)) return true;
    return distance && allowedDistance > 0 && *distance >= allowedDistance;
}

// A carrier's hit chance scales with its level, x1 at level 10, up to the cap.
inline float CreatureHitChance(float base, float creatureLevel, float levelMult)
{
    if (!(base > 0) || !(creatureLevel > 0) || !(levelMult > 0)) return base > 0 ? base : 0;
    return base * creatureLevel * levelMult;
}

struct LocationSeverity {
    std::uint32_t location{};
    int severity{};
};

// The first row naming the player's location or one of its parents, in search order. Elsewhere a
// disease has severity 0.
inline int SeverityAt(const std::vector<LocationSeverity>& rows, const std::vector<std::uint32_t>& locations)
{
    for (const auto& row : rows)
        if (std::ranges::find(locations, row.location) != locations.end()) return row.severity;
    return 0;
}

// Disease Cure's severity limit; Cure All has none.
inline bool Curable(int severity, std::optional<int> maxSeverity) { return !maxSeverity || severity <= *maxSeverity; }

struct Vec3 {
    float x{}, y{}, z{};
};

// A trigger primitive box: `half` extents around the reference, turned by its heading (Z angle,
// radians, clockwise from above as in every Bethesda reference). Upright boxes only.
inline bool InsideBox(Vec3 point, Vec3 center, float heading, Vec3 half)
{
    const float dx = point.x - center.x, dy = point.y - center.y, dz = point.z - center.z;
    const float c = std::cos(heading), s = std::sin(heading);
    const float localX = dx * c - dy * s, localY = dx * s + dy * c;
    return std::abs(localX) <= half.x && std::abs(localY) <= half.y && std::abs(dz) <= half.z;
}

// One disease run on the player: when it started and when its periodic effect fires next.
struct Course {
    double started{};
    double next{};
};

struct CourseEvents {
    std::vector<std::uint32_t> started, ended, repeated;
};

// For every disease the player carries: FireOnStart once, then
// every `interval(id)` seconds (0 = none), and OnEffectFinish when it ends, cured or worn off.
// `adopt` takes the current diseases silently (after a load).
template <class Interval>
CourseEvents TrackCourses(std::map<std::uint32_t, Course>& courses, const std::vector<std::uint32_t>& active, double clock,
    Interval&& interval, bool adopt)
{
    CourseEvents events;
    for (auto it = courses.begin(); it != courses.end();) {
        if (std::ranges::find(active, it->first) != active.end()) { ++it; continue; }
        events.ended.push_back(it->first);
        it = courses.erase(it);
    }
    for (const auto id : active) {
        const double every = std::max(0.0, static_cast<double>(interval(id)));
        auto [course, inserted] = courses.try_emplace(id, Course{clock, clock + every});
        if (inserted) {
            if (!adopt) events.started.push_back(id);
            continue;
        }
        if (every > 0 && clock >= course->second.next) {
            events.repeated.push_back(id);
            course->second.next = clock + every;
        }
    }
    return events;
}

// "12:34" or "1:02:03" for the Pip-Boy's remaining disease time.
inline std::string FormatRemaining(double seconds)
{
    const auto total = static_cast<long long>(std::ceil(std::isfinite(seconds) ? std::max(0.0, seconds) : 0.0));
    const auto hours = total / 3600, minutes = total / 60 % 60, rest = total % 60;
    char text[32];
    if (hours) std::snprintf(text, sizeof text, "%lld:%02lld:%02lld", hours, minutes, rest);
    else std::snprintf(text, sizeof text, "%lld:%02lld", minutes, rest);
    return text;
}
}
