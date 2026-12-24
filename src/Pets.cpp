#include "pch.h"
#include "fusionframework/PlayerUpdate.h"
#include "MenuRefs.h"
#include "CatalogReaderSupport.h"
#include "Pets.h"
#include "UiText.h"
#include "PetState.h"
#include "PetMenu.h"
#include "PetProgression.h"
#include "LegendaryPerks.h"
#include "PerkCards.h"
#include "NukeZones.h"
#include "LegendaryApi.h"
#include "FormLookup.h"
#include "HudProvider/Provider.h"
#include "PapyrusCompat.h"
#include "ScaleformTranslations.h"
#include "fusionui/Tasks.h"
#include <RE/N/NEW_REFR_DATA.h>
#include <RE/P/PowerArmor.h>
#include <RE/W/Workshop.h>
#include <atomic>
#include <fstream>
#include <mutex>

namespace b21tfa::pets {
namespace {
using Json = nlohmann::json;
constexpr unsigned kTag = kSaveTag;
struct Pet { std::uint32_t furniture{}, actor{}; Species species{}; };
std::vector<Pet> catalog;
Json source;
Json snapshot{{"pets", Json::array()}, {"ready", false}};
State state;
std::recursive_mutex mutex;
std::atomic_uint32_t generation{};
bool ready{}, loaded{}, seed{};
float tick{}, bank{};
std::vector<double> thresholds;
fusionhudprovider::ItemPreview preview;
std::uint32_t previewHome{};
float appliedCarry{};
struct AppliedProwess { std::uint32_t actor{}; float health{}, damage{}; } appliedProwess;
std::array<std::uint64_t, 3> pendingLegendary{};
void RefreshSnapshot();
float MaximumHealth(RE::Actor* actor, RE::ActorValueInfo* health)
{
    return actor->GetActorValue(*health) - actor->GetModifier(RE::ACTOR_VALUE_MODIFIER::kDamage, *health);
}

template<class T = RE::TESForm> T* Form(std::uint32_t id) { return id ? RE::TESForm::GetFormByID<T>(id) : nullptr; }
std::uint32_t Resolve(const Json& value)
{
    const auto* form = b21tfa::catalog::ResolveFormKey(value);
    return form ? form->GetFormID() : 0;
}
template<class T> T* Binding(const char* name) { return Form<T>(source.value("bindings", Json::object()).value(name, 0U)); }

std::uint64_t NodeUID(const Json& value)
{
    if (!value.is_string()) return 0;
    const auto& text = value.get_ref<const std::string&>();
    if (text.empty() || text.size() > 20 || text.find_first_not_of("0123456789") != std::string::npos) return 0;
    try { return std::stoull(text); } catch (...) { return 0; }
}

std::vector<std::uint64_t> Requirements(const Json& node)
{
    std::vector<std::uint64_t> result;
    for (const auto& value : node.value("requires", Json::array())) result.push_back(NodeUID(value));
    return result;
}

bool Deliverable(const Json& delivery)
{
    const auto kind = delivery.value("kind", std::string{});
    if (kind == "passive") {
        const auto family = delivery.value("family", std::string{});
        if (family == "grunt" || family == "infestation")
            return delivery.value("rank", 0U) >= 1 && delivery.value("rank", 0U) <= 3 &&
                delivery.value("count", 0U) >= 1 && delivery.value("count", 0U) <= 10;
        if (family == "fetch" || family == "nuke" || family == "fish") {
            const auto interval = delivery.value("interval", 1.0);
            return std::isfinite(interval) && interval > 0 &&
                delivery.contains("reward") && delivery["reward"].value("kind", std::string{}) == "item" && Deliverable(delivery["reward"]);
        }
        const auto magnitude = delivery.value("magnitude", 0.0F);
        return (family == "carry" || family == "prowess") && std::isfinite(magnitude) && magnitude > 0;
    }
    const auto count = delivery.value("count", 0LL);
    if (count <= 0 || count > INT_MAX) return false;
    if (kind == "perk_coins" || kind == "perk_packs") return true;
    return kind == "item" && Form<RE::TESBoundObject>(Resolve(delivery.value("form", Json{})));
}

Json ActivePassive(std::string_view family)
{
    auto* home = state.Find(state.worldHome);
    if (!loaded || !progression::Available() || !home || home->stored || !Form<RE::Actor>(home->actor)) return {};
    const auto species = static_cast<unsigned>(home->species);
    Json best;
    unsigned rank{};
    for (const auto& track : source["progression"]["tracks"]) {
        if (track.at("species") != species) continue;
        for (const auto& node : track["nodes"]) {
            const auto& claims = state.progress[species].claimed;
            if (std::ranges::find(claims, NodeUID(node.at("uid"))) == claims.end()) continue;
            const auto delivery = node.value("delivery", Json::object());
            if (delivery.value("family", std::string{}) != family || delivery.value("rank", 0U) <= rank || !Deliverable(delivery)) continue;
            best = delivery; rank = delivery.at("rank");
        }
    }
    return best;
}

bool Deliver(const Json& delivery);
void TickGifts(RE::PlayerCharacter* player, float delta)
{
    auto* home = state.Find(state.worldHome);
    if (!home || !loaded || !progression::Available()) return;
    auto& progress = state.progress[static_cast<unsigned>(home->species)];
    for (const auto* family : {"fetch", "nuke"}) {
        const auto passive = ActivePassive(family);
        if (passive.is_null()) continue;
        const bool nuke = std::string_view(family) == "nuke";
        auto* cell = player->GetParentCell();
        const auto position = player->GetPosition();
        const bool active = !nuke || (cell && cell->worldSpace && nukes::OverlapsZone(cell->worldSpace->GetFormID(), position.x, position.y, 0));
        AdvanceGift(nuke ? progress.nukeTime : progress.fetchTime, delta, passive.at("interval"), active,
            [&] { return Deliver(passive.at("reward")); });
    }
}

void QueueLegendary(std::string_view family)
{
    const auto passive = ActivePassive(family);
    if (passive.is_null()) return;
    auto& pending = pendingLegendary[passive.at("rank").get<unsigned>() - 1];
    const auto count = passive.at("count").get<unsigned>();
    if (pending <= UINT64_MAX - count) pending += count;
}

void GrantPendingLegendary(RE::PlayerCharacter* player)
{
    if (!loaded || !progression::Available()) return;
    for (unsigned i = 0; i < pendingLegendary.size(); ++i) {
        if (!pendingLegendary[i]) continue;
        if (legendaryapi::GenerateItem(player, static_cast<int>(i + 1))) --pendingLegendary[i];
        return;
    }
}

bool Deliver(const Json& delivery)
{
    if (!Deliverable(delivery)) return false;
    const auto kind = delivery.at("kind").get<std::string>();
    if (kind == "passive") return true;
    const auto count = delivery.at("count").get<std::uint32_t>();
    if (kind == "perk_coins") return legendary::CreditPerkCoins(count);
    if (kind == "perk_packs") return perkcards::GrantPacks(count);
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* item = Form<RE::TESBoundObject>(Resolve(delivery.at("form")));
    if (!player || !item) return false;
    player->AddObjectToContainer(item, nullptr, static_cast<std::int32_t>(count), nullptr, RE::ITEM_REMOVE_REASON::kNone);
    return true;
}

Json Board(unsigned selectedSpecies)
{
    auto tracks = source.at("progression").at("tracks");
    unsigned page{};
    for (unsigned i = 0; i < tracks.size(); ++i) {
        auto& track = tracks[i];
        const auto species = track.at("species").get<unsigned>();
        if (species >= state.progress.size() || thresholds.empty()) return {};
        if (species == selectedSpecies) page = i;
        const auto& progress = state.progress[species];
        const auto level = Level(progress.xp, thresholds);
        const auto start = thresholds[level - 1];
        const auto end = thresholds[std::min<std::size_t>(level, thresholds.size() - 1)];
        track["level"] = level;
        track["nextLevel"] = std::min<std::size_t>(level + 1, thresholds.size());
        track["fraction"] = end > start ? std::clamp((progress.xp - start) / (end - start), 0.0, 1.0) : 1.0;
        track["xpLabel"] = end > start ? i18n::Format("{} / {} XP", static_cast<unsigned>(progress.xp - start), static_cast<unsigned>(end - start)) : i18n::Text("MAX");
        for (auto& node : track["nodes"]) {
            const auto uid = NodeUID(node.at("uid"));
            node["claimed"] = std::ranges::find(progress.claimed, uid) != progress.claimed.end();
            node["claimable"] = CanClaim(progress, uid, node.at("level"), level, Requirements(node), loaded && progression::Available()) &&
                Deliverable(node.value("delivery", Json::object()));
        }
    }
    return {{"tracks", tracks}, {"page", page}};
}

void ReconcilePassives()
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* values = RE::ActorValue::GetSingleton();
    if (!player || !values) return;
    auto* home = state.Find(state.worldHome);
    auto* actor = home && !home->stored ? Form<RE::Actor>(home->actor) : nullptr;
    float carry{}, prowess = 1;
    if (loaded && progression::Available() && actor) {
        const auto species = static_cast<unsigned>(home->species);
        for (const auto& track : source["progression"]["tracks"]) {
            if (track.at("species") != species) continue;
            for (const auto& node : track["nodes"]) {
                const auto& claims = state.progress[species].claimed;
                if (std::ranges::find(claims, NodeUID(node.at("uid"))) == claims.end()) continue;
                const auto delivery = node.value("delivery", Json::object());
                if (delivery.value("kind", std::string{}) != "passive" || !Deliverable(delivery)) continue;
                if (!delivery.contains("magnitude")) continue;
                const auto magnitude = delivery.at("magnitude").get<float>();
                if (delivery.at("family") == "carry") carry = std::max(carry, magnitude);
                if (delivery.at("family") == "prowess") prowess = std::max(prowess, magnitude);
            }
        }
    }
    if (carry != appliedCarry) {
        player->ModActorValue(RE::ACTOR_VALUE_MODIFIER::kTemporary, *values->carryWeight, carry - appliedCarry);
        appliedCarry = carry;
    }
    const auto actorID = actor && progression::Available() ? actor->GetFormID() : 0;
    if (appliedProwess.actor && appliedProwess.actor != actorID) {
        if (auto* previous = Form<RE::Actor>(appliedProwess.actor)) {
            previous->ModActorValue(RE::ACTOR_VALUE_MODIFIER::kTemporary, *values->health, -appliedProwess.health);
            previous->ModActorValue(RE::ACTOR_VALUE_MODIFIER::kTemporary, *values->attackDamageMult, -appliedProwess.damage);
        }
        appliedProwess = {};
    }
    if (!actorID) return;
    appliedProwess.actor = actorID;
    const auto reconcile = [actor, prowess](RE::ActorValueInfo* value, float& applied) {
        const auto desired = PassiveBonus(actor->GetBaseActorValue(*value), prowess);
        if (desired != applied) actor->ModActorValue(RE::ACTOR_VALUE_MODIFIER::kTemporary, *value, desired - applied);
        applied = desired;
    };
    reconcile(values->health, appliedProwess.health);
    reconcile(values->attackDamageMult, appliedProwess.damage);
}

void ClaimNode(unsigned species, const std::string& uidText)
{
    std::lock_guard lock(mutex);
    if (!loaded || !progression::Available() || species >= state.progress.size()) return;
    const auto uid = NodeUID(uidText);
    for (const auto& track : source["progression"]["tracks"]) {
        if (track.at("species") != species) continue;
        for (const auto& node : track["nodes"]) {
            if (NodeUID(node.at("uid")) != uid) continue;
            auto& progress = state.progress[species];
            const auto delivery = node.value("delivery", Json::object());
            const bool claimed = Claim(progress, uid, node.at("level"), Level(progress.xp, thresholds), Requirements(node),
                loaded && progression::Available(), [&] { return Deliver(delivery); });
            spdlog::info("pets: claim species={} uid={} delivered={}", species, uid, claimed);
            ReconcilePassives();
            RefreshSnapshot();
            progression::Update(Board(species));
            return;
        }
    }
}

template<class T> bool Pack(RE::BSScript::IVirtualMachine& vm, RE::BSScript::Variable& value, T* form)
{ return papyrus::PackForm(vm, RE::BSScript::GetVMTypeID<T>(), form, value); }
template<class T> bool Pack(RE::BSScript::IVirtualMachine&, RE::BSScript::Variable& value, T primitive)
{ value = primitive; return true; }
template<class... Args> bool Call(RE::TESObjectREFR* target, const char* script, const char* method, Args... args)
{
    auto* game = RE::GameVM::GetSingleton();
    const auto vm = game ? game->GetVM() : nullptr;
    if (!vm || !target) return false;
    auto& policy = vm->GetObjectHandlePolicy();
    const auto type = target->As<RE::Actor>() ? RE::BSScript::GetVMTypeID<RE::Actor>() : RE::BSScript::GetVMTypeID<RE::TESObjectREFR>();
    const auto handle = policy.GetHandleForObject(type, target);
    if (handle == policy.EmptyHandle()) return false;
    std::vector<RE::BSScript::Variable> values(sizeof...(Args));
    unsigned i{};
    if (!(Pack(*vm, values[i++], args) && ...)) return false;
    return vm->DispatchMethodCall(handle, script, method,
        [values = std::move(values)](RE::BSScrapArray<RE::BSScript::Variable>& out) {
            out.resize(static_cast<std::uint32_t>(values.size()));
            for (unsigned j = 0; j < values.size(); ++j) out[j] = values[j];
            return true;
        }, RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor>{});
}
void Move(RE::Actor* actor, RE::TESObjectREFR* destination)
{ if (destination) Call(actor, "ObjectReference", "MoveTo", destination, 100.0F, 0.0F, 0.0F, false); }
void Link(RE::Actor* actor, RE::TESObjectREFR* target, const char* key)
{ if (auto* keyword = Binding<RE::BGSKeyword>(key)) actor->SetLinkedRef(target, keyword); }
unsigned PetLevel(const Home& home) { return Level(state.progress[static_cast<unsigned>(home.species)].xp, thresholds); }

void Configure(Home& home, bool move)
{
    auto* actor = Form<RE::Actor>(home.actor);
    auto* anchor = Form<RE::TESObjectREFR>(home.reference);
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!actor || !player) return;
    const bool world = state.worldHome == home.reference && !home.stored;
    if (home.stored) {
        Call(actor, "Actor", "SetPlayerTeammate", false, false, false);
        Call(actor, "Actor", "SetRestrained", false);
        if (auto* keyword = Binding<RE::BGSKeyword>("world_keyword")) actor->RemoveKeyword(keyword);
        actor->Disable(); return;
    }
    actor->Enable(false);
    Link(actor, player, "player_link");
    Link(actor, anchor, "home_link");
    Link(actor, anchor, "marker_link");
    Link(actor, player, "owner_link");
    if (auto* keyword = Binding<RE::BGSKeyword>("world_keyword")) {
        if (world && state.command != Command::Stay) actor->AddKeyword(keyword);
        else actor->RemoveKeyword(keyword);
    }
    Call(actor, "Actor", "SetGhost", !world);
    Call(actor, "Actor", "SetRestrained", world && state.command == Command::Stay);
    Call(actor, "Actor", "SetPlayerTeammate", world, false, true);
    if (!world || state.command == Command::Follow || state.command == Command::Stay) Call(actor, "Actor", "StopCombat");
    if (!home.name.empty() && actor->extraList) actor->extraList->SetOverrideName(home.name.c_str());
    if (auto* values = RE::ActorValue::GetSingleton(); values && values->aggression)
        actor->SetBaseActorValue(*values->aggression, world && state.command == Command::Attack ? 1.0F : 0.0F);
    if (move) Move(actor, world ? static_cast<RE::TESObjectREFR*>(player) : anchor);
    Call(actor, "Actor", "EvaluatePackage");
}

