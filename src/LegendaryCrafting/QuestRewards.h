#pragma once

namespace RE::BSScript { class IVirtualMachine; }

namespace b21tfa::legendarycrafting::QuestRewards {
    bool Register(RE::BSScript::IVirtualMachine* vm);
    void SetLoading(bool loading);
}
