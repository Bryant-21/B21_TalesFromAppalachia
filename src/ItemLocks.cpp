#include "pch.h"
#include "ItemLocks.h"
#include "HudProvider/Provider.h"
#include "core/ItemLockRules.h"

#include <atomic>

namespace b21tfa::itemlocks {
namespace {
using Stack = RE::BGSInventoryItem::Stack;
std::atomic_uint64_t generation{};
}

bool Locked(const RE::TESBoundObject* object, const RE::ExtraDataList* extra) { return fusionhudprovider::ItemLocked(object, extra); }

std::optional<Selection> Select(RE::TESObjectREFR& owner, RE::TESBoundObject* object, std::uint32_t index)
{
    if (!object || !owner.inventoryList) return {};
    RE::BSAutoReadLock lock{owner.inventoryList->rwLock};
    for (auto& item : owner.inventoryList->data) {
        if (item.object != object || item.IsQuestObject(index)) continue;
        auto* stack = item.stackData.get();
        for (auto i = index; stack && i; --i) stack = stack->nextStack.get();
        if (stack && stack->count) return Selection{owner.GetHandle(), object, RE::BSTSmartPointer<Stack>{stack}, stack->count, generation.load()};
    }
    return {};
}
std::optional<Selection> ExamineSelection(RE::ExamineMenu& menu, std::uint32_t index)
{
    auto owner = menu.inventorySource.get();
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (!owner || owner.get() != player) return {};
    if (menu.inspectMode) return Select(*owner, menu.GetCurrentObj(), menu.modStack);
    if (index >= menu.invInterface.stackedEntries.size()) return {};
    const auto& entry = menu.invInterface.stackedEntries[index];
    const auto* item = RE::BGSInventoryInterface::GetSingleton()->RequestInventoryItem(entry.invHandle.id);
    if (!item || entry.stackIndex.empty()) return {};
    const auto& indices = reinterpret_cast<const RE::BSTSmallArray<std::uint16_t, 4>&>(entry.stackIndex);
    return Select(*owner, item->object, indices[0]);
}
bool Current(const Selection& selected)
{
    if (selected.generation != generation.load()) return false;
    auto owner = selected.owner.get();
    if (!owner || !owner->inventoryList) return false;
    RE::BSAutoReadLock lock{owner->inventoryList->rwLock};
    for (const auto& item : owner->inventoryList->data) if (item.object == selected.object)
        for (auto* stack = item.stackData.get(); stack; stack = stack->nextStack.get())
            if (stack == selected.stack.get() && stack->count == selected.count) return true;
    return false;
}
// A save from before the locks moved: its TFLK keys join Fusion HUD's (same words as its 'ILCK').
bool LoadRecord(const F4SE::SerializationInterface* serial, std::uint32_t type, std::uint32_t version, std::uint32_t length)
{
    if (type != kSaveTag || version != 1) return false;
    if (length % 12 || length / 12 > 65535) { spdlog::error("item locks: invalid TFLK co-save record"); return true; }
    std::vector<std::uint32_t> words(length / 4);
    if (length && serial->ReadRecordData(words.data(), length) != length) return true;
    const auto decoded = fusionhud::itemlocks::Locks::Decode(words);
    if (!decoded) { spdlog::error("item locks: corrupt TFLK identities"); return true; }
    std::vector<std::uint32_t> resolved;
    for (const auto old : decoded->keys) {
        const auto owner = serial->ResolveFormID(old.owner), object = serial->ResolveFormID(old.object);
        if (owner && object) resolved.insert(resolved.end(), {*owner, *object, old.uid});
    }
    fusionhudprovider::ImportItemLocks(resolved);
    return true;
}
void Revert() { ++generation; }
}
