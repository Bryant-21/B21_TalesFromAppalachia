#include "pch.h"
#include "CampDispensers.h"
#include "CampDispensersRules.h"
#include "FormLookup.h"
#include "ItemLocks.h"
#include "UiText.h"

#include <array>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace b21tfa::campdispensers {
namespace {
constexpr auto kSource = "SeventySix.esm";
constexpr std::uint32_t kRecordVersion = 1;

struct Stocked { RE::TESFormID item{}; std::uint32_t count{}; };
struct SavedRow { std::uint32_t ref, item, count; };

std::mutex mutex;
std::unordered_map<RE::TESFormID, Stocked> stock;
std::array<std::vector<RE::BGSKeyword*>, 4> groupKeywords;
RE::BGSKeyword* dispenserKeyword{};
bool installed{};

RE::BGSKeywordForm* KeywordsOf(RE::TESForm* form)
{
    if (!form) return nullptr;
    switch (form->GetFormType()) {
    case RE::ENUM_FORM_ID::kALCH: return static_cast<RE::AlchemyItem*>(form);
    case RE::ENUM_FORM_ID::kMISC: return static_cast<RE::TESObjectMISC*>(form);
    case RE::ENUM_FORM_ID::kACTI: return static_cast<RE::TESObjectACTI*>(form);
    default: return nullptr;
    }
}

bool InGroup(RE::TESForm* form, Group group)
{
    auto* keywords = KeywordsOf(form);
    if (!keywords) return false;
    for (auto* keyword : groupKeywords[static_cast<std::size_t>(group)])
        if (keyword && keywords->HasKeyword(keyword)) return true;
    return false;
}

// A base is a dispenser when SeventySix.esm lists it, or when it carries PlayerDispenserKeyword
// (then it accepts alcohol with the default stock cap).
std::optional<Dispenser> DispenserFor(RE::TESObjectREFR& reference)
{
    auto* base = reference.GetObjectReference();
    if (!base || !base->Is(RE::TESObjectACTI::FORM_ID)) return std::nullopt;
    const auto origin = b21tfa::forms::LookupFormID(0, kSource);
    if (origin && base->formID >= origin && base->formID - origin <= 0xFFFFFF) {
        if (const auto known = FindDispenser(base->formID - origin)) return known;
    }
    auto* keywords = KeywordsOf(base);
    if (dispenserKeyword && keywords && keywords->HasKeyword(dispenserKeyword))
        return Dispenser{0, Group::Alcohol, kDefaultMaxStock};
    return std::nullopt;
}

void Notice(const std::string& text)
{
    RE::SendHUDMessage::ShowHUDMessage(text.c_str(), nullptr, true, false);
}

std::string NameOf(RE::TESForm* form)
{
    const std::string_view name = form ? RE::TESFullName::GetFullName(*form) : std::string_view{};
    return name.empty() ? std::string{"item"} : std::string{name};
}

std::vector<Stack> CarriedMatching(RE::PlayerCharacter& player, Group group)
{
    std::vector<Stack> carried;
    auto* inventory = player.inventoryList;
    if (!inventory) return carried;
    RE::BSAutoReadLock lock{inventory->rwLock};
    for (auto& item : inventory->data) {
        if (!item.object || !InGroup(item.object, group)) continue;
        // RemoveItem by form cannot pick a stack, so one protected stack rules out the whole item.
        bool protectedStack = false;
        std::uint32_t index{};
        for (auto* stack = item.stackData.get(); stack && !protectedStack; stack = stack->nextStack.get(), ++index)
            protectedStack = stack->IsEquipped() || item.IsQuestObject(index) ||
                             itemlocks::Locked(item.object, stack->extra.get());
        if (protectedStack) continue;
        carried.push_back({item.object->formID, item.GetCount()});
    }
    return carried;
}

void Handle(RE::TESObjectREFR& reference, const Dispenser& dispenser)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player) return;
    const auto key = reference.formID;
    Stocked current;
    {
        std::lock_guard lock(mutex);
        if (const auto found = stock.find(key); found != stock.end()) current = found->second;
    }
    const auto carried = CarriedMatching(*player, dispenser.group);
    switch (Decide(current.count, carried)) {
    case Action::Take: {
        auto* item = RE::TESForm::GetFormByID(current.item);
        auto* bound = item ? item->As<RE::TESBoundObject>() : nullptr;
        {
            std::lock_guard lock(mutex);
            if (!bound || current.count <= 1) stock.erase(key);
            else stock[key].count = current.count - 1;
        }
        if (!bound) return;
        RE::BSTSmartPointer<RE::ExtraDataList> extra;
        player->AddObjectToContainer(bound, extra, 1, nullptr, RE::ITEM_REMOVE_REASON::kNone);
        Notice(i18n::Format("Took {} ({} left)", NameOf(bound), current.count - 1));
        return;
    }
    case Action::Stock: {
        const auto pick = PickStock(carried, dispenser.maxStock);
        auto* item = pick ? RE::TESForm::GetFormByID(pick->item) : nullptr;
        auto* bound = item ? item->As<RE::TESBoundObject>() : nullptr;
        if (!bound) return;
        RE::TESObjectREFR::RemoveItemData removal{bound, static_cast<std::int32_t>(pick->count)};
        player->RemoveItem(removal);
        {
            std::lock_guard lock(mutex);
            stock[key] = {pick->item, pick->count};
        }
        Notice(i18n::Format("Stocked {} {}", pick->count, NameOf(bound)));
        return;
    }
    case Action::Nothing:
        Notice(i18n::Text("Nothing to dispense. Carry a matching item to stock it."));
        return;
    }
}

