#pragma once

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "UiText.h"

// Pure raid rules for RD01 Gleaming Depths: catalog, stage contract, solo scaling, damage gate,
// health thresholds, bar model and wipe decisions. No engine types.
// Form ids are SeventySix.esm local ids unless a comment says Fallout4.esm.
namespace b21tfa::raid {

namespace forms {
inline constexpr std::uint32_t kMaster = 0x78DA2A;
inline constexpr std::uint32_t kInstanceLocation = 0x770117;
inline constexpr std::uint32_t kInstanceCell = 0x770116;
inline constexpr std::uint32_t kMasterCheckpointAlias = 18;  // CurrentRespawnMarker
inline constexpr std::uint32_t kStalkerBase = 0x788130;
inline constexpr std::uint32_t kPerceptionCondition = 0x00036C;  // Fallout4.esm; Guardian HeatShield limb AV
inline constexpr std::uint32_t kLeftAttackCondition = 0x00036E;  // Fallout4.esm; Enc02 DrillFuelAV
inline constexpr std::uint32_t kEnemyInvulnerabilityPerk = 0x788131;  // Enc04 bosses shielded while held
inline constexpr std::uint32_t kEyebotBase = 0x78BEC2;                // Enc04 alias 47 repair bots
inline constexpr std::uint32_t kRepairFractionGlobal = 0x7AC16B;      // RepairAmountPercentage
inline constexpr std::uint32_t kRepairIntervalGlobal = 0x7AC177;      // RepairTickInterval
inline constexpr float kEyebotLinkRadius = 600;
}

// The one stage table; it must match BACUP's patches and B21_TFA_RaidController.
// Master stages live on 78DA2A; module stages on the module quest. Stand-in and threshold stages
// are in the module catalog below.
struct StageRow {
    std::uint32_t quest;
    std::uint16_t masterStart;
    std::uint16_t masterOwnerComplete;
    std::uint16_t moduleComplete;
    std::uint16_t moduleFail;  // 0 = none
    std::uint16_t moduleReward;
};
inline constexpr std::array kStages{
    StageRow{0x772A47, 175, 200, 9000, 0, 10000},     // Enc01 EN06 Guardian
    StageRow{0x78F7A1, 250, 300, 9000, 9999, 10000},  // Enc02 Drill
    StageRow{0x78B59E, 350, 500, 9000, 0, 10000},     // Enc04 Squad Epsilon
    StageRow{0x788127, 550, 600, 9000, 0, 10000},     // Enc05 Research Lab
    StageRow{0x786D41, 650, 700, 9000, 0, 10000},     // Enc06 Ultracite Terror
};

inline constexpr const StageRow* StageRowFor(std::uint32_t quest)
{
    for (const auto& row : kStages) if (row.quest == quest) return &row;
    return nullptr;
}

inline constexpr std::size_t kMaxBars = 3;  // StatusHUD encounter rows
inline constexpr std::size_t kMaxRewardRows = 64;
inline constexpr int kMaxGrantRolls = 20;

enum class TargetKind : std::uint8_t { Ref, Alias };
struct Target {
    TargetKind kind;
    std::uint32_t id;  // Ref: SeventySix placed ref; Alias: module alias id
};
inline constexpr Target Ref(std::uint32_t id) { return {TargetKind::Ref, id}; }
inline constexpr Target Alias(std::uint32_t id) { return {TargetKind::Alias, id}; }

enum class BarValue : std::uint8_t { Health, ActorValue };
enum class BarLabel : std::uint8_t { Name, WeakPart };
struct BarSpec {
    Target target;
    BarValue value;
    std::uint32_t av;  // Fallout4.esm actor value for BarValue::ActorValue
    float maximum;     // ActorValue scale
    BarLabel label;
    bool friendly;
    std::uint32_t shieldPerk{};  // row reads "(Shielded)" while the actor has this perk
};

enum class Scale : std::uint8_t { None, Guardian, Drill, Squad, Terror, Circuit, Generator };
struct ScaledActor { Target target; Scale scale; };

struct Threshold { float fraction; std::uint16_t stage; };

// Invisible Tales dummy actor standing in for a destructible FO76 STAT (circuits, generators).
// Destroyed = the dummy died: the host ref is disabled (FO76 destruction stage 1) and, when stage
// is non-zero, the module stage is set. Converted modules have no stages for this yet; 0 = none.
struct StandIn { std::uint32_t host; float baseHealth; Scale scale; std::uint16_t stage; };

struct GateSpec {
    Target boss;
    std::uint32_t weakPartAV;       // Fallout4.esm
    std::uint32_t vulnerableKeyword;
    std::uint32_t vulnerableAV;
    std::uint32_t dormantKeyword;
    float explosionRadius;
};

struct ModuleSpec {
    std::uint32_t quest;
    std::string_view name;
    std::span<const BarSpec> bars;
    std::span<const ScaledActor> scaled;
    Target thresholdActor;
    std::span<const Threshold> thresholds;
    std::span<const StandIn> standIns;
    std::optional<GateSpec> gate;
    bool eyebotRepair{};  // Enc04: linked eyebots heal generator stand-ins
};

namespace catalog {
inline constexpr std::array guardianBars{
    BarSpec{Ref(0x770F41), BarValue::Health, 0, 0, BarLabel::Name, false},
    BarSpec{Ref(0x770F41), BarValue::ActorValue, forms::kPerceptionCondition, 100, BarLabel::WeakPart, false}};
inline constexpr std::array guardianScaled{ScaledActor{Ref(0x770F41), Scale::Guardian}};
inline constexpr std::array guardianThresholds{Threshold{0.8F, 200}, Threshold{0.5F, 300}};
inline constexpr std::array guardianStandIns{
    StandIn{0x777907, 5940, Scale::Circuit, 0}, StandIn{0x77792C, 5940, Scale::Circuit, 0},
    StandIn{0x7778BB, 5940, Scale::Circuit, 0}, StandIn{0x77791C, 5940, Scale::Circuit, 0}};

inline constexpr std::array drillBars{
    BarSpec{Ref(0x793860), BarValue::Health, 0, 0, BarLabel::Name, true},
    BarSpec{Ref(0x78F7A9), BarValue::ActorValue, forms::kLeftAttackCondition, 100, BarLabel::Name, true}};
inline constexpr std::array drillScaled{ScaledActor{Ref(0x793860), Scale::Drill}};

inline constexpr std::array squadBars{
    BarSpec{Ref(0x7B2491), BarValue::Health, 0, 0, BarLabel::Name, false, forms::kEnemyInvulnerabilityPerk},
    BarSpec{Ref(0x7B2492), BarValue::Health, 0, 0, BarLabel::Name, false, forms::kEnemyInvulnerabilityPerk},
    BarSpec{Ref(0x7B2490), BarValue::Health, 0, 0, BarLabel::Name, false, forms::kEnemyInvulnerabilityPerk}};
inline constexpr std::array squadScaled{ScaledActor{Ref(0x7B2491), Scale::Squad},
    ScaledActor{Ref(0x7B2492), Scale::Squad}, ScaledActor{Ref(0x7B2490), Scale::Squad}};
inline constexpr std::array squadStandIns{StandIn{0x78B6A6, 2000, Scale::Generator, 0},
    StandIn{0x78B6A2, 2000, Scale::Generator, 0}, StandIn{0x78B6A3, 2000, Scale::Generator, 0}};

inline constexpr std::array labBars{BarSpec{Ref(0x78BEBA), BarValue::Health, 0, 0, BarLabel::Name, false}};

inline constexpr std::array terrorBars{
    BarSpec{Ref(0x7A2530), BarValue::Health, 0, 0, BarLabel::Name, false},
    BarSpec{Alias(36), BarValue::Health, 0, 0, BarLabel::Name, false}};
inline constexpr std::array terrorScaled{ScaledActor{Ref(0x7A2530), Scale::Terror}};
inline constexpr std::array terrorThresholds{Threshold{0.75F, 200}, Threshold{0.5F, 300}, Threshold{0.10F, 400}};

inline constexpr std::array modules{
    ModuleSpec{0x772A47, "Enc01 Guardian", guardianBars, guardianScaled, Ref(0x770F41), guardianThresholds,
        guardianStandIns, GateSpec{Ref(0x770F41), forms::kPerceptionCondition, 0x77B68F, 0x779DB9, 0x77D808, 256}},
    ModuleSpec{0x78F7A1, "Enc02 Drill", drillBars, drillScaled, Ref(0), {}, {}, std::nullopt},
    ModuleSpec{0x78B59E, "Enc04 Squad", squadBars, squadScaled, Ref(0), {}, squadStandIns, std::nullopt, true},
    ModuleSpec{0x788127, "Enc05 Lab", labBars, {}, Ref(0), {}, {}, std::nullopt},
    ModuleSpec{0x786D41, "Enc06 Terror", terrorBars, terrorScaled, Ref(0x7A2530), terrorThresholds, {}, std::nullopt},
};
}

inline constexpr const ModuleSpec* FindModule(std::uint32_t quest)
{
    for (const auto& spec : catalog::modules) if (spec.quest == quest) return &spec;
    return nullptr;
}

// Encounter tuning globals Tales writes at BeginRaid, before any module starts. The ini value 0
// keeps the record value captured at data load.
struct SoloGlobal { std::uint32_t global; std::string_view key; float minimum; float maximum; };
inline constexpr std::array kSoloGlobals{
    SoloGlobal{0x7AC17F, "iDrillFuelNeeded", 1, 50},      // NumFuelToDeposit (15)
    SoloGlobal{0x792886, "iDrillMaxRegular", 1, 30},      // wave cap regular (15)
    SoloGlobal{0x792887, "iDrillMaxSuicider", 1, 20},     // wave cap suicider (5)
    SoloGlobal{0x7AC175, "fDrillWaveTime", 5, 120},       // WaveTime (15 s)
    SoloGlobal{0x7AC16A, "iSquadMaxEyebots", 1, 10},      // MaxEyebots (5)
    SoloGlobal{0x7AC16E, "fSquadEyebotInterval", 5, 300}, // EyebotSpawnInterval (20 s)
};

// Enc01 circuit hits remove these absolute health chunks from the Guardian (shielded,
// vulnerable), so they scale with its solo health.
inline constexpr std::array kGuardianScaledGlobals{0x7AC180u, 0x7AC16Cu};

// The chunks are sized against the Guardian's record health (about 1/16 and 1/8 of it). Its solo
// health follows the level curve instead, so a chunk keeps that share of whatever health it got.
inline float ComponentDamage(float record, float soloHealth, float recordHealth, float fallbackMult)
{
    const auto value = recordHealth > 0 ? record * soloHealth / recordHealth : record * fallbackMult;
    return std::isfinite(value) && value >= 0 ? value : record * fallbackMult;
}

inline float SoloGlobalValue(float record, float configured, const SoloGlobal& row)
{
    return std::isfinite(configured) && configured > 0 ? std::clamp(configured, row.minimum, row.maximum) : record;
}

// Tales ini [Raids]. Defaults are tuned for one player.
struct Settings {
    bool enabled{true};
    bool wipeRecovery{true};
    float xpScale{0.25F};
    float guardianHealthMult{0.25F};
    float guardianShieldDamageMult{1.0F};
    float circuitHealthMult{0.35F};
    float drillHealthMult{1.0F};
    float squadHealthMult{0.10F};
    float generatorHealthMult{1.0F};
    float terrorHealthMult{0.10F};
    bool capStalkerDamage{true};
    float stalkerDamageCap{0.6F};
    std::array<float, kSoloGlobals.size()> soloGlobals{8, 6, 2, 20, 2, 30};  // solo defaults; 0 = record value
};

inline float ClampSetting(float value, float low, float high, float fallback)
{
    return std::isfinite(value) ? std::clamp(value, low, high) : fallback;
}

inline Settings Clamp(Settings raw)
{
    const Settings base;
    raw.xpScale = ClampSetting(raw.xpScale, 0, 10, base.xpScale);
    raw.guardianHealthMult = ClampSetting(raw.guardianHealthMult, 0.01F, 10, base.guardianHealthMult);
    raw.guardianShieldDamageMult = ClampSetting(raw.guardianShieldDamageMult, 0.01F, 10, base.guardianShieldDamageMult);
    raw.circuitHealthMult = ClampSetting(raw.circuitHealthMult, 0.01F, 10, base.circuitHealthMult);
    raw.drillHealthMult = ClampSetting(raw.drillHealthMult, 0.01F, 10, base.drillHealthMult);
    raw.squadHealthMult = ClampSetting(raw.squadHealthMult, 0.01F, 10, base.squadHealthMult);
    raw.generatorHealthMult = ClampSetting(raw.generatorHealthMult, 0.01F, 10, base.generatorHealthMult);
    raw.terrorHealthMult = ClampSetting(raw.terrorHealthMult, 0.01F, 10, base.terrorHealthMult);
    raw.stalkerDamageCap = ClampSetting(raw.stalkerDamageCap, 0.05F, 1, base.stalkerDamageCap);
    return raw;
}

inline float Multiplier(const Settings& settings, Scale scale)
{
    switch (scale) {
    case Scale::Guardian: return settings.guardianHealthMult;
    case Scale::Drill: return settings.drillHealthMult;
    case Scale::Squad: return settings.squadHealthMult;
    case Scale::Terror: return settings.terrorHealthMult;
    case Scale::Circuit: return settings.circuitHealthMult;
    case Scale::Generator: return settings.generatorHealthMult;
    case Scale::None: break;
    }
    return 1.0F;
}

inline float ScaledHealth(float base, float mult)
{
    const auto value = base * mult;
    return std::isfinite(value) ? std::max(1.0F, value) : 1.0F;
}

inline bool SameKey(std::string_view a, std::string_view b)
{
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
        return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
    });
}

