#pragma once

namespace RE { class TESObjectREFR; }
namespace b21tfa::exchange {
bool OpenPurveyor(RE::TESObjectREFR& reference);
bool RegisterPapyrus();
bool Install();
void Close();
}
