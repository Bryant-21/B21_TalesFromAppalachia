#pragma once

// Offline behaviour for FO76 CAMP dispensers (kegs, bowls, gift tree, Nuka-Cola vending machine).
namespace b21tfa::campdispensers {
inline constexpr std::uint32_t kSaveTag = 0x50444654;  // "TFDP"
bool Install();
void Revert();
void Save(const F4SE::SerializationInterface* serial);
bool LoadRecord(const F4SE::SerializationInterface* serial, std::uint32_t type, std::uint32_t version, std::uint32_t length);
}
