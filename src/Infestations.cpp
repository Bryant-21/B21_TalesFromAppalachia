#include "pch.h"
#include "CatalogReaderSupport.h"
#include "Pets.h"
#include "FormLookup.h"
#include "Infestations.h"
#include "InfestationMap.h"
#include "InfestationRules.h"
#include "TalesSettings.h"
#include "LeveledLists.h"
#include "NukeZones.h"
#include "PapyrusCompat.h"
#include "LegendaryApi.h"
#include "fusionframework/Task.h"

#include <RE/E/ExtraAliasInstanceArray.h>
#include <RE/N/NEW_REFR_DATA.h>
#include <RE/T/TESLevCharacter.h>
#include <atomic>
#include <chrono>
#include <fstream>
#include <mutex>
#include <random>
#include <unordered_set>

namespace b21tfa::infestations {
namespace {
using Json = nlohmann::json;
constexpr auto kPlugin = "SeventySix.esm";
constexpr std::uint32_t kCaps = 0x00000F;

struct Site {
    SiteDef def;
    std::string name;
    std::vector<std::uint32_t> clear, boss;
};
struct Faction { std::string key; std::uint32_t mob{}, boss{}; };
struct Region { std::uint32_t location{}; };
struct Catalog {
    Tuning tuning;
    double expireSeconds{};
    std::uint32_t quest{}, started{}, ended{}, bossMessage{}, explosion{}, roar{};
    std::uint32_t xp{}, caps{}, scrip{}, scripItem{}, bossRank{4};
    std::vector<Site> sites;
    std::vector<Faction> factions;
    std::vector<Region> regions;
    std::vector<std::uint32_t> mutations;
};

Catalog catalog;
State state;
std::recursive_mutex mutex;
std::atomic_bool loaded{};
std::atomic_uint32_t generation{};
bool ready{}, enabled{true};
auto lastHeavy = std::chrono::steady_clock::time_point{};

std::uint32_t Hex(const Json& value)
{
    const auto text = value.get<std::string>();
    std::size_t used = 0;
    const auto result = std::stoul(text, &used, 16);
    if (used != text.size() || result > 0xFFFFFF) throw std::runtime_error("invalid local form id " + text);
    return static_cast<std::uint32_t>(result);
}

template <class T = RE::TESForm>
T* Lookup(std::uint32_t local, const char* plugin = kPlugin)
{
    auto* data = RE::TESDataHandler::GetSingleton();
    auto* form = local && data ? b21tfa::forms::LookupForm(local, plugin) : nullptr;
    return form ? form->As<T>() : nullptr;
}

RE::TESObjectREFR* LoadedRef(std::uint32_t local)
{
    auto* ref = Lookup<RE::TESObjectREFR>(local);
    auto* cell = ref ? ref->GetParentCell() : nullptr;
    return cell && cell->IsAttached() && !ref->IsDeleted() ? ref : nullptr;
}

double GameHours()
{
    auto* calendar = RE::Calendar::GetSingleton();
    return calendar && calendar->gameDaysPassed ? calendar->gameDaysPassed->GetValue() * 24.0 : 0.0;
}

float GlobalValue(std::uint32_t local, float fallback)
{
    auto* global = Lookup<RE::TESGlobal>(local);
    return global ? global->GetValue() : fallback;
}

std::string Name(std::uint32_t local)
{
    auto* form = Lookup(local);
    return form ? std::string(RE::TESFullName::GetFullName(*form)) : std::string();
}

std::string Replace(std::string text, std::string_view token, std::string_view value)
{
    for (auto at = text.find(token); at != std::string::npos; at = text.find(token, at + value.size()))
        text.replace(at, token.size(), value);
    return text;
}

void Notify(const std::string& text)
{
    if (!text.empty()) RE::SendHUDMessage::ShowHUDMessage(text.c_str(), nullptr, true, false);
}

std::string ObjectiveText(std::uint16_t index)
{
    auto* quest = Lookup<RE::TESQuest>(catalog.quest);
    if (!quest) return {};
    for (auto* objective : quest->objectives)
        if (objective && objective->index == index) return objective->displayText.c_str();
    return {};
}

const Site* FindSite(std::uint32_t location)
{
    const auto found = std::ranges::find(catalog.sites, location, [](const Site& site) { return site.def.location; });
    return found == catalog.sites.end() ? nullptr : &*found;
}

std::unordered_set<const RE::BGSLocation*> OwnedLocations()
{
    std::unordered_set<const RE::BGSLocation*> owned;
    auto* data = RE::TESDataHandler::GetSingleton();
    if (!data) return owned;
    for (auto* quest : data->GetFormArray<RE::TESQuest>()) {
        if (!quest || !(quest->data.flags & 1)) continue;
        if (quest->nonDormantLocation) owned.insert(quest->nonDormantLocation);
        RE::BSAutoReadLock lock(quest->aliasAccessLock);
        for (const auto& entry : quest->aliasedLocMap)
            if (entry.second) owned.insert(entry.second);
    }
    return owned;
}

bool Blocked(const Site& site, const std::unordered_set<const RE::BGSLocation*>& owned)
{
    auto* world = Lookup<RE::TESWorldSpace>(site.def.world);
    auto* location = Lookup<RE::BGSLocation>(site.def.location);
    if (!world || !location) return true;
    if (nukes::OverlapsZone(world->GetFormID(), site.def.center.x, site.def.center.y, catalog.tuning.discoverRadius)) return true;
    return std::ranges::any_of(owned, [location](const RE::BGSLocation* claimed) {
        return claimed == location || claimed->IsParent(location);
    });
}

// The region, reward and announcement toggles in the data are live-service switches, every region off,
// so Tales ignores them; bInfestations is the player's switch.
bool RegionEnabled(std::uint32_t region)
{
    return std::ranges::find(catalog.regions, region, &Region::location) != catalog.regions.end();
}

bool Aliased(RE::TESObjectREFR* ref)
{
    auto* aliases = ref->extraList ? ref->extraList->GetByType<RE::ExtraAliasInstanceArray>() : nullptr;
    if (!aliases) return false;
    RE::BSAutoReadLock lock(aliases->aliasArrayLock);
    return !aliases->aliasArray.empty();
}

bool Replaceable(RE::TESObjectREFR* ref)
{
    auto* actor = ref ? ref->As<RE::Actor>() : nullptr;
    auto* npc = actor ? actor->GetNPC() : nullptr;
    using Flag = RE::ACTOR_BASE_DATA::Flag;
    return actor && npc && actor != RE::PlayerCharacter::GetSingleton() && !actor->IsDead(false) &&
        !ref->IsDisabled() && !ref->IsDeleted() && !Aliased(ref) &&
        actor->boolFlags.none(RE::Actor::BOOL_FLAGS::kEssential, RE::Actor::BOOL_FLAGS::kProtected,
            RE::Actor::BOOL_FLAGS::kIsCommandedActor, RE::Actor::BOOL_FLAGS::kScenePackage) &&
        npc->actorData.actorBaseFlags.none(Flag::kUnique, Flag::kEssential, Flag::kProtected, Flag::kInvulnerable);
}

RE::TESNPC* Pick(std::uint32_t list)
{
    auto* leveled = Lookup<RE::TESLevCharacter>(list);
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!leveled || !player) return nullptr;
    const b21tfa::leveled::ScopedSubject subject{{player, nullptr}};
    RE::BSScrapArray<RE::CALCED_OBJECT> choices;
    leveled->CalculateCurrentFormList(static_cast<std::uint16_t>(std::max<std::int16_t>(1, player->GetLevel())), 1, choices);
    for (const auto& choice : choices)
        if (auto* npc = choice.object ? choice.object->As<RE::TESNPC>() : nullptr) return npc;
    return nullptr;
}

RE::TESObjectREFR* Spawn(RE::TESObjectREFR* anchor, RE::TESNPC* base)
{
    auto* data = RE::TESDataHandler::GetSingleton();
    auto* cell = anchor ? anchor->GetParentCell() : nullptr;
    if (!data || !base || !cell || !cell->worldSpace) return nullptr;
    RE::NEW_REFR_DATA request;
    request.object = base;
    request.world = cell->worldSpace;
    request.location = anchor->GetPosition();
    request.direction = anchor->data.angle;
    request.forcePersist = true;
    request.initiallyDisabled = true;
    const auto created = data->CreateReferenceAtLocation(request).get();
    return created ? created.get() : nullptr;
}

void Remove(std::uint32_t id)
{
    auto* ref = id ? RE::TESForm::GetFormByID<RE::TESObjectREFR>(id) : nullptr;
    if (!ref) return;
    ref->Disable();
    ref->SetWantsDelete(true);
    ref->MarkAsDeleted();
}

template <class Pack>
bool Dispatch(RE::TESForm* target, std::uint32_t typeID, const char* script, const char* method, Pack&& pack)
{
    auto* game = RE::GameVM::GetSingleton();
    const auto vm = game ? game->GetVM() : nullptr;
    if (!vm || !target) return false;
    auto& policy = vm->GetObjectHandlePolicy();
    const auto handle = policy.GetHandleForObject(typeID, target);
    if (handle == policy.EmptyHandle()) return false;
    std::vector<RE::BSScript::Variable> values;
    if (!pack(*vm, values)) return false;
    return vm->DispatchMethodCall(handle, script, method,
        [values = std::move(values)](RE::BSScrapArray<RE::BSScript::Variable>& out) {
            out.resize(static_cast<std::uint32_t>(values.size()));
            for (std::size_t i = 0; i < values.size(); ++i) out[static_cast<std::uint32_t>(i)] = values[i];
            return true;
        }, RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor>{});
}

void Empower(RE::Actor* boss, std::uint32_t serial)
{
    if (!legendaryapi::ForceRank(boss, static_cast<int>(catalog.bossRank)))
        spdlog::warn("infestations: boss {:08X} did not accept rank {}", boss->GetFormID(), catalog.bossRank);
    if (catalog.mutations.empty()) return;
    auto* spell = Lookup<RE::SpellItem>(catalog.mutations[Mix(serial) % catalog.mutations.size()]);
    const bool queued = spell && Dispatch(boss, RE::BSScript::GetVMTypeID<RE::Actor>(), "Actor", "AddSpell",
        [spell](RE::BSScript::IVirtualMachine& vm, std::vector<RE::BSScript::Variable>& values) {
            values.resize(2);
            values[1] = false;
            return papyrus::PackForm(vm, RE::BSScript::GetVMTypeID<RE::SpellItem>(), spell, values[0]);
        });
    spdlog::info("infestations: boss {:08X} mutation {:08X} queued={}", boss->GetFormID(), spell ? spell->GetFormID() : 0, queued);
}

void Announce(RE::TESObjectREFR* boss)
{
    if (auto* explosion = Lookup(catalog.explosion)) {
        Dispatch(boss, RE::BSScript::GetVMTypeID<RE::TESObjectREFR>(), "ObjectReference", "PlaceAtMe",
            [explosion](RE::BSScript::IVirtualMachine& vm, std::vector<RE::BSScript::Variable>& values) {
                values.resize(5);
                values[1] = 1;
                values[2] = false;
                values[3] = false;
                values[4] = true;
                return papyrus::PackForm(vm, RE::BSScript::GetVMTypeID<RE::TESForm>(), explosion, values[0]);
            });
    }
    if (auto* roar = Lookup(catalog.roar)) {
        Dispatch(roar, RE::BSScript::GetVMTypeID<RE::BGSSoundDescriptorForm>(), "Sound", "Play",
            [boss](RE::BSScript::IVirtualMachine& vm, std::vector<RE::BSScript::Variable>& values) {
                values.resize(1);
                return papyrus::PackForm(vm, RE::BSScript::GetVMTypeID<RE::TESObjectREFR>(), boss, values[0]);
            });
    }
    Notify(Name(catalog.bossMessage));
    Notify(ObjectiveText(555));
}

void TryEngage(Instance& instance, const Site& site)
{
    std::vector<RE::TESObjectREFR*> loadedRefs;
    for (const auto local : site.clear)
        if (auto* ref = LoadedRef(local)) loadedRefs.push_back(ref);
    if (loadedRefs.size() * 2 < site.clear.size()) return;
    const auto& faction = catalog.factions[instance.faction % catalog.factions.size()];
    std::vector<Change> mobs;
    for (auto* ref : loadedRefs) {
        if (!Replaceable(ref)) continue;
        auto* replacement = Spawn(ref, Pick(faction.mob));
        if (!replacement) continue;
        ref->Disable();
        replacement->Enable(false);
        mobs.push_back({ref->GetFormID(), replacement->GetFormID()});
    }
    std::optional<Change> bossSlot;
    for (const auto local : site.boss) {
        auto* ref = LoadedRef(local);
        if (!ref || !Replaceable(ref)) continue;
        ref->Disable();
        bossSlot = Change{ref->GetFormID(), 0};
        break;
    }
    const auto spawned = mobs.size();
    if (Engage(instance, std::move(mobs), bossSlot)) Notify(ObjectiveText(5));
    spdlog::info("infestations: engaged serial={} location={:06X} faction={} loaded={} spawned={} boss={:08X} phase={}",
        instance.serial, instance.location, faction.key, loadedRefs.size(), spawned,
        bossSlot ? bossSlot->original : 0, static_cast<std::uint32_t>(instance.phase));
}

void TrySpawnBoss(Instance& instance)
{
    RE::TESObjectREFR* anchor = instance.bossSlot ? RE::TESForm::GetFormByID<RE::TESObjectREFR>(instance.bossSlot->original) : nullptr;
    for (const auto& mob : instance.mobs) {
        if (anchor) break;
        anchor = RE::TESForm::GetFormByID<RE::TESObjectREFR>(mob.original);
    }
    auto* cell = anchor ? anchor->GetParentCell() : nullptr;
    if (!cell || !cell->IsAttached()) return;
    const auto& faction = catalog.factions[instance.faction % catalog.factions.size()];
    auto* boss = Spawn(anchor, Pick(faction.boss));
    auto* actor = boss ? boss->As<RE::Actor>() : nullptr;
    if (!actor) {
        BossSpawnFailed(instance, catalog.tuning);
        spdlog::warn("infestations: boss spawn failed serial={} attempts={} phase={}", instance.serial,
            instance.bossAttempts, static_cast<std::uint32_t>(instance.phase));
        return;
    }
    Empower(actor, instance.serial);
    boss->Enable(false);
    BossSpawned(instance, boss->GetFormID(), catalog.tuning);
    if (!instance.bossSlot) instance.bossSlot = Change{};
    instance.bossSlot->replacement = boss->GetFormID();
    Announce(boss);
    spdlog::info("infestations: boss {:08X} base={:08X} serial={} attempt={}", boss->GetFormID(),
        boss->GetObjectReference()->GetFormID(), instance.serial, instance.bossAttempts);
}

void Grant(const Instance& instance)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
    if (!player) return;
    {
        const auto xp = static_cast<std::int32_t>(GlobalValue(catalog.xp, 0));
        // Native dispatch fills no Papyrus defaults: RewardPlayerXP fails without abDirect.
        if (xp > 0 && vm) static_cast<RE::BSScript::IVirtualMachine*>(vm)->DispatchStaticCall("Game", "RewardPlayerXP",
            RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor>{}, xp, false);
        const auto caps = static_cast<std::int32_t>(GlobalValue(catalog.caps, 0));
        if (auto* item = Lookup<RE::TESBoundObject>(kCaps, "Fallout4.esm"); item && caps > 0)
            player->AddObjectToContainer(item, nullptr, caps, nullptr, RE::ITEM_REMOVE_REASON::kNone);
        const auto scrip = static_cast<std::int32_t>(GlobalValue(catalog.scrip, 0));
        if (auto* item = Lookup<RE::TESBoundObject>(catalog.scripItem); item && scrip > 0)
            player->AddObjectToContainer(item, nullptr, scrip, nullptr, RE::ITEM_REMOVE_REASON::kNone);
        spdlog::info("infestations: reward serial={} xp={} caps={} scrip={}", instance.serial, xp, caps, scrip);
        pets::OnInfestationReward();
    }
    Notify(Replace(Name(catalog.ended), "<Alias=HTOActiveInfestationLocation>", Name(instance.location)));
}

