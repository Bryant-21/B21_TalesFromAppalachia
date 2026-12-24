#include "pch.h"
#include "PerkCardProcs.h"
#include "PerkCardProcsRules.h"
#include "PerkCards.h"
#include "PerkCardDefense.h"
#include "ItemRules.h"
#include "fusionframework/WeaponTypes.h"
#include "EquipmentBonuses.h"
#include "CndBridge.h"
#include "FormLookup.h"
#include "PapyrusCompat.h"
#include "PlayerGhoul.h"
#include <atomic>
#include <fstream>
#include <mutex>
#include <random>

namespace b21tfa::perkprocs {
namespace {
std::recursive_mutex mutex;
Profiles profiles;
using CardRanks = std::map<std::string, std::uint8_t>;
std::atomic<std::shared_ptr<const CardRanks>> ranks{std::make_shared<const CardRanks>()};
std::map<std::string, RE::SpellItem*> spells;
RE::BGSKeyword* heavyWeaponKeyword{};
std::map<unsigned, TimedValue> suppressed;
std::map<unsigned, float> tenderized;
TimedValue bulletShield;
bool installed{}, loaded{}, validSave{true};
std::uint64_t lastShot{};
std::atomic_uint64_t generation{};
std::vector<std::pair<unsigned, std::vector<char>>> preserved;

bool HooksReady(std::string_view key)
{
    return ghoul::HitHookReady() && (key != kBulletShield || cnd::EventsReady());
}

template<class T> T* Binding(const nlohmann::json& source, std::string_view key, std::string_view signature)
{
    const auto& mapped = source.at("target_forms").at(std::string(key));
    if (mapped.at("signature").get<std::string>() != signature) return nullptr;
    return forms::LookupForm<T>(itemrules::ParseHex(mapped.at("object_id").get<std::string>()), mapped.at("plugin").get<std::string>());
}

bool ValidEffects(const nlohmann::json& source, const Profile& profile, RE::SpellItem& spell, std::string_view key)
{
    if (spell.listOfEffects.size() != profile.effects.size()) return false;
    for (std::size_t i = 0; i < profile.effects.size(); ++i) {
        const auto& effect = profile.effects[i];
        const auto* actual = spell.listOfEffects[static_cast<unsigned>(i)];
        auto* setting = Binding<RE::EffectSetting>(source, Key(effect.setting), "MGEF");
        if (!actual || !setting || actual->effectSetting != setting || actual->data.magnitude != effect.magnitude ||
            actual->data.duration != effect.duration || actual->data.area) return false;
        if (key == kOverlyGenerous) {
            const auto* damageType = Binding<RE::BGSDamageType>(source, "060A85:SeventySix.esm", "DMGT");
            const auto* resistance = Binding<RE::ActorValueInfo>(source, "0002EA:SeventySix.esm", "AVIF");
            if (!damageType || !resistance || setting->data.archetype != RE::EffectArchetypes::ArchetypeID::kDamage ||
                setting->data.associatedForm != damageType ||
                setting->data.resistVariable != resistance) return false;
        } else if (key == kTenderizer) {
            if (setting->data.archetype != RE::EffectArchetypes::ArchetypeID::kValueModifier ||
                !setting->data.flags.any(RE::EffectSetting::EffectSettingData::Flag::kNoDuration)) return false;
        } else {
            const auto* expected = Binding<RE::ActorValueInfo>(source,
                key == kBulletShield ? "7ACE76:SeventySix.esm" : "43A391:SeventySix.esm", "AVIF");
            if (!expected || setting->data.archetype != RE::EffectArchetypes::ArchetypeID::kPeakValueModifier ||
                setting->data.primaryAV != expected) return false;
        }
    }
    return true;
}

void RemoveNativeEntries(RE::BGSPerk& perk, unsigned entryPoint)
{
    std::vector<RE::BGSPerkEntry*> retained;
    for (auto* entry : perk.perkEntries) {
        if (!entry) continue;
        const auto table = *reinterpret_cast<std::uintptr_t**>(entry);
        const auto type = reinterpret_cast<unsigned(*)(const void*)>(table[4])(entry);
        const auto point = *(reinterpret_cast<const std::uint8_t*>(entry) + 0x10);
        if (type != 2 || point != entryPoint) retained.push_back(entry);
    }
    perk.perkEntries.clear();
    for (auto* entry : retained) perk.perkEntries.push_back(entry);
}

unsigned Rank(const CardRanks& cards, std::string_view key)
{
    const auto found = cards.find(std::string(key));
    return found == cards.end() ? 0 : found->second;
}

const RE::TESObjectWEAP::InstanceData* Weapon(const RE::BGSObjectInstanceT<RE::TESObjectWEAP>& weapon)
{
    const auto* base = weapon.object ? weapon.object->As<RE::TESObjectWEAP>() : nullptr;
    return weapon.instanceData ? static_cast<const RE::TESObjectWEAP::InstanceData*>(weapon.instanceData.get()) :
        base ? &base->weaponData : nullptr;
}

bool Cast(RE::SpellItem& spell, RE::Actor& target)
{
    auto* game = RE::GameVM::GetSingleton();
    const auto vm = game ? game->GetVM() : nullptr;
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!vm || !player) return false;
    RE::BSScript::Variable receiver;
    if (!papyrus::PackForm(*vm, RE::BSScript::GetVMTypeID<RE::SpellItem>(), &spell, receiver)) return false;
    std::array<RE::BSScript::Variable, 3> arguments;
    if (!papyrus::PackForm(*vm, RE::BSScript::GetVMTypeID<RE::TESObjectREFR>(), player, arguments[0]) ||
        !papyrus::PackForm(*vm, RE::BSScript::GetVMTypeID<RE::Actor>(), player, arguments[1]) ||
        !papyrus::PackForm(*vm, RE::BSScript::GetVMTypeID<RE::TESObjectREFR>(), &target, arguments[2])) return false;
    const auto handle = vm->GetObjectHandlePolicy().GetHandleForObject(RE::BSScript::GetVMTypeID<RE::SpellItem>(), &spell);
    return vm->DispatchMethodCall(handle, "Spell", "RemoteCast",
        [arguments](RE::BSScrapArray<RE::BSScript::Variable>& out) { out.assign(arguments.begin(), arguments.end()); return true; },
        RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor>{});
}

void QueueSpell(RE::Actor& target, RE::SpellItem& spell)
{
    const auto epoch = generation.load();
    const auto handle = target.GetHandle();
    if (const auto* tasks = F4SE::GetTaskInterface()) tasks->AddTask([epoch, handle, spell = &spell] {
        std::lock_guard lock(mutex);
        const auto actor = handle.get();
        auto* target = actor ? actor->As<RE::Actor>() : nullptr;
        if (epoch != generation || !loaded || !target || target->IsDead(false)) return;
        if (!Cast(*spell, *target)) spdlog::warn("perk procs: spell failed to queue");
    });
}

class ActorEvents final : public RE::BSTEventSink<RE::TESDeathEvent>, public RE::BSTEventSink<RE::TESFormDeleteEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESDeathEvent& event, RE::BSTEventSource<RE::TESDeathEvent>*) override
    {
        if (event.dead && event.actorDying) {
            std::lock_guard lock(mutex);
            if (!loaded) return RE::BSEventNotifyControl::kContinue;
            suppressed.erase(event.actorDying->GetFormID());
            tenderized.erase(event.actorDying->GetFormID());
        }
        return RE::BSEventNotifyControl::kContinue;
    }
    RE::BSEventNotifyControl ProcessEvent(const RE::TESFormDeleteEvent& event, RE::BSTEventSource<RE::TESFormDeleteEvent>*) override
    {
        std::lock_guard lock(mutex);
        if (!loaded) return RE::BSEventNotifyControl::kContinue;
        suppressed.erase(event.formID);
        tenderized.erase(event.formID);
        return RE::BSEventNotifyControl::kContinue;
    }
};
ActorEvents actorEvents;
}

