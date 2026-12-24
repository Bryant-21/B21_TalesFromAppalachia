#include "pch.h"
#include "HotkeyCatalog.h"
#include "MenuRefs.h"
#include "CatalogReaderSupport.h"
#include "FormLookup.h"
#include "ScaleformMenu.h"
#include "LegendaryPerks.h"
#include "PerkCards.h"
#include "PerkWeight.h"
#include "PerkCardPassives.h"
#include "PerkCardCombat.h"
#include "PerkCardCrafting.h"
#include "PerkCardLoot.h"
#include "UiText.h"
#include "PerkCardUtility.h"
#include "PerkCardSupport.h"
#include "PerkCardGhoul.h"
#include "PerkCardProcs.h"
#include "PerkCardDefense.h"
#include "PerkCardSavior.h"
#include "PerkCardExtras.h"
#include "ItemEffects.h"
#include "PerkVaultBoy.h"
#include "LegendaryPerkCatalog.h"
#include "LegendaryPerkBindings.h"
#include "LegendaryPerkState.h"
#include "TalesSettings.h"
#include "LegendaryPerkAbilities.h"
#include "PerkDescription.h"
#include "MasterInfiltrator.h"
#include "NukeZones.h"
#include "PlayerMutations.h"
#include "PlayerGhoul.h"
#include "HardcoreSurvival.h"
#include "TeamPerkPassives.h"
#include "TeamPerkSupport.h"
#include "ScoutBadges.h"
#include "LegendaryCrafting/LooseModPool.h"
#include "CurrencyNotifications.h"
#include "CombatPerkStacks.h"
#include "VendorExtras.h"
#include "SurvivalTent.h"
#include "LeveledLists.h"
#include "LeveledListSave.h"
#include "fusionframework/InputHandlers.h"
#include "fusionframework/PlayerUpdate.h"
#include "EncounterSpawns.h"
#include "Infestations.h"
#include "Pets.h"
#include "CompanionProgression.h"
#include "RoamingEvents.h"
#include "ItemLocks.h"
#include "CampDispensers.h"
#include "Diseases.h"
#include "CampBuildWallpaper.h"
#include "RealtimeVATS.h"

#include <atomic>
#include <cmath>
#include <fstream>
#include <mutex>

namespace b21tfa::legendary {
namespace {

using Value = Scaleform::GFx::Value;
constexpr const char* kMenuName = "B21LegendaryPerksMenu";
// "TFAI": the Pip-Boy NEW list, kept by Fusion HUD's co-save since it took over the Pip-Boy tabs; old saves drop it.
constexpr std::uint32_t kRetiredNewItemsTag = 0x49414654;
// Enemy condition ledger ('CNPC'), now in B21_CND's co-save.
constexpr std::uint32_t kRetiredEnemyConditionTag = 0x434E5043;
// "CHAL": challenge progress, B21_Challenges' own co-save since the split; old saves drop it.
constexpr std::uint32_t kRetiredChallengesTag = 0x4C414843;
// "B2RS": respawn state, B21_Respawn's own co-save since the split; old saves drop it.
constexpr std::uint32_t kRetiredRespawnTag = 0x42325253;
// Food spoilage clock ('TFSP'), now in B21_FoodSpoilage's co-save.
constexpr std::uint32_t kRetiredFoodSpoilageTag = 'TFSP';
// TFLH: the recent-grant history moved to B21_Legendary's own co-save (fresh there).
constexpr std::uint32_t kRetiredLootHistoryTag = 0x484C4654;
// TFCH (recent builds) and TFCB (blueprints): Fusion HUD's workshop keeps them in its own co-save; old saves drop them.
constexpr std::uint32_t kRetiredBuildHistoryTag = 0x48434654, kRetiredBlueprintsTag = 0x42434654;
constexpr std::uint32_t kSaveTag = 0x4C414654;
constexpr std::uint32_t kSaveVersion = kStateVersion;
State state;
std::mutex stateMutex;
std::atomic_bool refresh{true};
std::atomic_bool loaded{false};
std::atomic_uint32_t generation{};
std::array<std::array<RE::BGSPerk*, 4>, kCardCount> perks{};
std::array<std::array<std::string, 4>, kCardCount> descriptions{};
std::array<std::string, kCardCount> names{};
std::array<std::uint8_t, kCardCount> applied{};
std::array<std::atomic_uint8_t, kCardCount> publishedRanks{};
std::atomic_bool raceAwareBridge{};
std::array<std::array<float, 4>, kCardCount> magnitudes{};
struct SavedRecord {
    std::uint32_t type;
    std::uint32_t version;
    std::vector<std::uint8_t> bytes;
};
std::vector<SavedRecord> savedRecords;
bool validSave = true;
bool valueHooksInstalled{};
bool registered{};
bool installed{};

bool Ready(std::size_t card)
{
    if (!RaceEligible(card, ghoul::IsGhoul())) return false;
    const std::string_view key = kCards[card].key;
    const bool supported = abilities::Ready(key) || key.starts_with("Legendary") || key == "PowerSprinter" || key == "Retribution" ||
        key == "FunkyDuds" || key == "SizzlingStyle" || key == "WhatRads" || key == "MasterInfiltrator" ||
        (key == "FeralRage" && perkghoul::FeralRageReady()) ||
        ((key == "AmmoFactory" || (key == "BloodSacrifice" && valueHooksInstalled)) &&
            std::all_of(magnitudes[card].begin(), magnitudes[card].end(),
            [](float value) { return std::isfinite(value) && value >= 1 && value <= 3; }));
    return supported && std::all_of(perks[card].begin(), perks[card].end(),
        [](auto* perk) { return perk != nullptr; });
}

void Reconcile(const State& desired)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player) return;
    for (std::size_t card = 0; card < kCardCount; ++card) {
        const bool enabled = desired.Equipped(card) && Ready(card) &&
            (std::string_view(kCards[card].key) != "PowerSprinter" || RE::PowerArmor::PlayerInPowerArmor());
        const std::uint8_t next = enabled ? desired.ranks[card] + 1 : 0;
        if (applied[card] == next) continue;
        if (applied[card] && perks[card][applied[card] - 1]) player->RemovePerk(perks[card][applied[card] - 1]);
        if (next) player->AddPerk(perks[card][next - 1]);
        applied[card] = next;
        publishedRanks[card] = next;
    }
    infiltrator::SetRank(applied[kMasterInfiltrator]);
    abilities::SetRanks(applied);
}

