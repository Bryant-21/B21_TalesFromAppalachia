#pragma once
#include "fusionhud/Abi.h"

#include <string>
#include <vector>

// The control prompts of the in-world placement modes (C.A.M.P., Survival Tent, Power Armor). Fusion HUD draws them as
// its prompt panel (FUSIONHUD_PromptPanel, claimed from the provider's advance).
namespace b21tfa::placementhud {

struct Prompt
{
    std::string key;
    std::string label;
};

// Shows - or, while already shown, re-fills - the panel. It stays up until Hide(), so callers do not repeat it on a
// timer the way an expiring HUD message needs.
void Show(std::string a_title, std::string a_subtitle, std::vector<Prompt> a_prompts);

// One-off line under the title, drawn in the hostile colour and expiring on its own; a HUD message while no panel shows.
void Status(std::string a_text);

void Hide();

// UI thread (the provider's advance): claims the panel while a mode shows it.
void Claim(FUSIONHUD_Overlays* a_out);

} // namespace b21tfa::placementhud