// Read-only view of the [Raids] keys for the Papyrus controller. The b/f type prefix is optional.
inline std::optional<float> SettingByName(const Settings& s, std::string_view key)
{
    const std::array<std::pair<std::string_view, float>, 12> rows{{
        {"bEnabled", s.enabled ? 1.0F : 0.0F}, {"bWipeRecovery", s.wipeRecovery ? 1.0F : 0.0F},
        {"fXPScale", s.xpScale}, {"fGuardianHealthMult", s.guardianHealthMult},
        {"fGuardianShieldDamageMult", s.guardianShieldDamageMult}, {"fCircuitHealthMult", s.circuitHealthMult},
        {"fDrillHealthMult", s.drillHealthMult}, {"fSquadHealthMult", s.squadHealthMult},
        {"fGeneratorHealthMult", s.generatorHealthMult}, {"fTerrorHealthMult", s.terrorHealthMult},
        {"bCapStalkerDamage", s.capStalkerDamage ? 1.0F : 0.0F}, {"fStalkerDamageCap", s.stalkerDamageCap}}};
    for (const auto& [name, value] : rows)
        if (SameKey(name, key) || SameKey(name.substr(1), key)) return value;
    for (std::size_t i = 0; i < kSoloGlobals.size(); ++i)
        if (SameKey(kSoloGlobals[i].key, key) || SameKey(kSoloGlobals[i].key.substr(1), key)) return s.soloGlobals[i];
    return std::nullopt;
}