void Restore(Instance& instance)
{
    auto step = [](Change& change) {
        if (change.restored) return;
        Remove(change.replacement);
        change.replacement = 0;
        if (!change.original) { change.restored = true; return; }
        auto* original = RE::TESForm::GetFormByID<RE::TESObjectREFR>(change.original);
        if (!original) return;
        if (!change.initiallyDisabled) original->Enable(false);
        change.restored = true;
    };
    for (auto& mob : instance.mobs) step(mob);
    if (instance.bossSlot) step(*instance.bossSlot);
    if (FinishRestore(instance))
        spdlog::info("infestations: restored serial={} location={:06X} outcome={}", instance.serial, instance.location,
            static_cast<std::uint32_t>(instance.outcome));
}

void Advance(Instance& instance, const RE::NiPoint3& player, std::uint32_t playerWorld,
    const std::unordered_set<const RE::BGSLocation*>& owned, double now)
{
    const auto* site = FindSite(instance.location);
    if (!site) {
        Finish(instance, Outcome::Blocked);
        BeginRestore(instance, false);
    } else {
        if (Expire(instance, now)) spdlog::info("infestations: expired serial={}", instance.serial);
        if (instance.phase == Phase::Searching && Blocked(*site, owned) && Block(instance))
            spdlog::info("infestations: blocked serial={} location={:06X}", instance.serial, instance.location);
        auto* world = Lookup<RE::TESWorldSpace>(site->def.world);
        const bool sameWorld = world && world->GetFormID() == playerWorld;
        const Point here{player.x, player.y, player.z};
        const bool nearby = sameWorld && PlanarDistance(here, site->def.center) <= catalog.tuning.discoverRadius * 2;
        if (sameWorld && Discover(instance, here, site->def.center, catalog.tuning))
            Notify(std::format("{}: {}", Name(catalog.quest), site->name));
        if (instance.phase == Phase::Searching && nearby) TryEngage(instance, *site);
        if (ShowRemaining(instance, catalog.tuning)) Notify(ObjectiveText(55));
        if (WantsBoss(instance, catalog.tuning) && nearby) TrySpawnBoss(instance);
        if (instance.phase == Phase::BossActive) {
            auto* boss = RE::TESForm::GetFormByID<RE::Actor>(instance.boss);
            if (!boss || boss->IsDeleted()) BossLost(instance, catalog.tuning);
            else if (boss->IsDead(false)) BossKilled(instance, instance.boss);
        }
        if (state.ClaimReward(instance)) Grant(instance);
        BeginRestore(instance, nearby);
    }
    if (instance.phase == Phase::Restoring) Restore(instance);
}