bool Install()
{
    std::lock_guard lock(mutex);
    if (installed) return true;
    try {
        const auto& source = perkcards::CatalogJson();
        if (source.is_null()) return false;
        auto parsed = ReadProfiles(source);
        for (auto& [key, profile] : parsed) {
            try {
                if (!HooksReady(key)) continue;
                auto* spell = Binding<RE::SpellItem>(source, Key(profile.entries.front().spell), "SPEL");
                if (!spell || !ValidEffects(source, profile, *spell, key)) continue;
                std::vector<RE::BGSPerk*> markers;
                for (const auto id : profile.perks) markers.push_back(Binding<RE::BGSPerk>(source, Key(id), "PERK"));
                if (std::ranges::any_of(markers, [](auto* marker) { return marker == nullptr; })) continue;
                if (key == kBulletShield && (profile.entries.size() != 1 || profile.entries.front().conditions.size() != 1 ||
                    !std::ranges::all_of(profile.entries.front().conditions, [](const auto& c) {
                    return c.function == 560 && c.tab == 1 && c.parameter == 0x04A0A3 && c.flags == 0 && c.comparison == 1;
                }))) continue;
                auto* heavyKeyword = key == kBulletShield ? Binding<RE::BGSKeyword>(source, "04A0A3:SeventySix.esm", "KYWD") : nullptr;
                if (key == kBulletShield && !heavyKeyword) continue;
                if ((key == kTenderizer || key == kSuppressor) &&
                    std::ranges::any_of(profile.entries, [](const auto& entry) { return !entry.conditions.empty(); })) continue;
                if (key == kOverlyGenerous && !std::ranges::all_of(profile.entries, [](const auto& entry) {
                    return std::ranges::all_of(entry.conditions, [](const auto& c) {
                        return c.tab == 0 && (c.function == 77 || (c.function == 14 && c.parameter == 0x2E1));
                    });
                })) continue;
                for (auto* marker : markers) RemoveNativeEntries(*marker, profile.entries.front().entryPoint);
                spells.emplace(key, spell);
                profiles.emplace(key, std::move(profile));
                if (heavyKeyword) heavyWeaponKeyword = heavyKeyword;
            } catch (const std::exception& error) {
                spdlog::warn("perk procs: {} binding unavailable: {}", key, error.what());
            }
        }
        installed = !profiles.empty();
        if (installed) {
            RE::TESDeathEvent::GetEventSource()->RegisterSink(static_cast<RE::BSTEventSink<RE::TESDeathEvent>*>(&actorEvents));
            RE::TESFormDeleteEvent::GetEventSource()->RegisterSink(static_cast<RE::BSTEventSink<RE::TESFormDeleteEvent>*>(&actorEvents));
        }
        for (const auto key : {kBulletShield, kOverlyGenerous, kSuppressor, kTenderizer})
            spdlog::info("perk procs: {} {}", key, profiles.contains(std::string(key)) ? "ready" : "source or runtime binding unavailable");
    } catch (const std::exception& error) {
        spdlog::error("perk procs: source unavailable: {}", error.what());
    }
    return installed;
}