inline std::string BarName(std::string_view name, bool shielded)
{
    return shielded ? i18n::Format("{} (Shielded)", name) : std::string{name};
}

inline bool RepairDue(float elapsedSeconds, float interval)
{
    return std::isfinite(interval) && interval > 0 && elapsedSeconds >= interval;
}

inline float RepairAmount(float fraction, float maxHealth, int eyebots)
{
    if (!std::isfinite(fraction) || !(maxHealth > 0) || eyebots <= 0) return 0;
    return std::clamp(fraction, 0.0F, 1.0F) * maxHealth * static_cast<float>(eyebots);
}

inline std::optional<float> HealthFraction(float current, float maximum)
{
    if (!std::isfinite(current) || !std::isfinite(maximum) || maximum <= 0) return std::nullopt;
    return std::clamp(current / maximum, 0.0F, 1.0F);
}

// Every not-yet-done threshold at or above the current fraction, highest first.
inline std::vector<std::uint16_t> CrossedStages(float fraction, std::span<const Threshold> rows, std::span<const bool> done)
{
    std::vector<std::uint16_t> stages;
    if (!std::isfinite(fraction) || fraction < 0) return stages;
    for (std::size_t i = 0; i < rows.size(); ++i)
        if (fraction <= rows[i].fraction && !(i < done.size() && done[i])) stages.push_back(rows[i].stage);
    return stages;
}

