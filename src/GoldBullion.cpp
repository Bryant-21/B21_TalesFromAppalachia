#include "pch.h"
#include "MenuRefs.h"
#include <RE/T/TESWeightForm.h>
#include "FormLookup.h"
#include "GoldBullion.h"
#include "GoldBullionRules.h"
#include "GoldBullionCatalog.h"
#include "PluginCatalog.h"
#include "ExchangeWindow.h"
#include "UiText.h"

#include <algorithm>
#include <atomic>
#include <fstream>
#include <optional>
#include <unordered_map>
#include <vector>
#include <nlohmann/json.hpp>

namespace b21tfa::bullion {
namespace {
constexpr auto kSource = "SeventySix.esm";
constexpr std::array<std::uint32_t, 3> kPressIDs{0x5A5433, 0x5A5434, 0x667490};
enum class CurrencyKind { Bullion, Stamps, Tadpole, Possum };
struct Vendor {
    std::uint32_t baseID;
    std::uint32_t factionID;
    bool minerva{};
    RE::TESBoundObject* base{};
    RE::TESFaction* faction{};
    CurrencyKind currency{};
};
std::array<Vendor, 8> vendors{{
    {0x5427AE, 0x57CE6B}, {0x58736B, 0x58736D}, {0x42517C, 0x59672B},
    {0x5FFDEC, 0x5FFDEA, true}, {0x76EA24, 0x788AFE},
    {0x639670, 0x63966E, false, nullptr, nullptr, CurrencyKind::Stamps},
    {0x3F7F87, 0x42473D, false, nullptr, nullptr, CurrencyKind::Tadpole},
    {0x4265A8, 0x426911, false, nullptr, nullptr, CurrencyKind::Possum}
}};
std::vector<RE::TESObjectACTI*> presses;
RE::TESObjectMISC* bullion{};
RE::TESObjectMISC* notes{};
RE::TESObjectMISC* stamps{};
RE::TESObjectMISC* tadpole{};
RE::TESObjectMISC* possum{};
std::unordered_map<RE::TESBoundObject*, std::uint32_t> prices;
std::unordered_map<RE::TESBoundObject*, std::uint32_t> stampPrices;
std::unordered_map<RE::TESBoundObject*, std::uint32_t> tadpolePrices, possumPrices;
std::atomic_uint64_t epoch{};
std::uint64_t revision{};
bool committing{};
std::vector<std::uint32_t> selected;
constexpr auto kChannel = trade::Channel::Bullion;
bool installed{};
bool open{};
RE::ObjectRefHandle station;
RE::ObjectRefHandle pendingBarter;
const Vendor* activeVendor{};

CurrencyKind Kind() { return activeVendor ? activeVendor->currency : CurrencyKind::Bullion; }
RE::TESObjectMISC* Currency()
{
    switch (Kind()) {
    case CurrencyKind::Stamps: return stamps;
    case CurrencyKind::Tadpole: return tadpole;
    case CurrencyKind::Possum: return possum;
    default: return bullion;
    }
}
std::string CurrencyName()
{
    switch (Kind()) {
    case CurrencyKind::Stamps: return i18n::Text("Stamps");
    case CurrencyKind::Tadpole: return i18n::Text("Tadpole Badges");
    case CurrencyKind::Possum: return i18n::Text("Possum Badges");
    default: return i18n::Text("Gold Bullion");
    }
}
const auto& Prices()
{
    switch (Kind()) {
    case CurrencyKind::Stamps: return stampPrices;
    case CurrencyKind::Tadpole: return tadpolePrices;
    case CurrencyKind::Possum: return possumPrices;
    default: return prices;
    }
}

std::uint32_t Count(RE::TESObjectREFR* owner, RE::TESBoundObject* object)
{
    auto* inventory = owner ? owner->inventoryList : nullptr;
    if (!inventory || !object) return 0;
    RE::BSAutoReadLock lock{inventory->rwLock};
    for (auto& item : inventory->data) if (item.object == object) return item.GetCount();
    return 0;
}

void Add(RE::TESObjectREFR* owner, RE::TESBoundObject* object, std::uint32_t count)
{
    RE::BSTSmartPointer<RE::ExtraDataList> extra;
    owner->AddObjectToContainer(object, extra, static_cast<std::int32_t>(count), nullptr, RE::ITEM_REMOVE_REASON::kNone);
}

void Remove(RE::TESObjectREFR* owner, RE::TESBoundObject* object, std::uint32_t count)
{
    RE::TESObjectREFR::RemoveItemData removal{object, static_cast<std::int32_t>(count)};
    owner->RemoveItem(removal);
}

struct PlayerInventory {
    RE::TESObjectREFR* player;
    std::uint32_t Count(RE::TESBoundObject* item) { return bullion::Count(player, item); }
    void Add(RE::TESBoundObject* item, std::uint32_t count) { bullion::Add(player, item, count); }
    void Remove(RE::TESBoundObject* item, std::uint32_t count) { bullion::Remove(player, item, count); }
};

const Vendor* FindVendor(RE::TESObjectREFR* reference)
{
    if (reference) for (const auto& vendor : vendors)
        if (vendor.base && reference->GetObjectReference() == vendor.base) return &vendor;
    return nullptr;
}

bool IsPress(RE::TESObjectREFR* reference)
{
    return reference && std::ranges::find(presses, reference->GetObjectReference()) != presses.end();
}

bool AtStation()
{
    auto reference = station.get();
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!open || !player || !reference || reference->IsDeleted() || reference->IsDisabled()) return false;
    if (activeVendor ? FindVendor(reference.get()) != activeVendor : !IsPress(reference.get())) return false;
    if (auto* actor = reference->As<RE::Actor>(); actor && actor->IsDead(false)) return false;
    auto* here = player->GetParentCell();
    auto* there = reference->GetParentCell();
    const bool sameSpace = here && there && (here == there ||
        (here->IsExterior() && there->IsExterior() && here->worldSpace && here->worldSpace == there->worldSpace));
    return sameSpace && (player->GetPosition() - reference->GetPosition()).SqrLength() <= 512.0F * 512.0F;
}

RE::TESObjectREFR* Chest()
{
    return activeVendor && activeVendor->faction ? activeVendor->faction->vendorData.merchantContainer : nullptr;
}

struct Offer {
    RE::TESBoundObject* object{};
    RE::BSTSmartPointer<RE::BGSInventoryItem::Stack> stack;
    std::uint32_t count{};
    std::uint32_t price{};
    std::string name;
};

std::vector<Offer> offers;

std::optional<Offer> Inspect(RE::BGSInventoryItem& item, RE::BGSInventoryItem::Stack& stack, std::uint32_t index)
{
    const auto& catalog = Prices();
    const auto value = catalog.find(item.object);
    if (!Currency() || value == catalog.end() || !stack.count || item.IsQuestObject(index)) return std::nullopt;
    const auto price = Price(value->second, activeVendor && activeVendor->minerva);
    if (!price) return std::nullopt;
    const char* name = item.GetDisplayFullName(index);
    Offer offer{item.object, {}, stack.count, price, name && *name ? name : i18n::Text("Unnamed item")};
    offer.stack.reset(&stack);
    return offer;
}

std::vector<Offer> Stock()
{
    std::vector<Offer> stock;
    auto* chest = Chest();
    auto* inventory = chest ? chest->inventoryList : nullptr;
    if (!inventory) return stock;
    RE::BSAutoReadLock lock{inventory->rwLock};
    for (auto& item : inventory->data) {
        std::uint32_t index{};
        for (auto* stack = item.stackData.get(); stack; stack = stack->nextStack.get(), ++index)
            if (auto offer = Inspect(item, *stack, index)) stock.push_back(std::move(*offer));
    }
    std::ranges::sort(stock, {}, &Offer::name);
    return stock;
}

std::optional<std::uint32_t> Validate(const Offer& offer)
{
    auto* chest = Chest();
    auto* inventory = chest ? chest->inventoryList : nullptr;
    if (!AtStation() || !inventory) return std::nullopt;
    RE::BSAutoReadLock lock{inventory->rwLock};
    for (auto& item : inventory->data) {
        if (item.object != offer.object) continue;
        std::uint32_t index{};
        for (auto* stack = item.stackData.get(); stack; stack = stack->nextStack.get(), ++index) {
            if (stack != offer.stack.get()) continue;
            auto current = Inspect(item, *stack, index);
            if (current && current->count == offer.count && current->price == offer.price && current->name == offer.name) return index;
            return std::nullopt;
        }
    }
    return std::nullopt;
}

bool Purchase(const Offer& offer)
{
    if (!Validate(offer)) return false;
    auto* player = RE::PlayerCharacter::GetSingleton();
    struct MerchantInventory : PlayerInventory {
        const Offer& offer;
        void Deliver(RE::TESBoundObject* item)
        {
            const auto index = Validate(offer);
            if (!index) return;
            RE::TESObjectREFR::RemoveItemData transfer{item, 1};
            transfer.stackData.push_back(*index);
            transfer.otherContainer = RE::PlayerCharacter::GetSingleton();
            player->RemoveItem(transfer);
        }
    };
    PlayerInventory inventory{player};
    MerchantInventory stock{{Chest()}, offer};
    const auto success = PurchaseItem(inventory, stock, static_cast<RE::TESBoundObject*>(Currency()), offer.price, offer.object);
    spdlog::info("{} purchase: {:08X} for {}; success {}; balance {}", CurrencyName(), offer.object->formID, offer.price, success, Count(player, Currency()));
    return success;
}

std::uint64_t Total()
{
    std::uint64_t total{};
    for (std::size_t i = 0; i < selected.size(); ++i)
        total += std::uint64_t(selected[i]) * (activeVendor ? offers[i].price : kBullionPerNote);
    return total;
}

void Refresh(std::string notice = {})
{
    trade::Frame frame;
    frame.generation = epoch.load();
    frame.revision = ++revision;
    frame.buying = activeVendor != nullptr;
    frame.bullion = Kind() == CurrencyKind::Bullion;
    frame.stamps = Kind() == CurrencyKind::Stamps;
    frame.badge = Kind() == CurrencyKind::Tadpole ? 1 : (Kind() == CurrencyKind::Possum ? 2 : 0);
    frame.finiteStock = true;
    frame.busy = committing;
    auto reference = station.get();
    const char* name = reference ? reference->GetDisplayFullName() : nullptr;
    frame.title = activeVendor ? (name && *name ? name : i18n::Text("Currency Vendor")) : i18n::Text("GOLD PRESS MACHINE");
    frame.balance = Count(RE::PlayerCharacter::GetSingleton(), Currency());
    frame.notice = std::move(notice);
    if (frame.notice.empty() && activeVendor && activeVendor->minerva)
        frame.notice = i18n::Text("Minerva's 25% discount is included in every price.");
    if (activeVendor) {
        for (std::size_t i = 0; i < offers.size(); ++i) {
            frame.rows.push_back({offers[i].name, offers[i].count, selected[i], offers[i].price});
            auto& row = frame.rows.back();
            auto* extra = offers[i].stack->extra.get();
            const auto* instance = extra ? extra->GetByType<RE::ExtraInstanceData>() : nullptr;
            row.weight = RE::TESWeightForm::GetFormWeight(offers[i].object, instance ? instance->data.get() : offers[i].object->GetBaseInstanceData());
            row.object = offers[i].object;
            row.extra = extra;
        }
    } else {
        frame.rows.push_back({i18n::Text("Treasury Note"), Count(RE::PlayerCharacter::GetSingleton(), notes), selected[0], kBullionPerNote});
        if (notes) {
            auto& row = frame.rows.back();
            row.weight = RE::TESWeightForm::GetFormWeight(notes, notes->GetBaseInstanceData());
            row.object = notes;
        }
    }
    trade::Publish(kChannel, std::move(frame));
}

void Reload(std::string notice = {})
{
    offers = activeVendor ? Stock() : std::vector<Offer>{};
    selected.assign(activeVendor ? offers.size() : 1, 0);
    Refresh(std::move(notice));
}

void CommitNext(std::uint64_t generation, std::uint32_t completed = 0)
{
    if (!open || !committing || generation != epoch.load()) return;
    if (!AtStation()) { Close(); return; }
    const auto it = std::ranges::find_if(selected, [](auto count) { return count > 0; });
    if (it == selected.end()) {
        committing = false;
        Reload(std::format("Purchased {} item(s).", completed));
        return;
    }
    const auto index = static_cast<std::size_t>(it - selected.begin());
    if (!Purchase(offers[index])) {
        committing = false;
        Reload(i18n::Format("Stopped after {} item(s). Stock or payment changed; uncompleted purchases were not charged.", completed));
        return;
    }
    --selected[index];
    --offers[index].count;
    Refresh(i18n::Format("Purchasing: {} item(s) completed...", completed + 1));
    F4SE::GetTaskInterface()->AddTask([generation, completed] { CommitNext(generation, completed + 1); });
}

void Action(std::uint64_t generation, std::uint64_t token, std::string action, std::uint32_t id)
{
    if (!open || generation != epoch.load()) return;
    if (action == "close" || action == "closed") { Close(); return; }
    if (!AtStation()) { Close(); return; }
    if (token != revision) { Refresh(i18n::Text("Selection refreshed. Please review the trade.")); return; }
    if (committing) { Refresh(i18n::Text("Trade in progress...")); return; }
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (action == "clear") std::ranges::fill(selected, 0);
    else if ((action == "add" || action == "addAll") && id < selected.size()) {
        std::uint32_t maximum{};
        if (activeVendor) {
            if (!Validate(offers[id])) { Reload(i18n::Text("Vendor stock changed. Please review the trade.")); return; }
            const auto other = Total() - std::uint64_t(selected[id]) * offers[id].price;
            const auto balance = Count(player, Currency());
            maximum = other > balance ? 0 : std::min(offers[id].count,
                static_cast<std::uint32_t>((balance - other) / offers[id].price));
        } else maximum = Exchangeable(Count(player, notes), Count(player, bullion));
        if (selected[id] >= maximum) {
            Refresh(activeVendor ? i18n::Format("Not enough {} or stock for another item.", CurrencyName()) : i18n::Text("No more notes fit within the 10,000 bullion holding limit."));
            return;
        }
        selected[id] = action == "addAll" ? maximum : selected[id] + 1;
    } else if (action == "removeAll" && id < selected.size()) selected[id] = 0;
    else if (action == "remove" && id < selected.size() && selected[id]) --selected[id];
    else if (action == "accept") {
        const auto total = Total();
        if (!total) { Refresh(i18n::Text("Select at least one item first.")); return; }
        if (!activeVendor) {
            const auto amount = selected[0];
            if (amount > Exchangeable(Count(player, notes), Count(player, bullion))) {
                Reload(i18n::Text("Notes or bullion balance changed. Please review the exchange."));
                return;
            }
            PlayerInventory inventory{player};
            const bool exchanged = ExchangeItems(inventory, static_cast<RE::TESBoundObject*>(notes), amount,
                static_cast<RE::TESBoundObject*>(bullion), amount * kBullionPerNote);
            Reload(exchanged ? i18n::Format("Exchanged {} notes for {} Gold Bullion.", amount, amount * kBullionPerNote) :
                i18n::Text("Exchange cancelled: inventory could not be updated."));
            return;
        }
        if (total > Count(player, Currency())) { Refresh(i18n::Format("Not enough {} for this basket.", CurrencyName())); return; }
        for (std::size_t i = 0; i < selected.size(); ++i) {
            if (selected[i] && (selected[i] > offers[i].count || !Validate(offers[i]))) {
                Reload(i18n::Text("Vendor stock changed. Please review the trade."));
                return;
            }
        }
        committing = true;
        CommitNext(generation);
        return;
    }
    Refresh();
}

bool Open(std::monostate, RE::TESObjectREFR* reference)
{
    const auto* vendor = FindVendor(reference);
    if (!vendor && !IsPress(reference)) return false;
    auto* tasks = F4SE::GetTaskInterface();
    if (!tasks) return true;
    const auto handle = reference->GetHandle();
    const auto generation = epoch.load();
    tasks->AddTask([handle, generation] {
        if (open || generation != epoch.load()) return;
        auto reference = handle.get();
        if (!reference) return;
        activeVendor = FindVendor(reference.get());
        station = handle;
        open = true;
        committing = false;
        ++epoch;
        if (!AtStation()) { Close(); return; }
        if (activeVendor) {
            auto* chest = Chest();
            auto* base = chest && chest->GetObjectReference() ? chest->GetObjectReference()->As<RE::TESObjectCONT>() : nullptr;
            if (base && !chest->inventoryList) chest->CreateInventoryList(base);
        }
        Reload();
        trade::Show(kChannel);
    });
    return true;
}

class ActivateSink final : public RE::BSTEventSink<RE::TESActivateEvent> {
public:
    RE::BSEventNotifyControl ProcessEvent(const RE::TESActivateEvent& event, RE::BSTEventSource<RE::TESActivateEvent>*) override
    {
        auto* reference = event.objectActivated.get();
        const auto* vendor = FindVendor(reference);
        if (event.actionRef.get() == RE::PlayerCharacter::GetSingleton() &&
            (IsPress(reference) || (vendor && vendor->base->As<RE::TESObjectACTI>())))
            Open({}, reference);
        return RE::BSEventNotifyControl::kContinue;
    }
};

class BarterSink final : public RE::BSTEventSink<RE::MenuOpenCloseEvent> {
public:
    RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent& event, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
    {
        if (event.menuName != RE::BarterMenu::MENU_NAME) return RE::BSEventNotifyControl::kContinue;
        if (event.opening) {
            auto menu = menurefs::Get<RE::BarterMenu>();
            auto vendor = menu ? menu->vendorActor.get() : RE::NiPointer<RE::TESObjectREFR>{};
            if (FindVendor(vendor.get())) {
                pendingBarter = vendor->GetHandle();
                menu->SetMenuSuppressed(true);
                menu->ClearTradingData();
                RE::UIMessageQueue::GetSingleton()->AddMessage(RE::BarterMenu::MENU_NAME, RE::UI_MESSAGE_TYPE::kHide);
            }
        } else if (auto vendor = pendingBarter.get()) {
            pendingBarter = {};
            Open({}, vendor.get());
        }
        return RE::BSEventNotifyControl::kContinue;
    }
};

bool LoadPrices(const std::vector<nlohmann::json>& documents, const char* section, std::unordered_map<RE::TESBoundObject*, std::uint32_t>& catalogPrices)
{
    try {
        for (const auto& row : MergePrices(documents, section)) {
            auto* record = b21tfa::forms::LookupForm(row.objectID, row.plugin);
            auto* form = record ? record->As<RE::TESBoundObject>() : nullptr;
            if (form && row.price > 0 && row.price <= INT32_MAX) catalogPrices.emplace(form, static_cast<std::uint32_t>(row.price));
        }
        return !catalogPrices.empty();
    } catch (const std::exception& error) {
        catalogPrices.clear();
        spdlog::error("{} price catalog: {}", section, error.what());
        return false;
    }
}
}