void Adopt(RE::TESObjectREFR* reference, bool placed = false)
{
    if (!reference || reference->IsDeleted() || reference->IsDisabled()) return;
    auto* workshopKeyword = forms::LookupForm<RE::BGSKeyword>(0x054BA6, "Fallout4.esm");
    if (!placed && (!workshopKeyword || !reference->GetLinkedRef(workshopKeyword))) return;
    auto* base = reference->GetObjectReference();
    const auto found = std::ranges::find(catalog, base ? base->GetFormID() : 0, &Pet::furniture);
    if (found == catalog.end()) return;
    const auto id = reference->GetFormID();
    if (auto* home = state.Find(id)) { home->stored = false; Configure(*home, false); return; }
    if (auto old = std::ranges::find(state.homes, found->furniture, &Home::furniture); old != state.homes.end()) {
        if (old->stored && state.ReplaceStored(found->furniture, id)) Configure(*state.Find(id), true);
        else spdlog::warn("pets: duplicate existing home {:08X} retained; canonical home {:08X}", id, old->reference);
        return;
    }
    auto* cell = reference->GetParentCell();
    auto* data = RE::TESDataHandler::GetSingleton();
    auto* npc = Form<RE::TESNPC>(found->actor);
    if (!cell || !data || !npc) return;
    RE::NEW_REFR_DATA request;
    request.object = npc;
    request.interior = cell->worldSpace ? nullptr : cell;
    request.world = cell->worldSpace;
    request.location = reference->GetPosition();
    request.location.x += 100;
    request.direction = reference->data.angle;
    request.forcePersist = true;
    // Same request as the engine's PlaceAtMe: an actor created disabled and enabled later stays in the low process
    // without 3D until its cell reloads; created enabled, AddReference moves it to high and loads it now.
    request.clearStillLoadingFlag = true;
    const auto created = data->CreateReferenceAtLocation(request).get();
    auto* actor = created ? created->As<RE::Actor>() : nullptr;
    if (!actor) { spdlog::error("pets: failed to create pet at home {:08X}", id); return; }
    if (state.AddHome({found->furniture, id, actor->GetFormID(), found->species})) {
        Configure(*state.Find(id), false);
        spdlog::info("pets: registered home {:08X}, actor {:08X}", id, actor->GetFormID());
    }
}

