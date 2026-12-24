#include "pch.h"
#include "RewardPresentation.h"
#include "GameIDs.h"
#include "HudRules.h"
#include "HudProvider/Provider.h"
#include "fusionui/screens/Style.h"
#include "ScaleformTranslations.h"
#include "LeveledLists.h"
#include "PipboyQuestCategories.h"
#include <RE/B/BSScript_Internal_Stack.h>
#include <RE/B/BSScript_StackFrame.h>
#include "fusionframework/Hooks.h"
#include <algorithm>
#include <atomic>
#include <deque>
#include <mutex>
#include <map>
#include <cstring>

namespace b21tfa::rewards {
namespace {
using Notify = RE::BSEventNotifyControl (*)(void*, const RE::HUDNotificationEvent&, RE::BSTEventSource<RE::HUDNotificationEvent>*);
using AddItem = void (*)(RE::TESObjectREFR*, RE::TESForm*, std::uint32_t, bool, std::uint32_t, RE::BSScript::IVirtualMachine*);
Notify originalNotify{};
AddItem originalAdd{};
std::atomic_bool questEnabled{true}, startEnabled{true}, locationEnabled{true}, ready{};
std::recursive_mutex mutex;
std::uint32_t sequence{};
std::uint32_t generation{};
// A quest's grants, one item per row. Fusion HUD itself announces picked-up and granted items.
struct Reward {
    std::uint32_t id{};
    std::vector<std::string> rows;
};
// kind: "quest" (completed/failed), "active" (started) or "location" (discovered). stock is the prefix FO4
// writes beside the title in QuestUpdates_mc, so the movie can tell a quest's start from its completion.
struct Notice { std::string kind, title, header, stock, swf; std::uint32_t token{}; };
std::deque<Reward> queue;
std::deque<Notice> notices;
using Counts = std::map<std::pair<std::uint32_t, std::string>, std::int64_t>;
Counts receipts;
std::chrono::steady_clock::time_point receiptTime;
// The banner on screen: a notice (by token) or the queue's front item (by id), and how long it has shown.
struct Showing {
    bool notice{};
    std::uint32_t token{};
    float age{};
};
std::optional<Showing> showing;

bool RewardCaller(std::string_view script, std::string_view function)
{
    const auto same = [](std::string_view left, std::string_view right) {
        return left.size() == right.size() && _strnicmp(left.data(), right.data(), left.size()) == 0;
    };
    return (same(script, "B21:QuestRewards") && same(function, "GrantRewardsForStage")) ||
        (same(script, "B21:B21_TFA_BountyDesk") && same(function, "Reward")) ||
        (same(script, "B21:B21_TFA_DailyOps") && (same(function, "Settle") || same(function, "RewardVernonDodge")));
}

bool RewardStack(RE::BSScript::IVirtualMachine* vm, std::uint32_t id)
{
    RE::BSTSmartPointer<RE::BSScript::Stack> stack;
    if (!vm || !static_cast<RE::BSScript::Internal::VirtualMachine*>(vm)->GetStackByID(id, stack) || !stack) return false;
    for (auto* frame = stack->top; frame; frame = frame->previousFrame) {
        const auto& function = frame->owningFunction;
        if (function && RewardCaller(function->GetObjectTypeName().c_str(), function->GetName().c_str())) return true;
    }
    return false;
}

Counts InventoryCounts(const RE::TESObjectREFR& player)
{
    Counts result;
    if (auto* inventory = player.inventoryList) {
        RE::BSAutoReadLock lock{inventory->rwLock};
        for (const auto& item : inventory->data) {
            if (!item.object) continue;
            for (auto* stack = item.stackData.get(); stack; stack = stack->nextStack.get()) {
                const auto* name = item.GetDisplayFullName(stack->extra.get());
                if (name && *name) result[{item.object->formID, name}] += stack->count;
            }
        }
    }
    return result;
}

void CollectReceipts(const Counts& before, const Counts& after)
{
    for (const auto& [key, count] : after) {
        const auto previous = before.find(key);
        const auto increase = count - (previous == before.end() ? 0 : previous->second);
        if (increase > 0) receipts[key] += increase;
    }
}

void AddQuestItem(RE::TESObjectREFR* owner, RE::TESForm* form, std::uint32_t count, bool silent,
                  std::uint32_t stackID, RE::BSScript::IVirtualMachine* vm)
{
    const bool capture = ready && questEnabled && owner && owner == RE::PlayerCharacter::GetSingleton() && RewardStack(vm, stackID);
    const auto before = capture ? InventoryCounts(*owner) : Counts{};
    {
        // AddNonRefItem rolls a leveled form for its owner.
        const leveled::ScopedSubject subject{{owner, nullptr}};
        originalAdd(owner, form, count, silent, stackID, vm);
    }
    if (capture) {
        const auto after = InventoryCounts(*owner);
        std::scoped_lock lock(mutex);
        CollectReceipts(before, after);
        receiptTime = std::chrono::steady_clock::now();
    }
}

std::string GameSetting(const char* name)
{
    auto* settings = RE::GameSettingCollection::GetSingleton();
    const auto* setting = settings ? settings->GetSetting(name) : nullptr;
    return setting && setting->GetType() == RE::Setting::SETTING_TYPE::kString ? std::string(setting->GetString()) : std::string{};
}

RE::BSEventNotifyControl OnNotification(void* self, const RE::HUDNotificationEvent& event,
    RE::BSTEventSource<RE::HUDNotificationEvent>* source)
{
    const auto result = originalNotify(self, event, source);
    if (!ready || event.suppressNotification) return result;
    // FO4's HUDCRC32::HDT_* types. HUDNotificationsModel shows quest and discovery events in QuestUpdates_mc
    // as "<GMST prefix> <title>"; quest ones also load the quest's SWF into QuestVaultBoy_mc.
    const char* type = event.messageType.c_str();
    const auto is = [&](const char* name) { return type && _stricmp(type, name) == 0; };
    Notice row;
    row.title = event.messageTitle.c_str();
    if (is("HDT_LOCATION_DISCOVERED")) {
        if (!locationEnabled) return result;
        row.kind = "location";
        row.stock = GameSetting("sDiscoveredText");
    } else if (!event.quest) {
        return result;
    } else if (is("HDT_QUEST_ADDED")) {
        if (!startEnabled) return result;
        row.kind = "active";
        row.stock = GameSetting("sHUDStarted");
    } else if (is("HDT_QUEST_COMPLETED") || is("HDT_QUEST_FAILED")) {
        if (!questEnabled) return result;
        const bool failed = is("HDT_QUEST_FAILED");
        const auto categories = pipboyquests::Snapshot();
        const bool isEvent = std::ranges::any_of(categories, [&](const auto& category) {
            return category.first == event.quest->formID && category.second == 4;
        });
        row.kind = "quest";
        row.header = std::string(isEvent ? "$EVENT" : "$QUEST") + (failed ? "FAILED" : "COMPLETED");
        row.stock = GameSetting(failed ? "sHUDFailed" : "sHUDCompleted");
    } else {
        return result;
    }
    if (event.quest) {
        if (row.title.empty()) row.title = event.quest->fullName.c_str();
        row.swf = event.quest->swfFile.c_str();
    }
    if (row.title.empty()) return result;
    std::scoped_lock lock(mutex);
    row.token = ++sequence;
    std::erase_if(notices, [&](const auto& value) { return value.title == row.title && value.kind == row.kind; });
    notices.push_back(std::move(row));
    if (notices.size() > 64) notices.pop_front();
    return result;
}

}

void Install()
{
    if (originalNotify) return;
    using fusionframework::hooks::Hook;
    REL::Relocation<std::uintptr_t> table{RE::VTABLE::HUDNotificationsModel[1]};
    originalNotify = reinterpret_cast<Notify>(table.write_vfunc(1, &OnNotification));
    if (fusionframework::hooks::Install(
            Hook{ids::QuestNotifications::AddNonRefItem, reinterpret_cast<void*>(&AddQuestItem), reinterpret_cast<void**>(&originalAdd)},
            "reward HUD"))
        spdlog::info("reward HUD: quest item receipts installed");
    else spdlog::error("reward HUD: quest item receipt hook unavailable; grants remain unchanged");
    spdlog::info("reward HUD: quest announcement bridge installed");
}

void Configure(bool quests, bool starts, bool locations)
{
    std::scoped_lock lock(mutex);
    if (questEnabled && !quests) queue.clear();
    questEnabled = quests;
    startEnabled = starts;
    locationEnabled = locations;
    if (!quests) receipts.clear();
    std::erase_if(notices, [&](const auto& notice) {
        return notice.kind == "quest" ? !quests : notice.kind == "active" ? !starts : !locations;
    });
}
bool Enabled() { return questEnabled || startEnabled || locationEnabled; }
void SetReady(bool value)
{
    std::scoped_lock lock(mutex);
    if (ready.exchange(value) && !value) { queue.clear(); ++generation; }
}
void Clear()
{
    std::scoped_lock lock(mutex);
    ready = false;
    queue.clear();
    notices.clear();
    showing.reset();
    receipts.clear();
    ++generation;
}

std::optional<Banner> AdvanceHUD(float delta, bool gameplay)
{
    namespace hud = fusionui::screens::hud;
    std::scoped_lock lock(mutex);
    if (!receipts.empty() && std::chrono::steady_clock::now() - receiptTime >= std::chrono::milliseconds(250)) {
        std::vector<std::string> rows;
        for (const auto& [key, count] : receipts)
            rows.push_back(key.second + (count > 1 ? " (" + std::to_string(count) + ")" : ""));
        ItemListReward(rows);
        receipts.clear();
    }
    // One banner at a time: quest and location notices first, then a quest's grants.
    if (!showing) {
        if (!notices.empty()) showing = Showing{true, notices.front().token};
        else if (!queue.empty()) showing = Showing{false, queue.front().id};
        else return std::nullopt;
    }
    const auto notice = std::ranges::find_if(notices, [](const auto& row) { return showing->notice && row.token == showing->token; });
    const bool item = !showing->notice && !queue.empty() && queue.front().id == showing->token;
    if (notice == notices.end() && !item) {
        showing.reset();
        return std::nullopt;
    }
    hud::Reward reward;
    if (item) {
        const auto& row = queue.front();
        // Facts only: Fusion HUD picks the banner and translates the label by its style.
        reward.kind = hud::RewardKind::Rewards;
        reward.header = "$ITEMREWARD";
        reward.lines = row.rows;
        reward.id = row.id;
    } else {
        reward.title = notice->title;
        if (notice->kind == "active") {
            reward.kind = hud::RewardKind::QuestStarted;
            reward.header = hudrules::Label(translations::Translate("$QUESTSTARTED"), "$QUESTSTARTED", notice->stock);
        } else if (notice->kind == "location") {
            reward.kind = hud::RewardKind::Discovered;
            reward.header = hudrules::Label(translations::Translate("$Discovered"), "$Discovered", notice->stock);
        } else {
            reward.kind = notice->header.starts_with("$EVENT") ? hud::RewardKind::EventCompleted : hud::RewardKind::QuestCompleted;
            reward.header = hudrules::Label(translations::Translate(notice->header), notice->header, notice->stock);
        }
    }
    if (gameplay && std::isfinite(delta)) showing->age += std::clamp(delta, 0.0F, 0.1F);
    reward.age = showing->age;
    const Banner banner{reward, !item};
    if (showing->age > fusionhudprovider::RewardLife(reward)) {
        if (item) queue.pop_front();
        else notices.erase(notice);
        showing.reset();
    }
    return banner;
}

void ItemListReward(const std::vector<std::string>& names)
{
    if (!questEnabled || !ready || names.empty()) return;
    std::scoped_lock lock(mutex);
    for (std::size_t at = 0; at < names.size() && queue.size() < 32; at += 6) {
        Reward row;
        row.id = ++sequence;
        row.rows.assign(names.begin()+at, names.begin()+std::min(at+6,names.size()));
        queue.push_back(std::move(row));
    }
}
}
