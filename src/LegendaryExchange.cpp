#include "pch.h"
#include "MenuRefs.h"
#include "FormLookup.h"
#include "LegendaryExchange.h"
#include "LegendaryApi.h"
#include "LegendaryExchangeRules.h"
#include "TalesSettings.h"
#include "Purveyor.h"
#include "ExchangeWindow.h"
#include "UiText.h"
#include <RE/T/TESWeightForm.h>

#include <algorithm>
#include <atomic>
#include <limits>
#include <optional>
#include <vector>

namespace b21tfa::exchange {
namespace {

constexpr auto kScript = "B21_TFA_LegendaryExchange";
constexpr auto kSource = "SeventySix.esm";
constexpr std::array<std::uint32_t, 20> kMachineIDs{
    0x41F7FD, 0x4244BC, 0x4244BD, 0x4244BE, 0x4244BF, 0x4244C0, 0x4244C1,
    0x4244C2, 0x4244C3, 0x4244C4, 0x4244C5, 0x4244C6, 0x4244C7, 0x59C89F,
    0x667196, 0x67B322, 0x68315D, 0x89C0F6, 0x8ABBC2, 0x8ABBC3
};

Prices prices;
std::atomic_bool ready{};
std::atomic_uint64_t epoch{};
std::uint64_t revision{};
bool buying{}, committing{};
bool open{};
RE::ObjectRefHandle machine;
RE::TESObjectMISC* currency{};
RE::BGSKeyword* powerArmorKeyword{};
std::vector<RE::TESObjectACTI*> machines;

struct Quote {
    RE::TESBoundObject* object{};
    RE::BSTSmartPointer<RE::BGSInventoryItem::Stack> stack;
    std::uint32_t count{};
    std::vector<std::uint32_t> mods;
    std::string name;
    int stars{};
    int price{};
};

std::uint32_t Count(RE::TESBoundObject* object)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* inventory = player ? player->inventoryList : nullptr;
    if (!inventory || !object) return 0;
    RE::BSAutoReadLock lock{ inventory->rwLock };
    for (auto& item : inventory->data) {
        if (item.object == object) return item.GetCount();
    }
    return 0;
}

bool IsMachine(RE::TESObjectREFR* reference)
{
    return reference && !reference->IsDeleted() && !reference->IsDisabled() &&
           std::ranges::find(machines, reference->GetObjectReference()) != machines.end();
}

bool AtMachine()
{
    auto reference = machine.get();
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!open || !player || !(buying ? purveyor::IsVendor(reference.get()) : IsMachine(reference.get()))) return false;
    auto* playerCell = player->GetParentCell();
    auto* machineCell = reference->GetParentCell();
    const bool sameSpace = playerCell && machineCell && (playerCell == machineCell ||
        (playerCell->IsExterior() && machineCell->IsExterior() && playerCell->worldSpace &&
         playerCell->worldSpace == machineCell->worldSpace));
    return sameSpace &&
           (player->GetPosition() - reference->GetPosition()).SqrLength() <= 512.0F * 512.0F;
}

std::vector<Quote> sessionItems;
std::vector<purveyor::Offer> offers;
std::vector<std::uint32_t> selected;

std::optional<Quote> Inspect(RE::BGSInventoryItem& item,
                           RE::BGSInventoryItem::Stack& stack, std::uint32_t index)
{
    auto* weapon = item.object ? item.object->As<RE::TESObjectWEAP>() : nullptr;
    auto* armor = item.object ? item.object->As<RE::TESObjectARMO>() : nullptr;
    if ((!weapon && !armor) || !stack.count || stack.IsEquipped() ||
        (stack.extra && stack.extra->IsFavorite()) || item.IsQuestObject(index)) return std::nullopt;

    auto* instance = stack.extra ? stack.extra->GetByType<RE::BGSObjectInstanceExtra>() : nullptr;
    Quote result;
    if (instance && instance->values) {
        for (const auto& attached : instance->GetIndexData()) {
            if (attached.disabled) continue;
            result.mods.push_back(attached.objectID);
        }
    }
    result.stars = legendaryapi::ItemStars(item.object, stack.extra.get());
    if (!result.stars) return std::nullopt;
    auto kind = weapon ? ItemKind::Weapon : ItemKind::Armor;
    if (armor && powerArmorKeyword && armor->HasKeyword(powerArmorKeyword, item.GetInstanceData(index))) {
        kind = ItemKind::PowerArmor;
    }
    result.price = prices.Get(kind, result.stars);
    if (result.price <= 0) return std::nullopt;
    result.object = item.object;
    result.stack.reset(&stack);
    result.count = stack.count;
    const auto* name = item.GetDisplayFullName(index);
    result.name = name && *name ? name : i18n::Text("Unnamed legendary item");
    std::ranges::sort(result.mods);
    return result;
}

