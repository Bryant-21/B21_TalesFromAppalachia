#include "pch.h"
#include "FurnitureBuffs.h"

#include "FormLookup.h"
#include "FurnitureBuffRules.h"
#include "GameIDs.h"
#include "fusionframework/PlayerUpdate.h"

#include <mutex>
#include <optional>

namespace b21tfa::furniturebuffs {
namespace {
struct Resolved {
    RE::BGSKeyword* keyword{};
    RE::SpellItem* spell{};
};
std::array<Resolved, kBuffs.size()> resolved{};
std::mutex mutex;
std::optional<Pending> pending;

// Spell.Cast(player, player): the instant caster, effectiveness 1, no blame actor.
void Cast(RE::SpellItem* spell)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* caster = player ? player->GetMagicCaster(static_cast<RE::MagicSystem::CastingSource>(3)) : nullptr;
    if (!caster) return;
    using CastSpellImmediate = void (*)(RE::MagicCaster*, RE::MagicItem*, bool, RE::TESObjectREFR*, float, bool, float,
        RE::Actor*);
    static REL::Relocation<CastSpellImmediate> cast{ids::FurnitureBuffs::CastSpellImmediate};
    cast(caster, spell, false, player, 1.0F, false, 0.0F, nullptr);
    spdlog::debug("furniture buffs: cast {:08X}", spell->GetFormID());
}

void Update(RE::PlayerCharacter*, float delta)
{
    RE::SpellItem* spell{};
    {
        std::lock_guard lock(mutex);
        if (!pending || !Tick(*pending, delta)) return;
        spell = resolved[pending->buff].spell;
        pending.reset();
    }
    Cast(spell);
}

class Sink final : public RE::BSTEventSink<RE::TESFurnitureEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESFurnitureEvent& event,
        RE::BSTEventSource<RE::TESFurnitureEvent>*) override
    {
        if (!event.actor || event.actor.get() != RE::PlayerCharacter::GetSingleton()) return RE::BSEventNotifyControl::kContinue;
        std::optional<std::size_t> match;
        // Not IsEnter(): kEnter is 0, and CommonLib's flag test is then true for every event.
        if (auto* furniture = event.targetFurniture.get();
            furniture && event.type == RE::TESFurnitureEvent::FurnitureEventType::kEnter)
            match = Match([&](std::size_t i) {
                return resolved[i].keyword && resolved[i].spell && furniture->HasKeywordHelper(resolved[i].keyword, nullptr);
            });
        std::lock_guard lock(mutex);
        pending.reset();
        if (match) pending = Pending{*match, kBuffs[*match].seconds};
        return RE::BSEventNotifyControl::kContinue;
    }
};
Sink sink;
}

void Install()
{
    std::size_t ready{};
    for (std::size_t i = 0; i < kBuffs.size(); ++i) {
        resolved[i] = {forms::LookupForm<RE::BGSKeyword>(kBuffs[i].keyword, "SeventySix.esm"),
            forms::LookupForm<RE::SpellItem>(kBuffs[i].spell, "SeventySix.esm")};
        ready += resolved[i].keyword && resolved[i].spell;
    }
    auto* source = RE::TESFurnitureEvent::GetEventSource();
    if (!ready || !source) {
        spdlog::warn("furniture buffs disabled: {} of {} buffs resolved", ready, kBuffs.size());
        return;
    }
    source->RegisterSink(&sink);
    fusionframework::player::OnUpdate(450, Update);
    spdlog::info("furniture buffs: {} of {} buffs ready", ready, kBuffs.size());
}

void BeforeLoad()
{
    std::lock_guard lock(mutex);
    pending.reset();
}
}
