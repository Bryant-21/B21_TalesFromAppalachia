#include "pch.h"
#include "HudProvider/Adapters.h"
#include "CurrencyNotifications.h"
#include "EquipmentBonuses.h"
#include "LegendaryBox.h"
#include "PerkWeight.h"
#include "fusionhud/Provider.h"

#include <string>

// Tales' FO76 facts on Fusion HUD's item lists: currency icons, perk-adjusted weights,
// the unique gem (B21_Legendary claims the stars), condition on quick loot and the world-item hover card, and the legendary box's smaller preview. Fusion HUD draws every other item's
// own icon and owns the locks.
namespace b21tfa::fusionhudprovider {
namespace {
// Handed to Fusion HUD; alive until the next itemRow call (main thread only).
std::string iconKey;

RE::TESBoundObject* ObjectOf(const FUSIONHUD_ItemSubject* subject)
{
    return subject && subject->object ? static_cast<RE::TESBoundObject*>(const_cast<void*>(subject->object)) : nullptr;
}

RE::TESObjectREFR* Ref(const void* ref) { return static_cast<RE::TESObjectREFR*>(const_cast<void*>(ref)); }

// Calls `use(item, stack)` for the subject's stack in its owner's inventory, under the inventory's lock.
template <class Use>
void WithStack(const FUSIONHUD_ItemSubject& subject, RE::TESBoundObject* object, Use&& use)
{
    auto* owner = Ref(subject.owner);
    auto* list = owner ? owner->inventoryList : nullptr;
    if (!list) return;
    const RE::BSAutoReadLock lock{list->rwLock};
    for (const auto& item : list->data) {
        if (item.object != object) continue;
        const auto* stack = item.stackData.get();
        for (auto index = subject.stackIndex; stack && index; --index) stack = stack->nextStack.get();
        if (stack) use(item, *stack);
        return;
    }
}
}

void ItemRow(const FUSIONHUD_ItemSubject* subject, FUSIONHUD_ItemRow* out)
{
    auto* object = ObjectOf(subject);
    if (!object) return;
    auto* extra = static_cast<RE::ExtraDataList*>(const_cast<void*>(subject->extra));
    WithStack(*subject, object, [&](const RE::BGSInventoryItem& item, const RE::BGSInventoryItem::Stack&) {
        const auto base = RE::TESWeightForm::GetFormWeight(object, item.GetInstanceData(subject->stackIndex));
        fusionhud::Claim(out, FUSIONHUD_ITEM_WEIGHT, &FUSIONHUD_ItemRow::weight,
                         perkweights::AdjustDisplayWeight(item, subject->stackIndex, base));
    });
    iconKey = currency::IconKey(object);
    if (!iconKey.empty()) {
        out->icon = iconKey.c_str();
        out->set |= FUSIONHUD_ITEM_ICON;
    }
    // FO76 shows a legendary box smaller than the item it holds.
    const auto tier = legendarybox::Tier(object);
    if (tier > 0) fusionhud::Claim(out, FUSIONHUD_ITEM_PREVIEW_SIZE, &FUSIONHUD_ItemRow::previewSize, 0.16F);
    if (equipmentbonuses::HasUnique(*object, extra)) fusionhud::Claim(out, FUSIONHUD_ITEM_UNIQUE, &FUSIONHUD_ItemRow::unique, 1);
}
}
