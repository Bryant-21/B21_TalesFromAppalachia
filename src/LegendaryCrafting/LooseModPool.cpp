#include "pch.h"
#include "FormLookup.h"
#include "LegendaryCrafting/LooseModPool.h"

#include "GameIDs.h"
#include "LegendaryApi.h"
#include "LegendaryBox.h"
#include "LegendaryCrafting/LooseModAssignment.h"
#include "LegendaryCrafting/LooseModReturn.h"

#include <algorithm>
#include <cctype>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace b21tfa::legendarycrafting::LooseModPool {
    namespace {
        using Mod = RE::BGSMod::Attachment::Mod;

        constexpr std::uint32_t kLegendaryModFlag = 0x10;  // OMOD record flag "Legendary Mod"
        constexpr std::uint32_t kLooseModItemFlag = 0x80;  // MISC: GetDefaultMod answers only with it set
        constexpr std::uint32_t kPoolListID       = 0x030010;
        constexpr std::uint32_t kVersion          = 1;
        constexpr std::uint32_t kMaxPairs         = 0x10000;
        constexpr std::string_view kShardPlugin   = "SeventySix.esm";
        constexpr std::string_view kOwnPlugin     = "B21_TalesFromAppalachia.esm";

        std::mutex                                   g_mutex;
        bool                                         g_installed{};
        std::unordered_map<Mod*, RE::TESObjectMISC*> g_authored;
        std::vector<RE::TESObjectMISC*>              g_pool;
        std::vector<LooseModPair>              g_saved;
        std::vector<LooseModPair>              g_applied;

        void SetLooseMod(Mod* a_mod, RE::TESObjectMISC* a_item) {
            using func_t = void(Mod*, RE::TESObjectMISC*);
            static REL::Relocation<func_t> func{ b21tfa::ids::LooseMods::SetLooseMod };
            func(a_mod, a_item);
        }

        void SetDefaultMod(RE::TESObjectMISC* a_item, Mod* a_mod) {
            using func_t = void(RE::TESObjectMISC*, Mod*);
            static REL::Relocation<func_t> func{ b21tfa::ids::LooseMods::SetDefaultMod };
            func(a_item, a_mod);
        }

        int SlotOf(const Mod* a_mod) {
            return legendaryapi::StarSlot(a_mod);
        }

        // Load order independent, so a game without a co-save record assigns the same items however
        // unrelated plugins move.
        std::pair<std::string, std::uint32_t> OrderKey(const RE::TESForm* a_form) {
            const auto* file = a_form->GetFile(0);
            if (!file) {
                return { std::string{}, a_form->formID };
            }
            std::string name(file->GetFilename());
            std::ranges::transform(name, name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return { std::move(name), a_form->formID & (file->IsLight() ? 0x00000FFFu : 0x00FFFFFFu) };
        }

        std::vector<Mod*> EffectsWithoutLooseMod() {
            std::vector<Mod*> effects;
            for (auto* mod : RE::TESDataHandler::GetSingleton()->GetFormArray<Mod>()) {
                if (mod && (mod->formFlags & kLegendaryModFlag) && SlotOf(mod) != 0 && !g_authored.contains(mod)) {
                    effects.push_back(mod);
                }
            }
            std::ranges::sort(effects, [](const Mod* a, const Mod* b) { return OrderKey(a) < OrderKey(b); });
            return effects;
        }

        void Release() {
            for (const auto& [effectID, itemID] : g_applied) {
                if (auto* mod = RE::TESForm::GetFormByID<Mod>(effectID)) {
                    SetLooseMod(mod, nullptr);
                }
                if (auto* item = RE::TESForm::GetFormByID<RE::TESObjectMISC>(itemID)) {
                    item->formFlags &= ~kLooseModItemFlag;
                }
            }
            g_applied.clear();
        }

        std::unordered_map<std::uint32_t, int> WatchedItems() {
            std::unordered_map<std::uint32_t, int> slots;
            for (const auto& [mod, item] : g_authored) {
                const auto* file = item->GetFile(0);
                const int   slot = SlotOf(mod);
                if (file && file->GetFilename() == kShardPlugin && slot != 0) {
                    slots.emplace(item->formID, slot);
                }
            }
            for (const auto& [effectID, itemID] : g_applied) {
                if (const auto* mod = RE::TESForm::GetFormByID<Mod>(effectID)) {
                    slots[itemID] = SlotOf(mod);
                }
            }
            return slots;
        }
    }

    static void Install() {
        auto* handler = RE::TESDataHandler::GetSingleton();
        auto* list    = handler ? b21tfa::forms::LookupForm<RE::BGSListForm>(kPoolListID, kOwnPlugin) : nullptr;
        if (!list) {
            spdlog::error("loose legendary mods: pool list {:06X} missing from {}; effects without a loose mod stay unremovable",
                          kPoolListID, kOwnPlugin);
            return;
        }
        std::lock_guard lock(g_mutex);
        for (auto* mod : handler->GetFormArray<Mod>()) {
            if (mod && (mod->formFlags & kLegendaryModFlag)) {
                if (auto* item = mod->GetLooseMod()) {
                    g_authored.emplace(mod, item);
                }
            }
        }
        for (auto* form : list->arrayOfForms) {
            if (auto* item = form ? form->As<RE::TESObjectMISC>() : nullptr) {
                g_pool.push_back(item);
            }
        }
        g_installed = true;
    }

    void Apply() {
        if (!g_installed) Install();
        std::lock_guard lock(g_mutex);
        if (!g_installed) {
            return;
        }
        Release();

        const auto                 effects = EffectsWithoutLooseMod();
        std::vector<std::uint32_t> effectIDs;
        std::vector<std::uint32_t> itemIDs;
        for (const auto* mod : effects) effectIDs.push_back(mod->formID);
        for (const auto* item : g_pool) itemIDs.push_back(item->formID);
        const auto assignment = AssignLooseMods(effectIDs, itemIDs, g_saved);

        for (const auto& [effectID, itemID] : assignment.pairs) {
            auto* mod  = RE::TESForm::GetFormByID<Mod>(effectID);
            auto* item = RE::TESForm::GetFormByID<RE::TESObjectMISC>(itemID);
            // The loader's order (Mod::InitItemImpl): flag, default mod, loose mod.
            item->formFlags |= kLooseModItemFlag;
            SetDefaultMod(item, mod);
            SetLooseMod(mod, item);
            // Not TESFullName::SetFullName: that marks a change the save would carry.
            item->fullName = std::string_view{ mod->fullName.c_str() };
            g_applied.push_back({ effectID, itemID });
        }
        if (assignment.unassigned) {
            spdlog::warn("loose legendary mods: pool of {} items exhausted; {} effects stay unremovable",
                         g_pool.size(), assignment.unassigned);
        }
        spdlog::info("loose legendary mods: {} effects use pool items, {} name their own", g_applied.size(), g_authored.size());
        const auto watched = WatchedItems();
        auto artwork = watched;
        for (const auto& [mod, item] : g_authored)
            if (const auto slot = SlotOf(mod); slot > 0)
                artwork[item->formID] = std::max(artwork[item->formID], slot);
        std::size_t changed = 0;
        for (const auto& [itemID, slot] : artwork)
            if (auto* item = RE::TESForm::GetFormByID<RE::TESObjectMISC>(itemID))
                changed += b21tfa::legendarybox::Apply(*item, slot);
        spdlog::info("loose legendary mods: {}/{} use tiered legendary box artwork (art capped at 3 stars)", changed, artwork.size());
        LooseModReturn::Watch(watched);
    }

    void Save(const F4SE::SerializationInterface* serial) {
        std::vector<std::uint32_t> flat;
        {
            std::lock_guard lock(g_mutex);
            for (const auto& [effectID, itemID] : g_applied) {
                flat.push_back(effectID);
                flat.push_back(itemID);
            }
        }
        const auto count = static_cast<std::uint32_t>(flat.size() / 2);
        if (!serial->OpenRecord(kSaveTag, kVersion) || !serial->WriteRecordData(&count, sizeof(count)) ||
            (count && !serial->WriteRecordData(flat.data(), static_cast<std::uint32_t>(flat.size() * sizeof(std::uint32_t))))) {
            spdlog::error("loose legendary mods: could not save the pool assignment");
        }
    }

    bool LoadRecord(const F4SE::SerializationInterface* serial, std::uint32_t type, std::uint32_t version,
                    std::uint32_t length) {
        if (type != kSaveTag) return false;
        std::uint32_t count = 0;
        if (version != kVersion || length < sizeof(count) || serial->ReadRecordData(&count, sizeof(count)) != sizeof(count) ||
            count > kMaxPairs || length != sizeof(count) + count * 2 * sizeof(std::uint32_t)) {
            spdlog::error("loose legendary mods: invalid pool assignment record; items are assigned afresh");
            return true;
        }
        std::vector<std::uint32_t> flat(count * 2);
        const auto                 bytes = static_cast<std::uint32_t>(flat.size() * sizeof(std::uint32_t));
        if (count && serial->ReadRecordData(flat.data(), bytes) != bytes) {
            spdlog::error("loose legendary mods: truncated pool assignment record; items are assigned afresh");
            return true;
        }
        std::vector<LooseModPair> pairs;
        for (std::size_t i = 0; i < flat.size(); i += 2) {
            const auto effect = serial->ResolveFormID(flat[i]);
            const auto item   = serial->ResolveFormID(flat[i + 1]);
            if (effect && *effect && item && *item) {
                pairs.push_back({ *effect, *item });
            }
        }
        std::lock_guard lock(g_mutex);
        g_saved = std::move(pairs);
        return true;
    }

    void Revert() {
        std::lock_guard lock(g_mutex);
        g_saved.clear();
    }
}
