#pragma once

namespace b21tfa::keypad {
bool RegisterPapyrus();
void Install();
void BeforeLoad();
// Digits this keypad's code takes, once Tales has read a code from it; 0 otherwise. Any thread.
std::int32_t CodeLength(RE::TESObjectREFR* keypad);
}