void Close()
{
    if (auto* queue = RE::UIMessageQueue::GetSingleton()) queue->AddMessage(kMenuName, RE::UI_MESSAGE_TYPE::kHide);
}

std::uint32_t Number(const Value& value)
{
    if (value.IsUInt()) return value.GetUInt();
    if (value.IsInt()) return value.GetInt() < 0 ? UINT32_MAX : static_cast<std::uint32_t>(value.GetInt());
    if (value.IsNumber()) {
        const auto number = value.GetNumber();
        if (std::isfinite(number) && number >= 0 && number <= UINT32_MAX && std::floor(number) == number)
            return static_cast<std::uint32_t>(number);
    }
    return UINT32_MAX;
}

std::uint32_t UnequipCost()
{
    return settings::Load().GetBool("LegendaryPerks", "bUnequipCost", false) ? 1U : 0U;
}

void Mutate(std::string action, std::uint32_t id, std::uint32_t slot)
{
    const auto epoch = generation.load();
    F4SE::GetTaskInterface()->AddTask([action = std::move(action), id, slot, epoch] {
        if (!loaded || generation != epoch || id >= kCardCount) return;
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) return;
        State next;
        {
            std::lock_guard lock(stateMutex);
            next = state;
            const auto coinsBefore = state.coins;
            bool changed = false;
            if (action == "LegendaryPerksMenu::SlotCard") {
                if (slot == 0) changed = next.Unequip(id, UnequipCost());
                else if (slot <= 6 && Ready(id)) changed = next.Equip(id, player->GetLevel());
            } else if (action == "LegendaryPerksMenu::UpgradeCard" && Ready(id)) {
                changed = next.Upgrade(id);
            }
            if (changed) state = next;
            currency::PerkCoinsChanged(coinsBefore, state.coins);
        }
        Reconcile(next);
        perkcards::RefreshSpecialBudget();
        refresh = true;
    });
}

class Menu : public RE::IMenu {
public:
    Menu()
    {
        menuName = kMenuName;
        menuFlags.set(RE::UI_MENU_FLAGS::kPausesGame, RE::UI_MENU_FLAGS::kUsesCursor,
            RE::UI_MENU_FLAGS::kUsesMenuContext, RE::UI_MENU_FLAGS::kModal);
        inputContext = RE::UserEvents::INPUT_CONTEXT_ID::kBasicMenuNav;
        // Cover Baka's fullscreen renderer and the Pip-Boy button bar.
        depthPriority = RE::UI_DEPTH_PRIORITY::kButtonBarSupressingMenu;
        auto* manager = RE::BSScaleformManager::GetSingleton();
        if (!manager || !b21tfa::scaleformmenu::Load(*manager, *this,
                "Interface/B21/TalesFromAppalachia/LegendaryPerks/legendaryperksmenu.swf")) {
            spdlog::error("legendary perks: converted menu is missing or failed to load");
            Close();
            return;
        }
        for (const auto* root : {"root1", "root"}) {
            Value candidate;
            if (uiMovie->GetVariable(&candidate, root) && candidate.IsObject() && candidate.HasMember("B21SetData")) {
                raceAwareBridge = candidate.HasMember("B21RaceAware");
                SetMenuCodeObject(*uiMovie, root);
                RefreshPlatform();
                break;
            }
        }
        if (!menuObj.IsObject()) {
            spdlog::error("legendary perks: menu has no converted bridge; regenerate the UI");
            Close();
            return;
        }
        spdlog::info("legendary perks: converted menu and bridge loaded");
        refresh = true;
    }

    static RE::IMenu* Create(const RE::UIMessage&) { return new Menu(); }

