#include "pch.h"
#include "ConsumeEvents.h"

#include "ScrapToStash.h"

namespace b21tfa::consumeevents {
namespace {
// shortcut: reaches sustenance's Consumed through its Papyrus binding; call it directly instead.
void ForwardToSustenance(RE::TESForm* item)
{
    auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
    if (vm)
        static_cast<RE::BSScript::IVirtualMachine*>(vm)->DispatchStaticCall("B21:B21_TFA_SustenanceNative", "Consumed",
            RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor>{}, item);
}

class Sink final : public RE::BSTEventSink<RE::TESEquipEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::TESEquipEvent& event, RE::BSTEventSource<RE::TESEquipEvent>*) override
    {
        if (!event.equipped || !event.actor || event.actor.get() != RE::PlayerCharacter::GetSingleton())
            return RE::BSEventNotifyControl::kContinue;
        auto* item = RE::TESForm::GetFormByID(event.baseObject);
        if (item && item->Is(RE::AlchemyItem::FORM_ID)) {
            scraptostash::Consumed(item);
            ForwardToSustenance(item);
        }
        return RE::BSEventNotifyControl::kContinue;
    }
};
Sink sink;
}

void Install()
{
    if (auto* source = RE::TESEquipEvent::GetEventSource()) source->RegisterSink(&sink);
    else spdlog::error("consume events: no equip event source; scrap to stash and sustenance miss aid items");
}
}