struct BarSample { bool present; bool dead; float current; float maximum; };

inline std::optional<float> BarFraction(BarValue value, float scale, const BarSample& sample)
{
    if (!sample.present || sample.dead) return std::nullopt;
    if (value == BarValue::Health) return HealthFraction(sample.current, sample.maximum);
    return HealthFraction(sample.current, scale);
}

enum class GateState : std::uint8_t { Dormant, Shielded, Vulnerable };

inline GateState ResolveGateState(bool dormantKeyword, bool vulnerableKeyword, float vulnerableAV)
{
    if (dormantKeyword) return GateState::Dormant;
    return vulnerableKeyword || (std::isfinite(vulnerableAV) && vulnerableAV > 0) ? GateState::Vulnerable : GateState::Shielded;
}

// DoHitMe's explosion limb path: condition = damage / (maxHealth * part% / 100) * 100.
inline float LimbConditionDamage(float damage, float maxHealth, float partPercent)
{
    if (!(damage > 0) || !(maxHealth > 0) || !(partPercent > 0)) return 0;
    const auto value = damage / (maxHealth * partPercent / 100) * 100;
    return std::isfinite(value) ? value : 0;
}

struct HitIn {
    GateState state;
    bool weakPartHit;
    bool explosion;
    bool explosionNearWeakPart;
    float healthDamage;
    float limbDamage;  // HitData::targetedLimbDamage, limb condition units
    float shieldMult;
    float maxHealth;
    float weakPartPercent;
};
struct HitOut {
    bool changed;
    float healthDamage;
    float limbDamage;
    bool zeroTotals;
    float manualShieldDamage;  // applied by the adapter as a condition damage on the weak-part AV
};