    void MapCodeObjectFunctions() override
    {
        MapCodeMethodToASFunction("LegendaryEvent", 0);
    }

    void Call(const Params& args) override
    {
        if (args.argCount != 2 || !args.args[0].IsString() || !args.args[1].IsObject()) return;
        const std::string action = args.args[0].GetString();
        if (action == "LegendaryPerksMenu::Hide") { Close(); return; }
        if (action == "GlobalFunc::playMenuSound") {
            Value soundID;
            if (args.args[1].GetMember("soundID", &soundID) && soundID.IsString() && *soundID.GetString())
                RE::UIUtils::PlayMenuSound(soundID.GetString());
            return;
        }
        Value id, slot;
        auto& payload = args.args[1];
        if (action == "LegendaryPerksMenu::UpgradeCard") {
            if (payload.GetMember("uniqueID", &id)) Mutate(action, Number(id), 0);
        } else if (action == "LegendaryPerksMenu::SlotCard") {
            if (payload.GetMember("basePerkID", &id) && payload.GetMember("slotIndex", &slot))
                Mutate(action, Number(id), Number(slot));
        }
    }

    void AdvanceMovie(float delta, std::uint64_t time) override
    {
        RE::IMenu::AdvanceMovie(delta, time);
        if (!uiMovie || !menuObj.IsObject() || !loaded) return;
        const bool pushed = refresh.exchange(false);
        if (pushed) PushData();
        Value menu;
        if (menuObj.GetMember("LegendaryPerksMenu_mc", &menu) && menu.IsObject())
            promptButtons.Show(*uiMovie, menu, scaleformmenu::GamepadInUse(), false, pushed,
                {"ButtonHintBar_mc", "ConfirmModal_mc.ButtonHintBar_mc"});
    }

    void PushData()
    {
        State snapshot;
        {
            std::lock_guard lock(stateMutex);
            snapshot = state;
        }
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) return;
        const auto level = static_cast<std::uint32_t>(player->GetLevel());
        const auto unlocked = snapshot.UnlockedSlots(level);
        const auto count = snapshot.EquippedCount();
        Value data, cards;
        uiMovie->CreateObject(&data);
        uiMovie->CreateArray(&cards);
        data.SetMember("perkCardCurrencyAmount", Value(snapshot.coins));
        data.SetMember("unequipCost", Value(UnequipCost()));
        data.SetMember("menuRequirementMet", Value(level >= 50));
        data.SetMember("cardSwapAvailable", Value(true));
        data.SetMember("newCardAvailable", Value(count < unlocked));
        data.SetMember("emptySlots", Value(static_cast<std::uint32_t>(unlocked > count ? unlocked - count : 0)));
        data.SetMember("nextUnlockLevel", Value(unlocked < kSlotLevels.size() ? kSlotLevels[unlocked] : 0U));
        data.SetMember("playerRace", Value(static_cast<std::uint32_t>(ghoul::IsGhoul() ? Race::Ghoul : Race::Human)));
        for (std::size_t index = 0; index < kCardCount; ++index) {
            if (!Ready(index)) continue;
            const auto& card = kCards[index];
            const auto rank = snapshot.ranks[index];
            Value entry, rankDescriptions;
            uiMovie->CreateObject(&entry);
            uiMovie->CreateArray(&rankDescriptions);
            for (std::size_t r = 0; r < 4; ++r) {
                Value description;
                uiMovie->CreateObject(&description);
                description.SetMember("description", Value(descriptions[index][r].c_str()));
                description.SetMember("rank", Value(static_cast<std::uint32_t>(r + 1)));
                rankDescriptions.PushBack(description);
            }
            entry.SetMember("uniqueID", Value(static_cast<std::uint32_t>(index)));
            entry.SetMember("perkID", Value(perks[index][rank]->GetFormID()));
            entry.SetMember("basePerkID", Value(perks[index][0]->GetFormID()));
            entry.SetMember("perkName", Value(names[index].c_str()));
            entry.SetMember("clipName", Value(card.clip));
            entry.SetMember("rankDescriptions", rankDescriptions);
            entry.SetMember("currentRank", Value(static_cast<std::uint32_t>(rank)));
            entry.SetMember("totalRanks", Value(4U));
            entry.SetMember("atMaxRank", Value(rank == 3));
            entry.SetMember("upgradeCost", Value(rank < 3 ? kUpgradeCosts[rank] : 0U));
            entry.SetMember("specialIndex", Value(0U));
            // Older bridges always report a human player, so they would refuse to slot ghoul cards.
            entry.SetMember("playerRaceRestriction", Value(static_cast<std::uint32_t>(
                raceAwareBridge || card.race == Race::Human ? card.race : Race::Any)));
            entry.SetMember("locked", Value(!Ready(index)));
            entry.SetMember("available", Value(Ready(index)));
            entry.SetMember("equipped", Value(snapshot.Equipped(index)));
            const auto flavor = !RaceEligible(index, ghoul::IsGhoul()) ?
                (card.race == Race::Ghoul ? i18n::Text("Ghoul characters only.") : i18n::Text("Human characters only.")) :
                Ready(index) ? std::string{} : i18n::Text("This perk requires updated conversion data.");
            entry.SetMember("flavorText", Value(flavor.c_str()));
            const auto position = std::find(snapshot.slots.begin(), snapshot.slots.end(), index + 1);
            entry.SetMember("equipIndex", Value(position == snapshot.slots.end() ? 0U :
                static_cast<std::uint32_t>(position - snapshot.slots.begin() + 1)));
            cards.PushBack(entry);
        }
        data.SetMember("perksArray", cards);
        Value args[]{data, Value(scaleformmenu::GamepadInUse())};
        if (!menuObj.Invoke("B21SetData", nullptr, args, 2))
            spdlog::error("legendary perks: menu bridge B21SetData is unavailable");
    }

    scaleformmenu::PromptButtons promptButtons;
};

