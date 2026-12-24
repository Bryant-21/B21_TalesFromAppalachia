#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <nlohmann/json.hpp>
#include <numbers>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>
#include <vector>

namespace b21tfa::infestations {
inline constexpr std::uint32_t kContractVersion = 1;
inline constexpr std::uint32_t kJournalVersion = 1;
inline constexpr std::size_t kRewardLedgerLimit = 256;

// Completed holds every ended site, whatever the outcome, until the player has left.
enum class Phase : std::uint32_t { Searching, Engaged, BossActive, Completed, Restoring, Done };

// Values 0-3 match HTO_MasterScript's Completion_* constants; the others are Tales-only.
enum class Outcome : std::uint32_t {
    Timeout = 0, BossDefeated = 1, BossFailedToSpawn = 2, EnemiesFailedToSpawn = 3,
    None = 100, Blocked = 101
};

struct Point { float x{}, y{}, z{}; };

struct SiteDef {
    std::uint32_t location{}, region{}, world{};
    Point center;
};

struct Tuning {
    double expireHours{100}, rotationHours{12}, cooldownHours{72};
    float searchRadius{35000}, discoverRadius{6000};
    float bossKillFraction{0.8F}, remainingFraction{0.5F};
    std::uint32_t maxConcurrent{2}, bossAttempts{3};
};

struct Change {
    std::uint32_t original{}, replacement{};
    bool initiallyDisabled{}, died{}, restored{};
};

struct Instance {
    std::uint32_t serial{}, location{}, region{}, faction{};
    Phase phase{Phase::Searching};
    Outcome outcome{Outcome::None};
    double started{}, expires{};
    Point fog;
    bool discovered{}, remainingShown{}, rewardGranted{};
    std::vector<Change> mobs;
    std::optional<Change> bossSlot;
    std::uint32_t boss{}, bossAttempts{};

    [[nodiscard]] std::uint32_t Killed() const
    {
        return static_cast<std::uint32_t>(std::ranges::count_if(mobs, &Change::died));
    }
    [[nodiscard]] bool Live() const
    {
        return phase == Phase::Searching || phase == Phase::Engaged || phase == Phase::BossActive;
    }
};

inline std::uint64_t Mix(std::uint64_t value)
{
    value += 0x9E3779B97F4A7C15ULL;
    value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ULL;
    value = (value ^ (value >> 27)) * 0x94D049BB133111EBULL;
    return value ^ (value >> 31);
}

inline double Unit(std::uint64_t value) { return static_cast<double>(Mix(value) >> 11) * 0x1.0p-53; }

// The fog is centred away from the site so the circle narrows the search without revealing it.
inline Point FogCenter(const Point& site, float radius, std::uint64_t seed)
{
    const double angle = Unit(seed) * 2 * std::numbers::pi;
    const double distance = std::sqrt(Unit(seed + 1)) * radius * 0.6;
    return {static_cast<float>(site.x + std::cos(angle) * distance),
        static_cast<float>(site.y + std::sin(angle) * distance), site.z};
}

inline float PlanarDistance(const Point& a, const Point& b) { return std::hypot(a.x - b.x, a.y - b.y); }

struct State {
    std::uint32_t nextSerial{1};
    double lastRotation{-std::numeric_limits<double>::infinity()};
    std::vector<Instance> active;
    std::map<std::uint32_t, double> cooldown;
    std::vector<std::uint32_t> rewarded;

    Instance* Find(std::uint32_t location)
    {
        const auto found = std::ranges::find(active, location, &Instance::location);
        return found == active.end() ? nullptr : &*found;
    }

    [[nodiscard]] bool Eligible(const SiteDef& site, bool blocked, bool regionEnabled, double now) const
    {
        if (blocked || !regionEnabled || !site.location || !std::isfinite(site.center.x) || !std::isfinite(site.center.y))
            return false;
        if (const auto found = cooldown.find(site.location); found != cooldown.end() && now < found->second) return false;
        // A restoring site waits for its temporary references to load again; it must not hold its region.
        return std::ranges::none_of(active, [&site](const Instance& live) {
            return live.location == site.location || (live.region == site.region && live.phase < Phase::Restoring);
        });
    }

