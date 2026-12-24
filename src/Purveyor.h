#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace RE { class TESObjectREFR; class TESObjectMISC; }
namespace b21tfa::exchange::purveyor {
// stars == 0 sells the list's item as rolled, for named weapons that carry their own effects.
// itemID != 0 sells that MISC directly instead of rolling a list.
struct Offer {
    std::string name;
    std::uint32_t price{}, stars{}, listID{};
    std::string plugin{"SeventySix.esm"};
    std::uint32_t itemID{};
};
void Install();
bool IsVendor(RE::TESObjectREFR* reference);
std::vector<Offer> Offers();
RE::TESObjectMISC* Preview(const Offer& offer);
bool Purchase(const Offer& offer, RE::TESObjectMISC* currency);
}