std::vector<Quote> Inventory()
{
    std::vector<Quote> result;
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* inventory = player ? player->inventoryList : nullptr;
    if (!inventory) return result;
    RE::BSAutoReadLock lock{ inventory->rwLock };
    for (auto& item : inventory->data) {
        std::uint32_t index{};
        for (auto* stack = item.stackData.get(); stack; stack = stack->nextStack.get(), ++index) {
            if (auto quote = Inspect(item, *stack, index)) result.push_back(std::move(*quote));
        }
    }
    std::ranges::sort(result, {}, &Quote::name);
    return result;
}

std::optional<std::uint32_t> Revalidate(const Quote& quote)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* inventory = player ? player->inventoryList : nullptr;
    if (!AtMachine() || !inventory) return std::nullopt;
    RE::BSAutoReadLock lock{ inventory->rwLock };
    for (auto& item : inventory->data) {
        if (item.object != quote.object) continue;
        std::uint32_t index{};
        for (auto* stack = item.stackData.get(); stack; stack = stack->nextStack.get(), ++index) {
            // Stack indices can change while a confirmation is open; identity is retained separately.
            if (stack != quote.stack.get()) continue;
            const auto current = Inspect(item, *stack, index);
            if (current && current->count == quote.count && current->mods == quote.mods &&
                current->stars == quote.stars && current->price == quote.price && current->name == quote.name) {
                return index;
            }
            return std::nullopt;
        }
    }
    return std::nullopt;
}

void RemoveCurrency(std::uint32_t count)
{
    RE::TESObjectREFR::RemoveItemData removal{ currency, static_cast<std::int32_t>(count) };
    RE::PlayerCharacter::GetSingleton()->RemoveItem(removal);
}

bool Exchange(const Quote& quote)
{
    if (!Revalidate(quote)) return false;
    const auto balance = Count(currency);
    if (balance > static_cast<std::uint32_t>(std::numeric_limits<std::int32_t>::max() - quote.price)) return false;
    auto* player = RE::PlayerCharacter::GetSingleton();
    RE::BSTSmartPointer<RE::ExtraDataList> extra;
    // Pay before removal, and reverse the payment if the exact stack cannot be removed.
    player->AddObjectToContainer(currency, extra, quote.price, nullptr, RE::ITEM_REMOVE_REASON::kNone);
    const auto credited = Count(currency);
    if (credited != balance + quote.price) {
        if (credited > balance) RemoveCurrency(credited - balance);
        return false;
    }
    const auto index = Revalidate(quote);
    if (!index) {
        RemoveCurrency(quote.price);
        return false;
    }
    const auto before = Count(quote.object);
    RE::TESObjectREFR::RemoveItemData removal{ quote.object, 1 };
    removal.stackData.push_back(*index);
    player->RemoveItem(removal);
    if (Count(quote.object) + 1 != before) {
        RemoveCurrency(quote.price);
        spdlog::warn("legendary exchange: removal rejected for {:08X} stack {}", quote.object->formID, *index);
        return false;
    }
    spdlog::info("legendary exchange: sold one {:08X} stack {} ({} effects) for {} scrip; balance {}",
                 quote.object->formID, *index, quote.stars, quote.price, Count(currency));
    return true;
}

void Refresh(std::string notice = {})
{
    trade::Frame frame;
    frame.generation = epoch.load();
    frame.revision = ++revision;
    frame.buying = buying;
    frame.busy = committing;
    frame.balance = Count(currency);
    frame.notice = std::move(notice);
    if (buying) {
        for (std::size_t i = 0; i < offers.size(); ++i) {
            const auto& offer = offers[i];
            const auto category = offer.itemID ? trade::Category::Misc :
                offer.listID == 0x417C4A || offer.listID == 0x60624D ? trade::Category::Apparel : trade::Category::Weapons;
            frame.rows.push_back({offer.name, std::max(selected[i], frame.balance / offer.price), selected[i], offer.price, offer.stars, category});
            frame.rows.back().countKnown = false;
            frame.rows.back().preview = purveyor::Preview(offer);
        }
    } else {
        for (std::size_t i = 0; i < sessionItems.size(); ++i) {
            const auto& item = sessionItems[i];
            frame.rows.push_back({item.name, item.count, selected[i], static_cast<unsigned>(item.price), static_cast<unsigned>(item.stars)});
            auto& row = frame.rows.back();
            const auto* instance = item.stack->extra ? item.stack->extra->GetByType<RE::ExtraInstanceData>() : nullptr;
            row.weight = RE::TESWeightForm::GetFormWeight(item.object, instance ? instance->data.get() : item.object->GetBaseInstanceData());
            row.object = item.object;
            row.extra = item.stack->extra.get();
        }
    }
    trade::Publish(trade::Channel::Scrip, std::move(frame));
}