class ActivateSink final : public RE::BSTEventSink<RE::TESActivateEvent> {
public:
    RE::BSEventNotifyControl ProcessEvent(const RE::TESActivateEvent& event,
                                          RE::BSTEventSource<RE::TESActivateEvent>*) override
    {
        if (event.actionRef.get() != RE::PlayerCharacter::GetSingleton()) return RE::BSEventNotifyControl::kContinue;
        auto reference = event.objectActivated.get();
        if (!reference || !DispenserFor(*reference)) return RE::BSEventNotifyControl::kContinue;
        const auto handle = reference->GetHandle();
        F4SE::GetTaskInterface()->AddTask([handle] {
            auto reference = handle.get();
            if (!reference) return;
            if (const auto dispenser = DispenserFor(*reference)) Handle(*reference, *dispenser);
        });
        return RE::BSEventNotifyControl::kContinue;
    }
};
}

bool Install()
{
    if (installed) return true;
    auto* source = RE::TESActivateEvent::GetEventSource();
    if (!source) return false;
    dispenserKeyword = b21tfa::forms::LookupForm<RE::BGSKeyword>(kPlayerDispenserKeyword, kSource);
    std::size_t resolved = 0;
    for (std::size_t group = 0; group < groupKeywords.size(); ++group) {
        for (const auto id : KeywordsFor(static_cast<Group>(group)))
            if (auto* keyword = b21tfa::forms::LookupForm<RE::BGSKeyword>(id, kSource)) {
                groupKeywords[group].push_back(keyword);
                ++resolved;
            }
    }
    if (!resolved && !dispenserKeyword) {
        spdlog::warn("camp dispensers: SeventySix.esm dispenser keywords not found; feature off");
        return false;
    }
    static ActivateSink sink;
    source->RegisterSink(&sink);
    installed = true;
    spdlog::info("camp dispensers: {} item-type keywords resolved", resolved);
    return true;
}

void Revert()
{
    std::lock_guard lock(mutex);
    stock.clear();
}

void Save(const F4SE::SerializationInterface* serial)
{
    std::vector<SavedRow> rows;
    {
        std::lock_guard lock(mutex);
        for (const auto& [ref, entry] : stock) rows.push_back({ref, entry.item, entry.count});
    }
    if (rows.empty()) return;
    if (!serial->OpenRecord(kSaveTag, kRecordVersion) ||
        !serial->WriteRecordData(rows.data(), static_cast<std::uint32_t>(rows.size() * sizeof(SavedRow))))
        spdlog::error("camp dispensers: could not save stock");
}

bool LoadRecord(const F4SE::SerializationInterface* serial, std::uint32_t type, std::uint32_t version, std::uint32_t length)
{
    if (type != kSaveTag) return false;
    if (version != kRecordVersion || length % sizeof(SavedRow) != 0) return true;
    std::vector<SavedRow> rows(length / sizeof(SavedRow));
    if (length && serial->ReadRecordData(rows.data(), length) != length) return true;
    std::lock_guard lock(mutex);
    for (const auto& row : rows) {
        const auto ref = serial->ResolveFormID(row.ref), item = serial->ResolveFormID(row.item);
        if (!row.count || !ref || !item) continue;
        stock[*ref] = {*item, row.count};
    }
    return true;
}
}