    [[nodiscard]] std::size_t Occupied() const
    {
        return static_cast<std::size_t>(std::ranges::count_if(active, [](const Instance& live) { return live.phase < Phase::Restoring; }));
    }

    // One draw per rotation window; the seed makes every choice reproducible offline.
    std::optional<std::size_t> Rotate(std::span<const SiteDef> sites, std::span<const bool> blocked,
        std::span<const bool> regionEnabled, std::uint32_t factions, const Tuning& tuning, double now, std::uint64_t seed)
    {
        if (!factions || blocked.size() != sites.size() || regionEnabled.size() != sites.size() ||
            Occupied() >= tuning.maxConcurrent || active.size() >= 16 || now < lastRotation + tuning.rotationHours ||
            nextSerial == UINT32_MAX)
            return std::nullopt;
        std::vector<std::size_t> candidates;
        for (std::size_t i = 0; i < sites.size(); ++i)
            if (Eligible(sites[i], blocked[i], regionEnabled[i], now)) candidates.push_back(i);
        lastRotation = now;
        if (candidates.empty()) return std::nullopt;
        const auto draw = Mix(seed ^ (static_cast<std::uint64_t>(nextSerial) << 32));
        const auto index = candidates[draw % candidates.size()];
        const auto& site = sites[index];
        Instance created;
        created.serial = nextSerial++;
        created.location = site.location;
        created.region = site.region;
        created.faction = static_cast<std::uint32_t>(Mix(draw) % factions);
        created.started = now;
        created.expires = now + tuning.expireHours;
        created.fog = FogCenter(site.center, tuning.searchRadius, draw);
        active.push_back(std::move(created));
        return index;
    }

    bool ClaimReward(Instance& instance)
    {
        if (instance.phase != Phase::Completed || instance.outcome != Outcome::BossDefeated || instance.rewardGranted ||
            std::ranges::find(rewarded, instance.serial) != rewarded.end()) return false;
        instance.rewardGranted = true;
        rewarded.push_back(instance.serial);
        if (rewarded.size() > kRewardLedgerLimit) rewarded.erase(rewarded.begin());
        return true;
    }

