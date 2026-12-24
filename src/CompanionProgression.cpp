#include "pch.h"
#include "CompanionProgression.h"
#include "CompanionProgressionState.h"
#include "FormLookup.h"
#include "TalesSettings.h"
#include "PerkCards.h"
#include "ScaleformTranslations.h"
#include "Teams.h"

#include <atomic>
#include <chrono>
#include <mutex>

namespace b21tfa::companionprogression {
namespace {
using Json = nlohmann::json;
using Clock = std::chrono::steady_clock;
std::mutex mutex;
Book book;
std::map<std::uint32_t, Clock::time_point> levelUps;
Json snapshot{{"enabled", false}, {"companions", Json::array()}};
std::atomic_bool enabled{}, loaded{};
std::atomic_uint64_t generation{};
std::atomic_int xpPercent{50};
bool validSave{true};
Clock::time_point settingsDue;
std::vector<std::pair<unsigned, std::string>> preserved;

std::array<RE::ActorValueInfo*, StatCount> Values()
{
    const auto* values = RE::ActorValue::GetSingleton();
    return values ? std::array{values->health, values->attackDamageMult, values->damageResistance,
        values->energyResistance, values->carryWeight} : std::array<RE::ActorValueInfo*, StatCount>{};
}

void ReadSettings()
{
    const auto now = Clock::now();
    if (now < settingsDue) return;
    const auto ini = settings::Load();
    const bool next = validSave && ini.GetBool("Companions", "bCompanionProgression", false);
    if (next != enabled) {
        std::lock_guard lock(mutex);
        levelUps.clear();
    }
    enabled = next;
    xpPercent = std::clamp(static_cast<int>(ini.GetInt("Companions", "iCompanionXPPercent", 50)), 0, 100);
    settingsDue = now + std::chrono::seconds(1);
}

void Reconcile(RE::Actor& actor, Progress& progress, bool active)
{
    const auto desired = active ? Bonuses(Level(progress.xp)) : Modifiers{};
    const auto delta = Difference(desired, progress.applied);
    const auto values = Values();
    for (unsigned i = 0; i < StatCount; ++i)
        if (values[i] && delta[i] != 0) {
            float damageDelta = 0;
            if (i == Health) {
                if (actor.IsDead(false) || actor.lifeState == static_cast<unsigned>(RE::ACTOR_LIFE_STATE::kBleedout)) continue;
                const auto current = actor.GetActorValue(*values[i]);
                const auto maximum = current - actor.GetModifier(RE::ACTOR_VALUE_MODIFIER::kDamage, *values[i]);
                damageDelta = HealthDamageDelta(current, maximum, delta[i]);
                // Heal the damage pool before shrinking maximum HP so removal cannot briefly kill a wounded companion.
                if (damageDelta > 0) actor.ModActorValue(RE::ACTOR_VALUE_MODIFIER::kDamage, *values[i], damageDelta);
            }
            actor.ModActorValue(RE::ACTOR_VALUE_MODIFIER::kTemporary, *values[i], delta[i]);
            if (damageDelta < 0) actor.ModActorValue(RE::ACTOR_VALUE_MODIFIER::kDamage, *values[i], damageDelta);
            progress.applied[i] = desired[i];
        }
}

bool Eligible(RE::Actor& actor, RE::PlayerCharacter& player)
{
    const auto* values = RE::ActorValue::GetSingleton();
    const auto* cell = actor.GetParentCell();
    const auto* playerCell = player.GetParentCell();
    const bool sameSpace = cell && playerCell && (cell == playerCell ||
        (!cell->IsInterior() && !playerCell->IsInterior() && cell->worldSpace == playerCell->worldSpace));
    const auto difference = actor.GetPosition() - player.GetPosition();
    return CanEarn({Enabled(), true, actor.Get3D() != nullptr, actor.IsDead(false), actor.IsDisabled(),
        values && values->waitingForPlayer && actor.GetActorValue(*values->waitingForPlayer) > 0,
        sameSpace, difference.Dot(difference)});
}

Json Labels()
{
    Json labels = Json::object();
    for (const auto name : {"Title", "Empty", "Level", "XP", "HP", "Bonuses", "Perks", "Shared", "Max", "Select", "Affinity", "NotTracked"})
        labels[name] = translations::Translate(std::string{"$B21_TFA_Companion"} + name);
    return labels;
}

Json Affinity(RE::Actor& actor, RE::ActorValueInfo* value)
{
    using namespace RE::BSScript;
    auto* game = RE::GameVM::GetSingleton();
    const auto vm = game ? game->GetVM() : nullptr;
    if (!value || !vm) return nullptr;
    auto& handles = vm->GetObjectHandlePolicy();
    const auto handle = handles.GetHandleForObject(GetVMTypeID<RE::Actor>(), &actor);
    RE::BSTSmartPointer<Object> script;
    if (handle == handles.EmptyHandle() ||
        !vm->FindBoundObject(handle, "CompanionActorScript", false, script, false) ||
        !script || !script->IsInitialized()) return nullptr;
    // Ada also has CompanionActorScript, but no affinity setup. Zero affinity alone cannot distinguish her from a neutral companion.
    const auto* starting = script->GetProperty("StartingThreshold");
    const auto* minimum = script->GetProperty("MinAffinity");
    const auto* maximum = script->GetProperty("MaxAffinity");
    if (!starting || !starting->is<Object>() || !get<Object>(*starting) ||
        !minimum || !minimum->is<float>() || !maximum || !maximum->is<float>()) return nullptr;
    const auto current = actor.GetActorValue(*value);
    const auto low = get<float>(*minimum), high = get<float>(*maximum);
    if (!std::isfinite(current) || !std::isfinite(low) || !std::isfinite(high) || high <= low) return nullptr;
    return {{"value", current}, {"min", low}, {"max", high}};
}

void Publish(const std::vector<teams::Member>& members)
{
    Book progress;
    {
        std::lock_guard lock(mutex);
        progress = book;
    }
    Json frame{{"enabled", Enabled()}, {"companions", Json::array()}, {"labels", Labels()}};
    const auto* values = RE::ActorValue::GetSingleton();
    auto* affinity = Enabled() ? forms::LookupForm<RE::ActorValueInfo>(0x0A1B80, "Fallout4.esm") : nullptr;
    if (frame["enabled"] == true)
        for (const auto& member : members) {
            auto* actor = RE::TESForm::GetFormByID<RE::Actor>(member.formID);
            if (!actor) continue;
            const auto level = Level(progress[member.formID].xp);
            const auto bonus = Bonuses(level);
            const auto hp = values && values->health ? actor->GetActorValue(*values->health) : 0;
            const auto maxHP = values && values->health ? hp - actor->GetModifier(RE::ACTOR_VALUE_MODIFIER::kDamage, *values->health) : 0;
            auto perks = Json::array();
            for (const auto& perk : kMilestones)
                perks.push_back({{"level", perk.level}, {"name", translations::Translate(perk.key)}, {"unlocked", level >= perk.level}});
            const auto* name = actor->GetDisplayFullName();
            frame["companions"].push_back({{"id", member.formID}, {"name", name ? name : ""}, {"level", level},
                {"xp", progress[member.formID].xp}, {"xpStart", Threshold(level)}, {"xpNext", Threshold(level + 1)},
                {"hp", std::isfinite(hp) ? std::max(0.0F, hp) : 0}, {"maxHP", std::isfinite(maxHP) ? std::max(0.0F, maxHP) : 0},
                {"healthBonus", bonus[Health]}, {"damageBonus", bonus[Damage]}, {"resistanceBonus", bonus[Resistance]},
                {"energyBonus", bonus[EnergyResistance]}, {"carryBonus", bonus[Carry]}, {"perks", perks},
                {"shared", perkcards::SharedCompanionCard(member.formID)}, {"affinity", Affinity(*actor, affinity)}});
        }
    std::lock_guard lock(mutex);
    snapshot = std::move(frame);
}
}

bool Enabled() { return loaded && enabled; }

unsigned ActorLevel(std::uint32_t actor)
{
    std::lock_guard lock(mutex);
    const auto found = book.find(actor);
    return found == book.end() ? 1 : Level(found->second.xp);
}

HUDState HUDProgress(std::uint32_t actor)
{
    if (!Enabled()) return {};
    std::lock_guard lock(mutex);
    const auto progress = book.find(actor);
    HUDState state{progress == book.end() ? 1U : Level(progress->second.xp)};
    if (const auto pulse = levelUps.find(actor); pulse != levelUps.end()) {
        const auto phase = std::chrono::duration<float>(Clock::now() - pulse->second).count() / 1.6F;
        if (phase >= 0 && phase < 1) state.levelUp = phase;
    }
    return state;
}

void Refresh()
{
    if (!loaded) return;
    ReadSettings();
    const auto members = teams::Members();
    {
        std::lock_guard lock(mutex);
        if (validSave) {
            std::erase_if(levelUps, [&members](const auto& pulse) {
                return Clock::now() - pulse.second >= std::chrono::milliseconds(1600) ||
                    std::ranges::none_of(members, [&pulse](const auto& member) { return member.formID == pulse.first; });
            });
            if (enabled) for (const auto& member : members) book.try_emplace(member.formID);
            for (auto& [id, progress] : book)
                if (auto* actor = RE::TESForm::GetFormByID<RE::Actor>(id))
                    Reconcile(*actor, progress, enabled && std::ranges::any_of(members,
                        [id](const auto& member) { return member.formID == id; }));
        }
    }
    Publish(members);
}

void AwardExperience(float amount)
{
    if (!Enabled() || !std::isfinite(amount) || amount <= 0) return;
    const auto earned = ScaledXP(amount, xpPercent);
    if (earned <= 0) return;
    const auto epoch = generation.load();
    F4SE::GetTaskInterface()->AddTask([earned, epoch] {
        if (generation != epoch || !Enabled()) return;
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player || player->IsDead(false)) return;
        for (const auto& member : teams::Members()) {
            auto* actor = RE::TESForm::GetFormByID<RE::Actor>(member.formID);
            if (!actor || !Eligible(*actor, *player)) continue;
            unsigned before, after;
            {
                std::lock_guard lock(mutex);
                auto& progress = book[member.formID];
                before = Level(progress.xp);
                Award(progress, earned, enabled);
                after = Level(progress.xp);
                if (after != before) {
                    Reconcile(*actor, progress, true);
                    levelUps[member.formID] = Clock::now();
                }
            }
            if (after != before) {
                spdlog::info("companion progression: {:08X} level {} -> {}", member.formID, before, after);
                const auto label = translations::Translate("$B21_TFA_CompanionLevel");
                const auto message = std::format("{}: {} {}", actor->GetDisplayFullName(),
                    label == "$B21_TFA_CompanionLevel" ? "LEVEL" : label, after);
                RE::SendHUDMessage::ShowHUDMessage(message.c_str(), nullptr, true, false);
            }
        }
        perkcards::RefreshCompanionShares();
        Refresh();
    });
}