void Seed()
{
    std::vector<std::uint32_t> ids;
    {
        const auto& [forms, lock] = RE::TESForm::GetAllForms();
        RE::BSAutoReadLock guard{lock};
        if (forms) for (const auto& [id, form] : *forms)
            if (form && form->Is(RE::TESObjectREFR::FORM_ID)) ids.push_back(id);
    }
    std::ranges::sort(ids);
    for (auto id : ids) Adopt(Form<RE::TESObjectREFR>(id));
}

void Update(RE::PlayerCharacter* player, float delta)
{
    std::lock_guard lock(mutex);
    if (!loaded) return;
    if (!progression::Available() && (appliedCarry || appliedProwess.actor)) { ReconcilePassives(); RefreshSnapshot(); }
    if (seed) { seed = false; Seed(); for (auto& home : state.homes) Configure(home, false); RefreshSnapshot(); }
    if (previewHome) Preview(previewHome);
    auto* ui = RE::UI::GetSingleton();
    if (!std::isfinite(delta) || delta <= 0 || delta > 1 || (ui && ui->menuMode)) return;
    if (state.worldHome) bank = std::min(60.0F, bank + delta);
    if ((tick += delta) < 2) return;
    ReconcilePassives();
    TickGifts(player, tick);
    tick = 0;
    GrantPendingLegendary(player);
    for (auto& home : state.homes) {
        auto* actor = Form<RE::Actor>(home.actor);
        auto* anchor = Form<RE::TESObjectREFR>(home.reference);
        if (!actor || home.stored) continue;
        if (anchor && (anchor->IsDeleted() || anchor->IsDisabled())) { state.Store(home.reference); Configure(home, false); continue; }
        const bool world = home.reference == state.worldHome;
        auto* target = world ? static_cast<RE::TESObjectREFR*>(player) : anchor;
        if (!target || (world && state.command == Command::Stay)) continue;
        auto* actorCell = actor->GetParentCell();
        auto* targetCell = target->GetParentCell();
        const bool differentSpace = actorCell != targetCell && (!actorCell || !targetCell || !actorCell->worldSpace || actorCell->worldSpace != targetCell->worldSpace);
        if (differentSpace || actor->GetPosition().GetDistance(target->GetPosition()) > (world ? 2500.0F : 1800.0F))
            Move(actor, target);
        if (world && state.command == Command::Protect && player->IsInCombat() && !actor->IsInCombat())
            if (const auto enemy = player->currentCombatTarget.get(); enemy && enemy.get() != actor && !enemy->IsDead(false))
                Call(actor, "Actor", "StartCombat", enemy.get());
    }
    RefreshSnapshot();
}