class Hotkey : public RE::BSInputEventUser {
public:
    bool ShouldHandleEvent(const RE::InputEvent* event) override
    {
        return loaded && event && event->eventType == RE::INPUT_EVENT_TYPE::kButton &&
            event->device != RE::INPUT_DEVICE::kNone;
    }

    void OnButtonEvent(const RE::ButtonEvent* event) override
    {
        if (!event) return;
        const bool keyboard = hotkeys::Is(*event, "LegendaryPerks") && event->QJustPressed();
        const bool gamepad = hotkeys::Is(*event, "LegendaryPerksPad") && event->QReleased(1.0f);
        // A Fusion UI window over the chart (Fusion HUD's own chart) disables what it takes; its hint opens the menu then.
        if ((!keyboard && !gamepad) || event->disabled) return;
        OpenFromPerkChart(keyboard ? "keyboard" : "controller");
    }
};

class LevelWatch : public RE::BSTEventSink<RE::LevelIncrease::Event> {
public:
    RE::BSEventNotifyControl ProcessEvent(const RE::LevelIncrease::Event& event,
        RE::BSTEventSource<RE::LevelIncrease::Event>*) override
    {
        if (loaded && event.newLevel <= 65535) {
            std::lock_guard lock(stateMutex);
            const auto coinsBefore = state.coins;
            if (state.ObserveLevel(event.newLevel)) refresh = true;
            currency::PerkCoinsChanged(coinsBefore, state.coins);
        }
        return RE::BSEventNotifyControl::kContinue;
    }
};

class CombatWatch : public RE::BSTEventSink<RE::TESHitEvent> {
public:
    RE::BSEventNotifyControl ProcessEvent(const RE::TESHitEvent& event,
        RE::BSTEventSource<RE::TESHitEvent>*) override
    {
        if (loaded && event.usesHitData && event.target.get() == RE::PlayerCharacter::GetSingleton() &&
            event.hitData.flags.all(RE::HitData::Flag::kBlocked, RE::HitData::Flag::kMeleeAttack)) {
            std::lock_guard lock(stateMutex);
            if (const auto rank = state.Rank("Retribution")) {
                if (state.retributionRemaining <= 0) perkvaultboy::Show("LGNRetribution");
                state.retributionRemaining = 15;
                state.retributionRank = rank;
            }
        }
        return RE::BSEventNotifyControl::kContinue;
    }
};

class CraftWatch : public RE::BSTEventSink<RE::ItemCrafted::Event> {
public:
    RE::BSEventNotifyControl ProcessEvent(const RE::ItemCrafted::Event& event,
        RE::BSTEventSource<RE::ItemCrafted::Event>*) override
    {
        if (!loaded || !event.recipe || !event.recipe->createdItem) return RE::BSEventNotifyControl::kContinue;
        auto* ammo = event.recipe->createdItem->As<RE::TESAmmo>();
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!ammo || !player) return RE::BSEventNotifyControl::kContinue;
        std::uint8_t rank;
        {
            std::lock_guard lock(stateMutex);
            rank = state.Rank("AmmoFactory");
        }
        if (rank && Ready(0)) {
            const auto count = static_cast<std::int32_t>(std::floor(event.recipe->data.numConstructed * (magnitudes[0][rank - 1] - 1)));
            if (count > 0) player->AddObjectToContainer(ammo, {}, count, nullptr, RE::ITEM_REMOVE_REASON::kNone);
        }
        return RE::BSEventNotifyControl::kContinue;
    }
};

using GetValueFn = float (*)(const RE::ActorValueOwner*, const RE::ActorValueInfo&);
using ModifyValueFn = void (*)(RE::ActorValueOwner*, RE::ACTOR_VALUE_MODIFIER, const RE::ActorValueInfo&, float);
GetValueFn originalGetValue{};
GetValueFn originalGetPermanentValue{};
ModifyValueFn originalModifyValue{};