bool TradesAt(RE::TESObjectREFR& reference)
{
    const auto* vendor = FindVendor(&reference);
    return vendor && vendor->base->As<RE::TESNPC>();
}

bool OpenTrade(RE::TESObjectREFR& reference) { return Open({}, &reference); }

void Close()
{
    ++epoch;
    ++revision;
    committing = false;
    selected.clear();
    offers.clear();
    trade::Hide(kChannel);
    open = false;
    station = {};
    pendingBarter = {};
    activeVendor = nullptr;
}

void RewardScoutBadges()
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player) return;
    std::array<std::uint32_t, 2> granted{};
    std::size_t index{};
    for (auto* badge : {tadpole, possum}) {
        const auto slot = index++;
        if (!badge) continue;
        const auto before = Count(player, badge);
        if (before >= 100) continue;
        Add(player, badge, 1);
        granted[slot] = Count(player, badge) > before ? 1 : 0;
        spdlog::info("Scout quest reward: {:08X}, balance {} -> {}", badge->formID, before, Count(player, badge));
    }
    const auto message = i18n::Format("Scout rewards: {} Tadpole badge, {} Possum badge (holding limit: 100 each).", granted[0], granted[1]);
    RE::SendHUDMessage::ShowHUDMessage(message.c_str(), nullptr, true, false);
}

