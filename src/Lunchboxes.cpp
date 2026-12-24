#include "pch.h"
#include "Lunchboxes.h"
#include "LunchboxRules.h"
#include "FormLookup.h"
#include "Idles.h"
#include <RE/B/BSAnimationGraphEvent.h>
#include <RE/B/BSAnimationGraphManager.h>
#include <RE/M/MiddleHighProcessData.h>
#include <algorithm>
#include <array>
#include <atomic>

namespace b21tfa::lunchboxes {
namespace {
using Process = RE::BSEventNotifyControl (*)(RE::BSAnimationGraphManager*, const RE::BSAnimationGraphEvent&,
    RE::BSTEventSource<RE::BSAnimationGraphEvent>*);
Process originalProcess{};
RE::AlchemyItem* lunchbox{};
RE::BGSSoundDescriptorForm* fanfare{};
std::array<RE::TESIdleForm*, 5> idles{};
std::atomic_uint64_t generation{};
bool consumed{};

bool LunchboxIdle(RE::PlayerCharacter* player)
{
    const auto* process = player ? player->currentProcess : nullptr;
    const auto* idle = process && process->middleHigh ? process->middleHigh->currentIdle : nullptr;
    return idle && std::ranges::find(idles, idle) != idles.end();
}

void Consume(RE::PlayerCharacter& player)
{
    auto* manager = RE::PipboyManager::GetSingleton();
    auto* equip = RE::ActorEquipManager::GetSingleton();
    if (!manager || !equip || !lunchbox || consumed ||
        (manager->itemAnimOnClose != lunchbox && !LunchboxIdle(&player))) return;
    // Both perspectives can emit the marker; clearing the queue also prevents another opening on close.
    consumed = true;
    if (manager->itemAnimOnClose == lunchbox) manager->itemAnimOnClose = nullptr;
    std::uint32_t count{};
    if (player.IsDead(false) || !player.GetItemCount(count, lunchbox, false) || !count) return;
    const bool equipped = equip->EquipObject(&player, RE::BGSObjectInstance{lunchbox, nullptr},
        0, 1, nullptr, false, true, true, false, false);
    auto* audio = RE::BSAudioManager::GetSingleton();
    RE::BSSoundHandle sound;
    const bool acquired = equipped && audio && fanfare && audio->GetSoundHandle(sound, fanfare, 0.0F, 0x10);
    if (acquired) sound.SetPosition(player.GetPosition());
    const bool played = acquired && sound.Play();
    spdlog::info("lunchbox: consumed={} sound={} form={:08X}", equipped, played, lunchbox->GetFormID());
}

RE::BSEventNotifyControl ProcessHook(RE::BSAnimationGraphManager* manager,
    const RE::BSAnimationGraphEvent& event, RE::BSTEventSource<RE::BSAnimationGraphEvent>* source)
{
    const std::string_view tag{event.tag.c_str()};
    if (ActionForEvent(tag, true, true, true, false) == AnimationAction::None)
        return originalProcess(manager, event, source);
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (player && event.holderID == reinterpret_cast<std::uintptr_t>(player)) {
        if (auto* tasks = F4SE::GetTaskInterface()) {
            tasks->AddTask([token = generation.load(), tag = std::string{tag}] {
                auto* current = RE::PlayerCharacter::GetSingleton();
                if (token != generation || !current) return;
                auto* pipboy = RE::PipboyManager::GetSingleton();
                const auto action = ActionForEvent(tag, true,
                    lunchbox && pipboy && pipboy->itemAnimOnClose == lunchbox, LunchboxIdle(current), consumed);
                if (action == AnimationAction::Begin) consumed = false;
                if (action == AnimationAction::Consume) Consume(*current);
                else if (action == AnimationAction::Finish) {
                    consumed = false;
                    b21tfa::idles::Stop(*current->currentProcess, current, true, false);
                }
            });
        }
    }
    return originalProcess(manager, event, source);
}
}

void BeforeLoad() { ++generation; consumed = false; }

void OnGameLoaded()
{
    BeforeLoad();
    lunchbox = forms::LookupForm<RE::AlchemyItem>(0x3DF247, "SeventySix.esm");
    fanfare = forms::LookupForm<RE::BGSSoundDescriptorForm>(0x44AF55, "SeventySix.esm");
    constexpr std::array ids{0x43BAEFu, 0x43E75Bu, 0x45F108u, 0x45F109u, 0x451099u};
    for (std::size_t i = 0; i < ids.size(); ++i)
        idles[i] = forms::LookupForm<RE::TESIdleForm>(ids[i], "SeventySix.esm");
    if (originalProcess || !lunchbox) return;
    auto* player = RE::PlayerCharacter::GetSingleton();
    RE::BSTSmartPointer<RE::BSAnimationGraphManager> manager;
    if (!player || !player->GetAnimationGraphManagerImpl(manager) || !manager) return;
    REL::Relocation<std::uintptr_t> table{*reinterpret_cast<std::uintptr_t*>(manager.get())};
    originalProcess = reinterpret_cast<Process>(table.write_vfunc(1, &ProcessHook));
    spdlog::info("lunchbox: item-use animation bridge installed");
}
}
