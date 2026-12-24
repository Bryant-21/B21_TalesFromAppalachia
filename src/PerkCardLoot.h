#pragma once

#include <cstdint>
#include <string_view>

namespace RE { class TESObjectREFR; }
namespace F4SE { class SerializationInterface; }

namespace b21tfa::perkloot {
bool Install();
void BeforeLoad();
void OnGameLoaded();
void Revert();
void Save(const F4SE::SerializationInterface* serial);
bool LoadRecord(const F4SE::SerializationInterface* serial, std::uint32_t type,
    std::uint32_t version, std::uint32_t length);
bool Ready(std::string_view card, unsigned rank);
void ApplyToContainer(RE::TESObjectREFR& container);
}
