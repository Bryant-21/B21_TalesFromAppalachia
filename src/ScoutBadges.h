#pragma once

namespace F4SE { class SerializationInterface; }
namespace b21tfa::scouts {
inline constexpr unsigned kSaveTag = 0x42534654;  // "TFSB"
// Older versions' legendary perk abilities also wrote this tag; its 2-byte version-1 records are Scout claims.
inline constexpr unsigned kLegacySaveTag = 0x42414654;
void Install();
void BeforeLoad();
void OnGameLoaded();
void Revert();
void Save(const F4SE::SerializationInterface* serial);
bool LoadRecord(const F4SE::SerializationInterface* serial, unsigned type, unsigned version, unsigned length);
}