class Watch final : public RE::BSTEventSink<RE::Workshop::ItemPlacedEvent>,
    public RE::BSTEventSink<RE::Workshop::ItemMovedEvent>, public RE::BSTEventSink<RE::Workshop::ItemDestroyedEvent>,
    public RE::BSTEventSink<RE::TESActivateEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::Workshop::ItemPlacedEvent& event, RE::BSTEventSource<RE::Workshop::ItemPlacedEvent>*) override
    { std::lock_guard lock(mutex); if (loaded) { Adopt(event.placedItem.get(), true); RefreshSnapshot(); } return RE::BSEventNotifyControl::kContinue; }
    RE::BSEventNotifyControl ProcessEvent(const RE::Workshop::ItemMovedEvent& event, RE::BSTEventSource<RE::Workshop::ItemMovedEvent>*) override
    { std::lock_guard lock(mutex); if (loaded && event.movedItem) if (auto* home = state.Find(event.movedItem->GetFormID())) Configure(*home, home->reference != state.worldHome); return RE::BSEventNotifyControl::kContinue; }
    RE::BSEventNotifyControl ProcessEvent(const RE::Workshop::ItemDestroyedEvent& event, RE::BSTEventSource<RE::Workshop::ItemDestroyedEvent>*) override
    { std::lock_guard lock(mutex); if (loaded && event.objectDestroyed) if (auto* home = state.Find(event.objectDestroyed->GetFormID())) { state.Store(home->reference); Configure(*home, false); } return RE::BSEventNotifyControl::kContinue; }
    RE::BSEventNotifyControl ProcessEvent(const RE::TESActivateEvent& event, RE::BSTEventSource<RE::TESActivateEvent>*) override
    {
        std::uint32_t selected{};
        { std::lock_guard lock(mutex); if (loaded && event.objectActivated && event.actionRef.get() == RE::PlayerCharacter::GetSingleton())
            for (const auto& home : state.homes) if (home.actor == event.objectActivated->GetFormID()) { selected = home.reference; break; } }
        if (selected) menu::Open(selected);
        return RE::BSEventNotifyControl::kContinue;
    }
} watch;
}