float VatsMultiplier(const RE::ActorValueOwner* owner, const RE::ActorValueInfo& value)
{
    if (!loaded || owner != static_cast<RE::ActorValueOwner*>(RE::PlayerCharacter::GetSingleton()) ||
        &value != RE::ActorValue::GetSingleton()->actionPoints) return 0;
    auto* vats = RE::VATS::GetSingleton();
    auto* ui = RE::UI::GetSingleton();
    if (!realtimevats::SpendingActionPoints() && (!vats || vats->mode != RE::VATS::VATS_MODE_ENUM::kPlayback) &&
        (!ui || !menurefs::IsOpen("VATSMenu"))) return 0;
    std::lock_guard lock(stateMutex);
    const auto rank = state.Rank("BloodSacrifice");
    return rank && Ready(1) ? magnitudes[1][rank - 1] : 0;
}

float GetValue(const RE::ActorValueOwner* owner, const RE::ActorValueInfo& value)
{
    if (const auto multiplier = VatsMultiplier(owner, value))
        return originalGetValue(owner, *RE::ActorValue::GetSingleton()->health) / multiplier;
    return originalGetValue(owner, value);
}

float GetPermanentValue(const RE::ActorValueOwner* owner, const RE::ActorValueInfo& value)
{
    if (const auto multiplier = VatsMultiplier(owner, value))
        return originalGetPermanentValue(owner, *RE::ActorValue::GetSingleton()->health) / multiplier;
    return originalGetPermanentValue(owner, value);
}

void ModifyValue(RE::ActorValueOwner* owner, RE::ACTOR_VALUE_MODIFIER modifier, const RE::ActorValueInfo& value, float delta)
{
    if (modifier == RE::ACTOR_VALUE_MODIFIER::kDamage && delta < 0) {
        if (const auto multiplier = VatsMultiplier(owner, value)) {
            originalModifyValue(owner, modifier, *RE::ActorValue::GetSingleton()->health, delta * multiplier);
            // Once per VATS sequence, not once per shot.
            perkvaultboy::Show("LGNBloodSacrifice", 30);
            return;
        }
    }
    if (owner == RE::PlayerCharacter::GetSingleton() && modifier == RE::ACTOR_VALUE_MODIFIER::kDamage)
        delta = perkextras::ModifyDrain(value, delta);
    originalModifyValue(owner, modifier, value, delta);
}

// Reconcile's inputs besides the state: race and power armor (read every frame), the rest changes at load or install,
// which the one-second pass covers.
struct ReconcileInputs {
    decltype(State{}.Encode()) encoded{};
    bool ghoul{}, powerArmor{};
    bool operator==(const ReconcileInputs&) const = default;
};

void ReconcileWhenChanged(const State& snapshot, float delta)
{
    static ReconcileInputs last;
    static float sinceReconcile = 1;
    sinceReconcile += delta;
    const ReconcileInputs now{snapshot.Encode(), ghoul::IsGhoul(), RE::PowerArmor::PlayerInPowerArmor()};
    if (sinceReconcile < 1 && now == last) return;
    sinceReconcile = 0;
    last = now;
    Reconcile(snapshot);
}

void Update(RE::PlayerCharacter* player, float delta)
{
    auto* ui = RE::UI::GetSingleton();
    auto* main = RE::Main::GetSingleton();
    if (!std::isfinite(delta) || delta <= 0 || delta > 1 || player->IsDead(false) ||
        (ui && (ui->menuMode || ui->itemMenuMode.load_unchecked())) ||
        (main && (!main->gameActive || main->freezeTime))) return;
    perkpassives::Update(player, delta);
    itemeffects::Update(*player, delta);
    perkextras::Update(player, delta);
    perkcombat::Update(delta, true);
    perkutility::Update(player, delta);
    perkghoul::Update(player, delta);
    perkprocs::Update(delta, true);
    perkdefense::Update(player, delta);
    if (!loaded) return;
    State snapshot;
    float restore = 0;
    {
        std::lock_guard lock(stateMutex);
        if (!state.Rank("Retribution")) state.retributionRemaining = 0;
        restore = std::min(delta, state.retributionRemaining) * state.retributionRank;
        state.retributionRemaining = std::max(0.0f, state.retributionRemaining - delta);
        snapshot = state;
    }
    ReconcileWhenChanged(snapshot, delta);
    abilities::Update(player, delta);
    if (restore > 0) {
        auto* values = RE::ActorValue::GetSingleton();
        player->RestoreActorValue(*values->health, restore);
        player->RestoreActorValue(*values->actionPoints, restore);
    }
}

