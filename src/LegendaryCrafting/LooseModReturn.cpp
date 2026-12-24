#include "pch.h"
#include "MenuRefs.h"
#include "LegendaryCrafting/LooseModReturn.h"
#include "TalesSettings.h"

#include <array>
#include <cstdint>
#include <mutex>
#include <random>

namespace b21tfa::legendarycrafting::LooseModReturn {
    namespace {
        constexpr std::uint32_t kPlayerFormID = 0x14;

        class Sink final : public RE::BSTEventSink<RE::TESContainerChangedEvent> {
        public:
            static Sink* Get() {
                static Sink instance;
                return &instance;
            }

            std::array<int, 5> chancePercent{};

            void Watch(std::unordered_map<std::uint32_t, int> a_itemSlots) {
                std::lock_guard lock(_mutex);
                _itemSlots = std::move(a_itemSlots);
            }

            RE::BSEventNotifyControl ProcessEvent(const RE::TESContainerChangedEvent& a_event,
                                                  RE::BSTEventSource<RE::TESContainerChangedEvent>*) override {
                // An item handed back by the workbench arrives from no container.
                // Anything with an old container was looted, bought or moved.
                if (a_event.oldContainerFormID != 0 || a_event.newContainerFormID != kPlayerFormID ||
                    a_event.itemCount <= 0) {
                    return RE::BSEventNotifyControl::kContinue;
                }
                int slot = 0;
                {
                    std::lock_guard lock(_mutex);
                    if (const auto it = _itemSlots.find(a_event.baseObjectFormID); it != _itemSlots.end()) {
                        slot = it->second;
                    }
                }
                if (slot < 1 || slot > static_cast<int>(chancePercent.size())) {
                    return RE::BSEventNotifyControl::kContinue;
                }
                auto* ui = RE::UI::GetSingleton();
                if (!ui || !b21tfa::menurefs::IsOpen("ExamineMenu")) {
                    return RE::BSEventNotifyControl::kContinue;
                }

                const int   chance = chancePercent[slot - 1];
                const int   roll   = std::uniform_int_distribution<int>(1, 100)(_rng);
                const bool  kept   = roll <= chance;
                auto*       item   = RE::TESForm::GetFormByID<RE::TESObjectMISC>(a_event.baseObjectFormID);
                const char* name   = item ? item->GetFullName() : nullptr;
                spdlog::info("loose legendary mod \"{}\" (slot {}): {} (rolled {} against {}%)", name ? name : "", slot,
                             kept ? "kept" : "lost", roll, chance);
                if (kept || !item) {
                    return RE::BSEventNotifyControl::kContinue;
                }

                // Removing inside the add event would re-enter the inventory code
                // that is still delivering the item; the next frame is safe.
                const auto formID = a_event.baseObjectFormID;
                const auto count  = a_event.itemCount;
                F4SE::GetTaskInterface()->AddTask([formID, count] {
                    auto* player = RE::PlayerCharacter::GetSingleton();
                    auto* misc   = RE::TESForm::GetFormByID<RE::TESObjectMISC>(formID);
                    if (!player || !misc) {
                        return;
                    }
                    RE::TESObjectREFR::RemoveItemData data{ misc, count };
                    player->RemoveItem(data);
                });
                return RE::BSEventNotifyControl::kContinue;
            }

        private:
            std::mutex                             _mutex;
            std::unordered_map<std::uint32_t, int> _itemSlots;
            std::mt19937                           _rng{ std::random_device{}() };
        };
    }

    void Install() {
        auto* sink           = Sink::Get();
        const auto settings  = b21tfa::settings::Load();
        constexpr std::array<int, 5> kDefaults{ 100, 25, 25, 25, 25 };
        for (int i = 0; i < 5; ++i)
            sink->chancePercent[i] = static_cast<int>(std::clamp<std::int64_t>(
                settings.GetInt("Legendary", "iReturnChance" + std::to_string(i + 1), kDefaults[i]), 0, 100));
        auto* source        = RE::TESContainerChangedEvent::GetEventSource();
        if (!source) {
            spdlog::error("loose legendary mods: no TESContainerChangedEvent source; return chance not installed");
            return;
        }
        source->RegisterSink(sink);
        spdlog::info("loose legendary mods: a replaced or removed effect returns with {}/{}/{}/{}/{}% chance by slot",
                     sink->chancePercent[0], sink->chancePercent[1], sink->chancePercent[2], sink->chancePercent[3],
                     sink->chancePercent[4]);
    }

    void Watch(std::unordered_map<std::uint32_t, int> itemSlots) {
        spdlog::info("loose legendary mods: {} items watched", itemSlots.size());
        Sink::Get()->Watch(std::move(itemSlots));
    }
}