bool CanPlace(RE::TESObjectREFR* reference)
{
    std::lock_guard lock(mutex);
    if (!ready || !reference || !reference->GetObjectReference()) return true;
    return state.CanPlace(reference->GetObjectReference()->GetFormID(), reference->GetFormID());
}
bool HasActivePet() { std::lock_guard lock(mutex); return loaded && state.worldHome != 0; }
unsigned ActiveLevel() { std::lock_guard lock(mutex); const auto* home = state.Find(state.worldHome); return loaded && home ? PetLevel(*home) : 0; }

void AwardExperience(float amount, bool kill)
{
    std::lock_guard lock(mutex);
    auto* home = state.Find(state.worldHome);
    if (!loaded || !progression::Available() || !home || !std::isfinite(amount) || !(amount > 0) || thresholds.empty()) return;
    AwardXp(state.progress[static_cast<unsigned>(home->species)], thresholds,
        bank * source.value("xp_per_second", 1.0) * (kill ? 1.1 : 1.0), progression::Available());
    bank = 0;
    RefreshSnapshot();
}

void BeforeLoad() { ++generation; { std::lock_guard lock(mutex); loaded = false; bank = tick = 0; previewHome = 0; preview.Close(); snapshot = {{"pets", Json::array()}, {"ready", false}}; } menu::Close(); progression::Close(); }
void OnGameLoaded() { std::lock_guard lock(mutex); loaded = ready; seed = true; }
void Revert() { ++generation; std::lock_guard lock(mutex); state = {}; appliedCarry = 0; appliedProwess = {}; pendingLegendary = {}; bank = 0; snapshot = {{"pets", Json::array()}, {"ready", false}}; }

