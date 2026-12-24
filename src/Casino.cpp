#include "pch.h"
#include "FormLookup.h"
#include "Casino.h"
#include "CasinoMenu.h"
#include "CasinoRules.h"

#include <array>
#include <atomic>
#include <limits>
#include <random>
#include <vector>

namespace b21tfa::casino {
namespace {
constexpr auto kSource = "SeventySix.esm";
struct Machine { std::uint32_t id; Game game; };
constexpr std::array machinesToLoad{
    Machine{0x8554FE, Game::Roulette}, Machine{0x733848, Game::Roulette}, Machine{0x6E58B4, Game::Roulette},
    Machine{0x6EB413, Game::Derby}, Machine{0x6D3A4E, Game::Derby},
    Machine{0x851052, Game::LuckyDice}, Machine{0x733849, Game::LuckyDice}, Machine{0x6E58B5, Game::LuckyDice},
    Machine{0x850EB0, Game::Slots10}, Machine{0x73C292, Game::Slots10}, Machine{0x6F5195, Game::Slots10},
    Machine{0x729BAF, Game::Slots10}, Machine{0x6D3A4F, Game::Slots10}, Machine{0x61E026, Game::Slots10},
    Machine{0x729BAD, Game::Slots25}, Machine{0x6DAACC, Game::Slots25},
    Machine{0x729BB0, Game::Slots100}, Machine{0x6D3A50, Game::Slots100},
};
struct LoadedMachine { RE::TESObjectACTI* base{}; Game game{}; };

std::vector<LoadedMachine> machines;
RE::TESObjectMISC* caps{};
std::atomic_uint64_t epoch{};
std::uint64_t revision{};
RE::ObjectRefHandle activeMachine;
Game activeGame{};
std::uint32_t possiblePayout{};
bool open{};

std::uint32_t CountCaps()
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* inventory = player ? player->inventoryList : nullptr;
    if (!inventory || !caps) return 0;
    RE::BSAutoReadLock lock{inventory->rwLock};
    for (auto& item : inventory->data) if (item.object == caps) return item.GetCount();
    return 0;
}

void RemoveCaps(std::uint32_t count)
{
    RE::TESObjectREFR::RemoveItemData removal{caps, static_cast<std::int32_t>(count)};
    RE::PlayerCharacter::GetSingleton()->RemoveItem(removal);
}

void AddCaps(std::uint32_t count)
{
    if (!count) return;
    RE::BSTSmartPointer<RE::ExtraDataList> extra;
    RE::PlayerCharacter::GetSingleton()->AddObjectToContainer(caps, extra, static_cast<std::int32_t>(count),
        nullptr, RE::ITEM_REMOVE_REASON::kNone);
}

std::optional<Game> FindGame(RE::TESObjectREFR* reference)
{
    if (!reference || reference->IsDeleted() || reference->IsDisabled()) return std::nullopt;
    auto* base = reference->GetObjectReference();
    for (const auto& machine : machines) if (machine.base == base) return machine.game;
    return std::nullopt;
}

bool AtMachine()
{
    auto reference = activeMachine.get();
    auto* player = RE::PlayerCharacter::GetSingleton();
    const auto game = FindGame(reference.get());
    if (!open || !player || !game || *game != activeGame) return false;
    auto* playerCell = player->GetParentCell();
    auto* machineCell = reference->GetParentCell();
    const bool sameSpace = playerCell && machineCell && (playerCell == machineCell ||
        (playerCell->IsExterior() && machineCell->IsExterior() && playerCell->worldSpace == machineCell->worldSpace));
    return sameSpace && (player->GetPosition() - reference->GetPosition()).SqrLength() <= 512.0F * 512.0F;
}

std::uint64_t RandomBits()
{
    static std::mt19937_64 engine{[] {
        std::random_device random;
        return (std::uint64_t(random()) << 32) | random();
    }()};
    return engine();
}

void Animate(RE::TESObjectREFR& reference, Game game, const Outcome& outcome)
{
    if (game == Game::Derby) {
        reference.SetGraphVariableInt("ResultIndex", static_cast<int>(outcome.result));
        reference.NotifyAnimationGraphImpl("PlayResult");
        return;
    }
    if (game < Game::Slots10) return;
    constexpr std::array names{"iTumblerResult01", "iTumblerResult02", "iTumblerResult03",
        "iTumblerResult04", "iTumblerResult05"};
    for (std::uint32_t i = 0; i < outcome.tumblerCount; ++i)
        reference.SetGraphVariableInt(names[i], static_cast<int>(outcome.tumblers[i]));
    reference.NotifyAnimationGraphImpl("StartSpin");
    reference.NotifyAnimationGraphImpl(outcome.result == 0 ? "Lose" : outcome.result < 3 ? "Win" : "Jackpot");
}

bool Transact(Game game, std::uint32_t chosenBet, RE::TESObjectREFR& reference, Outcome& outcome)
{
    const auto before = CountCaps();
    const auto cost = EntryCost(game);
    if (before < cost || before > static_cast<std::uint32_t>(std::numeric_limits<std::int32_t>::max())) return false;
    auto selected = Resolve(game, chosenBet, RandomBits());
    if (!selected || selected->payout > static_cast<std::uint32_t>(INT32_MAX) - (before - cost)) return false;
    if (!ApplyCapTransaction(before, cost, selected->payout, CountCaps, RemoveCaps, AddCaps)) {
        if (CountCaps() != before)
            spdlog::critical("casino: could not restore cap balance {} after failed transaction", before);
        return false;
    }
    outcome = *selected;
    Animate(reference, game, outcome);
    return true;
}

void Refresh()
{
    menu::Publish({epoch.load(), ++revision, static_cast<std::uint32_t>(activeGame), CountCaps(), possiblePayout});
}

void Action(std::uint64_t generation, std::uint64_t token, std::string event,
            std::uint32_t game, std::uint32_t chosenBet)
{
    if (!open || generation != epoch.load()) return;
    if (event == "closed" || event == "Casino::CloseMenu") { Close(); return; }
    if (token != revision || !AtMachine()) { Close(); return; }
    if (game != static_cast<std::uint32_t>(activeGame)) return;
    if (event == "Casino::ClearPossiblePayout") { possiblePayout = 0; Refresh(); return; }
    if (event == "Casino::GetPossiblePayout") {
        possiblePayout = PossiblePayout(activeGame, chosenBet).value_or(0);
        Refresh();
        return;
    }
    if (event != "Casino::SubmitBet") return;
    auto reference = activeMachine.get();
    Outcome outcome;
    if (!reference || !Transact(activeGame, chosenBet, *reference, outcome)) { Refresh(); return; }
    spdlog::info("casino: game {} result {} payout {} caps", game, outcome.result, outcome.payout);
    Close();
    menu::ShowResult({0, game, chosenBet, outcome.payout, outcome.result, outcome.color},
        ResultPresentation(activeGame) == Presentation::HUDWidget);
}

void OpenTable(RE::TESObjectREFR& reference, Game game)
{
    if (open) return;
    activeMachine = reference.GetHandle();
    activeGame = game;
    possiblePayout = 0;
    open = true;
    ++epoch;
    revision = 0;
    if (!AtMachine()) { Close(); return; }
    Refresh();
    menu::Show();
}

class ActivateSink final : public RE::BSTEventSink<RE::TESActivateEvent> {
public:
    RE::BSEventNotifyControl ProcessEvent(const RE::TESActivateEvent& event,
                                           RE::BSTEventSource<RE::TESActivateEvent>*) override
    {
        if (event.actionRef.get() != RE::PlayerCharacter::GetSingleton()) return RE::BSEventNotifyControl::kContinue;
        auto reference = event.objectActivated.get();
        const auto game = FindGame(reference);
        if (!game) return RE::BSEventNotifyControl::kContinue;
        const auto handle = reference->GetHandle();
        F4SE::GetTaskInterface()->AddTask([handle, game = *game] {
            auto reference = handle.get();
            const auto current = FindGame(reference.get());
            if (!reference || !current || *current != game) return;
            if (game < Game::Slots10) OpenTable(*reference, game);
            else {
                Outcome outcome;
                if (Transact(game, 0, *reference, outcome)) {
                    spdlog::info("casino slot: game {} result {} payout {} caps", static_cast<unsigned>(game), outcome.result, outcome.payout);
                    menu::ShowResult({0, static_cast<std::uint32_t>(game), 0, outcome.payout,
                        outcome.result, outcome.color}, ResultPresentation(game) == Presentation::HUDWidget);
                }
            }
        });
        return RE::BSEventNotifyControl::kContinue;
    }
};
}

void Close()
{
    ++epoch;
    ++revision;
    open = false;
    activeMachine = {};
    possiblePayout = 0;
    menu::Hide();
    menu::HideResults();
}

bool Install()
{
    if (!machines.empty()) return true;
    auto* data = RE::TESDataHandler::GetSingleton();
    auto* source = RE::TESActivateEvent::GetEventSource();
    if (!data || !source) return false;
    caps = b21tfa::forms::LookupForm<RE::TESObjectMISC>(0xF, "Fallout4.esm");
    if (!caps) return false;
    for (const auto& entry : machinesToLoad)
        if (auto* base = b21tfa::forms::LookupForm<RE::TESObjectACTI>(entry.id, kSource)) machines.push_back({base, entry.game});
    if (machines.empty()) return false;
    menu::Register(Action);
    static ActivateSink sink;
    source->RegisterSink(&sink);
    spdlog::info("casino: loaded {} machine types; source slot curves with explicit local payout policy", machines.size());
    return true;
}
}
