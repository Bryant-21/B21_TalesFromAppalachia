#pragma once

#include <cstdint>

namespace F4SE {
class SerializationInterface;
}

namespace b21tfa::survivaltent {

inline constexpr std::uint32_t kSaveTag{ 0x544E4554 };  // "TENT"

bool Install();
bool Available();
void Open();
void Close();
void BeforeLoad();
void BeforeSave();
void OnGameLoaded();

void Save(const F4SE::SerializationInterface* a_serial);
bool LoadRecord(const F4SE::SerializationInterface* a_serial, std::uint32_t a_type,
                std::uint32_t a_version, std::uint32_t a_length);
void Revert();

} // namespace b21tfa::survivaltent