    // Removes Done instances and starts their location's cooldown.
    std::vector<std::uint32_t> Retire(const Tuning& tuning, double now)
    {
        std::vector<std::uint32_t> retired;
        std::erase_if(active, [&](const Instance& instance) {
            if (instance.phase != Phase::Done) return false;
            cooldown[instance.location] = now + tuning.cooldownHours;
            retired.push_back(instance.location);
            return true;
        });
        return retired;
    }
};

inline bool Discover(Instance& instance, const Point& player, const Point& site, const Tuning& tuning)
{
    if (instance.discovered || !instance.Live() || PlanarDistance(player, site) > tuning.discoverRadius) return false;
    instance.discovered = true;
    return true;
}

inline void Finish(Instance& instance, Outcome outcome)
{
    if (!instance.Live()) return;
    instance.outcome = outcome;
    instance.phase = Phase::Completed;
}

inline bool Engage(Instance& instance, std::vector<Change> mobs, std::optional<Change> bossSlot)
{
    if (instance.phase != Phase::Searching) return false;
    std::erase_if(mobs, [](const Change& change) { return !change.original || !change.replacement; });
    instance.mobs = std::move(mobs);
    instance.bossSlot = bossSlot;
    if (instance.mobs.empty()) {
        Finish(instance, Outcome::EnemiesFailedToSpawn);
        return false;
    }
    instance.phase = Phase::Engaged;
    return true;
}

inline bool MarkKilled(Instance& instance, std::uint32_t replacement)
{
    if (instance.phase != Phase::Engaged && instance.phase != Phase::BossActive) return false;
    const auto found = std::ranges::find(instance.mobs, replacement, &Change::replacement);
    if (found == instance.mobs.end() || found->died) return false;
    found->died = true;
    return true;
}

inline std::uint32_t KillsNeeded(std::uint32_t total, float fraction)
{
    return static_cast<std::uint32_t>(std::ceil(static_cast<double>(total) * std::clamp(fraction, 0.0F, 1.0F) - 1e-6));
}

inline bool ShowRemaining(Instance& instance, const Tuning& tuning)
{
    if (instance.remainingShown || instance.phase != Phase::Engaged ||
        instance.Killed() < KillsNeeded(static_cast<std::uint32_t>(instance.mobs.size()), tuning.remainingFraction)) return false;
    instance.remainingShown = true;
    return true;
}

inline bool WantsBoss(const Instance& instance, const Tuning& tuning)
{
    return instance.phase == Phase::Engaged && !instance.boss && instance.bossAttempts < tuning.bossAttempts &&
        instance.Killed() >= KillsNeeded(static_cast<std::uint32_t>(instance.mobs.size()), tuning.bossKillFraction);
}

inline bool BossSpawned(Instance& instance, std::uint32_t boss, const Tuning& tuning)
{
    if (!WantsBoss(instance, tuning) || !boss) return false;
    ++instance.bossAttempts;
    instance.boss = boss;
    instance.phase = Phase::BossActive;
    return true;
}

inline void BossSpawnFailed(Instance& instance, const Tuning& tuning)
{
    if (!WantsBoss(instance, tuning)) return;
    if (++instance.bossAttempts >= tuning.bossAttempts) Finish(instance, Outcome::BossFailedToSpawn);
}

// The boss vanished without a death event, e.g. deleted by another system.
inline void BossLost(Instance& instance, const Tuning& tuning)
{
    if (instance.phase != Phase::BossActive) return;
    instance.boss = 0;
    instance.phase = Phase::Engaged;
    if (instance.bossAttempts >= tuning.bossAttempts) Finish(instance, Outcome::BossFailedToSpawn);
}

inline bool BossKilled(Instance& instance, std::uint32_t actor)
{
    if (instance.phase != Phase::BossActive || !actor || actor != instance.boss) return false;
    Finish(instance, Outcome::BossDefeated);
    return true;
}

inline bool Expire(Instance& instance, double now)
{
    if (!instance.Live() || now < instance.expires) return false;
    Finish(instance, Outcome::Timeout);
    return true;
}

inline bool Block(Instance& instance)
{
    if (instance.phase != Phase::Searching) return false;
    Finish(instance, Outcome::Blocked);
    return true;
}

// Replacements vanish only after the player has left, so bodies and the boss drop are not yanked mid-loot.
// Originals are re-enabled later, whenever their temporary references load again.
inline bool BeginRestore(Instance& instance, bool playerNear)
{
    if (instance.phase == Phase::Completed && !playerNear &&
        (instance.outcome != Outcome::BossDefeated || instance.rewardGranted)) instance.phase = Phase::Restoring;
    return instance.phase == Phase::Restoring;
}

inline bool FinishRestore(Instance& instance)
{
    if (instance.phase != Phase::Restoring) return false;
    const bool bossDone = !instance.bossSlot || instance.bossSlot->restored;
    if (!bossDone || !std::ranges::all_of(instance.mobs, &Change::restored)) return false;
    instance.phase = Phase::Done;
    return true;
}

struct Projection {
    enum class Mode { None, Survey, Frame } mode{Mode::None};
    double centerX{}, centerY{}, maxRange{}, mapPx{};
    double nwCellX{}, nwCellY{}, seCellX{}, seCellY{}, x0{}, y0{}, x1{}, y1{};