std::vector<map::Fog> Fogs()
{
    std::vector<map::Fog> fogs;
    for (const auto& instance : state.active) {
        const auto* site = FindSite(instance.location);
        if (!site || !instance.Live()) continue;
        fogs.push_back({instance.serial, instance.fog.x, instance.fog.y, catalog.tuning.searchRadius,
            site->def.center.x, site->def.center.y, instance.discovered, site->name});
    }
    return fogs;
}

void Tick()
{
    std::lock_guard lock(mutex);
    if (!ready || !loaded) return;
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* cell = player ? player->GetParentCell() : nullptr;
    auto* main = RE::Main::GetSingleton();
    if (!player || !main || !main->gameActive) return;
    const auto clock = std::chrono::steady_clock::now();
    if (clock - lastHeavy >= std::chrono::seconds(1)) {
        lastHeavy = clock;
        const double now = GameHours();
        const auto owned = OwnedLocations();
        if (enabled && state.Occupied() < catalog.tuning.maxConcurrent && now >= state.lastRotation + catalog.tuning.rotationHours) {
            const auto count = catalog.sites.size();
            std::vector<SiteDef> defs;
            const auto blocked = std::make_unique<bool[]>(count), regions = std::make_unique<bool[]>(count);
            for (std::size_t i = 0; i < count; ++i) {
                defs.push_back(catalog.sites[i].def);
                blocked[i] = Blocked(catalog.sites[i], owned);
                regions[i] = RegionEnabled(catalog.sites[i].def.region);
            }
            const auto seed = (static_cast<std::uint64_t>(std::random_device{}()) << 32) ^ std::random_device{}();
            if (const auto chosen = state.Rotate(defs, std::span<const bool>(blocked.get(), count), std::span<const bool>(regions.get(), count),
                    static_cast<std::uint32_t>(catalog.factions.size()), catalog.tuning, now, seed)) {
                const auto& created = state.active.back();
                const auto& site = catalog.sites[*chosen];
                spdlog::info("infestations: started serial={} location={:06X} {} faction={} fog=({}, {}) expires={}",
                    created.serial, site.def.location, site.name, catalog.factions[created.faction].key,
                    created.fog.x, created.fog.y, created.expires);
                Notify(Replace(Name(catalog.started), "<Alias=HTOActiveInfestationRegion>", Name(site.def.region)));
            }
        }
        const auto playerWorld = cell && cell->worldSpace ? cell->worldSpace->GetFormID() : 0;
        for (auto& instance : state.active) Advance(instance, player->GetPosition(), playerWorld, owned, now);
        for (const auto location : state.Retire(catalog.tuning, now))
            spdlog::info("infestations: retired location={:06X}", location);
    }
    auto* world = Lookup<RE::TESWorldSpace>(catalog.sites.empty() ? 0 : catalog.sites.front().def.world);
    if (world && world->GetFormEditorID()) map::Update(world->GetFormEditorID(), Fogs());
}

