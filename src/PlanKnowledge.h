#pragma once

namespace RE { class BGSConstructibleObject; class TESBoundObject; }

namespace b21tfa::plans
{
    bool Install();
    void OnGameLoaded();
    bool RecipeIsKnown(const RE::BGSConstructibleObject& recipe);
    bool PlanIsKnown(const RE::TESBoundObject* book);
}