    [[nodiscard]] std::optional<std::pair<double, double>> Pixel(double x, double y) const
    {
        if (mode == Mode::Survey && maxRange > 0 && mapPx > 0)
            return std::pair{(x - centerX) * mapPx / maxRange + mapPx / 2, (centerY - y) * mapPx / maxRange + mapPx / 2};
        if (mode == Mode::Frame) {
            const double width = (seCellX + 1 - nwCellX) * 4096, height = (nwCellY + 1 - seCellY) * 4096;
            if (width <= 0 || height <= 0) return std::nullopt;
            return std::pair{x0 + (x - nwCellX * 4096) * (x1 - x0) / width,
                y0 + ((nwCellY + 1) * 4096 - y) * (y1 - y0) / height};
        }
        return std::nullopt;
    }

    [[nodiscard]] std::optional<double> Radius(double x, double y, double radius) const
    {
        const auto center = Pixel(x, y), edge = Pixel(x + radius, y);
        if (!center || !edge) return std::nullopt;
        return std::abs(edge->first - center->first);
    }
};

inline Projection ParseProjection(const nlohmann::json& calibration)
{
    Projection result;
    if (!calibration.is_object()) return result;
    const auto number = [&calibration](const char* key) {
        const auto found = calibration.find(key);
        return found != calibration.end() && found->is_number() ? found->get<double>() : std::numeric_limits<double>::quiet_NaN();
    };
    const auto mode = calibration.value("mode", "");
    if (mode == "survey") {
        result = {Projection::Mode::Survey, number("centerX"), number("centerY"), number("maxRange"), number("mapPx")};
    } else if (mode == "frame") {
        result.mode = Projection::Mode::Frame;
        result.nwCellX = number("nwCellX"); result.nwCellY = number("nwCellY");
        result.seCellX = number("seCellX"); result.seCellY = number("seCellY");
        result.x0 = number("x0"); result.y0 = number("y0"); result.x1 = number("x1"); result.y1 = number("y1");
    }
    const auto finite = [](double value) { return std::isfinite(value); };
    const bool valid = result.mode == Projection::Mode::Survey ?
        finite(result.centerX) && finite(result.centerY) && finite(result.maxRange) && finite(result.mapPx) :
        finite(result.nwCellX) && finite(result.nwCellY) && finite(result.seCellX) && finite(result.seCellY) &&
            finite(result.x0) && finite(result.y0) && finite(result.x1) && finite(result.y1);
    if (!valid) result.mode = Projection::Mode::None;
    return result;
}

// Journal form IDs pass through `resolve` so a changed load order remaps them; zero drops the reference.
template <class Resolve>
inline std::uint32_t Remap(Resolve&& resolve, const nlohmann::json& value)
{
    const auto id = value.get<std::uint32_t>();
    return id ? resolve(id) : 0;
}

inline nlohmann::json EncodeChange(const Change& change)
{
    return nlohmann::json::array({change.original, change.replacement, change.initiallyDisabled, change.died, change.restored});
}

template <class Resolve>
inline Change DecodeChange(const nlohmann::json& row, Resolve&& resolve)
{
    if (!row.is_array() || row.size() != 5) throw std::runtime_error("invalid infestation change");
    return {Remap(resolve, row.at(0)), Remap(resolve, row.at(1)), row.at(2).get<bool>(), row.at(3).get<bool>(), row.at(4).get<bool>()};
}

inline nlohmann::json Encode(const State& state)
{
    auto instances = nlohmann::json::array();
    for (const auto& instance : state.active) {
        auto mobs = nlohmann::json::array();
        for (const auto& change : instance.mobs) mobs.push_back(EncodeChange(change));
        instances.push_back({{"serial", instance.serial}, {"location", instance.location}, {"region", instance.region},
            {"faction", instance.faction}, {"phase", static_cast<std::uint32_t>(instance.phase)},
            {"outcome", static_cast<std::uint32_t>(instance.outcome)}, {"started", instance.started},
            {"expires", instance.expires}, {"fog", {instance.fog.x, instance.fog.y, instance.fog.z}},
            {"discovered", instance.discovered}, {"remaining", instance.remainingShown},
            {"reward", instance.rewardGranted}, {"mobs", mobs},
            {"bossSlot", instance.bossSlot ? EncodeChange(*instance.bossSlot) : nlohmann::json()},
            {"boss", instance.boss}, {"bossAttempts", instance.bossAttempts}});
    }
    auto cooldown = nlohmann::json::array();
    for (const auto& [location, until] : state.cooldown) cooldown.push_back({location, until});
    return {{"version", kJournalVersion}, {"next", state.nextSerial},
        {"lastRotation", std::isfinite(state.lastRotation) ? nlohmann::json(state.lastRotation) : nlohmann::json()},
        {"active", instances}, {"cooldown", cooldown}, {"rewarded", state.rewarded}};
}

// Catalog location/region/faction values are plugin-local IDs; only live references are remapped.
template <class Resolve>
inline State Decode(const nlohmann::json& data, Resolve&& resolve)
{
    if (!data.is_object() || data.value("version", 0U) != kJournalVersion) throw std::runtime_error("unsupported infestation journal");
    State result;
    result.nextSerial = data.at("next").get<std::uint32_t>();
    if (const auto& last = data.at("lastRotation"); last.is_number()) result.lastRotation = last.get<double>();
    const auto& rows = data.at("active");
    if (!rows.is_array() || rows.size() > 16) throw std::runtime_error("invalid infestation instances");
    std::set<std::uint32_t> serials;
    for (const auto& row : rows) {
        Instance instance;
        instance.serial = row.at("serial");
        instance.location = row.at("location");
        instance.region = row.at("region");
        instance.faction = row.at("faction");
        const auto phase = row.at("phase").get<std::uint32_t>();
        const auto outcome = row.at("outcome").get<std::uint32_t>();
        if (phase > static_cast<std::uint32_t>(Phase::Done) || (outcome > 3 && outcome != 100 && outcome != 101) ||
            !instance.serial || instance.serial >= result.nextSerial || !serials.insert(instance.serial).second)
            throw std::runtime_error("invalid infestation instance");
        instance.phase = static_cast<Phase>(phase);
        instance.outcome = static_cast<Outcome>(outcome);
        instance.started = row.at("started");
        instance.expires = row.at("expires");
        const auto& fog = row.at("fog");
        instance.fog = {fog.at(0), fog.at(1), fog.at(2)};
        instance.discovered = row.at("discovered");
        instance.remainingShown = row.at("remaining");
        instance.rewardGranted = row.at("reward");
        const auto& mobs = row.at("mobs");
        if (!mobs.is_array() || mobs.size() > 128) throw std::runtime_error("invalid infestation population");
        for (const auto& mob : mobs) instance.mobs.push_back(DecodeChange(mob, resolve));
        if (const auto& slot = row.at("bossSlot"); !slot.is_null()) instance.bossSlot = DecodeChange(slot, resolve);
        instance.boss = Remap(resolve, row.at("boss"));
        instance.bossAttempts = row.at("bossAttempts");
        // A boss that no longer resolves cannot be completed; let the live controller decide.
        if (instance.phase == Phase::BossActive && !instance.boss) instance.phase = Phase::Engaged;
        if (!std::isfinite(instance.started) || !std::isfinite(instance.expires) || !std::isfinite(instance.fog.x) ||
            !std::isfinite(instance.fog.y)) throw std::runtime_error("nonfinite infestation instance");
        result.active.push_back(std::move(instance));
    }
    for (const auto& row : data.at("cooldown")) result.cooldown[row.at(0).get<std::uint32_t>()] = row.at(1).get<double>();
    result.rewarded = data.at("rewarded").get<std::vector<std::uint32_t>>();
    for (const auto& instance : result.active)
        if (instance.rewardGranted && std::ranges::find(result.rewarded, instance.serial) == result.rewarded.end())
            result.rewarded.push_back(instance.serial);
    return result;
}
}