class Deaths final : public RE::BSTEventSink<RE::TESDeathEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESDeathEvent& event, RE::BSTEventSource<RE::TESDeathEvent>*) override
    {
        if (!event.dead || !event.actorDying || !loaded) return RE::BSEventNotifyControl::kContinue;
        const auto id = event.actorDying->GetFormID();
        const auto epoch = generation.load();
        F4SE::GetTaskInterface()->AddTask([id, epoch] {
            if (epoch != generation) return;
            std::lock_guard lock(mutex);
            for (auto& instance : state.active) {
                if (MarkKilled(instance, id))
                    spdlog::info("infestations: mob {:08X} killed serial={} {}/{}", id, instance.serial, instance.Killed(), instance.mobs.size());
                if (BossKilled(instance, id)) spdlog::info("infestations: boss {:08X} killed serial={}", id, instance.serial);
            }
        });
        return RE::BSEventNotifyControl::kContinue;
    }
};
Deaths deaths;

// This catalog's ids are local to SeventySix.esm; every FormKey into it becomes the bare hex Parse reads.
void ToLocalIds(Json& value)
{
    if (value.is_string()) {
        if (const auto key = b21tfa::catalog::ParseFormKey(value.get_ref<const std::string&>()); key && key->plugin == "seventysix.esm")
            value = std::format("{:06X}", key->id);
    } else if (value.is_array() || value.is_object()) {
        for (auto& item : value) ToLocalIds(item);
    }
}

