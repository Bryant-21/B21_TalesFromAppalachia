#include "pch.h"
#include "FormLookup.h"
#include "ScaleformTranslations.h"
#include "CurrencyNotifications.h"
#include "HudProvider/Provider.h"
#include "HudRules.h"
#include "GoldBullionRules.h"
#include "LegendaryPerks.h"

#include <array>
#include <atomic>

namespace b21tfa::currency {
namespace {
// Slots match hudrules::CurrencyKey.
struct Currency {
    const char* plugin;
    std::uint32_t localID;
    RE::TESObjectMISC* item{};
    std::uint32_t balance{};
};
constexpr unsigned kCaps = 0, kPerkCoins = 7, kPerkPacks = 8;
std::array<Currency, 9> currencies{{
    {"Fallout4.esm", 0xF},
    {"SeventySix.esm", 0x3F7410},
    {"SeventySix.esm", 0x55C1C8},
    {"SeventySix.esm", 0x645E16},
    {"SeventySix.esm", 0x5A5443},
    {"SeventySix.esm", 0x42175F},
    {"SeventySix.esm", 0x421760},
    {nullptr, 0},
    {nullptr, 0}
}};
std::atomic_bool loaded{};
std::atomic_uint64_t generation{};
bool installed{};
std::array<RE::BGSSoundDescriptorForm*, 2> soundDescriptors{};

void Report(unsigned slot, std::uint32_t before, std::uint32_t after, bool separate)
{
    fusionhudprovider::CurrencyChange(hudrules::CurrencyKey(slot).c_str(), before, after, separate, soundDescriptors[0],
                                      soundDescriptors[1]);
}

std::uint32_t Count(RE::TESObjectMISC* currency)
{
    const auto* player = RE::PlayerCharacter::GetSingleton();
    auto* inventory = player ? player->inventoryList : nullptr;
    if (!inventory || !currency) return 0;
    RE::BSAutoReadLock lock{inventory->rwLock};
    for (const auto& entry : inventory->data)
        if (entry.object == currency) return entry.GetCount();
    return 0;
}

class InventorySink : public RE::BSTEventSink<RE::TESContainerChangedEvent> {
public:
    RE::BSEventNotifyControl ProcessEvent(const RE::TESContainerChangedEvent& event,
        RE::BSTEventSource<RE::TESContainerChangedEvent>*) override
    {
        if (!loaded || event.oldContainerFormID == event.newContainerFormID ||
            (event.oldContainerFormID != 0x14 && event.newContainerFormID != 0x14))
            return RE::BSEventNotifyControl::kContinue;
        // Caps are Fusion HUD's: it watches them in every game.
        for (unsigned i = kCaps + 1; i < currencies.size(); ++i) {
            if (!currencies[i].item || currencies[i].item->formID != event.baseObjectFormID) continue;
            const auto epoch = generation.load();
            F4SE::GetTaskInterface()->AddTask([i, epoch] {
                if (!loaded || generation != epoch) return;
                const auto balance = Count(currencies[i].item);
                Report(i, currencies[i].balance, balance, false);
                currencies[i].balance = balance;
            });
            break;
        }
        return RE::BSEventNotifyControl::kContinue;
    }
};
}

bool IsCurrency(const RE::TESBoundObject* object)
{
    return object && std::ranges::any_of(currencies, [object](const auto& currency) { return currency.item == object; });
}

std::string IconKey(const RE::TESBoundObject* object)
{
    if (!object) return {};
    for (unsigned i = 0; i < currencies.size(); ++i)
        if (currencies[i].item == object) return i == kCaps ? "currency.caps" : hudrules::CurrencyKey(i);
    return {};
}

void Install()
{
    if (installed) return;
    auto* data = RE::TESDataHandler::GetSingleton();
    auto* events = RE::TESContainerChangedEvent::GetEventSource();
    if (!data || !events || !F4SE::GetTaskInterface()) return;
    for (auto& currency : currencies)
        if (currency.plugin) currency.item = b21tfa::forms::LookupForm<RE::TESObjectMISC>(currency.localID, currency.plugin);
    soundDescriptors = {b21tfa::forms::LookupForm<RE::BGSSoundDescriptorForm>(0x439131, "SeventySix.esm"),
                        b21tfa::forms::LookupForm<RE::BGSSoundDescriptorForm>(0x439132, "SeventySix.esm")};
    if (!soundDescriptors[0] || !soundDescriptors[1])
        spdlog::warn("currency notifications: converted UICapsAppear/UICapsDisappear sound records are missing");
    static InventorySink sink;
    events->RegisterSink(&sink);
    installed = true;
    spdlog::info("currency notifications: player inventory listener registered (Fusion HUD shows them)");
}

void BeforeLoad()
{
    loaded = false;
    ++generation;
}

void OnGameLoaded()
{
    if (!installed) return;
    BeforeLoad();
    for (auto& currency : currencies) currency.balance = Count(currency.item);
    loaded = true;
}

void PerkCoinsChanged(std::uint32_t before, std::uint32_t after)
{
    if (loaded) Report(kPerkCoins, before, after, false);
}

void PerkPacksAdded(std::uint32_t count, std::uint32_t total)
{
    if (loaded && count && count <= total) Report(kPerkPacks, total - count, total, true);
}

std::vector<pipboytabs::core::CurrencyBalance> Snapshot()
{
    constexpr unsigned kGoldBullion = 2;
    static const auto capsName = translations::Translate("$B21_TFA_Caps");
    const auto* capsLabel = capsName == "$B21_TFA_Caps" ? "Caps" : capsName.c_str();
    std::vector<pipboytabs::core::CurrencyBalance> balances;
    for (unsigned i = 0; i < 8; ++i) {
        if (i == kPerkCoins) {
            balances.push_back({"$B21_TFA_PerkCoins", legendary::PerkCoins(), 0});
            continue;
        }
        auto* item = currencies[i].item;
        balances.push_back({item ? (i == kCaps ? capsLabel : item->GetFullName()) : nullptr, Count(item),
                            i == kGoldBullion ? bullion::kBullionLimit : 0});
    }
    return balances;
}
}
