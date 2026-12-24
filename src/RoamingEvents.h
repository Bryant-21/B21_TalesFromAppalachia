#pragma once

#include <cstdint>

namespace F4SE { class SerializationInterface; }

namespace b21tfa::roaming {
inline constexpr std::uint32_t kSaveTag = 0x42325245;  // 'B2RE'
void Install();
bool RegisterPapyrus();
void Revert();
void Save(const F4SE::SerializationInterface* serial);
bool LoadRecord(const F4SE::SerializationInterface* serial, std::uint32_t type, std::uint32_t version, std::uint32_t length);
}
