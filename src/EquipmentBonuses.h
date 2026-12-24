#pragma once
#include <map>
#include <string>
#include <vector>

namespace b21tfa::equipmentbonuses {
    enum class BonusIcon { kNone, kUnique, kSet };

    struct BonusLine {
        std::string text;
        BonusIcon icon{BonusIcon::kNone};
    };

    struct EquipmentBonuses {
        bool unique{};
        int equipped{};
        int required{};
        std::vector<BonusLine> effects;

        [[nodiscard]] bool Active() const { return required > 0 && equipped >= required; }
    };

    EquipmentBonuses Read(RE::TESBoundObject& object, const RE::ExtraDataList* extra);
    bool IsUnique(const RE::BGSMod::Attachment::Mod& mod);
    bool HasUnique(RE::TESBoundObject& object, const RE::ExtraDataList* extra);
    std::map<std::string, std::uint8_t> EquippedCardRanks();
    void InstallCombat();
    std::vector<RE::SpellItem*> RetaliationSpells(RE::PlayerCharacter& player, RE::Actor& attacker, const RE::HitData& hit);
}
