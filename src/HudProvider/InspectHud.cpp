#include "pch.h"
#include "HudProvider/Adapters.h"
#include "EquipmentBonuses.h"
#include "fusionhud/Provider.h"

// Tales' additions to Fusion HUD's inspect / workbench card: the unique gem, set pieces, the converted weapons' Charge
// Bonus scale. Fusion HUD itself lists Rename. B21_Legendary adds stars and effect lines, B21_CND the condition meter and Repair.
namespace b21tfa::fusionhudprovider {
namespace {
// BACUP writes FO76's full-charge damage bonus into FO4 MinPowerPerShot scaled by this;
// the card shows FO76's number.
constexpr double kConvertedMinPowerPerShotScale = 0.1;
}

void InspectItem(const FUSIONHUD_InspectSubject* subject, FUSIONHUD_InspectItem* out, FUSIONHUD_InspectEffectSink* sink)
{
    auto* object = subject && subject->object ? static_cast<RE::TESBoundObject*>(const_cast<void*>(subject->object)) : nullptr;
    if (!object) return;
    // BACUP scales FO76's full-charge bonus into FO4's minPowerPerShot.
    fusionhud::Claim(out, FUSIONHUD_INSPECT_CHARGE_SCALE, &FUSIONHUD_InspectItem::chargeScale,
                     1.0 / kConvertedMinPowerPerShotScale);
    if (b21tfa::equipmentbonuses::HasUnique(*object, static_cast<const RE::ExtraDataList*>(subject->extra)))
        fusionhud::Claim(out, FUSIONHUD_INSPECT_UNIQUE, &FUSIONHUD_InspectItem::unique, 1);
    const auto bonuses = b21tfa::equipmentbonuses::Read(*object, static_cast<const RE::ExtraDataList*>(subject->extra));
    if (bonuses.required > 0) {
        out->setItem = 1;
        out->setActive = bonuses.Active();
        out->set |= FUSIONHUD_INSPECT_SET;
    }
}

}
