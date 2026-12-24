#pragma once
#include <optional>

// Item locks are Fusion HUD's (its 'ILCK' co-save record). Tales asks it whether a stack is locked, and imports the
// locks older saves kept in Tales' own TFLK record. Selection names one stack for Tales' own stack actions.
namespace b21tfa::itemlocks {
inline constexpr std::uint32_t kSaveTag = 0x4B4C4654;  // TFLK: read once into Fusion HUD, no longer written
struct Selection {
    RE::ObjectRefHandle owner;
    RE::TESBoundObject* object{};
    RE::BSTSmartPointer<RE::BGSInventoryItem::Stack> stack;
    std::uint32_t count{};
    std::uint64_t generation{};
};
bool Locked(const RE::TESBoundObject*, const RE::ExtraDataList*);
std::optional<Selection> Select(RE::TESObjectREFR&, RE::TESBoundObject*, std::uint32_t);
std::optional<Selection> ExamineSelection(RE::ExamineMenu&, std::uint32_t);
bool Current(const Selection&);
bool LoadRecord(const F4SE::SerializationInterface*, std::uint32_t, std::uint32_t, std::uint32_t);
void Revert();
}
