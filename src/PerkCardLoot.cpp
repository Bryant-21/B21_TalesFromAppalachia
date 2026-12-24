#include "pch.h"
#include "PerkCardLoot.h"
#include "PerkCardLootCatalog.h"
#include "PerkCardLootLists.h"
#include "PerkCards.h"
#include "PerkVaultBoy.h"
#include "FormLookup.h"
#include "DailyOps.h"
#include <fstream>
#include <mutex>
#include <random>

namespace b21tfa::perkloot {
namespace {
constexpr std::uint32_t kSaveTag = 0x50434c54;
constexpr std::uint32_t kMaxSaveBytes = 16 * 1024 * 1024;
std::recursive_mutex mutex;
Catalog catalog;
Lists rewards;
Receipts receipts;
std::map<std::string, RE::TESForm*> forms;
std::map<std::string, std::pair<std::string, unsigned>> sourcePerks;
std::map<std::uint32_t, std::string> containers;
std::map<std::uint32_t, RE::ActorValueInfo*> actorValues;
std::set<std::uint32_t> pending;
std::uint64_t generation{};
bool installed{}, loaded{}, validSave{true}, seenRecord{};
std::vector<std::pair<unsigned, std::vector<std::uint8_t>>> preserved;
std::mt19937 generator{std::random_device{}()};
REL::Relocation<void (*)(RE::TESObjectREFR*, bool)> resetReference;
REL::Relocation<void (*)(RE::Actor*, bool)> resetActor;

float Roll() { return std::generate_canonical<float, 24>(generator); }

std::optional<float> EngineCondition(RE::PlayerCharacter& player, RE::TESForm* parameter, const char* name)
{
    auto* command = RE::SCRIPT_FUNCTION::LocateScriptCommand(name);
    if (!parameter || !command || !command->conditionFunction) return std::nullopt;
    RE::ConditionCheckParams params{};
    params.actionRef = &player;
    params.targetRef = &player;
    params.scopeActor = &player;
    float result{};
    if (!command->conditionFunction(params, parameter, nullptr, result) || !std::isfinite(result)) return std::nullopt;
    return result;
}

RE::TESForm* Resolve(const nlohmann::json& binding)
{
    if (binding.is_null()) return nullptr;
    return b21tfa::forms::LookupForm(itemrules::ParseHex(binding.at("object_id").get<std::string>()),
        binding.at("plugin").get<std::string>());
}

void ResetReference(RE::TESObjectREFR* ref, bool leveledOnly)
{
    resetReference(ref, leveledOnly);
    std::lock_guard lock(mutex);
    if (loaded && ref) receipts.Reset(ref->formID);
}
void ResetActor(RE::Actor* actor, bool leveledOnly)
{
    resetActor(actor, leveledOnly);
    std::lock_guard lock(mutex);
    if (loaded && actor) receipts.Reset(actor->formID);
}

class DeleteSink final : public RE::BSTEventSink<RE::TESFormDeleteEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESFormDeleteEvent& event,
        RE::BSTEventSource<RE::TESFormDeleteEvent>*) override
    {
        std::lock_guard lock(mutex);
        if (loaded) receipts.Reset(event.formID);
        return RE::BSEventNotifyControl::kContinue;
    }
} deleteSink;

bool Keyword(RE::TESForm* form, RE::TESForm* keyword)
{
    const auto* keywords = form ? form->As<RE::BGSKeywordForm>() : nullptr;
    const auto* target = keyword ? keyword->As<RE::BGSKeyword>() : nullptr;
    return keywords && target && keywords->HasKeyword(target);
}
}

