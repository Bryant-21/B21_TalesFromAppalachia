#include "pch.h"
#include "PerkCards.h"
#include "CompanionCardRules.h"
#include "CompanionProgression.h"
#include "CompanionProgressionState.h"
#include "PerkCardCatalog.h"
#include "PerkCardGates.h"
#include "PerkCardsDocument.h"
#include "PluginCatalog.h"
#include "PerkCardSerialization.h"
#include "PerkCardMenu.h"
#include "PerkCardMenuModel.h"
#include "PunchCardMenu.h"
#include "PunchCardModel.h"
#include "PerkCardPlayer.h"
#include "LegendaryPerks.h"
#include "TalesSettings.h"
#include "CurrencyNotifications.h"
#include "CombatPerkStacks.h"
#include "CombatPerkAdapters.h"
#include "PlayerGhoul.h"
#include "PerkDescription.h"
#include "FormLookup.h"
#include "Teams.h"
#include "PerkCardAbilities.h"
#include "PerkCardPassives.h"
#include "PerkCardCombat.h"
#include "PerkCardUtility.h"
#include "PerkCardSupport.h"
#include "PerkCardDefense.h"
#include "PerkCardProcs.h"
#include "PerkCardExtras.h"
#include "PerkCardSavior.h"
#include "PerkWeight.h"
#include "PerkCardCrafting.h"
#include "PerkCardLoot.h"
#include "CndBridge.h"
#include "EquipmentBonuses.h"
#include "TeamPerkPassives.h"
#include "TeamPerkSupport.h"
#include "PlayerMutations.h"

#include "fusionframework/PerkSystem.h"

#include <fstream>
#include <chrono>
#include <mutex>
#include <random>

