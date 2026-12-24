#include "pch.h"
#include "FormLookup.h"
#include "EnemyMutations.h"
#include <atomic>
#include <cmath>

namespace b21tfa::mutations {
namespace {
RE::ActorValueInfo* reflective = nullptr;
std::atomic_uint32_t generation{};

class HitWatch : public RE::BSTEventSink<RE::TESHitEvent> {
public:
    RE::BSEventNotifyControl ProcessEvent(const RE::TESHitEvent& event,
        RE::BSTEventSource<RE::TESHitEvent>*) override
    {
        using Flag = RE::HitData::Flag;
        if (!reflective || !event.usesHitData || !event.target || !event.cause ||
            event.hitData.flags.any(Flag::kExplosion, Flag::kRicochet, Flag::kPredictDamage, Flag::kPredictBaseDamage) ||
            !std::isfinite(event.hitData.healthDamage) || event.hitData.healthDamage <= 0 ||
            event.hitData.reflectedDamage > 0) return RE::BSEventNotifyControl::kContinue;
        auto* target = event.target->As<RE::Actor>();
        auto* attacker = event.cause->As<RE::Actor>();
        if (!target || !attacker || target == attacker || target->GetActorValue(*reflective) <= 0)
            return RE::BSEventNotifyControl::kContinue;
        const auto epoch = generation.load();
        F4SE::GetTaskInterface()->AddTask([epoch, subject = target->GetHandle(), cause = attacker->GetHandle(),
            damage = event.hitData.healthDamage * 0.25F] {
            if (epoch != generation) return;
            const auto source = subject.get();
            const auto victim = cause.get();
            auto* actor = victim ? victim->As<RE::Actor>() : nullptr;
            auto* sourceActor = source ? source->As<RE::Actor>() : nullptr;
            if (sourceActor && actor && !actor->IsDead(false)) actor->HandleHealthDamage(sourceActor, damage);
        });
        return RE::BSEventNotifyControl::kContinue;
    }
};
HitWatch hitWatch;
}

void Install(const char* plugin, unsigned reflectiveValue)
{
    auto* data = RE::TESDataHandler::GetSingleton();
    reflective = data ? b21tfa::forms::LookupForm<RE::ActorValueInfo>(reflectiveValue, plugin) : nullptr;
    if (reflective) RE::TESHitEvent::GetEventSource()->RegisterSink(&hitWatch);
    else spdlog::error("Enemy mutations: reflective phase actor value missing in {}", plugin);
}
void BeforeLoad() { ++generation; }
}
