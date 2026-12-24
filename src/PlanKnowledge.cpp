#include "pch.h"
#include "FormLookup.h"
#include "PlanKnowledge.h"
#include "CampBuildPlanRules.h"
#include "GameIDs.h"
#include "UiText.h"

#include "fusionframework/Hooks.h"
#include "fusionframework/Items.h"
#include <atomic>
#include <charconv>
#include <mutex>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace
{
    using ReadItem = bool (*)(RE::TESBoundObject*, std::uint32_t, std::uint32_t, bool&);

    ReadItem originalReadItem{};
    bool installed{};
    std::unordered_map<RE::TESFormID, RE::TESGlobal*> learnedPlans;
    std::unordered_set<const RE::TESGlobal*> planGlobals;
    std::unordered_set<std::string> displayNames;
    std::mutex displayNamesMutex;
    std::atomic_bool refreshQueued{};

    bool IsPlan(const RE::TESBoundObject* book)
    {
        return book && learnedPlans.contains(book->GetFormID());
    }

    void QueueNameRefresh()
    {
        if (refreshQueued.exchange(true)) {
            return;
        }
        F4SE::GetTaskInterface()->AddTask([] {
            refreshQueued = false;
            auto* player = RE::PlayerCharacter::GetSingleton();
            auto* manager = RE::PipboyDataManager::GetSingleton();
            if (!player || !player->inventoryList || !manager || !manager->inventoryData.inventoryObject) {
                return;
            }
            std::vector<RE::BGSInventoryItem> plans;
            {
                const RE::BSAutoReadLock lock{player->inventoryList->rwLock};
                for (const auto& item : player->inventoryList->data) {
                    if (IsPlan(item.object)) {
                        plans.push_back(item);
                    }
                }
            }
            auto& inventory = manager->inventoryData;
            inventory.LockDataGroup();
            using RebuildItem = void (*)(RE::PipboyInventoryData*, const RE::BGSInventoryItem*);
            static REL::Relocation<RebuildItem> rebuild{b21tfa::ids::PipboyInventoryData::RepopulateItem};
            for (const auto& item : plans) {
                rebuild(&inventory, &item);
            }
            inventory.UnlockDataGroup();
        });
    }

    class PlanWatch final :
        public RE::BSTEventSink<RE::MenuOpenCloseEvent>,
        public RE::BSTEventSink<RE::BGSInventoryListEvent::Event>
    {
    public:
        RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent& event,
            RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
        {
            if (event.opening && event.menuName == RE::PipboyMenu::MENU_NAME) {
                QueueNameRefresh();
            }
            return RE::BSEventNotifyControl::kContinue;
        }

        RE::BSEventNotifyControl ProcessEvent(const RE::BGSInventoryListEvent::Event& event,
            RE::BSTEventSource<RE::BGSInventoryListEvent::Event>*) override
        {
            if (IsPlan(event.objAffected)) {
                QueueNameRefresh();
            }
            return RE::BSEventNotifyControl::kContinue;
        }
    };
    PlanWatch planWatch;

    bool IsKnown(const RE::TESBoundObject* book)
    {
        if (!book || !book->Is(RE::ENUM_FORM_ID::kBOOK)) {
            return false;
        }
        const auto found = learnedPlans.find(book->GetFormID());
        return found != learnedPlans.end() && found->second->GetValue() >= 1.0f;
    }

    const char* MarkKnown(const RE::TESBoundObject* book, const char* name)
    {
        if (!name || !IsKnown(book)) {
            return name;
        }
        // Sorting may hold several returned pointers at once. Interned labels stay valid
        // across later name queries and save loads without changing any base form.
        const std::lock_guard lock{displayNamesMutex};
        const auto [label, inserted] = displayNames.emplace(b21tfa::i18n::Format("[Known] {}", name));
        if (inserted) {
            spdlog::info("plan knowledge: known name {:08X}: {}", book->GetFormID(), *label);
        }
        return label->c_str();
    }

    // FusionFramework owns the display-name detours; the legendary prefix (order 100) runs before "[Known]" (200).
    const char* KnownDecorator(const RE::TESBoundObject* object, const RE::ExtraDataList*, const char* name)
    {
        return MarkKnown(object, name);
    }

    bool ReadItemHook(RE::TESBoundObject* book, std::uint32_t handle, std::uint32_t stack, bool& closePipboy)
    {
        if (!IsPlan(book)) {
            return originalReadItem(book, handle, stack, closePipboy);
        }
        closePipboy = false;
        if (IsKnown(book)) {
            RE::SendHUDMessage::ShowHUDMessage(b21tfa::i18n::Text("You already know this plan.").c_str(), nullptr, true, false);
            return false;
        }

        const auto* inventory = RE::BGSInventoryInterface::GetSingleton();
        const auto* item = inventory ? inventory->RequestInventoryItem(handle) : nullptr;
        const auto* selected = item ? item->stackData.get() : nullptr;
        for (std::uint32_t index = 0; selected && index < stack; ++index) {
            selected = selected->nextStack.get();
        }
        const auto* extra = selected ? selected->extra.get() : nullptr;
        const auto* unique = extra ? extra->GetByType<RE::ExtraUniqueID>() : nullptr;
        const auto* handles = extra ? extra->GetByType<RE::ExtraReferenceHandles>() : nullptr;
        const auto reference = handles ? handles->originalRef.get() : RE::NiPointer<RE::TESObjectREFR>{};
        if (!item || item->object != book || !selected || !selected->count || (!reference && (!unique || !unique->uniqueID))) {
            spdlog::warn("plan knowledge: no read-event identity for {:08X}, handle {}, stack {}", book->GetFormID(), handle, stack);
            RE::SendHUDMessage::ShowHUDMessage(b21tfa::i18n::Text("Unable to read this plan. The plan has been kept.").c_str(), nullptr, true, false);
            return false;
        }

        // BookMenu normally sends this event. Preserve its reference/unique-ID tuple
        // so OnRead reaches both the inventory script and quest aliases without a menu.
        using SendBookRead = void (*)(const RE::NiPointer<RE::TESObjectREFR>&, std::uint16_t, std::uint32_t);
        static REL::Relocation<SendBookRead> sendRead{b21tfa::ids::TESObjectREFR_Events::SendBookRead};
        sendRead(reference, unique ? unique->uniqueID : 0, unique ? unique->baseID : 0);
        spdlog::info("plan knowledge: read without BookMenu {:08X}, learned global {:08X}={}",
            book->GetFormID(), learnedPlans.at(book->GetFormID())->GetFormID(), learnedPlans.at(book->GetFormID())->GetValue());
        return true;
    }

    void IndexPlans()
    {
        constexpr std::string_view prefix = "B21_PlanLearned_";
        auto* data = RE::TESDataHandler::GetSingleton();
        for (auto* global : data->GetFormArray<RE::TESGlobal>()) {
            if (!global || !global->formEditorID.c_str()) {
                continue;
            }
            const std::string_view editorID{global->formEditorID.c_str()};
            if (!editorID.starts_with(prefix) || editorID.size() != prefix.size() + 6) {
                continue;
            }
            const auto suffix = editorID.substr(prefix.size());
            std::uint32_t localID{};
            const auto [end, error] = std::from_chars(suffix.data(), suffix.data() + suffix.size(), localID, 16);
            auto* file = global->GetFile(0);
            if (error != std::errc{} || end != suffix.data() + suffix.size() || !file) {
                continue;
            }
            auto* book = b21tfa::forms::LookupForm<RE::TESObjectBOOK>(localID, file->filename);
            if (book) {
                learnedPlans.emplace(book->GetFormID(), global);
                planGlobals.insert(global);
            }
        }
        spdlog::info("plan knowledge: indexed {} converted plans", learnedPlans.size());
        if (learnedPlans.empty()) {
            spdlog::warn("plan knowledge: generated plan globals absent; conversion regeneration is required");
        }
    }

}