bool Install()
{
    std::lock_guard lock(mutex);
    if (installed) return true;
    try {
        const auto& document = perkcards::CatalogJson();
        if (document.is_null()) return false;
        catalog = Catalog::Read(document);
        for (const auto& reason : catalog.unavailable) spdlog::warn("loot perks: unavailable {}", reason);
        if (!document.contains("loot_catalog")) {
            spdlog::warn("loot perks: source container reward metadata missing; regenerate BACUP catalog");
            return false;
        }
        rewards = Lists::Read(document);
        for (auto& [_, list] : rewards.lists) for (auto& entry : list.entries) if (!entry.countGlobal.empty()) {
            const auto* global = b21tfa::forms::LookupForm<RE::TESGlobal>(itemrules::ParseHex(std::string_view(entry.countGlobal).substr(0, 6)),
                entry.countGlobal.substr(7));
            if (!global || !std::isfinite(global->GetValue()) || global->GetValue() < 0 || global->GetValue() > 100000) continue;
            entry.count = global->GetValue();
            entry.countGlobal.clear();
        }
        for (const auto& [key, binding] : document.at("target_forms").items()) {
            auto* form = Resolve(binding);
            if (form) forms.emplace(key, form);
            if (form && binding.at("signature") == "AVIF")
                actorValues.emplace(itemrules::ParseHex(std::string_view(key).substr(0, 6)), form->As<RE::ActorValueInfo>());
        }
        for (auto it = catalog.cards.begin(); it != catalog.cards.end();) {
            bool valid = true;
            for (const auto& rank : it->second) for (const auto& entry : rank) {
                for (const auto& item : entry.items) valid &= forms.contains(item.form);
                for (const auto& actor : entry.actors) valid &= forms.contains(actor);
            }
            if (!valid) { spdlog::warn("loot perks: condition forms unavailable for {}", it->first); it = catalog.cards.erase(it); }
            else ++it;
        }
        for (const auto& card : document.at("cards")) {
            unsigned rank{};
            for (const auto& row : card.at("ranks"))
                sourcePerks.emplace(row.at("source_perk").get<std::string>(),
                    std::pair{card.at("key").get<std::string>(), ++rank});
        }
        rewards.Prune([&](const ListEntry& entry) {
            const auto found = forms.find(entry.form);
            return entry.countGlobal.empty() && found != forms.end() && found->second->As<RE::TESBoundObject>() &&
                !found->second->Is(RE::ENUM_FORM_ID::kLVLI);
        });
        for (const auto& reason : rewards.skipped) spdlog::warn("loot perks: skipped {}", reason);
        for (const auto& [key, _] : rewards.containers)
            if (const auto found = forms.find(key); found != forms.end()) containers.emplace(found->second->formID, key);
        resetReference = REL::Relocation<std::uintptr_t>{RE::VTABLE::TESObjectREFR[0]}.write_vfunc(0xb1, ResetReference);
        resetActor = REL::Relocation<std::uintptr_t>{RE::VTABLE::Actor[0]}.write_vfunc(0xb1, ResetActor);
        RE::TESFormDeleteEvent::GetEventSource()->RegisterSink(&deleteSink);
        installed = true;
        spdlog::info("loot perks: {} cards, {} source container bindings and {} reward lists ready",
            catalog.cards.size(), containers.size(), rewards.lists.size());
        return true;
    } catch (const std::exception& error) {
        spdlog::error("loot perks: generated catalog unavailable: {}", error.what());
        return false;
    }
}

bool Ready(std::string_view card, unsigned rank)
{
    std::lock_guard lock(mutex);
    const auto found = catalog.cards.find(std::string(card));
    return installed && found != catalog.cards.end() && rank && rank <= found->second.size();
}