void Save(const F4SE::SerializationInterface* serial)
{
    std::lock_guard lock(mutex);
    Json data{{"world", state.worldHome}, {"command", static_cast<unsigned>(state.command)}, {"bank", bank}, {"homes", Json::array()}, {"progress", Json::array()}};
    for (const auto& home : state.homes) data["homes"].push_back({{"furniture", home.furniture}, {"reference", home.reference}, {"actor", home.actor},
        {"species", static_cast<unsigned>(home.species)}, {"name", home.name}, {"apparel", home.apparel}, {"stored", home.stored}});
    for (const auto& progress : state.progress) data["progress"].push_back({{"xp", progress.xp}, {"claimed", progress.claimed},
        {"fetchTime", progress.fetchTime}, {"nukeTime", progress.nukeTime}});
    data["applied"] = {{"carry", appliedCarry}, {"actor", appliedProwess.actor}, {"health", appliedProwess.health}, {"damage", appliedProwess.damage}};
    data["pendingLegendary"] = pendingLegendary;
    const auto bytes = data.dump();
    if (!serial->OpenRecord(kTag, 1) || !serial->WriteRecordData(bytes.data(), static_cast<unsigned>(bytes.size()))) spdlog::error("pets: save failed");
}
bool LoadRecord(const F4SE::SerializationInterface* serial, unsigned type, unsigned version, unsigned length)
{
    if (type != kTag) return false;
    if (version != 1 || length > 1024 * 1024) { spdlog::error("pets: unsupported save record"); return true; }
    std::string bytes(length, '\0');
    if (serial->ReadRecordData(bytes.data(), length) != length) return true;
    try {
        const auto data = Json::parse(bytes);
        State next;
        const auto resolve = [serial](const Json& value) { return serial->ResolveFormID(value.get<unsigned>()).value_or(0); };
        for (const auto& row : data.at("homes")) {
            Home home{resolve(row.at("furniture")), resolve(row.at("reference")), resolve(row.at("actor")), static_cast<Species>(row.at("species").get<unsigned>())};
            home.name = row.at("name").get<std::string>(); home.stored = row.at("stored").get<bool>();
            if (row.at("apparel").is_array()) {
                for (const auto& item : row.at("apparel")) if (const auto resolved = resolve(item)) home.apparel.push_back(resolved);
            } else if (const auto resolved = resolve(row.at("apparel"))) home.apparel.push_back(resolved);
            if (!home.reference) { home.reference = home.actor; home.stored = true; }
            next.AddHome(std::move(home));
        }
        next.Assign(resolve(data.at("world")));
        const auto command = data.at("command").get<unsigned>();
        if (command <= static_cast<unsigned>(Command::Attack)) next.command = static_cast<Command>(command);
        if (data.at("progress").size() != next.progress.size()) throw std::runtime_error("invalid species count");
        for (unsigned i = 0; i < next.progress.size(); ++i) {
            const auto& row = data["progress"][i];
            const auto xp = row.at("xp").get<double>();
            if (!std::isfinite(xp) || xp < 0) throw std::runtime_error("invalid XP");
            next.progress[i] = {xp, row.at("claimed").get<std::vector<std::uint64_t>>()};
            const auto timer = [&row](const char* name) { const auto value = row.value(name, 0.0); return std::isfinite(value) && value >= 0 ? value : 0.0; };
            next.progress[i].fetchTime = timer("fetchTime"); next.progress[i].nukeTime = timer("nukeTime");
        }
        const auto applied = data.value("applied", Json::object());
        const auto finite = [&applied](const char* key) { const auto value = applied.value(key, 0.0F); return std::isfinite(value) && value >= 0 ? value : 0.0F; };
        const auto carry = finite("carry");
        const AppliedProwess prowess{serial->ResolveFormID(applied.value("actor", 0U)).value_or(0), finite("health"), finite("damage")};
        const auto pending = data.value("pendingLegendary", std::array<std::uint64_t, 3>{});
        const auto savedBank = data.value("bank", 0.0F);
        std::lock_guard lock(mutex); state = std::move(next);
        appliedCarry = carry; appliedProwess = prowess; pendingLegendary = pending;
        bank = std::isfinite(savedBank) ? std::clamp(savedBank, 0.0F, 60.0F) : 0;
    } catch (const std::exception& error) { spdlog::error("pets: invalid save: {}", error.what()); }
    return true;
}