void Reload(std::string notice = {})
{
    sessionItems.clear();
    offers.clear();
    if (buying) offers = purveyor::Offers();
    else sessionItems = Inventory();
    selected.assign(buying ? offers.size() : sessionItems.size(), 0);
    Refresh(std::move(notice));
}

void CommitNext(std::uint64_t generation, std::uint32_t completed = 0)
{
    if (!open || !committing || generation != epoch.load()) return;
    if (!AtMachine()) { Close(); return; }
    const auto it = std::ranges::find_if(selected, [](auto count) { return count > 0; });
    if (it == selected.end()) {
        committing = false;
        Reload(std::format("Completed {} item(s).", completed));
        return;
    }
    const auto index = static_cast<std::size_t>(it - selected.begin());
    const bool success = buying ? purveyor::Purchase(offers[index], currency) : Exchange(sessionItems[index]);
    if (!success) {
        committing = false;
        Reload(i18n::Format("Stopped after {} item(s): inventory changed, insufficient Scrip, or item could not be created. Uncompleted items were not charged.", completed));
        return;
    }
    --selected[index];
    if (!buying) --sessionItems[index].count;
    Refresh(i18n::Format("Processing trade: {} item(s) completed...", completed + 1));
    F4SE::GetTaskInterface()->AddTask([generation, completed] { CommitNext(generation, completed + 1); });
}

void Action(std::uint64_t generation, std::uint64_t token, std::string action, std::uint32_t id)
{
    if (!open || generation != epoch.load()) return;
    if (action == "closed") { Close(); return; }
    if (action == "close") { Close(); return; }
    if (token != revision) { Refresh(); return; }
    if (!AtMachine()) { Close(); return; }
    if (committing) { Refresh(i18n::Text("Trade in progress...")); return; }
    if (action == "clear") { std::ranges::fill(selected, 0); Refresh(); return; }
    if ((action == "add" || action == "addAll") && id < selected.size()) {
        const auto maximum = buying ? Count(currency) / offers[id].price : sessionItems[id].count;
        if (action == "addAll") selected[id] = maximum;
        else if (selected[id] < maximum) ++selected[id];
        else if (buying) { Refresh(i18n::Text("Not enough Legendary Scrip for another item.")); return; }
    } else if (action == "removeAll" && id < selected.size()) selected[id] = 0;
    else if (action == "remove" && id < selected.size() && selected[id]) --selected[id];
    else if (action == "accept") {
        std::uint64_t total{};
        for (std::size_t i = 0; i < selected.size(); ++i) {
            total += std::uint64_t(selected[i]) * (buying ? offers[i].price : sessionItems[i].price);
            if (!buying && selected[i] && !Revalidate(sessionItems[i])) { Reload(i18n::Text("Inventory changed. Please review your selection.")); return; }
        }
        if (!total) { Refresh(i18n::Text("Select at least one item first.")); return; }
        if (buying && total > Count(currency)) { Refresh(i18n::Text("Not enough Legendary Scrip for this basket.")); return; }
        if (!buying && total + Count(currency) > INT32_MAX) { Refresh(i18n::Text("This trade exceeds the game's inventory count limit.")); return; }
        committing = true;
        CommitNext(generation);
        return;
    }
    Refresh();
}

bool OpenExchange(std::monostate, RE::TESObjectREFR* reference)
{
    if (!ready.load() || (!IsMachine(reference) && !purveyor::IsVendor(reference))) return false;
    auto* tasks = F4SE::GetTaskInterface();
    if (!tasks) return false;
    const auto handle = reference->GetHandle();
    const auto currentEpoch = epoch.load();
    tasks->AddTask([handle, currentEpoch] {
        if (open || currentEpoch != epoch.load()) return;
        auto reference = handle.get();
        if (!IsMachine(reference.get()) && !purveyor::IsVendor(reference.get())) return;
        machine = handle;
        buying = purveyor::IsVendor(reference.get());
        committing = false;
        open = true;
        ++epoch;
        if (!AtMachine()) { Close(); return; }
        Reload();
        spdlog::info("Scrip session opened: ref={:08X}, mode={}, entries={}", reference->formID,
            buying ? "Purveyor" : "exchange", buying ? offers.size() : sessionItems.size());
        trade::Show(trade::Channel::Scrip);
    });
    return true;
}

