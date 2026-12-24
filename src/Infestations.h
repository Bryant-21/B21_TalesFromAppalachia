#pragma once

namespace b21tfa::infestations {
inline constexpr std::uint32_t kSaveTag = 0x42324946;
bool Install();
void BeforeLoad();
void OnGameLoaded();
void Revert();
void Save(const F4SE::SerializationInterface* serial);
bool LoadRecord(const F4SE::SerializationInterface* serial, std::uint32_t type,
    std::uint32_t version, std::uint32_t length);
}
