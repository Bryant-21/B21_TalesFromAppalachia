#include "pch.h"
#include "FormLookup.h"
#include "PerkCardPlayer.h"
#include "EquipmentBonuses.h"
#include "PerkCardVanillaBindings.h"
#include "PerkCardCatalog.h"
#include "PerkCardRuntime.h"
#include "PerkWeight.h"
#include "PerkCardCrafting.h"
#include "PerkCardUtility.h"
#include "PerkCardNativeEntries.h"
#include "PerkCardGhoul.h"
#include "PerkCardGates.h"
#include "PlayerGhoul.h"
#include "TeamPerkPassives.h"

#include "fusionframework/PerkSystem.h"

namespace b21tfa::perkcards {
namespace {
RE::BGSPerk* ResolvePerk(std::string_view key)
{
    auto* data = RE::TESDataHandler::GetSingleton();
    if (!data || key.size() < 8 || key[6] != ':') return nullptr;
    try {
        return b21tfa::forms::LookupForm<RE::BGSPerk>(ReadObjectID(key.substr(0, 6)), std::string(key.substr(7)));
    } catch (const std::exception&) { return nullptr; }
}

std::array<RE::ActorValueInfo*, 7> SpecialValues()
{
    std::array<RE::ActorValueInfo*, 7> values{};
    auto* data = RE::TESDataHandler::GetSingleton();
    if (data)
        for (std::uint32_t stat = 0; stat < 7; ++stat)
            values[stat] = b21tfa::forms::LookupForm<RE::ActorValueInfo>(0x2C2 + stat, "Fallout4.esm");
    return values;
}

// The HasPerk condition reads the same rank, but the perk system answers it for card-satisfied vanilla ranks too.
bool HasPerk(RE::PlayerCharacter& player, RE::BGSPerk& perk) { return player.GetPerkRank(&perk) != 0; }

// The chain's highest owned rank, counting the ranks the perk system has set aside.
std::optional<std::uint8_t> ChainRank(RE::TESDataHandler& data, RE::PlayerCharacter& player, std::uint32_t root)
{
    auto* form = data.LookupForm(root, "Fallout4.esm");
    auto* perk = form ? form->As<RE::BGSPerk>() : nullptr;
    if (!perk) return std::nullopt;
    std::set<RE::BGSPerk*> visited;
    std::uint8_t rank{};
    while (perk && visited.insert(perk).second) {
        if (visited.size() > 255) return std::nullopt;
        if (HasPerk(player, *perk) || fusionframework::perksystem::SetAsideRank(perk))
            rank = static_cast<std::uint8_t>(visited.size());
        perk = perk->nextPerk;
    }
    return rank;
}
}

std::optional<PlayerSnapshot> ReadPlayerSnapshot()
{
    auto* data = RE::TESDataHandler::GetSingleton();
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!data || !player) return std::nullopt;
    auto* form = b21tfa::forms::LookupForm(0x04A09E, "Fallout4.esm");
    auto* quest = form ? form->As<RE::TESQuest>() : nullptr;
    if (!quest) return std::nullopt;
    PlayerSnapshot result;
    for (std::size_t stat = 0; stat < 7; ++stat) {
        const auto training = ChainRank(*data, *player, kTrainingRoots[stat]);
        if (!training) return std::nullopt;
        result.training[stat] = *training;
        auto* valueForm = b21tfa::forms::LookupForm(0x2C2 + static_cast<std::uint32_t>(stat), "Fallout4.esm");
        auto* value = valueForm ? valueForm->As<RE::ActorValueInfo>() : nullptr;
        if (!value) return std::nullopt;
        result.vanilla.baseSpecial[stat] = player->GetBaseActorValue(*value);
        RE::TESConditionItem condition{};
        condition.data.value = 1;
        condition.data.functionData.function = RE::SCRIPT_OUTPUT::kScript_GetStageDone;
        condition.data.functionData.param[0] = quest;
        condition.data.functionData.param[1] = reinterpret_cast<void*>(720 + stat * 10);
        result.permanent[stat] = condition.IsTrue(player, player) ? 1 : 0;
    }
    return result;
}

void ResolveCardEffects(Catalog& catalog)
{
    std::size_t resolved{};
    std::size_t repaired{};
    std::size_t removed{};
    for (auto& [key, card] : catalog.cards) {
        const auto nativeGhoul = card.race == 2 && perkghoul::SupportsCard(key);
        const auto ownedGhoul = nativeGhoul && perkghoul::OwnsEffects(key);
        for (auto& rank : card.ranks) {
            auto* perk = ResolvePerk(rank.perk);
            if (perk && ownedGhoul) perk->perkEntries.clear();
            if (perk) removed += RemoveForeignEntryPoints(perk->perkEntries);
            if (card.race == 2) {
                if (rank.nativeAdapter) rank.available = rank.nativeAdapter == 4 ? teamperks::SupportsCard(key) : ghoul::Available();
                else rank.available = perk && nativeGhoul;
            } else rank.available = perk != nullptr;
            if (rank.available && perk && perk->data.numRanks == 0) {
                // FO76 single-rank cards can have a zero limit, which FO4 AddPerk rejects.
                perk->data.numRanks = 1;
                ++repaired;
            }
            resolved += rank.available;
        }
    }
    spdlog::info("perk cards: resolved {} converted rank PERKs for runtime application", resolved);
    if (repaired) spdlog::info("perk cards: repaired {} zero-rank converted card PERKs", repaired);
    if (removed) spdlog::info("perk cards: removed {} foreign entry points from regular card PERKs", removed);
}