std::int32_t GetBalance(std::monostate)
{
    return ready.load() ? static_cast<std::int32_t>(Count(currency)) : 0;
}

class ActivateSink final : public RE::BSTEventSink<RE::TESActivateEvent> {
public:
    RE::BSEventNotifyControl ProcessEvent(const RE::TESActivateEvent& event,
                                          RE::BSTEventSource<RE::TESActivateEvent>*) override
    {
        if (event.actionRef.get() == RE::PlayerCharacter::GetSingleton() && (IsMachine(event.objectActivated.get()) || purveyor::IsVendor(event.objectActivated.get()))) {
            OpenExchange({}, event.objectActivated.get());
        }
        return RE::BSEventNotifyControl::kContinue;
    }
};

class BarterSink final : public RE::BSTEventSink<RE::MenuOpenCloseEvent> {
    RE::ObjectRefHandle pending;
    std::uint64_t pendingEpoch{};
public:
    RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent& event,
        RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
    {
        if (event.menuName != RE::BarterMenu::MENU_NAME) return RE::BSEventNotifyControl::kContinue;
        if (event.opening) {
            auto barter = menurefs::Get<RE::BarterMenu>();
            auto actor = barter ? barter->vendorActor.get() : RE::NiPointer<RE::TESObjectREFR>{};
            if (purveyor::IsVendor(actor.get())) {
                pending = actor->GetHandle();
                pendingEpoch = epoch.load();
                barter->SetMenuSuppressed(true);
                barter->ClearTradingData();
                RE::UIMessageQueue::GetSingleton()->AddMessage(RE::BarterMenu::MENU_NAME, RE::UI_MESSAGE_TYPE::kHide);
            }
        } else if (auto actor = pending.get()) {
            pending = {};
            if (pendingEpoch == epoch.load()) OpenExchange({}, actor.get());
        }
        return RE::BSEventNotifyControl::kContinue;
    }
};

bool Bind(RE::BSScript::IVirtualMachine* vm)
{
    vm->BindNativeMethod(kScript, "GetBalance", GetBalance);
    return true;
}

void LoadSettings()
{
    const auto ini = settings::Load();
    auto read = [&](const std::string& prefix, std::array<int, 5>& values) {
        for (std::size_t i = 0; i < values.size(); ++i) {
            const auto key = "i" + prefix + std::to_string(i + 1);
            const int value = static_cast<int>(ini.GetInt("Scrip", key, values[i]));
            if (value >= 0 && value <= 1000000) values[i] = value;
        }
    };
    read("Weapon", prices.weapon);
    read("Armor", prices.armor);
    read("PowerArmor", prices.powerArmor);
}

}

bool OpenPurveyor(RE::TESObjectREFR& reference) { return purveyor::IsVendor(&reference) && OpenExchange({}, &reference); }

void Close()
{
    ++epoch;
    ++revision;
    open = false;
    committing = false;
    sessionItems.clear();
    offers.clear();
    selected.clear();
    trade::Hide(trade::Channel::Scrip);
    machine = {};
}

bool RegisterPapyrus()
{
    auto* papyrus = F4SE::GetPapyrusInterface();
    return papyrus && papyrus->Register(Bind);
}

bool Install()
{
    if (ready.load()) return true;
    auto* data = RE::TESDataHandler::GetSingleton();
    if (!data) return false;
    currency = b21tfa::forms::LookupForm<RE::TESObjectMISC>(0x3F7410, kSource);
    powerArmorKeyword = b21tfa::forms::LookupForm<RE::BGSKeyword>(0x04D8A1, "Fallout4.esm");
    if (!currency || !legendaryapi::Api() || !powerArmorKeyword) return false;
    for (auto id : kMachineIDs) {
        if (auto* base = b21tfa::forms::LookupForm<RE::TESObjectACTI>(id, kSource)) machines.push_back(base);
    }
    auto* source = RE::TESActivateEvent::GetEventSource();
    if (machines.empty() || !source) return false;
    LoadSettings();
    purveyor::Install();
    trade::Register(trade::Channel::Scrip, Action);
    static BarterSink barterSink;
    RE::UI::GetSingleton()->RegisterSink<RE::MenuOpenCloseEvent>(&barterSink);
    static ActivateSink sink;
    source->RegisterSink(&sink);
    ready.store(true);
    spdlog::info("legendary exchange: {} machine types; integrated legendary ranks; unlimited exchanges", machines.size());
    return true;
}

}