// Merges every active plugin's Infestations document (later wins); sites are SeventySix.esm's alone.
Json MergedCatalog()
{
    const auto documents = b21tfa::catalog::KnownDocuments("Infestations", 1);
    if (documents.empty()) throw std::runtime_error("converted catalog is missing");
    auto merged = b21tfa::catalog::MergedSettings(documents);
    merged["version"] = kContractVersion;
    const auto* sites = b21tfa::catalog::SeventySixOnly(documents, "sites");
    merged["sites"] = sites && sites->is_array() ? *sites : Json::array();
    merged["factions"] = b21tfa::catalog::MergedArrayBy(documents, "factions", [](const Json& row) -> std::optional<std::string> {
        const auto key = row.find("key");
        return key != row.end() && key->is_string() ? std::optional{key->get<std::string>()} : std::nullopt;
    });
    merged["regions"] = b21tfa::catalog::MergedArray(documents, "regions", {"location"});
    merged["mutations"] = Json::array();
    for (const auto& row : b21tfa::catalog::MergedArray(documents, "mutations", {"form"})) merged["mutations"].push_back(row.at("form"));
    ToLocalIds(merged);
    return merged;
}

Catalog Parse(const Json& data)
{
    if (data.at("version") != kContractVersion || data.at("plugin") != kPlugin) throw std::runtime_error("unsupported catalog");
    Catalog result;
    const auto& tuning = data.at("tuning");
    result.expireSeconds = tuning.at("expire_seconds");
    result.tuning.searchRadius = tuning.at("marker_radius");
    result.tuning.bossKillFraction = tuning.at("boss_kill_fraction");
    result.tuning.remainingFraction = tuning.at("remaining_fraction");
    const auto& forms = data.at("forms");
    result.quest = Hex(forms.at("quest"));
    result.started = Hex(forms.at("started_message"));
    result.ended = Hex(forms.at("ended_message"));
    result.bossMessage = Hex(forms.at("boss_message"));
    result.explosion = Hex(forms.at("boss_explosion"));
    result.roar = Hex(forms.at("boss_roar"));
    const auto& reward = data.at("reward");
    result.xp = Hex(reward.at("xp_global"));
    result.caps = Hex(reward.at("caps_global"));
    result.scrip = Hex(reward.at("scrip_global"));
    result.scripItem = Hex(reward.at("scrip_item"));
    result.bossRank = std::clamp(b21tfa::catalog::ValueOr(reward, "boss_rank", 4U), 1U, 5U);
    // An unreadable mutation, faction, region, site or site ref costs only itself.
    const auto each = [](const Json& rows, const char* what, auto&& read) {
        for (const auto& row : rows) {
            try {
                read(row);
            } catch (const std::exception& error) {
                spdlog::warn("infestations: skipped {} {}: {}", what, row.dump().substr(0, 80), error.what());
            }
        }
    };
    each(data.at("mutations"), "mutation", [&](const Json& row) { result.mutations.push_back(Hex(row)); });
    each(data.at("factions"), "faction", [&](const Json& row) {
        result.factions.push_back({row.at("key"), Hex(row.at("mob")), Hex(row.at("boss"))});
    });
    each(data.at("regions"), "region", [&](const Json& row) { result.regions.push_back({Hex(row.at("location"))}); });
    each(data.at("sites"), "site", [&](const Json& row) {
        Site site;
        site.def.location = Hex(row.at("location"));
        site.def.region = Hex(row.at("region"));
        site.def.world = Hex(row.at("world"));
        const auto& center = row.at("center");
        site.def.center = {center.at(0), center.at(1), center.at(2)};
        each(row.at("clear"), "site ref", [&](const Json& ref) { site.clear.push_back(Hex(ref)); });
        each(row.at("boss"), "site boss ref", [&](const Json& ref) { site.boss.push_back(Hex(ref)); });
        if (site.clear.empty() || site.boss.empty()) throw std::runtime_error("site without population");
        result.sites.push_back(std::move(site));
    });
    if (result.sites.empty() || result.factions.empty()) throw std::runtime_error("catalog has no sites or factions");
    return result;
}
}