inline HitOut Gate(const HitIn& hit)
{
    if (hit.state == GateState::Vulnerable) return {false, hit.healthDamage, hit.limbDamage, false, 0};
    HitOut out{true, 0, 0, true, 0};
    if (hit.state == GateState::Dormant) return out;
    if (hit.explosion) {
        // Explosion limb damage is derived from healthDamage inside DoHitMe, so the shield share is
        // applied by hand and the engine sees a zero-damage hit.
        if (hit.explosionNearWeakPart)
            out.manualShieldDamage = LimbConditionDamage(hit.healthDamage, hit.maxHealth, hit.weakPartPercent) * hit.shieldMult;
        return out;
    }
    if (hit.weakPartHit) {
        const auto limb = hit.limbDamage > 0 ? hit.limbDamage
                                             : LimbConditionDamage(hit.healthDamage, hit.maxHealth, hit.weakPartPercent);
        out.limbDamage = std::isfinite(limb * hit.shieldMult) ? std::max(0.0F, limb * hit.shieldMult) : 0;
    }
    return out;
}

inline float CapStalkerDamage(float damage, float playerMaxHealth, float cap)
{
    if (!(playerMaxHealth > 0) || !std::isfinite(damage)) return damage;
    return std::min(damage, playerMaxHealth * cap);
}

struct DeathContext { bool enabled; bool raidActive; bool insideInstance; bool recovering; bool destinationKnown; };
enum class DeathAction : std::uint8_t { Vanilla, Absorb, Recover };

inline DeathAction DecideDeath(const DeathContext& death)
{
    if (!death.enabled || !death.raidActive || !death.insideInstance) return DeathAction::Vanilla;
    if (death.recovering) return DeathAction::Absorb;
    return death.destinationKnown ? DeathAction::Recover : DeathAction::Vanilla;
}

enum class CheckpointSource : std::uint8_t { None, Explicit, MasterAlias, Arrival };
inline CheckpointSource PickCheckpoint(bool explicitValid, bool masterAliasValid, bool arrivalValid)
{
    if (explicitValid) return CheckpointSource::Explicit;
    if (masterAliasValid) return CheckpointSource::MasterAlias;
    return arrivalValid ? CheckpointSource::Arrival : CheckpointSource::None;
}

struct StandInState { bool hostEnabled; bool dummyExists; bool dummyDead; bool deathHandled; };
enum class StandInAction : std::uint8_t { None, Spawn, Destroyed, Respawn };

inline StandInAction DecideStandIn(const StandInState& s)
{
    if (!s.dummyExists) return s.hostEnabled ? StandInAction::Spawn : StandInAction::None;
    if (!s.dummyDead) return StandInAction::None;
    if (!s.deathHandled) return StandInAction::Destroyed;
    return s.hostEnabled ? StandInAction::Respawn : StandInAction::None;
}

inline bool ValidRewards(std::size_t titleLength, std::size_t items, std::size_t counts, std::int32_t xp,
    std::int32_t caps, std::int32_t scrip)
{
    return titleLength > 0 && titleLength <= 128 && items == counts && items <= kMaxRewardRows && xp >= 0 &&
        caps >= 0 && scrip >= 0;
}

inline int ClampGrantCount(int count) { return count <= 0 ? 0 : std::min(count, kMaxGrantRolls); }
}