void Save(const F4SE::SerializationInterface* serial)
{
    perkcards::Save(serial);
    perkpassives::Save(serial);
    perkloot::Save(serial);
    perkutility::Save(serial);
    perksupport::Save(serial);
    perkghoul::Save(serial);
    perkprocs::Save(serial);
    perksavior::Save(serial);
    perkextras::Save(serial);
    itemeffects::Save(serial);
    abilities::Save(serial);
    std::lock_guard lock(stateMutex);
    for (const auto& record : savedRecords) {
        if (record.type == nukes::kSaveTag) continue;
        if (record.type == playermutations::kSaveTag) continue;
        if (record.type == scouts::kSaveTag && record.version == 1) continue;
        if (record.type == kRetiredNewItemsTag) continue;
        if (record.type == kRetiredChallengesTag) continue;
        if (record.type == kRetiredEnemyConditionTag || record.type == vendorextras::kRetiredRestockTag) continue;
        if (record.type == legendarycrafting::LooseModPool::kSaveTag) continue;
        if (record.type == kRetiredLootHistoryTag) continue;
        if (record.type == survivaltent::kSaveTag) continue;
        if (record.type == infestations::kSaveTag) continue;
        if (record.type == pets::kSaveTag) continue;
        if (record.type == b21tfa::roaming::kSaveTag) continue;
        if (record.type == b21tfa::leveled::save::kDisabledTag) continue;
        if (record.type == b21tfa::leveled::save::kRollsTag) continue;
        if (record.type == itemlocks::kSaveTag && record.version == 1) continue;
        if (record.type == campdispensers::kSaveTag) continue;
        if (record.type == kRetiredFoodSpoilageTag) continue;
        if (record.type == b21tfa::diseases::kSaveTag) continue;
        if (record.type == abilities::kSaveTag) continue;
        if (record.type == perkpassives::kSaveTag) continue;
        if (record.type == perkutility::kSaveTag) continue;
        if (record.type == perksupport::kSaveTag) continue;
        if (record.type == perkghoul::kSaveTag) continue;
        if (record.type == perkprocs::kSaveTag) continue;
        if (record.type == perksavior::kSaveTag) continue;
        if (record.type == perkextras::kSaveTag || record.type == itemeffects::kSaveTag) continue;
        if (record.type == teamperks::kSaveTag || record.type == teamsupport::kSaveTag) continue;
        if (validSave && record.type == kSaveTag) continue;
        if (!serial->OpenRecord(record.type, record.version) ||
            !serial->WriteRecordData(record.bytes.data(), static_cast<std::uint32_t>(record.bytes.size())))
            spdlog::error("legendary perks: could not preserve existing co-save record");
    }
    if (validSave) {
        const auto bytes = state.Encode();
        if (!serial->OpenRecord(kSaveTag, kSaveVersion) || !serial->WriteRecordData(bytes.data(), static_cast<std::uint32_t>(bytes.size())))
            spdlog::error("legendary perks: failed to save progression");
    }
    nukes::Save(serial);
    playermutations::Save(serial);
    ghoul::Save(serial);
    hardcore::Save(serial);
    teamperks::Save(serial);
    teamsupport::Save(serial);
    scouts::Save(serial);
    survivaltent::Save(serial);
    infestations::Save(serial);
    pets::Save(serial);
    companionprogression::Save(serial);
    b21tfa::roaming::Save(serial);
    b21tfa::leveled::Save(serial);
    b21tfa::encounters::Save(serial);
    campdispensers::Save(serial);
    b21tfa::diseases::Save(serial);
    campbuild::campwallpaper::Save(serial);
    legendarycrafting::LooseModPool::Save(serial);
}

void Revert(const F4SE::SerializationInterface*)
{
    combatperks::Revert();
    abilities::Revert();
    perkcards::Revert();
    perkweights::BeforeLoad();
    perkpassives::Revert();
    perkcombat::BeforeLoad();
    perkcrafting::BeforeLoad();
    perkloot::Revert();
    perkutility::Revert();
    perksupport::Revert();
    perkghoul::Revert();
    perkprocs::Revert();
    perkdefense::BeforeLoad();
    perksavior::Revert();
    perkextras::Revert();
    itemeffects::Revert();
    nukes::Revert();
    playermutations::Revert();
    ghoul::Revert();
    hardcore::Revert();
    teamperks::Revert();
    teamsupport::Revert();
    scouts::Revert();
    survivaltent::Revert();
    infestations::Revert();
    pets::Revert();
    companionprogression::Revert();
    b21tfa::roaming::Revert();
    b21tfa::leveled::Revert();
    b21tfa::encounters::Revert();
    itemlocks::Revert();
    campdispensers::Revert();
    b21tfa::diseases::Revert();
    campbuild::campwallpaper::Revert();
    vendorextras::Revert();
    legendarycrafting::LooseModPool::Revert();
    BeforeLoad();
    std::lock_guard lock(stateMutex);
    state = {};
    savedRecords.clear();
    validSave = true;
}