bool Install()
{
    const auto ini = settings::Load();
    enabled = ini.GetBool("World", "bInfestations", true);
    try {
        auto parsed = Parse(MergedCatalog());
        std::erase_if(parsed.factions, [](const Faction& faction) {
            return !Lookup<RE::TESLevCharacter>(faction.mob) || !Lookup<RE::TESLevCharacter>(faction.boss);
        });
        const auto before = parsed.sites.size();
        std::erase_if(parsed.sites, [](const Site& site) {
            return !Lookup<RE::BGSLocation>(site.def.location) || !Lookup<RE::TESWorldSpace>(site.def.world);
        });
        if (parsed.factions.empty() || parsed.sites.empty() || !Lookup<RE::TESQuest>(parsed.quest))
            throw std::runtime_error("converted SeventySix records do not resolve");
        for (auto& site : parsed.sites) site.name = Name(site.def.location);
        parsed.tuning.maxConcurrent = static_cast<std::uint32_t>(std::clamp(static_cast<int>(ini.GetInt("World", "iMaxInfestations", 2)), 1, 6));
        parsed.tuning.rotationHours = std::clamp(static_cast<float>(ini.GetFloat("World", "fInfestationHours", 12.0F)), 1.0F, 720.0F);
        auto* calendar = RE::Calendar::GetSingleton();
        const float timescale = calendar && calendar->timeScale ? calendar->timeScale->GetValue() : 20.0F;
        parsed.tuning.expireHours = parsed.expireSeconds * std::max(1.0F, timescale) / 3600.0;
        catalog = std::move(parsed);
        spdlog::info("infestations: catalog sites={}/{} factions={} regions={} expire={:.1f} game hours enabled={}",
            catalog.sites.size(), before, catalog.factions.size(), catalog.regions.size(), catalog.tuning.expireHours, enabled);
    } catch (const std::exception& error) {
        spdlog::warn("infestations: unavailable: {}", error.what());
        return false;
    }
    map::Install();
    RE::TESDeathEvent::GetEventSource()->RegisterSink(&deaths);
    static std::once_flag ticking;
    std::call_once(ticking, [] { fusionframework::task::Every(std::chrono::milliseconds(250), [] { return loaded.load(); }, Tick); });
    ready = true;
    return true;
}