namespace b21tfa::perkcards {
namespace {
std::mutex mutex;
State state;
GeneratedCatalog catalog;
bool loaded{};
bool validSave{true};
bool foundSave{};
bool installed{};
// The fo76 perk system runs kOwn (restart-only); enabled: and it is this character's system (each load).
bool configured{};
bool enabled{};
std::uint32_t playerLevel{1};
std::uint64_t generation{};
std::uint64_t loadEpoch{};
std::uint64_t frameSequence{1};
bool menuOpen{};
bool gameplayReady{};
std::optional<PlayerSnapshot> playerSnapshot;
std::optional<MigrationAllocation> migrationAllocation;
struct Preserved {
    std::uint32_t version;
    std::string bytes;
};
std::vector<Preserved> preserved;
std::map<const RE::TESNPC*, companioncards::Choice> cardTable;
companioncards::LenderGrace lenderGrace;

// Built-in rows plus [CompanionCards]; rows whose plugin isn't loaded resolve to no NPC and drop out.
void ReadCardTable()
{
    companioncards::CardIndex index;
    for (const auto& [key, text] : catalog.text) companioncards::AddCard(index, key, text.name);
    const auto ini = settings::Load();
    const auto rows = config::StringRows(ini, "CompanionCards");
    const auto table = companioncards::Build(rows ? &*rows : nullptr, index);
    for (const auto& line : table.errors) spdlog::warn("perk cards: [CompanionCards] skipped bad line '{}'", line);
    cardTable.clear();
    for (const auto& [npc, choice] : table.rows)
        if (const auto* base = forms::LookupForm<RE::TESNPC>(npc.id, npc.plugin)) cardTable[base] = choice;
}

void NotifyPacks(std::uint32_t count)
{
    if (!count) return;
    const auto epoch = loadEpoch;
    const auto total = state.packs;
    F4SE::GetTaskInterface()->AddTask([epoch, count, total] {
        std::lock_guard lock(mutex);
        if (loaded && validSave && loadEpoch == epoch) currency::PerkPacksAdded(count, total);
    });
}

bool PreparePlayer()
{
    if (!enabled && !state.active) return false;
    auto next = state;
    next.sharedCards.clear();
    if (enabled && !next.initialized) {
        playerSnapshot = ReadPlayerSnapshot();
        if (!playerSnapshot) return false;
        migrationAllocation = PlanMigrationAllocation(playerSnapshot->vanilla.baseSpecial,
            playerSnapshot->training, playerSnapshot->permanent);
        if (!migrationAllocation || !InitializeMigration(next, catalog.rules, playerSnapshot->vanilla,
                *migrationAllocation, playerLevel) || !CaptureEffectBaseline(next, catalog.rules)) return false;
    } else if (!next.initialized) return false;
    else if (enabled && !next.active) {
        playerSnapshot = ReadPlayerSnapshot();
        if (!playerSnapshot || !CaptureEffectBaseline(next, catalog.rules)) return false;
        next.vanilla = playerSnapshot->vanilla;
        next.SetActive(true, playerLevel);
    } else if (!enabled && next.active) next.SetActive(false, playerLevel);
    else if (next.active) CapturePermanentBonuses(next);
    if (enabled) next.AwardLevel(playerLevel);
    next.SetLegendaryBonuses(catalog.rules, legendary::SpecialBonuses());
    next.SetGhoul(catalog.rules, ghoul::IsGhoul());
    next.ReconcileAvailability(catalog.rules);
    if (!ApplyPlayerState(state, next, catalog.rules)) return false;
    next.SyncLoadout();
    state = std::move(next);
    return enabled && state.active;
}

void Reconcile(std::uint64_t epoch)
{
    std::lock_guard lock(mutex);
    if (epoch != loadEpoch || !loaded) return;
    enabled = CardsRun(configured, fusionframework::perksystem::Active());
    const auto packsBefore = state.packs;
    if (catalog.rules.Valid()) {
        gameplayReady = PreparePlayer();
        NotifyPacks(state.packs - packsBefore);
        spdlog::info("perk cards: player reconciled; enabled={}, active={}, level={}, picks={}, SPECIAL={}, permanent={}, packs={}",
            enabled, gameplayReady, playerLevel, state.picks, state.specialPoints, state.bonusPoints, state.packs);
    }
    ++frameSequence;
}

class LevelWatch : public RE::BSTEventSink<RE::LevelIncrease::Event> {
public:
    RE::BSEventNotifyControl ProcessEvent(const RE::LevelIncrease::Event& event,
        RE::BSTEventSource<RE::LevelIncrease::Event>*) override
    {
        std::lock_guard lock(mutex);
        if (enabled && loaded && validSave && event.newLevel >= 1 && event.newLevel <= 65535) {
            playerLevel = event.newLevel;
            const auto packsBefore = state.packs;
            if (state.AwardLevel(playerLevel)) {
                ++frameSequence;
                NotifyPacks(state.packs - packsBefore);
                spdlog::info("perk cards: level {}; picks={}, SPECIAL points={}, unopened packs={}",
                    playerLevel, state.picks, state.specialPoints, state.packs);
            }
        }
        return RE::BSEventNotifyControl::kContinue;
    }
} levelWatch;

std::uint64_t PackSeed()
{
    std::random_device source;
    std::uint64_t seed = std::chrono::high_resolution_clock::now().time_since_epoch().count();
    for (unsigned index = 0; index < 4; ++index) seed = (seed << 16) ^ source();
    return seed;
}

std::optional<combatperks::EquippedCards> EquippedCombatCards()
{
    std::lock_guard lock(mutex);
    std::vector<combatperks::EquippedCard> cards;
    for (const auto& [key, rank] : EffectiveCards(state)) cards.push_back({key, rank});
    return combatperks::AdaptEquippedCards(enabled && loaded && validSave && gameplayReady && state.active, cards);
}
}

const nlohmann::json& CatalogJson()
{
    static const nlohmann::json merged = [] {
        std::vector<nlohmann::json> documents;
        for (auto& document : b21tfa::catalog::LoadDocuments("PerkCards")) documents.push_back(std::move(document.json));
        return document::MergeDocuments(documents);
    }();
    return merged;
}

void Install()
{
    std::lock_guard lock(mutex);
    if (installed) return;
    installed = true;
    namespace perksystem = fusionframework::perksystem;
    using perksystem::Mode;
    if (!perksystem::Register({kPerkSystem, "FO76 perk cards", perksystem::Bit(Mode::kOwn) | perksystem::Bit(Mode::kFo4),
            Mode::kOwn, nullptr, &gates::Satisfies}))
        spdlog::error("perk cards: perk system registration rejected");
    configured = perksystem::ModeOf(kPerkSystem) == Mode::kOwn;
    spdlog::info("perk cards: perk system mode {} (restart-only)", configured ? "own" : "fo4");
    if (configured) {
        combatperks::SetEquippedCardsProvider(&EquippedCombatCards);
        menu::Register();
        punchcards::Register();
        RE::LevelIncrease::GetEventSource()->RegisterSink(&levelWatch);
    }
    const auto& sourceCatalog = CatalogJson();
    if (sourceCatalog.is_null()) {
        spdlog::info("perk cards: generated catalog absent; reward packs will remain unopened");
        return;
    }
    try {
        catalog = ReadCatalog(sourceCatalog);
        if (const auto& ghoulCatalog = ghoul::CatalogJson(); !ghoulCatalog.empty()) {
            try { AppendGhoulCatalog(catalog, ghoulCatalog); }
            catch (const std::exception& error) { spdlog::warn("perk cards: ghoul supplement rejected: {}", error.what()); }
        }
        for (const auto& skipped : catalog.skipped) spdlog::warn("perk cards: skipped {}", skipped);
        const auto plugin = sourceCatalog.at("output_plugin").get<std::string>();
        for (auto& [key, text] : catalog.text)
            for (auto& description : text.descriptions)
                description = ResolvePerkDescriptionGlobals(description, plugin);
        ResolveCardEffects(catalog.rules);
        std::vector<std::string_view> nativeOwned;
        for (const auto& [key, card] : catalog.rules.cards)
            if (perkpassives::SupportsCard(key) || perkcombat::OwnsEffects(key) || perkutility::OwnsEffects(key) ||
                perksupport::SupportsCard(key) || teamperks::SupportsCard(key) ||
                teamsupport::SupportsCard(key) || playermutations::SupportsCard(key) ||
                perkdefense::SupportsCard(key) || perkprocs::SupportsCard(key) || perkextras::OwnsEffects(key) ||
                perksavior::SupportsCard(key) || combatperks::SupportsCard(key))
                nativeOwned.push_back(key);
        ValidateCardAbilities(sourceCatalog, catalog.rules, nativeOwned);
        const auto ready = [&](std::string_view key, unsigned point, unsigned rank, const RE::BGSPerk* perk, unsigned count) {
            if (!point) return std::ranges::find(nativeOwned, key) != nativeOwned.end() || perkextras::SupportsCard(key) ||
                perkutility::SupportsCard(key) || perkcombat::Supports(key);
            switch (point) {
            case 158: return perkweights::SupportsCard(key);
            case 163: case 166: case 176: return perk && cnd::SupportsPerkEntry(*perk, point, count);
            case 164: case 177: case 191: return perkcrafting::SupportsCard(key);
            case 169: return perkloot::Ready(key, rank);
            case 175: return perksavior::SupportsCard(key);
            case 168: case 174: case 182: return perkutility::SupportsCard(key);
            case 159: case 179: return perksupport::SupportsCard(key);
            case 170: case 173: return perkprocs::SupportsCard(key);
            case 184: case 186: return teamsupport::SupportsCard(key);
            case 190: case 210: return combatperks::SupportsCard(key);
            case 204: case 205: return perkextras::SupportsCard(key);
            default: return false;
            }
        };
        ValidateCardConsumers(sourceCatalog, catalog.rules, ready);
        spdlog::info("perk cards: loaded {} card definitions", catalog.rules.cards.size());
        if (!catalog.pack.Valid(catalog.rules))
            spdlog::warn("perk cards: catalog has no pack-drawing tables; card display available, pack opening disabled");
    } catch (const std::exception& error) {
        spdlog::error("perk cards: catalog rejected: {}", error.what());
    }
}

void BeforeLoad()
{
    {
        std::lock_guard lock(mutex);
        loaded = false;
        enabled = false;
        gameplayReady = false;
        playerSnapshot.reset();
        migrationAllocation.reset();
        lenderGrace.Clear();
        menuOpen = false;
        ++generation;
        ++loadEpoch;
    }
    gates::Clear();
    menu::Hide();
    punchcards::Hide();
}

void OnGameLoaded()
{
    Install();
    std::lock_guard lock(mutex);
    ReadCardTable();
    auto* player = RE::PlayerCharacter::GetSingleton();
    loaded = validSave && player;
    playerLevel = player ? player->GetLevel() : 1;
    // Before the perk system's refresh below sets the FO4 chart aside afresh.
    if (loaded) MigrateLegacyVanilla(state);
    ++frameSequence;
    // Tasks run in order, so Reconcile sees the system the perk system picked for this character.
    fusionframework::perksystem::Refresh();
    const auto epoch = loadEpoch;
    F4SE::GetTaskInterface()->AddTask([epoch] { Reconcile(epoch); });
}

void Revert()
{
    std::lock_guard lock(mutex);
    loaded = false;
    enabled = false;
    gameplayReady = false;
    playerSnapshot.reset();
    migrationAllocation.reset();
    menuOpen = false;
    ++generation;
    ++loadEpoch;
    validSave = true;
    foundSave = false;
    state = {};
    preserved.clear();
    gates::Clear();
}

bool LoadRecord(const F4SE::SerializationInterface* serial, std::uint32_t type,
    std::uint32_t version, std::uint32_t length)
{
    if (type != kSaveTag) return false;
    std::lock_guard lock(mutex);
    const bool duplicate = foundSave;
    foundSave = true;
    if (length > kMaxSaveBytes) {
        validSave = false;
        spdlog::error("perk cards: oversized co-save record; preserve through the shared dispatcher");
        return false;
    }
    Preserved record{version, std::string(length, '\0')};
    const auto read = serial->ReadRecordData(record.bytes.data(), length);
    const auto decoded = (version >= 1 && version <= kSaveVersion) && read == length ? Decode(record.bytes, catalog.rules) : std::nullopt;
    preserved.push_back(std::move(record));
    if (duplicate || !decoded) {
        validSave = false;
        spdlog::error("perk cards: invalid, duplicate or unsupported co-save; pack rewards remain pending with their producer");
    } else if (validSave) {
        state = *decoded;
        auto choices = std::move(state.companionChoices);
        state.companionChoices.clear();
        for (const auto& [actor, card] : choices) {
            const auto resolved = serial->ResolveFormID(actor);
            if (resolved && *resolved) state.companionChoices[*resolved] = card;
        }
    }
    return true;
}

void Save(const F4SE::SerializationInterface* serial)
{
    std::lock_guard lock(mutex);
    if (gameplayReady && validSave) CapturePermanentBonuses(state);
    if (validSave) state.SyncLoadout();
    const auto write = [&](std::uint32_t version, const std::string& bytes) {
        if (!serial->OpenRecord(kSaveTag, version) ||
            !serial->WriteRecordData(bytes.data(), static_cast<std::uint32_t>(bytes.size())))
            spdlog::error("perk cards: failed to write co-save record");
    };
    if (validSave) write(kSaveVersion, Encode(state));
    else for (const auto& record : preserved) write(record.version, record.bytes);
}

bool GrantPacks(std::uint64_t count)
{
    std::lock_guard lock(mutex);
    if (!enabled || !loaded || !validSave || !state.GrantPacks(count)) return false;
    NotifyPacks(static_cast<std::uint32_t>(count));
    ++frameSequence;
    spdlog::info("perk cards: accepted {} reward packs; unopened={}", count, state.packs);
    return true;
}

bool Enabled()
{
    std::lock_guard lock(mutex);
    return enabled;
}

bool Active()
{
    std::lock_guard lock(mutex);
    return enabled && loaded && validSave && gameplayReady && state.active;
}

std::shared_ptr<const CardRankMap> EffectiveCardRanksShared()
{
    auto equipment = equipmentbonuses::EquippedCardRanks();
    std::lock_guard lock(mutex);
    // Every State change that alters the cards bumps revision (menu actions, shares, legendary/ghoul bonuses).
    struct Key {
        bool run;
        std::uint64_t epoch, revision;
        std::size_t shared, equipped;
        CardRankMap equipment;
        bool operator==(const Key&) const = default;
    };
    static Key cachedKey;
    static std::shared_ptr<const CardRankMap> cached;
    Key key{enabled && loaded && validSave && gameplayReady && state.active, loadEpoch, state.revision,
        state.sharedCards.size(), state.equipped.size(), std::move(equipment)};
    if (!cached || !(key == cachedKey)) {
        cached = std::make_shared<const CardRankMap>(
            key.run ? EffectiveCards(state, catalog.rules, key.equipment) : CardRankMap{});
        cachedKey = std::move(key);
    }
    return cached;
}

std::map<std::string, std::uint8_t> EffectiveCardRanks() { return *EffectiveCardRanksShared(); }

void RefreshEquipmentRanks()
{
    const auto equipment = equipmentbonuses::EquippedCardRanks();
    std::lock_guard lock(mutex);
    static std::map<std::string, std::uint8_t> previous;
    if (!enabled || !loaded || !validSave || !gameplayReady || !state.active || equipment == previous) return;
    auto next = state;
    if (ApplyPlayerState(state, next, catalog.rules)) {
        state = std::move(next);
        previous = equipment;
    }
}

void RefreshCompanionShares()
{
    const auto members = teams::Members();
    std::lock_guard lock(mutex);
    if (!enabled || !loaded || !validSave || !gameplayReady || !state.active) return;
    // Ghoul-only cards reach a companion only through the table (Hancock), never through the random pool.
    const auto usable = [&](const std::string& key) {
        const auto card = catalog.rules.cards.find(key);
        return card != catalog.rules.cards.end() && !card->second.ranks.empty() && card->second.ranks[0].available &&
            state.RaceEligible(card->second);
    };
    std::optional<std::vector<std::string>> builtPool;
    const auto poolOf = [&]() -> const std::vector<std::string>& {
        if (!builtPool) {
            builtPool.emplace();
            for (const auto& [key, card] : catalog.rules.cards)
                if (card.race != 2 && usable(key)) builtPool->push_back(key);
        }
        return *builtPool;
    };
    std::vector<std::uint32_t> ids;
    for (const auto& member : members) ids.push_back(member.formID);
    const auto now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    auto next = state;
    next.sharedCards.clear();
    for (const auto lender : lenderGrace.Lenders(ids, now)) {
        auto* actor = RE::TESForm::GetFormByID<RE::Actor>(lender);
        if (!actor) continue;
        const auto row = cardTable.find(actor->GetNPC());
        const auto configured = row != cardTable.end() ? std::optional{row->second} : std::nullopt;
        const auto lend = [&](const std::string& key) {
            const auto rank = companionprogression::SharedRank(companionprogression::ActorLevel(lender),
                companionprogression::Enabled(), catalog.rules.cards.at(key));
            next.sharedCards[key] = std::max(next.sharedCards[key], rank);
        };
        switch (companioncards::Resolve(configured, configured && usable(configured->card))) {
        case companioncards::Lend::Card:
            next.companionChoices[lender] = configured->card;
            lend(configured->card);
            break;
        case companioncards::Lend::Nothing:
            next.companionChoices.erase(lender);
            break;
        case companioncards::Lend::Random: {
            const auto& pool = poolOf();
            auto choice = next.companionChoices.find(lender);
            if (choice == next.companionChoices.end() && !pool.empty())
                choice = next.companionChoices.emplace(lender, pool[PackSeed() % pool.size()]).first;
            if (choice != next.companionChoices.end() && std::ranges::find(pool, choice->second) != pool.end())
                lend(choice->second);
            break;
        }
        }
    }
    if (next.sharedCards == state.sharedCards && next.companionChoices == state.companionChoices) return;
    if (next.sharedCards != state.sharedCards && !ApplyPlayerState(state, next, catalog.rules)) return;
    ++next.revision;
    state = std::move(next);
    ++frameSequence;
}

std::string SharedCompanionCard(std::uint32_t actor)
{
    std::lock_guard lock(mutex);
    if (!enabled || !loaded || !validSave || !gameplayReady || !state.active) return {};
    const auto choice = state.companionChoices.find(actor);
    if (choice == state.companionChoices.end() || !state.sharedCards.contains(choice->second)) return {};
    const auto text = catalog.text.find(choice->second);
    if (text == catalog.text.end()) return {};
    const auto card = catalog.rules.cards.find(choice->second);
    if (!companionprogression::Enabled() || card == catalog.rules.cards.end()) return text->second.name;
    const auto rank = companionprogression::SharedRank(companionprogression::ActorLevel(actor), true, card->second);
    return std::format("{} ({})", text->second.name, rank);
}

void RefreshSpecialBudget()
{
    const auto bonuses = legendary::SpecialBonuses();
    std::lock_guard lock(mutex);
    if (!loaded || !validSave || !gameplayReady || !state.active) return;
    auto next = state;
    if (next.SetLegendaryBonuses(catalog.rules, bonuses) && ApplyPlayerState(state, next, catalog.rules)) {
        next.SyncLoadout();
        state = std::move(next);
        ++frameSequence;
    }
}

bool RefreshGhoulEligibility()
{
    std::lock_guard lock(mutex);
    if (!validSave) return false;
    if (!loaded || !catalog.rules.Valid()) return !state.active;
    auto next = state;
    if (!next.SetGhoul(catalog.rules, ghoul::IsGhoul())) return true;
    if (state.active && (!gameplayReady || !ApplyPlayerState(state, next, catalog.rules))) return false;
    next.SyncLoadout();
    state = std::move(next);
    ++frameSequence;
    return true;
}

unsigned NativeGhoulRank(unsigned adapter)
{
    std::lock_guard lock(mutex);
    if (!enabled || !loaded || !validSave || !gameplayReady || !state.active || !ghoul::IsGhoul()) return 0;
    for (const auto& [key, rank] : EffectiveCards(state))
        if (catalog.rules.cards.at(key).ranks.at(rank - 1).nativeAdapter == adapter) return rank;
    return 0;
}
unsigned GhoulChemDietRank() { return NativeGhoulRank(1); }
bool GhoulMoralSupport() { return NativeGhoulRank(2) != 0; }
unsigned GhoulHyperReflexesRank() { return NativeGhoulRank(3); }
unsigned GhoulUnitedOrdealRank() { return NativeGhoulRank(4); }

bool Available()
{
    std::lock_guard lock(mutex);
    return enabled && loaded && validSave;
}

std::uint32_t UnopenedPacks()
{
    std::lock_guard lock(mutex);
    return enabled && loaded && validSave ? state.packs : 0;
}

bool ShowMenu()
{
    {
        std::lock_guard lock(mutex);
        if (!enabled || !loaded || !validSave || !catalog.rules.Valid()) {
            spdlog::warn("perk cards: menu request rejected; enabled={}, loaded={}, validSave={}, catalog={}",
                enabled, loaded, validSave, catalog.rules.Valid());
            return false;
        }
    }
    if (auto* queue = RE::UIMessageQueue::GetSingleton()) {
        queue->AddMessage(menu::kName, RE::UI_MESSAGE_TYPE::kShow);
        return true;
    }
    return false;
}

namespace menu {
std::uint64_t Begin()
{
    std::lock_guard lock(mutex);
    if (!enabled || !loaded || !validSave || !catalog.rules.Valid()) return 0;
    if (!gameplayReady) gameplayReady = PreparePlayer();
    else CapturePermanentBonuses(state);
    menuOpen = true;
    ++frameSequence;
    return ++generation;
}

void End(std::uint64_t epoch)
{
    std::lock_guard lock(mutex);
    if (epoch != generation) return;
    menuOpen = false;
    ++generation;
}

std::optional<nlohmann::json> Frame(std::uint64_t epoch, std::uint64_t& sequence, std::uint32_t& coins)
{
    const auto balance = legendary::PerkCoins();
    const auto legendaryAvailable = legendary::Available();
    std::lock_guard lock(mutex);
    if (!loaded || !menuOpen || epoch != generation || (sequence == frameSequence && coins == balance))
        return std::nullopt;
    auto view = state;
    view.ghoul = ghoul::IsGhoul();
    view.active = gameplayReady && state.active;
    if (!view.initialized && migrationAllocation) {
        view.allocation = migrationAllocation->allocation;
        view.bonuses = migrationAllocation->permanent;
    }
    auto frame = MenuFrame(catalog, view, playerLevel, generation, balance, legendaryAvailable);
    sequence = frameSequence;
    coins = balance;
    return frame;
}

void Dispatch(std::uint64_t epoch, const std::string& action, const nlohmann::json& payload)
{
    const auto balance = legendary::PerkCoins();
    std::lock_guard lock(mutex);
    if (!loaded || !menuOpen || epoch != generation) return;
    ++frameSequence;
    if (!gameplayReady || !state.active || !validSave) return;
    CapturePermanentBonuses(state);
    auto next = state;
    const auto result = ApplyMenuAction(next, catalog, playerLevel, generation, action, payload,
        UINT32_MAX - balance, action == "OpenCardPack" ? std::optional{PackSeed()} : std::nullopt);
    if (!result.changed || !ApplyPlayerState(state, next, catalog.rules)) {
        spdlog::warn("perk cards: rejected {} at revision {}", action, state.revision);
        return;
    }
    if (result.coins && !legendary::CreditPerkCoins(result.coins)) {
        auto undo = state;
        ApplyPlayerState(next, undo, catalog.rules);
        return;
    }
    state = std::move(next);
    state.SyncLoadout();
    spdlog::info("perk cards: committed {}; revision={}, owned={}, equipped={}, picks={}, SPECIAL={}, packs={}",
        action, state.revision, state.owned.size(), state.equipped.size(), state.picks, state.specialPoints, state.packs);
}

bool CanOpenPack(std::uint64_t epoch)
{
    std::lock_guard lock(mutex);
    return gameplayReady && loaded && menuOpen && validSave && epoch == generation &&
        CanOpenPacks(state, catalog, playerLevel);
}
}

namespace punchcards {
std::uint64_t Begin()
{
    const auto epoch = menu::Begin();
    if (!epoch) return 0;
    std::lock_guard lock(mutex);
    if (!gameplayReady || !PrepareLoadouts(state)) { menuOpen = false; ++generation; return 0; }
    ++frameSequence;
    return epoch;
}

std::optional<nlohmann::json> Frame(std::uint64_t epoch, std::uint64_t& sequence)
{
    std::lock_guard lock(mutex);
    if (!loaded || !menuOpen || epoch != generation || sequence == frameSequence) return std::nullopt;
    sequence = frameSequence;
    return PunchCardFrame(catalog, state, generation);
}

void Dispatch(std::uint64_t epoch, const std::string& action, const nlohmann::json& payload)
{
    std::lock_guard lock(mutex);
    if (!loaded || !menuOpen || epoch != generation || !gameplayReady || !validSave) return;
    ++frameSequence;
    CapturePermanentBonuses(state);
    auto next = state;
    if (!ApplyPunchCardAction(next, catalog.rules, playerLevel, generation, action, payload) ||
        !next.Valid(catalog.rules) || !ApplyPlayerState(state, next, catalog.rules)) {
        spdlog::warn("punch cards: rejected {} at revision {}", action, state.revision);
        return;
    }
    state = std::move(next);
    spdlog::info("punch cards: committed {}; loadout={}, allocation={}, unspent={}",
        action, state.activeLoadout, State::Total(state.allocation), state.specialPoints);
}
}

}
