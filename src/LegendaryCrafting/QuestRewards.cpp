#include "pch.h"
#include "FormLookup.h"
#include "LegendaryCrafting/QuestRewards.h"
#include "LegendaryApi.h"

#include "ItemRules.h"
#include "RewardPresentation.h"
#include "Pets.h"

#include <atomic>
#include <cmath>
#include <random>

namespace b21tfa::legendarycrafting::QuestRewards {
    namespace {
        constexpr std::uint32_t kLunchboxID = 0x3DF247;  // SCORE_Lunchbox_Consumable
        constexpr float kLunchboxChance = 5.0f;
        std::atomic<std::uint64_t> generation{0};
        std::atomic<bool> loading{true};

        void MaybeAddLunchbox(RE::PlayerCharacter& player) {
            static thread_local std::mt19937 rng{ std::random_device{}() };
            if (!b21tfa::itemrules::StockRoll(std::uniform_real_distribution<float>{0, 1}(rng), kLunchboxChance, false, false)) {
                return;
            }
            auto* data = RE::TESDataHandler::GetSingleton();
            auto* lunchbox = data ? b21tfa::forms::LookupForm<RE::AlchemyItem>(kLunchboxID, "SeventySix.esm") : nullptr;
            if (!lunchbox) {
                return;
            }
            player.AddObjectToContainer(lunchbox, {}, 1, nullptr, RE::ITEM_REMOVE_REASON::kNone);
            b21tfa::rewards::ItemListReward({lunchbox->GetFullName()});
            spdlog::info("quest reward: added bonus lunchbox {:08X}", lunchbox->GetFormID());
        }

        std::int32_t APIVersion(std::monostate) { return 1; }

        void Request(std::monostate, RE::ActorValueInfo* pendingRank) {
            const auto* tasks = F4SE::GetTaskInterface();
            if (!tasks || !pendingRank || loading.load()) {
                return;
            }
            const auto id = pendingRank->GetFormID();
            const auto requestedGeneration = generation.load();
            tasks->AddTask([id, requestedGeneration]() {
                if (loading.load() || generation.load() != requestedGeneration) {
                    return;
                }
                auto* marker = RE::TESForm::GetFormByID<RE::ActorValueInfo>(id);
                auto* player = RE::PlayerCharacter::GetSingleton();
                if (!marker || !player) {
                    return;
                }
                const float value = player->GetActorValue(*marker);
                if (!std::isfinite(value) || value < 1.0f || value > 5.0f || std::trunc(value) != value) {
                    return;
                }
                if (legendaryapi::GenerateItem(player, static_cast<int>(value))) {
                    // Item delivery and the saved acknowledgement run in the same game task.
                    player->SetActorValue(*marker, 0.0f);
                    if (const auto* eid = marker->GetFormEditorID(); eid && std::string_view(eid) == "B21_TFA_GruntRewardPending")
                        b21tfa::pets::OnGruntReward();
                    spdlog::info("quest reward marker {:08X}: delivered {}-star item", id, value);
                    MaybeAddLunchbox(*player);
                }
            });
        }
    }

    void SetLoading(bool value) {
        if (value) {
            loading.store(true);
            generation.fetch_add(1);
        } else {
            loading.store(false);
        }
    }

    bool Register(RE::BSScript::IVirtualMachine* vm) {
        if (!vm) return false;
        vm->BindNativeMethod("B21_TFA_LegendaryStarsNative", "GetQuestRewardAPIVersion", APIVersion);
        vm->BindNativeMethod("B21_TFA_LegendaryStarsNative", "RequestQuestReward", Request);
        return true;
    }
}