namespace {
std::uint32_t Count(RE::TESObjectREFR* owner, RE::TESBoundObject* object)
{
    auto* inventory = owner ? owner->inventoryList : nullptr;
    if (!inventory || !object) return 0;
    RE::BSAutoReadLock lock{inventory->rwLock};
    for (const auto& item : inventory->data) if (item.object == object) return item.GetCount();
    return 0;
}
void Transfer(RE::TESObjectREFR* from, RE::TESObjectREFR* to, RE::TESBoundObject* object)
{
    if (!from || !to || !object || !Count(from, object)) return;
    RE::TESObjectREFR::RemoveItemData removal{object, 1};
    removal.otherContainer = to;
    from->RemoveItem(removal);
}
void RefreshSnapshot()
{
    auto* values = RE::ActorValue::GetSingleton();
    auto* player = RE::PlayerCharacter::GetSingleton();
    snapshot = {{"ready", loaded}, {"world", state.worldHome}, {"thresholds", thresholds}, {"pets", Json::array()}};
    for (const auto& home : state.homes) {
        auto* actor = Form<RE::Actor>(home.actor);
        const auto level = PetLevel(home);
        const auto xp = state.Progress(home.reference).xp;
        const auto start = thresholds.empty() ? 0 : thresholds[std::min<std::size_t>(level - 1, thresholds.size() - 1)];
        const auto end = thresholds.empty() ? 0 : thresholds[std::min<std::size_t>(level, thresholds.size() - 1)];
        std::string name = home.name;
        if (name.empty() && actor && actor->GetObjectReference()) name = RE::TESFullName::GetFullName(*actor->GetObjectReference());
        Json row{{"id", home.reference}, {"name", name}, {"species", static_cast<unsigned>(home.species)},
            {"level", level}, {"xp", xp}, {"xpStart", start}, {"xpNext", end}, {"stored", home.stored},
            {"world", state.worldHome == home.reference}, {"command", static_cast<unsigned>(state.command)},
            {"hp", actor && values ? actor->GetActorValue(*values->health) : 0},
            {"maxHP", actor && values ? MaximumHealth(actor, values->health) : 0}, {"apparel", home.apparel},
            {"clothes", Json::array()}};
        for (const auto& clothing : source.value("apparel", Json::array())) {
            const auto id = clothing.value("form", 0U);
            auto* item = Form<RE::TESObjectARMO>(id);
            const bool equipped = std::ranges::find(home.apparel, id) != home.apparel.end();
            if (item && clothing.value("species", 99U) == static_cast<unsigned>(home.species) && (equipped || Count(player, item)))
                row["clothes"].push_back({{"id", id}, {"name", RE::TESFullName::GetFullName(*item)}, {"equipped", equipped}});
        }
        snapshot["pets"].push_back(std::move(row));
    }
}
void Act(const std::string& action, std::uint32_t id, const std::string& value)
{
    std::lock_guard lock(mutex);
    auto* home = state.Find(id);
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* actor = home ? Form<RE::Actor>(home->actor) : nullptr;
    if (!loaded || !home || !actor || !player) return;
    if (action == "assign" || action == "dismiss") {
        const auto old = state.worldHome;
        if (action == "assign" && (!Binding<RE::TESPackage>("follow") || !Binding<RE::BGSKeyword>("world_keyword"))) return;
        if (state.Assign(action == "dismiss" ? 0 : id)) {
            bank = 0;
            if (auto* previous = state.Find(old)) Configure(*previous, true);
            Configure(*home, true);
        }
    } else if (action == "follow" || action == "stay" || action == "protect" || action == "attack") {
        if (state.worldHome != id) return;
        state.command = action == "stay" ? Command::Stay : action == "protect" ? Command::Protect : action == "attack" ? Command::Attack : Command::Follow;
        Configure(*home, false);
        if (action == "attack") if (const auto target = player->currentCombatTarget.get(); target && target.get() != actor && !target->IsDead(false))
            Call(actor, "Actor", "StartCombat", target.get());
    } else if (action == "rename") {
        if (value.find('\0') != std::string::npos || value.size() > 4096) return;
        home->name = value;
        if (actor->extraList) actor->extraList->SetOverrideName(value.empty() ? RE::TESFullName::GetFullName(*actor->GetObjectReference()).data() : value.c_str());
    } else if (action == "pet" || action == "speak" || action == "sit") {
        const auto species = std::to_string(static_cast<unsigned>(home->species));
        const auto interactions = source.value("interactions", Json::object());
        auto* idle = Form<RE::TESIdleForm>(interactions.value(species, Json::object()).value(action, 0U));
        if (!idle || home->stored || actor->IsInCombat() || actor->GetPosition().GetDistance(player->GetPosition()) > 350) return;
        if (action == "pet") {
            auto* camera = RE::PlayerCamera::GetSingleton();
            const char* key = camera && camera->QCameraEquals(RE::CameraState::kFirstPerson) ? "player_pet_first" : "player_pet";
            if (RE::PowerArmor::ActorInPowerArmor(*player)) key = "player_pet_pa";
            if (auto* paired = Binding<RE::TESIdleForm>(key)) Call(player, "Actor", "PlayIdleWithTarget", paired, static_cast<RE::TESObjectREFR*>(actor));
        }
        Call(actor, "Actor", "PlayIdleWithTarget", idle, static_cast<RE::TESObjectREFR*>(player));
    } else if (action == "equip" || action == "unequip") {
        const auto wanted = action == "unequip" ? 0U : static_cast<unsigned>(std::stoul(value));
        if (std::ranges::find(home->apparel, wanted) != home->apparel.end()) return;
        RE::TESObjectARMO* item{};
        std::vector<std::string> slots;
        if (wanted) for (const auto& clothing : source.value("apparel", Json::array()))
            if (clothing.value("form", 0U) == wanted && clothing.value("species", 99U) == static_cast<unsigned>(home->species)) {
                item = Form<RE::TESObjectARMO>(wanted); slots = clothing.value("slots", std::vector<std::string>{});
            }
        if (wanted && (!item || !Count(player, item))) return;
        std::erase_if(home->apparel, [&](unsigned equipped) {
            bool conflict = !wanted;
            for (const auto& clothing : source.value("apparel", Json::array())) if (clothing.value("form", 0U) == equipped)
                for (const auto& slot : clothing.value("slots", std::vector<std::string>{}))
                    conflict |= std::ranges::find(slots, slot) != slots.end();
            if (conflict) if (auto* previous = Form<RE::TESObjectARMO>(equipped)) {
                Call(actor, "Actor", "UnequipItem", static_cast<RE::TESForm*>(previous), false, true);
                Transfer(actor, player, previous);
            }
            return conflict;
        });
        if (item) {
            Transfer(player, actor, item);
            Call(actor, "Actor", "EquipItem", static_cast<RE::TESForm*>(item), false, true);
            home->apparel.push_back(wanted);
        }
    } else if (action == "progression") {
        if (!progression::Available()) return;
        ClosePreview();
        progression::Open(Board(static_cast<unsigned>(home->species)));
    } else if (action == "heal") {
        auto* values = RE::ActorValue::GetSingleton();
        auto* stim = Binding<RE::TESBoundObject>("stimpak");
        if (!values || !stim || !Count(player, stim) || actor->GetActorValue(*values->health) >= MaximumHealth(actor, values->health)) return;
        RE::TESObjectREFR::RemoveItemData removal{stim, 1}; player->RemoveItem(removal);
        actor->RestoreActorValue(*values->health, MaximumHealth(actor, values->health));
    }
    ReconcilePassives();
    RefreshSnapshot();
}
}