void BeforeLoad()
{
    ++generation;
    loaded = false;
    std::lock_guard lock(mutex);
    map::ClearSession();
}

void OnGameLoaded()
{
    std::lock_guard lock(mutex);
    lastHeavy = {};
    loaded = ready;
}

void Revert()
{
    std::lock_guard lock(mutex);
    state = {};
}

void Save(const F4SE::SerializationInterface* serial)
{
    std::lock_guard lock(mutex);
    if (!ready && state.active.empty() && state.rewarded.empty()) return;
    const auto bytes = Encode(state).dump();
    if (!serial->OpenRecord(kSaveTag, kJournalVersion) ||
        !serial->WriteRecordData(bytes.data(), static_cast<std::uint32_t>(bytes.size())))
        spdlog::error("infestations: could not save the site journal");
}

bool LoadRecord(const F4SE::SerializationInterface* serial, std::uint32_t type, std::uint32_t version, std::uint32_t length)
{
    if (type != kSaveTag) return false;
    std::string bytes(length, '\0');
    if (serial->ReadRecordData(bytes.data(), length) != length || version != kJournalVersion) {
        spdlog::error("infestations: unsupported site journal; starting with no active sites");
        return true;
    }
    try {
        auto decoded = Decode(Json::parse(bytes), [serial](std::uint32_t id) { return serial->ResolveFormID(id).value_or(0); });
        std::lock_guard lock(mutex);
        state = std::move(decoded);
        spdlog::info("infestations: restored journal active={} rewarded={}", state.active.size(), state.rewarded.size());
    } catch (const std::exception& error) {
        spdlog::error("infestations: invalid site journal: {}", error.what());
    }
    return true;
}
}