bool Install()
{
    if (installed) return true;
    auto* data = RE::TESDataHandler::GetSingleton();
    auto* ui = RE::UI::GetSingleton();
    auto* activation = RE::TESActivateEvent::GetEventSource();
    if (!data || !ui || !activation) return false;
    bullion = b21tfa::forms::LookupForm<RE::TESObjectMISC>(0x55C1C8, kSource);
    notes = b21tfa::forms::LookupForm<RE::TESObjectMISC>(0x5A5443, kSource);
    stamps = b21tfa::forms::LookupForm<RE::TESObjectMISC>(0x645E16, kSource);
    tadpole = b21tfa::forms::LookupForm<RE::TESObjectMISC>(0x42175F, kSource);
    possum = b21tfa::forms::LookupForm<RE::TESObjectMISC>(0x421760, kSource);
    if (!bullion || !notes) return false;
    for (auto id : kPressIDs) if (auto* press = b21tfa::forms::LookupForm<RE::TESObjectACTI>(id, kSource)) presses.push_back(press);
    for (auto& vendor : vendors) {
        auto* record = b21tfa::forms::LookupForm(vendor.baseID, kSource);
        vendor.base = record ? record->As<RE::TESBoundObject>() : nullptr;
        vendor.faction = b21tfa::forms::LookupForm<RE::TESFaction>(vendor.factionID, kSource);
    }
    std::vector<nlohmann::json> documents;
    for (auto& document : b21tfa::catalog::LoadDocuments("GoldBullion")) documents.push_back(std::move(document.json));
    if (!LoadPrices(documents, "bullion", prices)) spdlog::error("bullion vendors: no price catalog; purchases disabled");
    if (!LoadPrices(documents, "stamps", stampPrices)) spdlog::error("Giuseppe: no Stamp price catalog; purchases disabled");
    if (!LoadPrices(documents, "tadpole", tadpolePrices)) spdlog::error("Tadpole machine: no badge price catalog; purchases disabled");
    if (!LoadPrices(documents, "possum", possumPrices)) spdlog::error("Possum machine: no badge price catalog; purchases disabled");
    static ActivateSink activateSink;
    static BarterSink barterSink;
    activation->RegisterSink(&activateSink);
    ui->RegisterSink<RE::MenuOpenCloseEvent>(&barterSink);
    trade::Register(kChannel, Action);
    installed = true;
    spdlog::info("gold bullion: {} press types, {} prices; unlimited daily exchanges", presses.size(), prices.size());
    return true;
}
}