void Load(const F4SE::SerializationInterface* serial)
{
    Revert(serial);
    std::uint32_t type, version, length;
    bool found = false;
    while (serial->GetNextRecordInfo(type, version, length)) {
        if (perkcards::LoadRecord(serial, type, version, length)) continue;
        if (perkpassives::LoadRecord(serial, type, version, length)) continue;
        if (perkloot::LoadRecord(serial, type, version, length)) continue;
        if (perkutility::LoadRecord(serial, type, version, length)) continue;
        if (perksupport::LoadRecord(serial, type, version, length)) continue;
        if (perkghoul::LoadRecord(serial, type, version, length)) continue;
        if (perkprocs::LoadRecord(serial, type, version, length)) continue;
        if (perksavior::LoadRecord(serial, type, version, length)) continue;
        if (perkextras::LoadRecord(serial, type, version, length)) continue;
        if (itemeffects::LoadRecord(serial, type, version, length)) continue;
        if (type == kRetiredChallengesTag) continue;
        if (nukes::LoadRecord(serial, type, version, length)) continue;
        if (playermutations::LoadRecord(serial, type, version, length)) continue;
        if (ghoul::LoadRecord(serial, type, version, length)) continue;
        if (hardcore::LoadRecord(serial, type, version, length)) continue;
        if (teamperks::LoadRecord(serial, type, version, length)) continue;
        if (teamsupport::LoadRecord(serial, type, version, length)) continue;
        if (scouts::LoadRecord(serial, type, version, length)) continue;
        if (type == kRetiredNewItemsTag) continue;
        if (survivaltent::LoadRecord(serial, type, version, length)) continue;
        // Death and respawn moved to B21_Respawn; its saves start fresh there.
        if (type == kRetiredRespawnTag) continue;
        if (infestations::LoadRecord(serial, type, version, length)) continue;
        if (pets::LoadRecord(serial, type, version, length)) continue;
        if (companionprogression::LoadRecord(serial, type, version, length)) continue;
        if (b21tfa::roaming::LoadRecord(serial, type, version, length)) continue;
        if (b21tfa::leveled::LoadRecord(serial, type, version, length)) continue;
        if (b21tfa::encounters::LoadRecord(serial, type, version, length)) continue;
        if (itemlocks::LoadRecord(serial, type, version, length)) continue;
        if (campdispensers::LoadRecord(serial, type, version, length)) continue;
        if (type == kRetiredFoodSpoilageTag) continue;
        if (b21tfa::diseases::LoadRecord(serial, type, version, length)) continue;
        if (type == kRetiredBuildHistoryTag || type == kRetiredBlueprintsTag) continue;
        if (campbuild::campwallpaper::LoadRecord(serial, type, version, length)) continue;
        if (abilities::LoadRecord(serial, type, version, length)) continue;
        // Enemy condition moved to B21_CND's own co-save (fresh there); drop Tales' old records.
        if (type == kRetiredEnemyConditionTag || vendorextras::LoadRecord(serial, type, version, length)) continue;
        if (type == kRetiredLootHistoryTag || legendarycrafting::LooseModPool::LoadRecord(serial, type, version, length)) continue;
        SavedRecord record{type, version, std::vector<std::uint8_t>(length)};
        const auto read = serial->ReadRecordData(record.bytes.data(), length);
        const auto decoded = State::Decode(record.bytes, version);
        std::lock_guard lock(stateMutex);
        savedRecords.push_back(std::move(record));
        if (type != kSaveTag) continue;
        if (found || version < 1 || version > kSaveVersion || read != length || !decoded) {
            spdlog::error("legendary perks: unsupported or invalid progression record");
            validSave = false;
            continue;
        }
        found = true;
        state = *decoded;
        if (version == 1) state.UpgradeFromVersion1();
    }
}

}

bool Register()
{
    auto* serial = F4SE::GetSerializationInterface();
    if (!serial || !F4SE::GetTaskInterface()) return false;
    serial->SetUniqueID(kSaveTag);
    serial->SetSaveCallback(Save);
    serial->SetLoadCallback(Load);
    serial->SetRevertCallback(Revert);
    registered = true;
    return true;
}

