#pragma once

// Gives converted FO76 benches back the mode FO4 dropped: Modify at the Tinker's bench, Craft at
// weapons and armor benches. Q / View switches between CookingMenu and ExamineMenu while seated.
namespace b21tfa::workbenchmodes {
bool Install();
bool OpenScrap(RE::TESObjectREFR*);
}
