#include "pch.h"
#include "PerkCardUtility.h"
#include "PerkCardUtilityRules.h"
#include "PerkCards.h"
#include "PerkCardGhoul.h"
#include "PerkVaultBoy.h"
#include "FormLookup.h"
#include "Sustenance.h"
#include "GameIDs.h"
#include <RE/A/AIFormulas.h>
#include <RE/E/EquippedWeaponData.h>
#include <RE/M/MiddleHighProcessData.h>
#include <RE/W/Workshop.h>
#include "fusionframework/Hooks.h"
#include <atomic>
#include <format>
#include <fstream>
#include <random>

namespace b21tfa::perkutility {
namespace {
using BarterValue = float (*)(float, float, bool, RE::TESObjectREFR*);
BarterValue originalBarter{};
using VATSMode = void (*)(RE::VATS*, RE::VATS::VATS_MODE_ENUM);
VATSMode originalVATSMode{};
using FloraActivate = bool (*)(RE::TESFlora*, RE::TESObjectREFR*, RE::TESObjectREFR*, RE::TESBoundObject*, std::int32_t);
FloraActivate originalFloraActivate{};
struct HarvestData {
    std::uintptr_t* vtable;
    RE::BGSPerk* parent;
    std::uint16_t id;
    std::uint8_t padding[6];
    float value;
    std::uint32_t padding2;
};
struct HarvestEntry {
    std::uintptr_t* vtable;
    std::uint8_t rank, priority, padding[6];
    std::uint8_t entryPoint, function, conditionCount, padding2[5];
    HarvestData* data;
    RE::TESCondition* conditions;
    RE::BGSPerk* parent;
};
static_assert(sizeof(HarvestData) == 0x20 && offsetof(HarvestData, value) == 0x18);
static_assert(sizeof(HarvestEntry) == 0x30 && offsetof(HarvestEntry, data) == 0x18);
HarvestEntry* harvestEntry{};
RE::BGSPerk* woodMarker{};
RE::BGSKeyword* woodKeyword{};
std::atomic_uint32_t woodRank{};
Catalog catalog;
std::vector<RE::BGSPerk*> barterExclusions;
std::array<std::vector<RE::BGSPerk*>, 2> campExclusions;
std::array<RE::BGSPerk*, 3> strangerMarkers{};
RE::BGSKeyword* automaticKeyword{};
RE::BGSDefaultObject *strangerPerkDefault{}, *strangerChanceDefault{};
thread_local bool strangerScoped{};
std::atomic<float> barterBonus{};
std::atomic<float> campMultiplier{1};
std::atomic_uint32_t reloadRank{};
std::atomic_uint32_t strangerRank{};
std::atomic_bool loaded{};
MagazineObserver magazine;
std::vector<RE::BGSKeyword*> alcoholKeywords;
float appliedLuck{};
bool installed{}, validSave{true}, seenRecord{};
std::vector<std::pair<std::uint32_t, std::vector<std::uint8_t>>> preserved;

bool HasPerk(RE::PlayerCharacter& player, RE::BGSPerk& perk)
{
    RE::TESConditionItem condition{};
    condition.data.value = 1;
    condition.data.functionData.function = RE::SCRIPT_OUTPUT::kScript_HasPerk;
    condition.data.functionData.param[0] = &perk;
    return condition.IsTrue(&player, &player);
}

bool ActivateFlora(RE::TESFlora* flora, RE::TESObjectREFR* target, RE::TESObjectREFR* activator,
    RE::TESBoundObject* object, std::int32_t count)
{
    const float previous = harvestEntry->data->value;
    struct Restore { float& value; float previous; ~Restore() { value = previous; } } restore{harvestEntry->data->value, previous};
    harvestEntry->data->value = WoodHarvestMultiplier(catalog.woodMultiplier, loaded && woodRank.load(),
        activator && activator->IsPlayerRef(), flora && flora->HasKeyword(woodKeyword));
    return originalFloraActivate(flora, target, activator, object, count);
}

bool InstallWoodHarvest()
{
    if (!woodMarker || woodMarker->perkEntries.size() != 1 || !woodKeyword) return false;
    const auto* source = reinterpret_cast<const HarvestEntry*>(woodMarker->perkEntries.front());
    using Type = std::uint32_t (*)(const void*);
    if (!source || reinterpret_cast<Type>(source->vtable[4])(source) != 2 || source->entryPoint != 87 ||
        source->function != 3 || source->conditionCount != 3 || !source->data ||
        reinterpret_cast<Type>(source->data->vtable[1])(source->data) != 1 || source->data->value != catalog.woodMultiplier) return false;
    REL::Relocation<std::uintptr_t> table{RE::VTABLE::TESFlora[0]};
    REL::Relocation<FloraActivate> expected{ids::PerkUtility::FloraActivate};
    if (reinterpret_cast<std::uintptr_t*>(table.address())[0x40] != expected.address()) return false;
    auto* entry = RE::calloc<HarvestEntry>(1);
    auto* data = RE::calloc<HarvestData>(1);
    auto* conditions = RE::calloc<RE::TESCondition>(2);
    if (!entry || !data || !conditions) { RE::free(entry); RE::free(data); RE::free(conditions); return false; }
    *entry = *source; *data = *source->data;
    entry->conditionCount = 2; entry->conditions = conditions; entry->data = data;
    data->value = 1;
    // FO4 supplies actor/ingredient filters; the source FLOR filter is scoped at activation instead.
    woodMarker->perkEntries[0] = reinterpret_cast<RE::BGSPerkEntry*>(entry);
    harvestEntry = entry; originalFloraActivate = expected.get();
    table.write_vfunc(0x40, ActivateFlora);
    return true;
}

float Barter(float value, float charisma, bool selling, RE::TESObjectREFR* vendor)
{
    const bool eligible = loaded && vendor && vendor->As<RE::Actor>() && !vendor->IsPlayerRef();
    return originalBarter(value, VendorCharisma(charisma, barterBonus.load(), eligible, false), selling, vendor);
}

void SetVATSMode(RE::VATS* vats, RE::VATS::VATS_MODE_ENUM mode)
{
    const unsigned rank = strangerRank.load();
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* nativePerk = strangerPerkDefault ? strangerPerkDefault->GetForm<RE::BGSPerk>() : nullptr;
    auto* chance = strangerChanceDefault ? strangerChanceDefault->GetForm<RE::TESGlobal>() : nullptr;
    if (!loaded || strangerScoped || mode != RE::VATS::VATS_MODE_ENUM::kPlayback ||
        vats->mode.any(RE::VATS::VATS_MODE_ENUM::kPlayback) || !player || rank < 1 || rank > 3 ||
        !nativePerk || !chance || !player->GetPerkRank(strangerMarkers[rank - 1]) ||
        (rank < 3 && player->GetPerkRank(strangerMarkers[rank]))) {
        originalVATSMode(vats, mode); return;
    }
    RE::TESConditionItem automatic{};
    automatic.data.value = 1;
    automatic.data.functionData.function = RE::SCRIPT_OUTPUT::kScript_WornHasKeyword;
    automatic.data.functionData.param[0] = automaticKeyword;
    const float probability = StrangerProbability(catalog.strangerChance[rank - 1][automatic.IsTrue(player, player)],
        chance->value, player->GetPerkRank(nativePerk) != 0);
    struct Restore {
        RE::BGSDefaultObject& perk;
        RE::TESGlobal& chance;
        RE::TESForm* oldPerk;
        float oldChance;
        ~Restore() { perk.form = oldPerk; chance.value = oldChance; strangerScoped = false; }
    } restore{*strangerPerkDefault, *chance, strangerPerkDefault->form, chance->value};
    strangerScoped = true;
    strangerPerkDefault->form = strangerMarkers[rank - 1];
    chance->value = probability;
    originalVATSMode(vats, mode);
}

bool ReadCatalog()
{
    try {
        const auto& source = perkcards::CatalogJson();
        if (source.is_null()) return false;
        std::vector<std::string> skipped;
        catalog = Catalog::Read(source, &skipped);
        for (const auto& card : skipped) spdlog::warn("utility perks: skipped {}", card);
        const auto bind = [&](const std::string& key) {
            const auto& targets = source.at("target_forms");
            const auto found = targets.find(key);
            if (found == targets.end() || !found->is_object()) throw std::runtime_error("Unmapped utility target " + key);
            const auto& target = *found;
            if (target.at("signature") != "PERK") throw std::runtime_error("Invalid utility exclusion target");
            auto* perk = forms::LookupForm<RE::BGSPerk>(itemrules::ParseHex(target.at("object_id").get<std::string>()),
                target.at("plugin").get<std::string>());
            if (!perk) throw std::runtime_error("Missing utility exclusion target");
            return perk;
        };
        const auto sourceKey = [&](std::uint32_t id) { return std::format("{:06X}:{}", id, source.at("source_plugin").get<std::string>()); };
        // An exclusion perk that is not loaded cannot be held, so it is simply left out; Woodchucker and
        // Mysterious Stranger turn off on their own when their targets are missing.
        const auto exclusion = [&](std::uint32_t id, std::vector<RE::BGSPerk*>& into) {
            try {
                into.push_back(bind(sourceKey(id)));
            } catch (const std::exception& error) { spdlog::warn("utility perks: exclusion skipped: {}", error.what()); }
        };
        for (const auto id : catalog.barterExclusions) exclusion(id, barterExclusions);
        for (unsigned rank = 0; rank < catalog.campExclusions.size(); ++rank)
            for (const auto id : catalog.campExclusions[rank]) exclusion(id, campExclusions[rank]);
        if (catalog.woodReady) try {
                woodMarker = bind(catalog.woodMarker);
                const auto& target = source.at("target_forms").at(sourceKey(catalog.woodKeyword));
                if (target.at("signature") != "KYWD") throw std::runtime_error("Invalid wood harvest keyword target");
                woodKeyword = forms::LookupForm<RE::BGSKeyword>(itemrules::ParseHex(target.at("object_id").get<std::string>()), target.at("plugin").get<std::string>());
                if (!woodKeyword) throw std::runtime_error("Missing wood harvest keyword target");
        } catch (const std::exception& error) {
            catalog.woodReady = false;
            spdlog::warn("utility perks: Woodchucker unavailable: {}", error.what());
        }
        if (catalog.strangerReady) try {
                for (unsigned rank = 0; rank < strangerMarkers.size(); ++rank) strangerMarkers[rank] = bind(catalog.strangerMarkers[rank]);
                const auto& target = source.at("target_forms").at(sourceKey(0x04A0A2));
                if (target.at("signature") != "KYWD") throw std::runtime_error("Invalid automatic weapon keyword target");
                automaticKeyword = forms::LookupForm<RE::BGSKeyword>(itemrules::ParseHex(target.at("object_id").get<std::string>()),
                    target.at("plugin").get<std::string>());
                if (!automaticKeyword) throw std::runtime_error("Missing automatic weapon keyword target");
        } catch (const std::exception& error) {
            catalog.strangerReady = false;
            spdlog::warn("utility perks: Mysterious Stranger unavailable: {}", error.what());
        }
        return true;
    } catch (const std::exception& error) {
        spdlog::error("utility perks: invalid generated source catalog: {}", error.what());
        return false;
    }
}

struct WeaponState {
    RE::BGSObjectInstanceT<RE::TESObjectWEAP> weapon;
    RE::TESAmmo* ammo{};
    std::uint32_t loaded{};
    std::uint64_t identity{};
};

std::optional<WeaponState> EquippedWeapon(RE::PlayerCharacter& player)
{
    RE::BGSObjectInstance equipped{nullptr, nullptr};
    player.GetEquippedItem(&equipped, RE::BGSEquipIndex{0});
    auto* weapon = equipped.object ? equipped.object->As<RE::TESObjectWEAP>() : nullptr;
    const auto* instance = equipped.instanceData ?
        static_cast<const RE::TESObjectWEAP::InstanceData*>(equipped.instanceData.get()) : weapon ? &weapon->weaponData : nullptr;
    auto* process = player.currentProcess;
    auto* middle = process ? process->middleHigh : nullptr;
    if (!weapon || !instance || !instance->ammoCapacity || !middle) return std::nullopt;
    const RE::BSAutoLock lock{middle->equippedItemsLock};
    for (const auto& item : middle->equippedItems) {
        if (item.equipIndex.index != 0 || item.item.object != weapon ||
            item.item.instanceData.get() != equipped.instanceData.get() || !item.data) continue;
        const auto* data = static_cast<const RE::EquippedWeaponData*>(item.data.get());
        if (!data->ammo) return std::nullopt;
        return WeaponState{RE::BGSObjectInstanceT<RE::TESObjectWEAP>{weapon, equipped.instanceData.get()},
            data->ammo, data->ammoCount, (std::uint64_t(weapon->formID) << 32) ^ reinterpret_cast<std::uintptr_t>(equipped.instanceData.get())};
    }
    return std::nullopt;
}

float RandomPercent()
{
    static std::mt19937 random{std::random_device{}()};
    return std::uniform_real_distribution<float>{0, 100}(random);
}

bool AlcoholActive(RE::PlayerCharacter& player)
{
    const auto* effects = player.GetActiveEffectList();
    if (!effects) return false;
    for (const auto& active : effects->data) {
        if (!active || !active->effect || !active->effect->effectSetting ||
            active->flags.any(RE::ActiveEffect::Flags::kInactive, RE::ActiveEffect::Flags::kDispelled,
                RE::ActiveEffect::Flags::kWornOff, RE::ActiveEffect::Flags::kRemovedEffects) ||
            (active->duration > 0 && active->elapsedSeconds >= active->duration)) continue;
        const auto* setting = active->effect->effectSetting;
        if (std::ranges::any_of(alcoholKeywords, [&](auto* keyword) { return setting->HasKeyword(keyword); })) return true;
    }
    return false;
}

bool WithinOwnedWorkshop(RE::PlayerCharacter& player)
{
    auto* workshop = RE::Workshop::FindNearestValidWorkshop(player);
    const auto* playerCell = player.GetParentCell();
    const auto* workshopCell = workshop ? workshop->GetParentCell() : nullptr;
    if (!playerCell || !workshopCell ||
        (playerCell != workshopCell && (playerCell->IsInterior() || workshopCell->IsInterior() ||
            playerCell->worldSpace != workshopCell->worldSpace))) return false;
    auto* game = RE::GameVM::GetSingleton();
    const auto vm = game ? game->GetVM() : nullptr;
    if (!vm) return false;
    auto& policy = vm->GetObjectHandlePolicy();
    const auto handle = policy.GetHandleForObject(RE::BSScript::GetVMTypeID<RE::TESObjectREFR>(), workshop);
    RE::BSTSmartPointer<RE::BSScript::Object> script;
    if (handle == policy.EmptyHandle() || !vm->FindBoundObject(handle, "WorkshopScript", false, script, false) ||
        !script || !script->IsInitialized()) return false;
    const auto* owned = script->GetProperty("OwnedByPlayer");
    return owned && owned->is<bool>() && RE::BSScript::get<bool>(*owned) &&
        RE::Workshop::IsLocationWithinBuildableArea(*workshop, player.GetPosition());
}
}

void Install()
{
    if (installed || !ReadCatalog()) return;
    catalog.woodReady = catalog.woodReady && InstallWoodHarvest();
    for (const auto* plugin : {"Fallout4.esm", "SeventySix.esm"})
        if (auto* keyword = forms::LookupForm<RE::BGSKeyword>(0x05240A, plugin)) alcoholKeywords.push_back(keyword);
    catalog.alcoholReady &= !alcoholKeywords.empty();
    if (catalog.strangerReady) {
        const auto* defaults = RE::BGSDefaultObject::GetSingleton();
        if (defaults) for (auto* object : *defaults) {
            if (!object) continue;
            if (object->formEditorID == "VATSMysteriousStrangerPerk") strangerPerkDefault = object;
            else if (object->formEditorID == "VATSStrangerChance") strangerChanceDefault = object;
        }
        catalog.strangerReady = strangerPerkDefault && strangerPerkDefault->GetForm<RE::BGSPerk>() &&
            strangerChanceDefault && strangerChanceDefault->GetForm<RE::TESGlobal>();
        if (catalog.strangerReady) {
            catalog.strangerReady = fusionframework::hooks::Install(
                fusionframework::hooks::Hook{ids::PerkUtility::VATSSetMode, reinterpret_cast<void*>(&SetVATSMode),
                    reinterpret_cast<void**>(&originalVATSMode)}, "utility perks");
        }
    }
    if (catalog.barterReady) {
        catalog.barterReady = fusionframework::hooks::Install(
            fusionframework::hooks::Hook{RE::ID::AIFormulas::GetBarterValue, reinterpret_cast<void*>(&Barter),
                reinterpret_cast<void**>(&originalBarter)}, "utility perks");
    }
    installed = catalog.barterReady || catalog.reloadReady || catalog.alcoholReady || catalog.campReady || catalog.strangerReady || catalog.woodReady;
    spdlog::info("utility perks: vendor Charisma={}, native instant reload={}, alcohol Luck={}, camp drain={}, native Stranger={}",
        catalog.barterReady, catalog.reloadReady, catalog.alcoholReady, catalog.campReady, catalog.strangerReady);
}

bool SupportsCard(std::string_view key)
{
    return installed && ((key == HardBargain && catalog.barterReady) || (key == QuickHands && catalog.reloadReady) ||
        (key == HappyGoLucky && catalog.alcoholReady) ||
        (key == HappyCamper && catalog.campReady && sustenance::IsInstalled()) ||
        (key == MysteriousStranger && catalog.strangerReady) || (key == Woodchucker && catalog.woodReady));
}

bool InstantReloadReady() { return installed && catalog.reloadReady; }
bool OwnsEffects(std::string_view key) { return SupportsCard(key); }
float SustenanceMultiplier() { return campMultiplier.load(); }

void BeforeLoad()
{
    loaded = false; barterBonus = 0; reloadRank = strangerRank = woodRank = 0; campMultiplier = 1; magazine.Reset();
}

void OnGameLoaded()
{
    BeforeLoad();
    loaded = installed && validSave && RE::PlayerCharacter::GetSingleton();
    Refresh();
}

void Refresh()
{
    if (!loaded) return;
    const auto ranks = perkcards::EffectiveCardRanks();
    const auto barter = ranks.find(std::string(HardBargain));
    auto* player = RE::PlayerCharacter::GetSingleton();
    const bool excluded = !player || std::ranges::any_of(barterExclusions,
        [&](auto* perk) { return HasPerk(*player, *perk); });
    barterBonus = catalog.barterReady && barter != ranks.end() && barter->second && !excluded ? catalog.barterCharisma : 0;
    const auto reload = ranks.find(std::string(QuickHands));
    reloadRank = catalog.reloadReady && reload != ranks.end() && reload->second <= 3 ? reload->second : 0;
    const auto stranger = ranks.find(std::string(MysteriousStranger));
    strangerRank = catalog.strangerReady && stranger != ranks.end() && stranger->second <= 3 ? stranger->second : 0;
    const auto wood = ranks.find(std::string(Woodchucker));
    woodRank = catalog.woodReady && wood != ranks.end() && wood->second == 1 ? 1 : 0;
    const auto camper = ranks.find(std::string(HappyCamper));
    const unsigned campRank = catalog.campReady && camper != ranks.end() ? camper->second : 0;
    const bool campExcluded = campRank >= 1 && campRank <= 2 && player &&
        std::ranges::any_of(campExclusions[campRank - 1], [&](auto* perk) { return HasPerk(*player, *perk); });
    campMultiplier = CampSustenance(catalog.campDrain, campRank,
        campRank && player && WithinOwnedWorkshop(*player), campExcluded);
    const auto alcohol = ranks.find(std::string(HappyGoLucky));
    const auto* values = RE::ActorValue::GetSingleton();
    if (player && values && values->luck) {
        const unsigned rank = catalog.alcoholReady && alcohol != ranks.end() ? alcohol->second : 0;
        ReconcileLuck(appliedLuck, AlcoholLuck(rank, AlcoholActive(*player)), [&](float delta) {
            player->ModActorValue(RE::ACTOR_VALUE_MODIFIER::kTemporary, *values->luck, delta);
        });
    }
}

void Update(RE::PlayerCharacter* player, float)
{
    const auto* ui = RE::UI::GetSingleton();
    const auto* main = RE::Main::GetSingleton();
    const unsigned rank = reloadRank.load();
    const float quickHands = rank ? catalog.instantReloadChance[rank - 1] : 0;
    const float chance = std::max(quickHands, perkghoul::InstantReloadChance() * 100);
    if (!loaded || !player || chance <= 0 || !ui || !main || !main->gameActive || player->IsDead(false)) {
        magazine.Reset(); return;
    }
    if (main->freezeTime || ui->menuMode || ui->itemMenuMode.load_unchecked()) return;
    const auto weapon = EquippedWeapon(*player);
    if (!weapon) { magazine.Reset(); return; }
    const bool emptied = magazine.Observe(weapon->identity, weapon->loaded);
    if (!emptied) return;
    std::uint32_t reserve{};
    const bool hasReserve = player->GetItemCount(reserve, weapon->ammo, false) && reserve;
    if (!InstantReload(chance, RandomPercent(), true, hasReserve)) return;
    // ReloadCompleteHandler normally calls this virtual refill; it retains native ammo and perk bookkeeping.
    static_cast<RE::Actor*>(player)->ReloadWeapon(weapon->weapon, RE::BGSEquipIndex{0});
    perkvaultboy::Show(quickHands >= chance ? "QuickHands" : "WildWestHands");
    if (const auto current = EquippedWeapon(*player)) magazine.Observe(current->identity, current->loaded);
}

void Revert()
{
    BeforeLoad(); appliedLuck = 0; validSave = true; seenRecord = false; preserved.clear();
}

void Save(const F4SE::SerializationInterface* serial)
{
    if (!validSave) {
        for (const auto& [version, bytes] : preserved)
            if (serial->OpenRecord(kSaveTag, version)) serial->WriteRecordData(bytes.data(), static_cast<std::uint32_t>(bytes.size()));
        return;
    }
    if (!serial->OpenRecord(kSaveTag, 1) || !serial->WriteRecordData(&appliedLuck, sizeof(appliedLuck)))
        spdlog::error("utility perks: could not save alcohol Luck delta");
}

bool LoadRecord(const F4SE::SerializationInterface* serial, std::uint32_t type,
    std::uint32_t version, std::uint32_t length)
{
    if (type != kSaveTag) return false;
    std::vector<std::uint8_t> bytes(length);
    const auto read = serial->ReadRecordData(bytes.data(), length);
    preserved.emplace_back(version, bytes);
    float next{};
    const bool valid = !seenRecord && version == 1 && length == sizeof(next) && read == length;
    seenRecord = true;
    if (valid) std::memcpy(&next, bytes.data(), sizeof(next));
    if (!valid || !ValidLuckDelta(next)) {
        validSave = false;
        spdlog::error("utility perks: invalid alcohol Luck co-save preserved; controller disabled");
    } else if (validSave) appliedLuck = next;
    return true;
}
}