namespace b21tfa::plans
{
    bool RecipeIsKnown(const RE::BGSConstructibleObject& recipe)
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        std::vector<campbuild::PlanCondition> conditions;
        for (auto* item = recipe.conditions.head; item; item = item->next) {
            const auto& data = item->data;
            const bool plan = data.functionData.function == RE::SCRIPT_OUTPUT::kScript_GetGlobalValue &&
                !data.aliasParams && !data.packDataParams &&
                planGlobals.contains(static_cast<RE::TESGlobal*>(data.functionData.param[0]));
            conditions.push_back({plan, !plan || (player && item->IsTrue(player, player)), bool(data.compareOr)});
        }
        return campbuild::PlansSatisfied(conditions);
    }

    bool PlanIsKnown(const RE::TESBoundObject* book) { return IsKnown(book); }

    bool Install()
    {
        if (installed) {
            return true;
        }
        IndexPlans();
        using fusionframework::hooks::Hook;
        if (!fusionframework::items::AddNameDecorator(200, KnownDecorator) ||
            !fusionframework::hooks::Install(Hook{ids::PipboyInventoryMenu::ReadItem, reinterpret_cast<void*>(ReadItemHook),
                reinterpret_cast<void**>(&originalReadItem)}, "plan knowledge")) {
            return false;
        }
        installed = true;
        RE::UI::GetSingleton()->RegisterSink<RE::MenuOpenCloseEvent>(&planWatch);
        spdlog::info("plan knowledge: hooks installed; popup-free inventory reads, cached-name refresh and legendary weapon names enabled");
        return true;
    }

    void OnGameLoaded()
    {
        if (!installed) {
            return;
        }
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (player && player->inventoryList) {
            player->inventoryList->RegisterSink(&planWatch);
        }
        std::size_t known{};
        for (const auto& [book, global] : learnedPlans) {
            if (global->GetValue() >= 1.0f) {
                ++known;
            }
        }
        spdlog::info("plan knowledge: save loaded, {} of {} plans known", known, learnedPlans.size());
        QueueNameRefresh();
    }
}