Json Snapshot() { std::lock_guard lock(mutex); return snapshot; }

void BeforeLoad()
{
    loaded = false;
    ++generation;
    std::lock_guard lock(mutex);
    levelUps.clear();
    snapshot = {{"enabled", false}, {"companions", Json::array()}};
}

void OnGameLoaded()
{
    settingsDue = {};
    ReadSettings();
    loaded = true;
    Refresh();
    spdlog::info("companion progression: {} ({} saved companions)", Enabled() ? "enabled" : "disabled", book.size());
}

void Revert()
{
    BeforeLoad();
    std::lock_guard lock(mutex);
    book.clear();
    preserved.clear();
    validSave = true;
}

void Save(const F4SE::SerializationInterface* serial)
{
    std::lock_guard lock(mutex);
    if (!validSave) {
        for (const auto& [version, bytes] : preserved)
            if (serial->OpenRecord(kSaveTag, version)) serial->WriteRecordData(bytes.data(), static_cast<unsigned>(bytes.size()));
        return;
    }
    const auto bytes = Encode(book);
    if (!serial->OpenRecord(kSaveTag, 1) || !serial->WriteRecordData(bytes.data(), static_cast<unsigned>(bytes.size())))
        spdlog::error("companion progression: save failed");
}

bool LoadRecord(const F4SE::SerializationInterface* serial, unsigned type, unsigned version, unsigned length)
{
    if (type != kSaveTag) return false;
    std::lock_guard lock(mutex);
    if (length > 4 * 1024 * 1024) { validSave = false; return false; }
    std::string bytes(length, '\0');
    if (serial->ReadRecordData(bytes.data(), length) != length) { validSave = false; return true; }
    preserved.emplace_back(version, bytes);
    const auto next = version == 1 ? Decode(bytes, [serial](auto id) { return serial->ResolveFormID(id).value_or(0); }) : std::nullopt;
    if (!next || preserved.size() != 1) {
        validSave = false;
        spdlog::error("companion progression: invalid or unsupported co-save; preserved with progression disabled");
    } else book = *next;
    return true;
}
}
