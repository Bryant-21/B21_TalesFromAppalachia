#include "pch.h"
#include "MunitionsCompat.h"
#include "MunitionsCompatRules.h"
#include "FormLookup.h"
#include "fusionframework/Task.h"

#include <atomic>
#include <chrono>
#include <deque>
#include <limits>
#include <mutex>
#include <ranges>
#include <vector>

namespace b21tfa::munitions {
namespace {
std::array<Replacement<RE::TESAmmo>, kAmmoPairs.size()> replacements;
std::atomic_uint64_t generation{};
std::atomic_bool loaded{};
bool installed{};
thread_local bool normalizing{};

unsigned PatchForms()
{
    auto* data = RE::TESDataHandler::GetSingleton();
    unsigned changed{};
    for (auto* weapon : data->GetFormArray<RE::TESObjectWEAP>())
        if (weapon) changed += Replace(weapon->weaponData.ammo, replacements);
    for (auto* mod : data->GetFormArray<RE::BGSMod::Attachment::Mod>()) {
        if (!mod) continue;
        for (auto& property : mod->GetBuffer<RE::BGSMod::Property::Mod>(1))
            if (property.type == RE::BGSMod::Property::TYPE::kForm)
                changed += Replace(property.data.form, replacements);
    }
    for (auto* list : data->GetFormArray<RE::TESLevItem>()) {
        if (!list) continue;
        if (list->leveledLists) for (std::uint32_t i = 0; i < list->baseListCount; ++i)
            changed += Replace(list->leveledLists[i].form, replacements);
        if (list->scriptAddedLists) for (std::uint32_t i = 0; i < list->scriptListCount; ++i)
            if (auto* entry = list->scriptAddedLists[i]) changed += Replace(entry->form, replacements);
    }
    for (auto* list : data->GetFormArray<RE::BGSListForm>()) {
        if (!list) continue;
        for (auto*& form : list->arrayOfForms) changed += Replace(form, replacements);
        if (list->scriptAddedTempForms) for (auto& id : *list->scriptAddedTempForms)
            for (const auto& pair : replacements)
                if (pair.source && pair.target && id == pair.source->formID) { id = pair.target->formID; ++changed; break; }
    }
    const auto patchContainer = [&](RE::TESContainer* container) {
        if (container) container->ForEachContainerObject([&](RE::ContainerObject& entry) {
            changed += Replace(entry.obj, replacements);
            return true;
        });
    };
    for (auto* container : data->GetFormArray<RE::TESObjectCONT>()) patchContainer(container);
    for (auto* npc : data->GetFormArray<RE::TESNPC>()) patchContainer(npc);
    for (auto* recipe : data->GetFormArray<RE::BGSConstructibleObject>()) {
        if (!recipe) continue;
        changed += Replace(recipe->createdItem, replacements);
        if (recipe->requiredItems) for (auto& item : *recipe->requiredItems)
            changed += Replace(item.first, replacements);
        for (auto* condition = recipe->conditions.head; condition; condition = condition->next) {
            if (condition->data.aliasParams || condition->data.packDataParams) continue;
            for (auto*& parameter : condition->data.functionData.param) changed += Replace(parameter, replacements);
        }
    }
    return changed;
}

std::uint32_t Count(RE::TESObjectREFR& ref, const RE::TESBoundObject* object)
{
    auto* inventory = ref.inventoryList;
    if (!inventory) return 0;
    RE::BSAutoReadLock lock{inventory->rwLock};
    for (const auto& item : inventory->data) if (item.object == object) return item.GetCount();
    return 0;
}

void PatchInstance(RE::ExtraDataList* extra)
{
    auto* instance = extra ? extra->GetByType<RE::ExtraInstanceData>() : nullptr;
    if (instance && instance->data)
        Replace(static_cast<RE::TESObjectWEAP::InstanceData*>(instance->data.get())->ammo, replacements);
}

void Normalize(RE::TESObjectREFR& ref)
{
    auto* base = ref.GetObjectReference();
    if (Replace(base, replacements)) {
        ref.SetObjectReference(base);
        if (ref.Get3D()) ref.UpdateReference3D();
    } else if (base && base->As<RE::TESObjectWEAP>()) {
        PatchInstance(ref.extraList.get());
    }
    auto* inventory = ref.inventoryList;
    if (!inventory) return;
    struct StackSwap {
        RE::TESBoundObject* source;
        RE::TESBoundObject* target;
        std::uint32_t index;
        std::uint32_t count;
        RE::BSTSmartPointer<RE::ExtraDataList> extra;
    };
    std::vector<StackSwap> stacks;
    {
        RE::BSAutoWriteLock lock{inventory->rwLock};
        for (auto& item : inventory->data) {
            auto* target = item.object;
            const bool replace = Replace(target, replacements);
            const bool weapon = item.object && item.object->As<RE::TESObjectWEAP>();
            if (!replace && !weapon) continue;
            std::uint32_t index{};
            for (auto* stack = item.stackData.get(); stack; stack = stack->nextStack.get(), ++index) {
                if (weapon) PatchInstance(stack->extra.get());
                if (!replace || !stack->count || item.IsQuestObject(index)) continue;
                RE::BSTSmartPointer<RE::ExtraDataList> extra;
                if (stack->extra) {
                    extra.reset(new RE::ExtraDataList());
                    extra->CopyList(stack->extra.get());
                }
                stacks.push_back({item.object, target, index,
                    std::min(stack->count, static_cast<std::uint32_t>(std::numeric_limits<std::int32_t>::max())), extra});
            }
        }
    }
    normalizing = true;
    // Removing later stacks first keeps the saved stack indices valid.
    for (const auto& stack : stacks | std::views::reverse) {
        const auto before = Count(ref, stack.source);
        RE::TESObjectREFR::RemoveItemData removal{stack.source, static_cast<std::int32_t>(stack.count)};
        removal.stackData.push_back(stack.index);
        ref.RemoveItem(removal);
        const auto removed = RemovedCount(before, Count(ref, stack.source), stack.count);
        if (!removed) continue;
        const auto targetBefore = Count(ref, stack.target);
        ref.AddObjectToContainer(stack.target, stack.extra, static_cast<std::int32_t>(removed), nullptr, RE::ITEM_REMOVE_REASON::kNone);
        const auto added = RemovedCount(Count(ref, stack.target), targetBefore, removed);
        if (added < removed) {
            ref.AddObjectToContainer(stack.source, stack.extra, static_cast<std::int32_t>(removed - added), nullptr, RE::ITEM_REMOVE_REASON::kNone);
            spdlog::error("munitions compat: ammo conversion rejected for {:08X} in {:08X}; refunded {}",
                stack.source->formID, ref.formID, removed - added);
        }
    }
    normalizing = false;
}

// A cell load fires one event per ref; the ticker normalizes a few per tick instead of all in one frame.
constexpr std::size_t kNormalizePerTick = 8;
std::mutex pendingMutex;
std::deque<std::pair<RE::TESFormID, std::uint64_t>> pending;

void Queue(RE::TESFormID id)
{
    if (!loaded || !id) return;
    std::lock_guard lock(pendingMutex);
    pending.emplace_back(id, generation.load());
}

void NormalizePending()
{
    for (std::size_t done = 0; done < kNormalizePerTick; ++done) {
        RE::TESFormID id;
        {
            std::lock_guard lock(pendingMutex);
            if (pending.empty()) return;
            const auto [next, queuedIn] = pending.front();
            pending.pop_front();
            if (queuedIn != generation) continue;
            id = next;
        }
        if (!loaded) return;
        if (auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(id)) Normalize(*ref);
    }
}

class Watch final : public RE::BSTEventSink<RE::TESContainerChangedEvent>, public RE::BSTEventSink<RE::TESObjectLoadedEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESContainerChangedEvent& event,
        RE::BSTEventSource<RE::TESContainerChangedEvent>*) override
    {
        if (normalizing || !loaded) return RE::BSEventNotifyControl::kContinue;
        auto* form = RE::TESForm::GetFormByID(event.baseObjectFormID);
        if (Replace(form, replacements) || (form && form->As<RE::TESObjectWEAP>())) Queue(event.newContainerFormID);
        return RE::BSEventNotifyControl::kContinue;
    }

