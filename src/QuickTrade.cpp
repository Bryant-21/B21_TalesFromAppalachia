#include "pch.h"
#include "QuickTrade.h"
#include "QuickTradeRules.h"
#include "FormLookup.h"
#include "GoldBullion.h"
#include "LegendaryExchange.h"
#include "Purveyor.h"
#include "fusionframework/Vendors.h"
#include <RE/N/NEW_REFR_DATA.h>

#include <algorithm>
#include <array>
#include <utility>
#include <vector>

// FO76's R) Trade comes from FusionFramework's quick trade; Tales opens its own screens through it and keeps FO76's gates.
namespace b21tfa::quicktrade {
namespace {
using fusionframework::vendors::QuickTradeClaim;
constexpr auto kSource = "SeventySix.esm";
constexpr auto kPlugin = "B21_TalesFromAppalachia.esm";

// MODUS's vending terminals are talking activators and barter needs an actor, so Trade opens it with an unseen
// stand-in in the terminal's vendor faction.
struct Modus {
    std::uint32_t terminalID, standInID;
    RE::TESForm* terminal{};
    RE::TESNPC* standIn{};
};
std::array<Modus, 4> modus{{{0x37E55A, 0x000839}, {0x37E558, 0x00083A}, {0x37E553, 0x00083B}, {0x37E556, 0x00083C}}};
RE::ObjectRefHandle openStandIn;

RE::BGSKeyword *ally{}, *crater{}, *foundation{}, *wayward{}, *waywardBlock{}, *gold{}, *stamps{};
RE::BGSPerk *craterPerk{}, *foundationPerk{}, *waywardPerk{}, *specialPerk{};

const Modus* FindModus(RE::TESObjectREFR& reference)
{
    const auto* base = reference.GetObjectReference();
    const auto found = std::ranges::find_if(modus, [&](const Modus& terminal) { return terminal.terminal && terminal.terminal == base; });
    return found == modus.end() ? nullptr : &*found;
}

bool IsStandIn(const RE::TESForm* base)
{
    return base && std::ranges::any_of(modus, [&](const Modus& terminal) { return terminal.standIn == base; });
}

bool Has(RE::TESObjectREFR& reference, const RE::BGSKeyword* keyword) { return keyword && reference.HasKeywordHelper(keyword, nullptr); }
bool Has(RE::PlayerCharacter& player, RE::BGSPerk* perk) { return perk && player.GetPerkRank(perk) != 0; }

template <class... Args>
void Call(RE::TESObjectREFR& reference, const char* script, const char* method, Args... args)
{
    auto* game = RE::GameVM::GetSingleton();
    const auto vm = game ? game->GetVM() : nullptr;
    if (!vm) return;
    const auto type = reference.As<RE::Actor>() ? RE::BSScript::GetVMTypeID<RE::Actor>() : RE::BSScript::GetVMTypeID<RE::TESObjectREFR>();
    const auto handle = vm->GetObjectHandlePolicy().GetHandleForObject(type, &reference);
    std::vector<RE::BSScript::Variable> values(sizeof...(Args));
    std::size_t index{};
    ((values[index++] = args), ...);
    vm->DispatchMethodCall(handle, script, method,
        [values = std::move(values)](RE::BSScrapArray<RE::BSScript::Variable>& out) {
            out.assign(values.begin(), values.end());
            return true;
        }, RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor>{});
}

void OpenModus(const Modus& terminal)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* cell = player ? player->GetParentCell() : nullptr;
    auto* data = RE::TESDataHandler::GetSingleton();
    if (!terminal.standIn || !cell || !data) return;
    RE::NEW_REFR_DATA request;
    request.object = terminal.standIn;
    request.interior = cell->worldSpace ? nullptr : cell;
    request.world = cell->worldSpace;
    request.location = player->GetPosition();
    request.location.z -= 500.0F;  // out of sight under the player, where the old VendorRuntime script kept it
    const auto created = data->CreateReferenceAtLocation(request).get();
    auto* actor = created ? created->As<RE::Actor>() : nullptr;
    if (!actor) {
        spdlog::error("quick trade: no MODUS stand-in for terminal {:06X}", terminal.terminalID);
        return;
    }
    Call(*actor, "Actor", "SetAlpha", 0.0F, false);
    Call(*actor, "Actor", "SetRestrained", true);
    Call(*actor, "Actor", "ShowBarterMenu");
    openStandIn = actor->GetHandle();
}

QuickTradeClaim ClaimTrade(RE::TESObjectREFR& reference)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player) return QuickTradeClaim::kNone;
    const Vendor vendor{
        .ally = Has(reference, ally),
        .talesScreen = bullion::TradesAt(reference) || exchange::purveyor::IsVendor(&reference) || FindModus(reference),
        .crater = Has(reference, crater),
        .foundation = Has(reference, foundation),
        .wayward = Has(reference, wayward),
        .waywardBlocked = Has(reference, waywardBlock),
        .gold = Has(reference, gold),
        .stamps = Has(reference, stamps)};
    const Access access{Has(*player, craterPerk), Has(*player, foundationPerk), Has(*player, waywardPerk), Has(*player, specialPerk)};
    return Claim(vendor, access);
}

