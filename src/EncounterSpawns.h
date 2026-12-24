#pragma once

#include <cstdint>

namespace F4SE { class SerializationInterface; }

namespace b21tfa::encounters {

void Install();
void OnGameLoaded();
void Revert();
void Save(const F4SE::SerializationInterface* serial);
bool LoadRecord(const F4SE::SerializationInterface* serial, std::uint32_t type, std::uint32_t version, std::uint32_t length);
// Thread-safe. True when the ESS roll gave the location this keyword.
bool LocationHasRolledKeyword(const RE::BGSLocation* location, const RE::BGSKeyword* keyword);
// Thread-safe. The keyword the ESS roll gave the location on one axis (0 = main), or null.
RE::BGSKeyword* RolledKeyword(const RE::BGSLocation* location, std::size_t axis);

}