bool SupportsCard(std::string_view card)
{
    if (card == kBulletShield && !perkdefense::DeflectReady()) return false;
    std::lock_guard lock(mutex);
    return installed && HooksReady(card) && profiles.contains(std::string(card));
}
void BeforeLoad() { std::lock_guard lock(mutex); loaded = false; ++generation; ranks = std::make_shared<const CardRanks>(); }
void Revert() { BeforeLoad(); std::lock_guard lock(mutex); validSave = true; suppressed.clear(); tenderized.clear(); bulletShield = {}; preserved.clear(); lastShot = 0; }
void OnGameLoaded() { std::lock_guard lock(mutex); loaded = installed && validSave; lastShot = 0; }
void Update(float seconds, bool gameplayActive)
{
    const auto current = std::make_shared<const CardRanks>(perkcards::EffectiveCardRanks());
    std::lock_guard lock(mutex);
    ranks = current;
    if (!loaded || !gameplayActive) return;
    bulletShield.Advance(seconds);
    for (auto& [id, value] : suppressed) value.Advance(seconds);
    std::erase_if(suppressed, [](const auto& entry) { return entry.second.remaining <= 0; });
}

float DeflectChanceBonus(const RE::Actor* actor)
{
    std::lock_guard lock(mutex);
    return loaded && actor == RE::PlayerCharacter::GetSingleton() && Rank(*ranks.load(), kBulletShield) ? bulletShield.Value() : 0;
}

