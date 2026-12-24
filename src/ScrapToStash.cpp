#include "pch.h"
#include "FormLookup.h"
#include "ScrapToStash.h"
#include "Stash.h"
#include "ScrapToStashRules.h"
#include "ItemLocks.h"
#include "UiText.h"

#include <RE/B/BGSComponent.h>
#include <RE/B/BGSInventoryItem.h>
#include <RE/B/BGSInventoryList.h>
#include <RE/T/TESDataHandler.h>
#include <RE/T/TESObjectMISC.h>

#include <atomic>
#include <vector>

namespace b21tfa::scraptostash {
namespace {
constexpr std::uint32_t kItemID = 0x54B4EC;  // ATX_Utility_ScrapToStash
std::atomic<RE::TESBoundObject*> item{};

struct Junk {
    RE::TESObjectMISC* misc{};
    itemlocks::Selection selected;
};

std::vector<Junk> CollectJunk(RE::TESObjectREFR& player)
{
    std::vector<Junk> junk;
    if (!player.inventoryList) return junk;
    RE::BSAutoReadLock lock{player.inventoryList->rwLock};
    for (auto& entry : player.inventoryList->data) {
        auto* misc = entry.object ? entry.object->As<RE::TESObjectMISC>() : nullptr;
        if (!misc || !misc->componentData || misc->componentData->empty() || misc->IsLooseMod()) continue;
        std::uint32_t index{};
        for (auto* stack = entry.stackData.get(); stack; stack = stack->nextStack.get(), ++index) {
            if (stack->count && !entry.IsQuestObject(index) && !itemlocks::Locked(misc, stack->extra.get()))
                junk.push_back({misc, {player.GetHandle(), misc, RE::BSTSmartPointer<RE::BGSInventoryItem::Stack>{stack},
                    stack->count, 0}});
        }
    }
    return junk;
}

void Scrap()
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* stash = stash::Home();
    if (!player || !stash) {
        spdlog::error("scrap to stash: player or stash home unavailable");
        return;
    }
    // Using the kit already consumed it; nothing is scrapped, so it goes back.
    if (stash::Full()) {
        player->AddObjectToContainer(item.load(), {}, 1, nullptr, RE::ITEM_REMOVE_REASON::kNone);
        spdlog::info("scrap to stash: stash at its weight limit; kit returned");
        RE::SendHUDMessage::ShowHUDMessage(i18n::Text("Your stash is full.").c_str(), nullptr, true, false);
        return;
    }
    const auto scrapped = ScrapJunkTo(*stash);
    RE::SendHUDMessage::ShowHUDMessage((scrapped ? i18n::Text("Your junk was scrapped and sent to your stash.") : i18n::Text("You have no junk to scrap.")).c_str(),
        nullptr, true, false);
}
}

void Consumed(const RE::TESForm* form)
{
    if (!form || form != item.load()) return;
    if (auto* tasks = F4SE::GetTaskInterface()) tasks->AddTask(Scrap);
}

std::vector<Component> JunkComponents(RE::TESObjectMISC& misc)
{
    std::vector<Component> components;
    if (!misc.componentData || misc.IsLooseMod()) return components;
    for (const auto& [form, value] : *misc.componentData) {
        auto* component = form ? form->As<RE::BGSComponent>() : nullptr;
        if (component && component->scrapItem && value.i > 0)
            components.push_back({component->scrapItem->formID, static_cast<std::int32_t>(value.i)});
    }
    return components;
}

std::int64_t ScrapJunkTo(RE::TESObjectREFR& destination)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!player || !player->inventoryList) return 0;
    Yield yield;
    std::int64_t scrapped{};
    for (const auto& junk : CollectJunk(*player)) {
        const auto components = JunkComponents(*junk.misc);
        if (components.empty()) continue;
        std::optional<std::uint32_t> selected;
        {
            RE::BSAutoReadLock lock{player->inventoryList->rwLock};
            for (auto& entry : player->inventoryList->data) {
                if (entry.object != junk.misc) continue;
                std::uint32_t index{};
                for (auto* stack = entry.stackData.get(); stack; stack = stack->nextStack.get(), ++index)
                    if (stack == junk.selected.stack.get() && stack->count == junk.selected.count &&
                        !entry.IsQuestObject(index) && !itemlocks::Locked(junk.misc, stack->extra.get())) selected = index;
            }
        }
        if (!selected || junk.selected.count > INT32_MAX) continue;
        const auto before = player->inventoryList->GetItemCount(junk.misc);
        RE::TESObjectREFR::RemoveItemData remove{junk.misc, static_cast<std::int32_t>(junk.selected.count)};
        remove.stackData.push_back(*selected);
        player->RemoveItem(remove);
        const auto after = player->inventoryList->GetItemCount(junk.misc);
        const auto removed = before > after ? std::min(before - after, junk.selected.count) : 0;
        AddYield(yield, removed, components);
        scrapped += removed;
    }
    for (const auto& [id, total] : yield)
        if (auto* scrap = RE::TESForm::GetFormByID<RE::TESBoundObject>(id); scrap && total <= INT32_MAX)
            destination.AddObjectToContainer(scrap, {}, static_cast<std::int32_t>(total), nullptr, RE::ITEM_REMOVE_REASON::kNone);
    spdlog::info("junk scrap: {} item(s), {} component type(s), destination {:08X}", scrapped, yield.size(), destination.formID);
    return scrapped;
}

void Install()
{
    auto* data = RE::TESDataHandler::GetSingleton();
    auto* form = data ? b21tfa::forms::LookupForm(kItemID, "SeventySix.esm") : nullptr;
    auto* bound = form && form->GetFormType() == RE::ENUM_FORM_ID::kALCH ? form->As<RE::TESBoundObject>() : nullptr;
    item.store(bound);
    if (bound) spdlog::info("scrap to stash: item {:08X} ready", bound->formID);
    else spdlog::warn("scrap to stash: SeventySix.esm has no aid item {:06X}; reconvert to enable it", kItemID);
}

RE::TESBoundObject* Item() { return item.load(); }
}