bool CaptureEffectBaseline(State& state, const Catalog& catalog)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player) return false;
    std::map<std::string, std::uint8_t> baseline;
    for (const auto& [key, card] : catalog.cards)
        for (const auto& rank : card.ranks)
            if (auto* perk = ResolvePerk(rank.perk); perk && HasPerk(*player, *perk))
                baseline[rank.perk] = player->GetPerkRank(perk);
    state.effectBaseline = std::move(baseline);
    return true;
}

bool ApplyPlayerState(const State& previous, State& next, const Catalog& catalog)
{
    auto proposed = next;
    const auto equipment = equipmentbonuses::EquippedCardRanks();
    const auto plan = PlanPlayerState(previous, proposed, catalog, equipment);
    auto* player = RE::PlayerCharacter::GetSingleton();
    const auto values = SpecialValues();
    if (!plan || !player || std::ranges::find(values, nullptr) != values.end()) return false;
    struct Change {
        RE::BGSPerk* perk;
        std::optional<std::uint8_t> before, after;
    };
    std::vector<Change> changes;
    for (const auto& [key, after] : plan->perks) {
        auto* perk = ResolvePerk(key);
        if (!perk) {
            if (!after) continue;
            spdlog::error("perk cards: player transaction cannot resolve {}", key);
            return false;
        }
        const auto before = HasPerk(*player, *perk) ? std::optional{player->GetPerkRank(perk)} : std::nullopt;
        if (before != after) changes.push_back({perk, before, after});
    }
    std::array<float, 7> beforeSpecial;
    for (std::size_t stat = 0; stat < 7; ++stat) beforeSpecial[stat] = player->GetBaseActorValue(*values[stat]);
    const auto apply = [&](const Change& change, std::optional<std::uint8_t> desired) {
        if (HasPerk(*player, *change.perk)) player->RemovePerk(change.perk);
        if (desired) player->AddPerk(change.perk, *desired);
    };
    for (const auto& change : changes) apply(change, change.after);
    for (std::size_t stat = 0; stat < 7; ++stat) player->SetBaseActorValue(*values[stat], plan->special[stat]);
    bool valid = std::all_of(changes.begin(), changes.end(), [&](const Change& change) {
        const bool present = HasPerk(*player, *change.perk);
        const auto rank = player->GetPerkRank(change.perk);
        const bool matches = present == change.after.has_value() && (!change.after || rank == *change.after);
        if (!matches) spdlog::error("perk cards: effect {:08X} expected rank {}, observed present={} rank={}",
            change.perk->GetFormID(), change.after.value_or(0), present, rank);
        return matches;
    });
    for (std::size_t stat = 0; stat < 7; ++stat)
        valid = valid && player->GetBaseActorValue(*values[stat]) == plan->special[stat];
    if (!valid) {
        for (auto it = changes.rbegin(); it != changes.rend(); ++it) apply(*it, it->before);
        for (std::size_t stat = 0; stat < 7; ++stat) player->SetBaseActorValue(*values[stat], beforeSpecial[stat]);
        spdlog::error("perk cards: player transaction failed verification and was rolled back");
        return false;
    }
    next = std::move(proposed);
    std::vector<const RE::BGSPerk*> gatePerks;
    if (next.active)
        for (auto rank : SatisfiedGateRanks(EffectiveCards(next, catalog, equipment), catalog, false))
            if (auto* perk = ResolvePerk(rank)) gatePerks.push_back(perk);
    gates::Set(std::move(gatePerks));
    std::vector<RE::BGSPerk*> grants;
    for (const auto& key : plan->grants)
        if (auto* perk = ResolvePerk(key)) grants.push_back(perk);
    fusionframework::perksystem::SetGrants(kPerkSystem, grants);
    if (auto* tasks = F4SE::GetTaskInterface()) {
        tasks->AddTask([] {
            perkweights::Refresh();
            perkutility::Refresh();
        });
        // It rewrites the open CookingMenu's costs and rebuilds its list.
        tasks->AddUITask([] { perkcrafting::Refresh(); });
    }
    return true;
}

void CapturePermanentBonuses(State& state)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    const auto values = SpecialValues();
    if (!player || !state.initialized || !state.active || std::ranges::find(values, nullptr) != values.end()) return;
    for (std::size_t stat = 0; stat < 7; ++stat) {
        const auto delta = player->GetBaseActorValue(*values[stat]) - state.allocation[stat] - state.bonuses[stat];
        if (std::isfinite(delta) && delta > 0 && std::floor(delta) == delta && delta <= UINT8_MAX - state.bonuses[stat]) {
            state.bonuses[stat] += static_cast<std::uint8_t>(delta);
            ++state.revision;
        }
    }
}

void MigrateLegacyVanilla(State& state)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player) return;
    const auto release = ReleaseLegacyVanilla(state);
    if (!release) return;
    for (const auto& key : release->remove)
        if (auto* perk = ResolvePerk(key); perk && HasPerk(*player, *perk)) player->RemovePerk(perk);
    std::size_t restored{};
    for (const auto& [key, rank] : release->restore)
        if (auto* perk = ResolvePerk(key); perk && !HasPerk(*player, *perk)) {
            player->AddPerk(perk, rank);
            ++restored;
        }
    player->perkCount = static_cast<std::int8_t>(std::clamp(player->perkCount + release->points, 0, 127));
    spdlog::info("perk cards: legacy save migrated; {} FO4 perks and {} perk points given back, {} card grants removed",
        restored, release->points, release->remove.size());
}
}