void Install()
{
    if (installed || !registered) return;
    static Hotkey hotkey;
    static LevelWatch levelWatch;
    static CombatWatch combatWatch;
    static CraftWatch craftWatch;
    auto* data = RE::TESDataHandler::GetSingleton();
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!data || !player || !RE::UI::GetSingleton() || !RE::MenuControls::GetSingleton()) return;
    Bindings bindings;
    try {
        const auto documents = catalog::KnownDocuments("LegendaryPerks", 1);
        if (documents.empty()) {
            spdlog::warn("legendary perks: no F4SE/Plugins/B21_TalesFromAppalachia/LegendaryPerks document for the active plugins; install the generated bindings");
            return;
        }
        bindings = ReadBindings(documents);
    } catch (const std::exception& error) {
        spdlog::error("legendary perks: cannot read runtime bindings: {}", error.what());
        return;
    }
    std::size_t resolvedPerks = 0;
    for (std::size_t card = 0; card < kCardCount; ++card) {
        for (std::size_t rank = 0; rank < 4; ++rank) {
            const auto& perkKey = bindings.perks[card][rank];
            auto* form = perkKey.id ? b21tfa::forms::LookupForm(perkKey.id, perkKey.plugin) : nullptr;
            perks[card][rank] = form ? form->As<RE::BGSPerk>() : nullptr;
            if (auto* perk = perks[card][rank]) {
                ++resolvedPerks;
                RE::BSString description;
                perk->GetDescription(description, perk);
                descriptions[card][rank] = ResolvePerkDescriptionGlobals(description.c_str(), perkKey.plugin);
                if (rank == 0) names[card] = perk->fullName.c_str();
            }
            const auto& valueKey = bindings.values[card][rank];
            auto* valueForm = valueKey.id ? b21tfa::forms::LookupForm(valueKey.id, valueKey.plugin) : nullptr;
            if (auto* value = valueForm ? valueForm->As<RE::TESGlobal>() : nullptr) magnitudes[card][rank] = value->value;
        }
    }
    spdlog::info("legendary perks: resolved {}/{} perks", resolvedPerks, kCardCount * 4);
    if (!perks[0][0]) {
        spdlog::warn("legendary perks: Ammo Factory {:06X}:{} did not resolve; bindings and converted plugin must match",
            bindings.perks[0][0].id, bindings.perks[0][0].plugin);
        return;
    }
    infiltrator::Install();
    abilities::Install();
    RE::UI::GetSingleton()->RegisterMenu(kMenuName, Menu::Create);
    fusionframework::input::Register(&hotkey);
    RE::LevelIncrease::GetEventSource()->RegisterSink(&levelWatch);
    RE::TESHitEvent::GetEventSource()->RegisterSink(&combatWatch);
    RE::ItemCrafted::RegisterSink(&craftWatch);
    fusionframework::player::OnUpdate(330, &Update);
    auto* owner = static_cast<RE::ActorValueOwner*>(player);
    REL::Relocation<std::uintptr_t> valueTable{*reinterpret_cast<std::uintptr_t*>(owner)};
    originalGetValue = reinterpret_cast<GetValueFn>(valueTable.write_vfunc(1, &GetValue));
    originalGetPermanentValue = reinterpret_cast<GetValueFn>(valueTable.write_vfunc(2, &GetPermanentValue));
    originalModifyValue = reinterpret_cast<ModifyValueFn>(valueTable.write_vfunc(6, &ModifyValue));
    valueHooksInstalled = true;
    installed = true;
    std::size_t count = 0;
    for (std::size_t card = 0; card < kCardCount; ++card) if (Ready(card)) ++count;
    spdlog::info("legendary perks: {} of {} gameplay adapters available", count, kCardCount);
}

void BeforeLoad()
{
    loaded = false;
    ++generation;
    abilities::BeforeLoad();
    infiltrator::SetRank(0);
    for (auto& rank : publishedRanks) rank = 0;
    if (installed) Close();
}

bool Available() { return loaded; }

void OpenFromPerkChart(const char* via)
{
    // The perk cards open it from their own LEGENDARY PERKS button.
    if (!loaded || menurefs::IsOpen(kMenuName) || menurefs::IsOpen("B21PerkCardsMenu") || menurefs::IsOpen("Console") ||
        !menurefs::IsOpen("LevelUpMenu"))
        return;
    spdlog::info("legendary perks: open requested via {}", via);
    if (auto* queue = RE::UIMessageQueue::GetSingleton()) queue->AddMessage(kMenuName, RE::UI_MESSAGE_TYPE::kShow);
}

void RefreshGhoulEligibility()
{
    if (!installed || !loaded || !validSave) return;
    State snapshot;
    {
        std::lock_guard lock(stateMutex);
        state.PruneForGhoul(ghoul::IsGhoul());
        snapshot = state;
    }
    Reconcile(snapshot);
    refresh = true;
}

void OnGameLoaded()
{
    Install();
    if (!installed) return;
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player) return;
    State snapshot;
    {
        std::lock_guard lock(stateMutex);
        if (!validSave) return;
        state.ObserveLevel(static_cast<std::uint32_t>(player->GetLevel()));
        snapshot = state;
    }
    for (const auto& ranks : perks) for (auto* perk : ranks) if (perk) player->RemovePerk(perk);
    applied.fill(0);
    for (auto& rank : publishedRanks) rank = 0;
    Reconcile(snapshot);
    refresh = true;
    loaded = true;
    abilities::OnGameLoaded();
}

std::uint8_t AppliedRank(std::string_view key)
{
    for (std::size_t card = 0; card < kCardCount; ++card)
        if (key == kCards[card].key) return publishedRanks[card];
    return 0;
}

std::uint32_t PerkCoins()
{
    std::lock_guard lock(stateMutex);
    return state.coins;
}

std::array<std::uint8_t, 7> SpecialBonuses()
{
    std::lock_guard lock(stateMutex);
    std::array<std::uint8_t, 7> result{};
    if (!loaded || !validSave) return result;
    constexpr std::array<std::size_t, 7> cards{17, 16, 13, 12, 14, 11, 15};
    constexpr std::array<std::uint8_t, 4> points{1, 2, 3, 5};
    for (std::size_t stat = 0; stat < cards.size(); ++stat)
        if (state.Equipped(cards[stat]) && Ready(cards[stat])) result[stat] = points[state.ranks[cards[stat]]];
    return result;
}

bool CreditPerkCoins(std::uint32_t count)
{
    std::lock_guard lock(stateMutex);
    const auto before = state.coins;
    if (!loaded || !validSave || !state.Credit(count)) return false;
    refresh = true;
    currency::PerkCoinsChanged(before, state.coins);
    return true;
}

}
