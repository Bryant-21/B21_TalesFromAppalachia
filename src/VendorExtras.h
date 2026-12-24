#pragma once

namespace b21tfa::vendorextras {
inline constexpr std::uint32_t kRetiredRestockTag = 'CNEC';
// Legendary mod prices and vendor extras; only while B21_CND condition is on. kGameDataReady, main thread.
bool Install();
void Revert();
bool LoadRecord(const F4SE::SerializationInterface* serial, std::uint32_t type, std::uint32_t version, std::uint32_t length);
// B21CND_VendorStock: a legendary effect for a weapon B21_CND stocks ([Vendors] fLegendaryWeaponChance).
RE::BGSMod::Attachment::Mod* LegendaryVendorEffect(RE::TESBoundObject& weapon, bool specialty);
}