static void Apply(RE::TESObjectREFR& container)
{
    const auto active = perkcards::EffectiveCardRanks();
    const auto enabled = perkcards::Enabled();
    std::lock_guard lock(mutex);
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* actor = container.As<RE::Actor>();
    auto* base = container.GetObjectReference();
    if (!installed || !loaded || !validSave || !enabled || !player || &container == player ||
        !base || container.IsDeleted() || (actor && !actor->IsDead(true)) ||
        (!actor && !base->Is(RE::ENUM_FORM_ID::kCONT))) return;
    if (!actor && (container.IsCreated() || !containers.contains(base->formID) ||
        (container.GetHasOwner() && container.IsAnOwner(player, true, true)))) return;
    if (actor) {
        const auto* file = base->GetFile(0);
        if (!file || _stricmp(file->filename, "SeventySix.esm") != 0) return;
    }
    if (!container.inventoryList) {
        if (auto* object = base->As<RE::TESObjectCONT>()) container.CreateInventoryList(object);
        else if (auto* npc = base->As<RE::TESNPC>()) container.CreateInventoryList(npc);
    }
    if (!container.inventoryList || !receipts.Begin(container.formID)) return;
    std::map<RE::TESBoundObject*, std::uint32_t> additions;
    std::map<RE::TESBoundObject*, std::uint32_t> inventory;
    std::set<RE::TESBoundObject*> protectedItems;
    {
        RE::BSAutoReadLock inventoryLock(container.inventoryList->rwLock);
        for (auto& item : container.inventoryList->data) {
            if (!item.object) continue;
            std::uint64_t count{};
            std::uint32_t index{};
            for (const auto* stack = item.stackData.get(); stack; stack = stack->nextStack.get(), ++index) {
                if (item.IsQuestObject(index)) protectedItems.insert(item.object);
                count += stack->count;
            }
            if (count <= 1000000 && !protectedItems.contains(item.object))
                inventory[item.object] = static_cast<std::uint32_t>(count);
        }
    }
    const auto source = [&](std::uint32_t id) { return std::format("{:06X}:SeventySix.esm", id); };
    const auto evaluate = [&](const itemrules::PerkCondition& test) -> std::optional<float> {
        if (test.function == 14) {
            const auto value = actorValues.find(test.parameter1);
            if (value != actorValues.end() && value->second) return player->GetActorValue(*value->second);
        } else if (test.function == 77) return Roll() * 100;
        else if (test.function == 448) {
            const auto binding = sourcePerks.find(source(test.parameter1));
            if (binding == sourcePerks.end()) return 0.0F;
            const auto rank = active.find(binding->second.first);
            return rank != active.end() && rank->second >= binding->second.second ? 1.0F : 0.0F;
        } else if (test.function == 74 || test.function == 682) {
            const auto form = forms.find(source(test.parameter1));
            return form == forms.end() ? std::nullopt
                : EngineCondition(*player, form->second, test.function == 74 ? "GetGlobalValue" : "WornHasKeyword");
        } else if (test.function == 5002) return dailyops::OperationActive() ? 1.0F : 0.0F;
        // FO76-only state Tales has no source for; answered 0, as the leveled-list conditions do.
        else if (test.function == 5006) return 0.0F;
        return std::nullopt;
    };
    if (const auto binding = containers.find(base->formID); binding != containers.end())
        for (const auto& [list, count] : rewards.containers.at(binding->second)) {
            std::map<RE::TESBoundObject*, std::uint32_t> drawn;
            const bool valid = rewards.Draw(list, count, player->GetLevel(), evaluate, Roll, [&](const std::string& key, unsigned quantity) {
                if (const auto target = forms.find(key); target != forms.end())
                    if (auto* object = target->second->As<RE::TESBoundObject>(); object && !protectedItems.contains(object))
                        drawn[object] += quantity;
            });
            if (valid) for (const auto& [item, quantity] : drawn) additions[item] += quantity;
            else spdlog::warn("loot perks: refused invalid or cyclic reward list {}", list);
        }
    for (const auto& [item, count] : additions) inventory[item] += count;
    const float luck = player->GetActorValue(*RE::ActorValue::GetSingleton()->luck);
    std::set<std::pair<std::string, unsigned>> procs;
    for (const auto& [card, rank] : active) {
        const auto rules = catalog.cards.find(card);
        if (rules == catalog.cards.end() || !rank || rank > rules->second.size()) continue;
        for (const auto& entry : rules->second[rank - 1]) for (const auto& [item, count] : inventory) {
            if (!Matches(entry, [&](const std::string& key) { return Keyword(item, forms.at(key)); },
                [&](const std::string& key) { return item == forms.at(key); }, [&](const std::string& key) {
                    if (!actor) return false;
                    RE::TESConditionItem condition{};
                    condition.data.value = 1;
                    condition.data.functionData.function = RE::SCRIPT_OUTPUT::kScript_HasKeyword;
                    condition.data.functionData.param[0] = forms.at(key);
                    return condition.IsTrue(actor, actor);
                })) continue;
            const auto extra = ExtraCount(entry, luck, count, Roll());
            additions[item] += extra;
            if (extra) procs.emplace(card, rank);
        }
    }
    for (const auto& [item, count] : additions)
        if (count && count <= 1000000) container.AddObjectToContainer(item, {}, static_cast<std::int32_t>(count), nullptr, RE::ITEM_REMOVE_REASON::kNone);
    for (const auto& [perk, rank] : sourcePerks)
        if (procs.contains(rank)) perkvaultboy::ShowSourcePerk(perk);
}