Json Snapshot() { std::lock_guard lock(mutex); auto result = snapshot; result["progressionAvailable"] = loaded && progression::Available(); return result; }
void OnFishCaught()
{
    std::lock_guard lock(mutex);
    const auto passive = ActivePassive("fish");
    if (!passive.is_null()) Deliver(passive.at("reward"));
}
void OnGruntReward() { std::lock_guard lock(mutex); QueueLegendary("grunt"); }
void OnInfestationReward() { std::lock_guard lock(mutex); QueueLegendary("infestation"); }
void Request(std::string action, std::uint32_t home, std::string value)
{
    const auto stamp = generation.load();
    fusionui::QueueGameTask([stamp, action = std::move(action), home, value = std::move(value)] {
        if (stamp != generation) return;
        try {
            if (action == "preview") Preview(home);
            else if (action == "close_preview") ClosePreview();
            else if (action == "claim") ClaimNode(home, value);
            else Act(action, home, value);
        } catch (const std::exception& error) { spdlog::warn("pets: rejected {}: {}", action, error.what()); }
    });
}
void Preview(std::uint32_t home)
{
    std::lock_guard lock(mutex);
    if (!loaded) return;
    if (const auto* ui = RE::UI::GetSingleton(); ui && menurefs::IsOpen("B21_TFAPetProgression")) return;
    if (previewHome != home) { preview.Close(); previewHome = home; }
    const auto* row = state.Find(home);
    const auto* actor = row ? Form<RE::Actor>(row->actor) : nullptr;
    if (actor) {
        preview.Show(actor->GetObjectReference(), actor->extraList.get(), 0.65F, 0.34F, "B21_TFAPetPreview");
        preview.Display();
    }
}
void ClosePreview() { std::lock_guard lock(mutex); previewHome = 0; preview.Close(); }

void Install()
{
    if (ready) return;
    try {
        const auto documents = b21tfa::catalog::KnownDocuments("Pets", 1);
        if (documents.empty()) { spdlog::warn("pets: no Pets catalog for the active plugins; disabled"); return; }
        source = b21tfa::catalog::MergedSettings(documents);
        source["pets"] = b21tfa::catalog::MergedArray(documents, "pets", {"actor"});
        source["apparel"] = b21tfa::catalog::MergedArray(documents, "apparel", {"form"});
        for (auto& [key, value] : source["bindings"].items()) value = Resolve(value);
        for (auto& [species, actions] : source["interactions"].items()) for (auto& [action, value] : actions.items()) value = Resolve(value);
        for (auto& clothing : source["apparel"]) clothing["form"] = Resolve(clothing["form"]);
        for (const auto& row : source.at("pets")) {
            const auto furniture = Resolve(row["home"]), actor = Resolve(row["actor"]);
            const auto species = b21tfa::catalog::ValueOr(row, "species", "");
            const std::array names{"dog", "cat", "radhog", "deathclaw"};
            const auto found = std::ranges::find(names, species);
            if (Form<RE::TESFurniture>(furniture) && Form<RE::TESNPC>(actor) && found != names.end())
                catalog.push_back({furniture, actor, static_cast<Species>(found - names.begin())});
        }
        if (catalog.empty() || !Binding<RE::TESPackage>("sandbox")) throw std::runtime_error("pet forms missing");
        thresholds = source.value("xp_thresholds", std::vector<double>{0});
        if (thresholds.empty() || thresholds.front() != 0 || !std::ranges::is_sorted(thresholds)) throw std::runtime_error("invalid XP thresholds");
        for (const auto& pet : catalog) {
            auto* npc = Form<RE::TESNPC>(pet.actor);
            npc->actorData.actorBaseFlags.set(RE::ACTOR_BASE_DATA::Flag::kEssential);
            npc->actorData.actorBaseFlags.reset(RE::ACTOR_BASE_DATA::Flag::kRespawn);
            npc->actorData.actorBaseFlags.reset(RE::ACTOR_BASE_DATA::Flag::kInvulnerable);
            npc->actorData.actorBaseFlags.reset(RE::ACTOR_BASE_DATA::Flag::kIsGhost);
            auto& packages = npc->aiPackList.listPackages;
            packages.clear();
            auto tail = packages.before_begin();
            if (auto* follow = Binding<RE::TESPackage>("follow")) tail = packages.insert_after(tail, follow);
            packages.insert_after(tail, Binding<RE::TESPackage>("sandbox"));
        }
    } catch (const std::exception& error) { spdlog::error("pets: {}", error.what()); return; }
    RE::Workshop::RegisterForItemPlaced(&watch);
    RE::Workshop::RegisterForItemMoved(&watch);
    RE::Workshop::RegisterForItemDestroyed(&watch);
    RE::TESActivateEvent::GetEventSource()->RegisterSink(&watch);
    fusionframework::player::OnUpdate(390, Update);
    menu::Install();
    try { progression::Install(source.value("progression", Json::object())); }
    catch (const std::exception& error) { spdlog::warn("pets: optional progression disabled: {}", error.what()); }
    ready = true;
    spdlog::info("pets: installed {} variants", catalog.size());
}
}