    RE::BSEventNotifyControl ProcessEvent(const RE::TESObjectLoadedEvent& event,
        RE::BSTEventSource<RE::TESObjectLoadedEvent>*) override
    {
        if (!event.loaded) return RE::BSEventNotifyControl::kContinue;
        auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(event.formID);
        auto* base = ref ? ref->GetObjectReference() : nullptr;
        if (!base) return RE::BSEventNotifyControl::kContinue;
        // Only refs Normalize can change: actors and containers (inventory), weapons, or a replaced base.
        if (!ref->Is(RE::Actor::FORM_ID) && !base->As<RE::TESObjectCONT>() && !base->As<RE::TESObjectWEAP>()) {
            auto* probe = base;
            if (!Replace(probe, replacements)) return RE::BSEventNotifyControl::kContinue;
        }
        Queue(event.formID);
        return RE::BSEventNotifyControl::kContinue;
    }
};
}

void Install()
{
    if (installed) return;
    if (!forms::LoadedFile(kPlugin)) {
        spdlog::info("munitions compat: {} not loaded; skipped", kPlugin);
        return;
    }
    auto* containers = RE::TESContainerChangedEvent::GetEventSource();
    auto* objects = RE::TESObjectLoadedEvent::GetEventSource();
    if (!forms::LoadedFile("SeventySix.esm") || !containers || !objects || !F4SE::GetTaskInterface()) {
        spdlog::warn("munitions compat: converted master or inventory events unavailable; skipped");
        return;
    }
    auto* tinkers = forms::LookupForm<RE::BGSKeyword>(0x012FF2, "SeventySix.esm");
    unsigned bound{};
    for (std::size_t i = 0; i < kAmmoPairs.size(); ++i) {
        const auto& pair = kAmmoPairs[i];
        auto* source = forms::LookupForm<RE::TESAmmo>(pair.munitions, kPlugin);
        auto* target = forms::LookupForm<RE::TESAmmo>(pair.fo76, "SeventySix.esm");
        if (!source || !target) {
            spdlog::warn("munitions compat: {} missing an ammo form; unchanged", pair.name);
            continue;
        }
        replacements[i] = {source, target};
        ++bound;
        unsigned recipes{};
        for (auto* recipe : RE::TESDataHandler::GetSingleton()->GetFormArray<RE::BGSConstructibleObject>())
            if (recipe && !recipe->IsDeleted() && recipe->createdItem == target && tinkers &&
                recipe->benchKeyword == tinkers && recipe->filterKeywords.size) ++recipes;
        spdlog::info("munitions compat: {} {:08X} -> {:08X}; {} Tinker's recipes", pair.name, source->formID, target->formID, recipes);
    }
    if (!bound) return;
    static Watch watch;
    containers->RegisterSink(static_cast<RE::BSTEventSink<RE::TESContainerChangedEvent>*>(&watch));
    objects->RegisterSink(static_cast<RE::BSTEventSink<RE::TESObjectLoadedEvent>*>(&watch));
    installed = true;
    fusionframework::task::Every(std::chrono::milliseconds(50), [] { return loaded.load(); }, NormalizePending);
    spdlog::info("munitions compat: {} ammo pairs; {} references replaced", bound, PatchForms());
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
    PatchForms();
    loaded = true;
    std::vector<RE::TESFormID> refs;
    {
        const auto [all, lock] = RE::TESForm::GetAllForms();
        RE::BSAutoReadLock guard{lock.get()};
        if (all) for (const auto& [id, form] : *all) {
            auto* ref = form ? form->As<RE::TESObjectREFR>() : nullptr;
            if (!ref) continue;
            auto* base = ref->GetObjectReference();
            if (ref->inventoryList || Replace(base, replacements) || (base && base->As<RE::TESObjectWEAP>())) refs.push_back(id);
        }
    }
    const auto current = generation.load();
    F4SE::GetTaskInterface()->AddTask([current, refs = std::move(refs)] {
        if (!loaded || generation != current) return;
        for (const auto id : refs)
            if (auto* ref = RE::TESForm::GetFormByID<RE::TESObjectREFR>(id)) Normalize(*ref);
    });
}
}