void ApplyToContainer(RE::TESObjectREFR& container)
{
    const auto* tasks = F4SE::GetTaskInterface();
    std::lock_guard lock(mutex);
    auto* base = container.GetObjectReference();
    auto* actor = container.As<RE::Actor>();
    if (!tasks || !installed || !loaded || !validSave || !container.formID ||
        !base || receipts.inspected.contains(container.formID)) return;
    if (!actor && (container.IsCreated() || !containers.contains(base->formID))) return;
    if (actor) {
        const auto* file = base->GetFile(0);
        if (!actor->IsDead(true) || !file || _stricmp(file->filename, "SeventySix.esm") != 0) return;
    }
    if (!pending.insert(container.formID).second) return;
    const auto handle = container.GetHandle();
    const auto id = container.formID;
    const auto requestGeneration = generation;
    tasks->AddTask([handle, id, requestGeneration] {
        {
            std::lock_guard taskLock(mutex);
            if (requestGeneration != generation || !loaded) return;
            pending.erase(id);
        }
        if (const auto ref = handle.get()) Apply(*ref);
    });
}

void BeforeLoad()
{
    std::lock_guard lock(mutex);
    loaded = false; ++generation; pending.clear(); receipts.inspected.clear(); validSave = true; seenRecord = false; preserved.clear();
}
void OnGameLoaded() { std::lock_guard lock(mutex); loaded = true; }
void Revert() { BeforeLoad(); }
void Save(const F4SE::SerializationInterface* serial)
{
    std::lock_guard lock(mutex);
    if (!validSave) {
        for (const auto& [version, bytes] : preserved)
            if (serial->OpenRecord(kSaveTag, version)) serial->WriteRecordData(bytes.data(), static_cast<std::uint32_t>(bytes.size()));
        return;
    }
    const auto bytes = nlohmann::json(receipts.inspected).dump();
    if (!serial->OpenRecord(kSaveTag, 1) || !serial->WriteRecordData(bytes.data(), static_cast<std::uint32_t>(bytes.size())))
        spdlog::error("loot perks: cannot save inspection receipts");
}
bool LoadRecord(const F4SE::SerializationInterface* serial, std::uint32_t type, std::uint32_t version, std::uint32_t length)
{
    if (type != kSaveTag) return false;
    std::lock_guard lock(mutex);
    if (length > kMaxSaveBytes) { validSave = false; return true; }
    std::vector<std::uint8_t> bytes(length);
    const auto read = serial->ReadRecordData(bytes.data(), length);
    preserved.emplace_back(version, bytes);
    try {
        if (seenRecord || version != 1 || read != length) throw std::runtime_error("invalid receipt record");
        seenRecord = true;
        const auto value = nlohmann::json::parse(bytes);
        const auto ids = value.get<std::set<std::uint32_t>>();
        if (nlohmann::json(ids) != value || ids.contains(0)) throw std::runtime_error("invalid receipt identities");
        for (const auto id : ids) {
            if (const auto resolved = serial->ResolveFormID(id); resolved && *resolved) receipts.inspected.insert(*resolved);
        }
    } catch (const std::exception& error) {
        validSave = false;
        spdlog::error("loot perks: co-save preserved; grants disabled: {}", error.what());
    }
    return true;
}
}