void OnActorReset(RE::Actor* actor)
{
    if (!actor) return;
    std::lock_guard lock(mutex);
    if (!loaded) return;
    suppressed.erase(actor->GetFormID());
    tenderized.erase(actor->GetFormID());
}

void OnWeaponFired(std::uint64_t token,
    const RE::BSTArray<RE::NiPointer<RE::Projectile>, RE::BSScrapArrayAllocator>& projectiles)
{
    std::lock_guard lock(mutex);
    const auto profile = profiles.find(std::string(kBulletShield));
    if (!loaded || !token || token == lastShot || profile == profiles.end()) return;
    lastShot = token;
    const auto effect = SelectedEffect(profile->second, Rank(*ranks.load(), kBulletShield));
    if (!effect) return;
    const RE::TESObjectWEAP::InstanceData* weapon{};
    for (const auto& projectile : projectiles) if (projectile && (weapon = Weapon(projectile->weaponSource))) break;
    RE::BGSObjectInstance equipped{nullptr, nullptr};
    if (!weapon) {
        if (auto* player = RE::PlayerCharacter::GetSingleton()) player->GetEquippedItem(&equipped, RE::BGSEquipIndex{0});
        if (const auto* base = equipped.object ? equipped.object->As<RE::TESObjectWEAP>() : nullptr)
            weapon = equipped.instanceData ? static_cast<const RE::TESObjectWEAP::InstanceData*>(equipped.instanceData.get()) : &base->weaponData;
    }
    if (weapon && weapon->keywords && weapon->keywords->HasKeyword(heavyWeaponKeyword))
        bulletShield.Refresh(effect->magnitude, effect->duration);
}

void OnHit(RE::Actor* target, RE::HitData* hit)
{
    std::lock_guard lock(mutex);
    if (!loaded || !target || !hit || !std::isfinite(hit->healthDamage) || hit->healthDamage <= 0 ||
        hit->reflectedDamage > 0 || hit->flags.any(RE::HitData::Flag::kRicochet, RE::HitData::Flag::kPredictDamage, RE::HitData::Flag::kPredictBaseDamage)) return;
    const auto attacker = hit->aggressor.get();
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!attacker || !player) return;
    if (target == player && attacker.get() != player)
        for (auto* spell : equipmentbonuses::RetaliationSpells(*player, *attacker, *hit)) QueueSpell(*attacker, *spell);
    if (const auto found = suppressed.find(attacker->GetFormID()); found != suppressed.end() && profiles.contains(std::string(kSuppressor))) {
        const auto multiplier = SuppressionMultiplier(found->second.Value(), profiles.at(std::string(kSuppressor)).outgoingDamageFactor);
        hit->healthDamage *= multiplier;
        hit->targetedLimbDamage *= multiplier;
    }
    if (const auto found = tenderized.find(target->GetFormID()); found != tenderized.end() && target != player && profiles.contains(std::string(kTenderizer))) {
        const auto multiplier = TenderizerMultiplier(found->second);
        hit->healthDamage *= multiplier;
        hit->targetedLimbDamage *= multiplier;
    }
    if (attacker.get() != player || target == player) return;
    const auto cards = ranks.load();
    if (const auto profile = profiles.find(std::string(kTenderizer)); profile != profiles.end()) {
        if (const auto effect = SelectedEffect(profile->second, Rank(*cards, kTenderizer)))
            tenderized[target->GetFormID()] = AddTenderizer(tenderized[target->GetFormID()], effect->magnitude);
    }
    if (const auto profile = profiles.find(std::string(kSuppressor)); profile != profiles.end()) {
        if (const auto effect = SelectedEffect(profile->second, Rank(*cards, kSuppressor)))
            suppressed[target->GetFormID()].Refresh(effect->magnitude, effect->duration);
    }
    const auto profile = profiles.find(std::string(kOverlyGenerous));
    if (profile == profiles.end() || !Rank(*cards, kOverlyGenerous)) return;
    const auto* weapon = Weapon(hit->weapon);
    const auto type = weapon ? *weapon->type : RE::WEAPON_TYPE::kHandToHand;
    if (hit->flags.any(RE::HitData::Flag::kBash, RE::HitData::Flag::kTimedBash, RE::HitData::Flag::kExplosion) ||
        (type != RE::WEAPON_TYPE::kHandToHand && !itemrules::IsMeleeWeaponType(type))) return;
    const auto* values = RE::ActorValue::GetSingleton();
    if (!values || !values->rads) return;
    static std::mt19937 random{std::random_device{}()};
    const auto roll = std::generate_canonical<float, 24>(random) * 100;
    for (const auto& entry : profile->second.entries) {
        if (!Matches(entry.conditions, [&](const Condition& c) -> std::optional<float> {
            return c.function == 77 ? roll : player->GetActorValue(*values->rads);
        })) continue;
        QueueSpell(*target, *spells.at(std::string(kOverlyGenerous)));
        break;
    }
}