void OpenTrade(RE::TESObjectREFR& reference)
{
    if (bullion::OpenTrade(reference) || exchange::OpenPurveyor(reference)) return;
    if (const auto* terminal = FindModus(reference)) OpenModus(*terminal);
}

class BarterSink final : public RE::BSTEventSink<RE::MenuOpenCloseEvent> {
public:
    RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent& event, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
    {
        if (event.opening || event.menuName != RE::BarterMenu::MENU_NAME) return RE::BSEventNotifyControl::kContinue;
        // A handle kept across a load can name another reference: only a stand-in is removed.
        if (auto standIn = std::exchange(openStandIn, {}).get(); standIn && IsStandIn(standIn->GetObjectReference())) {
            Call(*standIn, "ObjectReference", "Disable", false);
            Call(*standIn, "ObjectReference", "Delete");
        }
        return RE::BSEventNotifyControl::kContinue;
    }
};
}

void Install()
{
    static bool installed{};
    if (installed) return;
    const auto keyword = [](std::uint32_t id) { return forms::LookupForm<RE::BGSKeyword>(id, kSource); };
    const auto perk = [](std::uint32_t id) { return forms::LookupForm<RE::BGSPerk>(id, kSource); };
    ally = forms::LookupForm<RE::BGSKeyword>(0xFFF101, kPlugin);
    crater = keyword(0x5614E6);
    foundation = keyword(0x59276B);
    wayward = keyword(0x593DCF);
    waywardBlock = keyword(0x59E145);
    gold = keyword(0x5A11A1);
    stamps = keyword(0x65D4C8);
    craterPerk = perk(0x5614E5);
    foundationPerk = perk(0x59276C);
    waywardPerk = perk(0x593DD5);
    specialPerk = perk(0x5A11A2);
    for (auto& terminal : modus) {
        terminal.terminal = forms::LookupForm(terminal.terminalID, kSource);
        terminal.standIn = forms::LookupForm<RE::TESNPC>(terminal.standInID, kPlugin);
    }
    if (!fusionframework::vendors::AddQuickTradeHandler(50, {ClaimTrade, OpenTrade})) {
        spdlog::error("quick trade: FusionFramework refused Tales' handler; FO76 vendors keep the framework's barter");
        return;
    }
    static BarterSink barterSink;
    if (auto* ui = RE::UI::GetSingleton()) ui->RegisterSink<RE::MenuOpenCloseEvent>(&barterSink);
    installed = true;
    spdlog::info("quick trade: Tales handler registered (bullion, Purveyor, MODUS, FO76 vendor gates)");
}
}
