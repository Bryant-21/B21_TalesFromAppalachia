#include "pch.h"
#include "HudProvider/Adapters.h"
#include "CombatPerkStacks.h"
#include "Diseases.h"
#include "GameIDs.h"
#include "FormLookup.h"
#include "LegendaryPerkAbilities.h"
#include "TeamPerkPassives.h"
#include "TeamPerkSupport.h"
#include "fusionhud/Provider.h"

#include <algorithm>
#include <array>

namespace b21tfa::fusionhudprovider {
namespace {
// Converted FO4 keywords carry no icon name; the keyword-to-icon links live here.
struct IconKeyword { std::uint32_t id; const char* icon; const RE::BGSKeyword* keyword; };
std::array<IconKeyword, 22> iconKeywords{{
    {0x033AF2, "MutationIcon", nullptr}, {0x001EAE, "DiseaseIcon", nullptr}, {0x50FBFE, "RadiationIcon", nullptr},
    {0x001EAF, "HungerIcon", nullptr}, {0x001EB1, "ThristIcon", nullptr}, {0x50CBBB, "ChemsIcon", nullptr},
    {0x4FA7C3, "AlcoholIcon", nullptr}, {0x4FA7C4, "StealthBoyIcon", nullptr}, {0x50E532, "EncumberedIcon", nullptr},
    {0x50F98D, "TrackingDartIcon", nullptr}, {0x4F87FF, "HealingFromItemIcon", nullptr},
    {0x50F88A, "CandyBucketIcon", nullptr}, {0x7A769E, "FeralIcon", nullptr},
    {0x3D3668, "DrinkSodaIcon", nullptr}, {0x3D3669, "DrinkTeaIcon", nullptr}, {0x3D3667, "DrinkGenericIcon", nullptr},
    {0x83DB47, "LifeSaverIcon", nullptr}, {0x83DB48, "EMTIcon", nullptr}, {0x83DB49, "PARebootIcon", nullptr},
    {0x852E7D, "ScoutsCourageIcon", nullptr}, {0x868BD1, "PerkIcon", nullptr}, {0x3C7B1C, "GenericEffectIcon", nullptr}}};
constexpr std::array kNativeIcons{
    "UnknownIcon", "radialIconEmpty", "PistolIcon", "LaserPistolIcon", "PlasmaPistolIcon",
    "ShotgunIcon", "RifleIcon", "AssaultRifleIcon", "GaussRifleIcon", "LaserMusketIcon",
    "LaserRifleIcon", "PlasmaRifleIcon", "OneHandMeleeIcon", "TwoHandMeleeIcon", "HandToHandIcon",
    "MissileLauncherIcon", "FatmanIcon", "MinigunIcon", "GatlingLaserIcon", "CryolatorIcon",
    "FlamerIcon", "FlareGunIcon", "GammaGunIcon", "JunkJetIcon", "RailwayRifleIcon", "SyringerIcon",
    "BroadsiderIcon", "AlienBlasterIcon", "RipperIcon", "ShishkebabIcon", "ThrownWeaponIcon",
    "MineIcon", "BottlecapMineIcon", "CryoMineIcon", "CryoGrenadeIcon", "PlasmaMineIcon",
    "PlasmaGrenadeIcon", "PulseMineIcon", "PulseGrenadeIcon", "MolotovIcon", "NukaGrenadeIcon",
    "RepairKitIcon", "SurgeryKitIcon", "ArmorIcon", "GlovesIcon", "HelmetIcon", "BookIcon",
    "ClothesIcon", "AmmoIcon", "AdrenalineIcon", "DiseaseIcon", "SleepIcon", "HungerIcon",
    "ThirstIcon", "ChemsIcon", "StimpakIcon", "FoodIcon", "AlcoholIcon", "StealthBoyIcon", "UnknownIcon"
};
static_assert(kNativeIcons.size() == static_cast<unsigned>(RE::PipboyInventoryData::ITEM_ICON_ID::kMax) + 1);

// The stock effect card category of a consumable (PipboyInventoryData's item icon name).
const char* StockIcon(RE::TESBoundObject* object)
{
    using GetIcon = std::uint32_t (*)(RE::TESForm*, const RE::BGSInventoryItem::Stack*);
    static REL::Relocation<GetIcon> getIcon{ids::PipboyInventoryData::GetItemIconID};
    const auto id = getIcon(object, nullptr);
    return id < kNativeIcons.size() && id > 1 ? kNativeIcons[id] : "UnknownIcon";
}
const RE::BGSKeyword* hideKeyword{};
std::array<const RE::BGSKeyword*, 3> colorKeywords{};

void Card(FUSIONHUD_EffectSink* sink, const char* icon, float remaining, int stacks = 0)
{
    const FUSIONHUD_EffectCard card{sizeof(FUSIONHUD_EffectCard), icon, 0, remaining, stacks};
    sink->add(sink->host, &card);
}
}

void EffectsInstall()
{
    for (auto& row : iconKeywords) row.keyword = forms::LookupForm<RE::BGSKeyword>(row.id, "SeventySix.esm");
    hideKeyword = forms::LookupForm<RE::BGSKeyword>(0x180AEE, "SeventySix.esm");
    constexpr std::array<std::uint32_t, 3> colors{0x001EC9, 0x002144, 0x001ECA};  // SURV_Icon_ColorRed/Orange/Yellow
    for (std::size_t i = 0; i < colors.size(); ++i) colorKeywords[i] = forms::LookupForm<RE::BGSKeyword>(colors[i], "SeventySix.esm");
}

void EffectInfo(const void* opaque, FUSIONHUD_Effect* out)
{
    const auto* active = static_cast<const RE::ActiveEffect*>(opaque);
    if (!active || !active->effect || !active->effect->effectSetting) return;
    auto* setting = active->effect->effectSetting;
    const auto has = [&](const RE::BGSKeyword* keyword) {
        return keyword && ((active->spell && static_cast<const RE::BGSKeywordForm*>(active->spell)->HasKeyword(keyword)) ||
            setting->HasKeyword(keyword));
    };
    if (has(hideKeyword)) {
        fusionhud::Claim(out, FUSIONHUD_EFFECT_HIDE, &FUSIONHUD_Effect::hide, 1);
        return;
    }
    const auto icon = std::find_if(iconKeywords.begin(), iconKeywords.end(), [&](const IconKeyword& row) { return has(row.keyword); });
    if (icon != iconKeywords.end()) {
        out->icon = icon->icon;
        out->set |= FUSIONHUD_EFFECT_ICON;
        fusionhud::Claim(out, FUSIONHUD_EFFECT_NEGATIVE, &FUSIONHUD_Effect::negative, std::any_of(colorKeywords.begin(), colorKeywords.end(), has));
    }
    // The stock card category a consumable falls under, which keyworded consumables stand in for.
    if (auto* consumable = active->spell ? active->spell->As<RE::AlchemyItem>() : nullptr) {
        out->replaces = StockIcon(consumable);
        out->set |= FUSIONHUD_EFFECT_REPLACES;
    }
}

void EffectCards(FUSIONHUD_EffectSink* sink)
{
    const auto [bulletStorm, onslaught] = combatperks::CurrentStacks();
    for (const int stacks : {static_cast<int>(bulletStorm), static_cast<int>(onslaught)})
        if (stacks > 0) Card(sink, "OnslaughtIcon", -1, stacks);
    // FO76's at-risk cue: the disease icon in the normal colour while in toxic air or risky water.
    if (diseases::AtRisk()) Card(sink, "DiseaseIcon", -1);
    if (teamperks::HasActiveBonus()) Card(sink, "PerkIcon", -1);
    if (const float cooldown = teamsupport::EMTCooldown(); cooldown > 0) Card(sink, "EMTIcon", std::clamp(cooldown / 180, 0.0F, 1.0F));
    const auto reboot = legendary::abilities::PowerArmorRebootCooldown();
    if (reboot.remaining > 0 && reboot.total > 0) Card(sink, "PARebootIcon", std::clamp(reboot.remaining / reboot.total, 0.0F, 1.0F));
}
}