void Save(const F4SE::SerializationInterface* serial)
{
    std::lock_guard lock(mutex);
    const auto write = [&](unsigned version, const std::vector<char>& bytes) {
        if (!serial->OpenRecord(kSaveTag, version) || !serial->WriteRecordData(bytes.data(), static_cast<unsigned>(bytes.size())))
            spdlog::error("perk procs: failed to save state");
    };
    if (!validSave) { for (const auto& [version, bytes] : preserved) write(version, bytes); return; }
    nlohmann::json rows = nlohmann::json::array();
    for (const auto& [id, value] : suppressed) rows.push_back({id, value.amount, value.remaining});
    nlohmann::json stacks = nlohmann::json::array();
    for (const auto& [id, value] : tenderized) stacks.push_back({id, value});
    const auto bytes = nlohmann::json{{"bullet_shield", {bulletShield.amount, bulletShield.remaining}}, {"suppressed", rows}, {"tenderized", stacks}}.dump();
    write(2, std::vector<char>(bytes.begin(), bytes.end()));
}

bool LoadRecord(const F4SE::SerializationInterface* serial, unsigned type, unsigned version, unsigned length)
{
    if (type != kSaveTag) return false;
    std::lock_guard lock(mutex);
    if (length > 1024 * 1024) { validSave = false; return true; }
    std::vector<char> bytes(length);
    if (serial->ReadRecordData(bytes.data(), length) != length) { validSave = false; return true; }
    preserved.emplace_back(version, bytes);
    try {
        if ((version != 1 && version != 2) || preserved.size() != 1) throw std::runtime_error("unsupported proc save");
        const auto state = nlohmann::json::parse(bytes);
        const auto read = [](const nlohmann::json& row, unsigned offset, float maximumDuration) {
            TimedValue value{row.at(offset).get<float>(), row.at(offset + 1).get<float>()};
            if (!std::isfinite(value.amount) || !std::isfinite(value.remaining) || value.amount < 0 || value.amount > 100 ||
                value.remaining < 0 || value.remaining > maximumDuration) throw std::runtime_error("invalid proc duration");
            return value;
        };
        bulletShield = read(state.at("bullet_shield"), 0, 600);
        suppressed.clear();
        for (const auto& row : state.at("suppressed")) {
            if (const auto resolved = serial->ResolveFormID(row.at(0).get<unsigned>())) suppressed.emplace(*resolved, read(row, 1, 600));
        }
        tenderized.clear();
        if (version >= 2) for (const auto& row : state.at("tenderized")) {
            const auto amount = row.at(1).get<float>();
            if (!std::isfinite(amount) || amount < 0 || amount > 100) throw std::runtime_error("invalid tenderizer stacks");
            if (const auto resolved = serial->ResolveFormID(row.at(0).get<unsigned>())) tenderized.emplace(*resolved, amount);
        }
    } catch (const std::exception& error) { validSave = false; spdlog::error("perk procs: saved state unavailable: {}", error.what()); }
    return true;
}
}
