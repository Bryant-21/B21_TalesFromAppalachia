#include "pch.h"
#include "CatalogReaderSupport.h"
#include "EquipmentBonuses.h"
#include "ItemEffects.h"
#include "LegendaryApi.h"
#include "FormLookup.h"
#include "ScaleformTranslations.h"
#include "ItemRules.h"
#include "ItemRules.h"
#include "fusionframework/ConditionCatalog.h"
#include "CndBridge.h"
#include "ItemRules.h"
#include "fusionframework/WeaponTypes.h"
#include <RE/A/ActiveEffect.h>
#include "fusionframework/Paths.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <fstream>
#include <nlohmann/json.hpp>
#include <set>

namespace b21tfa::equipmentbonuses {
namespace {
struct Retaliation {
    RE::BGSPerk* perk;
    RE::SpellItem* spell;
    RE::EffectSetting* cooldown;
    RE::TESConditionItem* chance;
};
std::vector<Retaliation> retaliation;

RE::BGSMod::Attachment::Mod* LegacyUnique(RE::TESBoundObject& object)
{
    // SeventySix.esm keeps the old survival-reward base beside the new keyword-filtered laser template.
    return &object == forms::LookupForm<RE::TESObjectWEAP>(0x42B0CF, "SeventySix.esm") ?
        forms::LookupForm<RE::BGSMod::Attachment::Mod>(0x8EE1EB, "SeventySix.esm") : nullptr;
}

std::vector<RE::BGSMod::Attachment::Mod*> UniqueMods(RE::TESBoundObject& object, const RE::ExtraDataList* extra)
{
    std::vector<RE::BGSMod::Attachment::Mod*> result;
    const auto* mods = extra ? extra->GetByType<RE::BGSObjectInstanceExtra>() : nullptr;
    if (mods && mods->values) for (const auto& attached : mods->GetIndexData()) {
        if (attached.disabled) continue;
        auto* mod = RE::TESForm::GetFormByID<RE::BGSMod::Attachment::Mod>(attached.objectID);
        if (mod && IsUnique(*mod)) result.push_back(mod);
    }
    if (result.empty()) if (auto* mod = LegacyUnique(object)) result.push_back(mod);
    return result;
}

bool Contains(RE::TESBoundObject& object, const RE::ExtraDataList* extra, RE::TESForm* member)
{
    if (member == &object) return true;
    const auto* mods = extra ? extra->GetByType<RE::BGSObjectInstanceExtra>() : nullptr;
    if (mods && mods->values) for (const auto& attached : mods->GetIndexData())
        if (!attached.disabled && attached.objectID == member->formID) return true;
    return false;
}

std::vector<RE::TESForm*> Members(const RE::EnchantmentItem& enchantment)
{
    std::vector<RE::TESForm*> members;
    for (const auto* effect : enchantment.listOfEffects) {
        for (auto* condition = effect ? effect->conditions.head : nullptr; condition; condition = condition->next) {
            const auto& data = condition->data;
            if (static_cast<unsigned>(*data.functionData.function) != 182 || data.compareOr ||
                data.valueIsGlobal || data.condition != 0 || data.value != 1) continue;
            auto* form = static_cast<RE::TESForm*>(data.functionData.param[0]);
            if (form && std::ranges::find(members, form) == members.end()) members.push_back(form);
        }
    }
    return members;
}

void Replace(std::string& text, std::string_view token, std::string_view value)
{
    for (auto pos = text.find(token); pos != std::string::npos; pos = text.find(token, pos + value.size()))
        text.replace(pos, token.size(), value);
}

void Add(EquipmentBonuses& result, std::string text, BonusIcon icon)
{
    if (!text.empty() && std::ranges::none_of(result.effects, [&](const auto& line) { return line.text == text; }))
        result.effects.push_back({std::move(text), icon});
}

void DescribePerk(EquipmentBonuses& result, RE::BGSPerk& perk, BonusIcon icon)
{
    RE::BSString description;
    perk.TESDescription::GetDescription(description, &perk);
    Add(result, description.empty() ? perk.GetFullName() : description.c_str(), icon);
}

void Describe(EquipmentBonuses& result, const RE::MagicItem& enchantment, BonusIcon icon)
{
    for (unsigned index = 0; index < enchantment.listOfEffects.size(); ++index) {
        const auto* effect = enchantment.listOfEffects[index];
        if (!effect || !effect->effectSetting) continue;
        std::string text{effect->effectSetting->magicItemDescription.c_str()};
        float magnitude = effect->data.magnitude;
        if (const auto scaled = itemeffects::Describe(enchantment, index)) {
            magnitude = scaled->current;
            Replace(text, "<+MAG.MAX>", std::format("{:+g}", scaled->maximum));
        }
        Replace(text, "<+MAG>", std::format("{:+g}", magnitude));
        Replace(text, "<MAG>", std::format("{:g}", magnitude));
        Replace(text, "<DUR>", std::format("{}", effect->data.duration));
        if (text.empty() && effect->effectSetting->data.perk)
            DescribePerk(result, *effect->effectSetting->data.perk, icon);
        Add(result, std::move(text), icon);
    }
}

void DescribeForm(EquipmentBonuses& result, RE::TESForm* form)
{
    if (!form) return;
    if (auto* perk = form->As<RE::BGSPerk>()) DescribePerk(result, *perk, BonusIcon::kUnique);
    if (auto* enchantment = form->As<RE::EnchantmentItem>()) Describe(result, *enchantment, BonusIcon::kUnique);
    if (auto* spell = form->As<RE::SpellItem>()) Describe(result, *spell, BonusIcon::kUnique);
}

const std::map<std::uint32_t, std::vector<RE::TESForm*>>& SourceBonusForms()
{
    // FO4 cannot retain FO76's direct perk-grant OMOD property. BACUP preserves it in this catalog.
    static const auto formsByMod = [] {
        std::map<std::uint32_t, std::vector<RE::TESForm*>> result;
        try {
            for (const auto& document : cnd::ConditionDocuments()) {
                try {
                    const auto catalog = itemrules::ConditionCatalog::Read(document);
                    const auto resolve = [&](std::uint32_t source) -> RE::TESForm* {
                        const auto target = catalog.targets.find(source);
                        return target == catalog.targets.end() ? nullptr : forms::LookupForm(target->second.objectID, target->second.plugin);
                    };
                    for (const auto& [source, attachment] : catalog.attachments) {
                        auto* form = resolve(source);
                        auto* mod = form ? form->As<RE::BGSMod::Attachment::Mod>() : nullptr;
                        if (!mod || !IsUnique(*mod)) continue;
                        auto& bonuses = result[mod->formID];
                        std::set<std::uint32_t> visited;
                        const auto visit = [&](auto&& self, std::uint32_t id) -> void {
                            if (!visited.insert(id).second) return;
                            const auto found = catalog.attachments.find(id);
                            if (found == catalog.attachments.end()) return;
                            for (const auto bonus : found->second.bonusForms)
                                if (auto* value = resolve(bonus); value &&
                                    (value->As<RE::BGSPerk>() || value->As<RE::SpellItem>() || value->As<RE::EnchantmentItem>()))
                                    bonuses.push_back(value);
                            for (const auto& child : found->second.includes)
                                if (!child.optional && !child.chooseOne && !child.minimumLevel) self(self, child.mod);
                        };
                        visit(visit, source);
                    }
                } catch (const std::exception& error) {
                    spdlog::warn("equipment bonus source catalog document unavailable: {}", error.what());
                }
            }
        } catch (const std::exception& error) {
            spdlog::warn("equipment bonus source catalog unavailable: {}", error.what());
        }
        return result;
    }();
    return formsByMod;
}
}

bool IsUnique(const RE::BGSMod::Attachment::Mod& mod)
{
    auto* keyword = RE::BGSKeyword::GetTypedKeywordByIndex(RE::KeywordType::kAttachPoint, mod.attachPoint.keywordIndex);
    return keyword && keyword == forms::LookupForm<RE::BGSKeyword>(0x47A264, "SeventySix.esm");
}

bool HasUnique(RE::TESBoundObject& object, const RE::ExtraDataList* extra)
{
    // ap_customName also carries name-only overrides (paints, Daily Ops mutation names); FO76's uniques are the mods there
    // that add ObjectTypeUnique.
    static RE::BGSKeyword* unique{};
    if (!unique) unique = forms::LookupForm<RE::BGSKeyword>(0x8CB7F9, "SeventySix.esm");
    if (!unique) return false;
    return std::ranges::any_of(UniqueMods(object, extra), [](RE::BGSMod::Attachment::Mod* mod) {
        return std::ranges::any_of(mod->GetBuffer<RE::BGSMod::Property::Mod>(1), [](const auto& property) {
            return property.target == 31 && property.type == RE::BGSMod::Property::TYPE::kForm &&
                (property.op == RE::BGSMod::Property::OP::kAdd || property.op == RE::BGSMod::Property::OP::kSet) &&
                property.data.form == unique;
        });
    });
}

void InstallCombat()
{
    if (!retaliation.empty()) return;
    const std::array<std::pair<unsigned, std::vector<unsigned>>, 3> bindings{{
        {0x5535F2, {0x5535F1, 0x5617E2, 0x5617E3, 0x5ACB20}},
        {0x5535F5, {0x5535F4, 0x564071}},
        {0x6F4D1E, {0x6F4DB0}}}};
    for (const auto& [id, spells] : bindings) {
        auto* perk = forms::LookupForm<RE::BGSPerk>(id, "SeventySix.esm");
        if (!perk || perk->perkEntries.size() != spells.size()) continue;
        std::vector<RE::BGSPerkEntry*> retained;
        for (std::size_t i = 0; i < spells.size(); ++i) {
            auto* entry = perk->perkEntries[static_cast<unsigned>(i)];
            retained.push_back(entry);
            if (!entry) continue;
            const auto* table = *reinterpret_cast<std::uintptr_t**>(entry);
            if (reinterpret_cast<unsigned(*)(const void*)>(table[4])(entry) != 2) continue;
            auto* data = reinterpret_cast<void*(*)(const void*)>(table[2])(entry);
            if (!data) continue;
            const auto* dataTable = *reinterpret_cast<std::uintptr_t**>(data);
            if (reinterpret_cast<unsigned(*)(const void*)>(dataTable[1])(data) != 5) continue;
            auto* spell = forms::LookupForm<RE::SpellItem>(spells[i], "SeventySix.esm");
            if (!spell) continue;
            // Same OG/AE spell parameter layout validated by PerkCardAbilities.
            *reinterpret_cast<RE::SpellItem**>(static_cast<std::byte*>(data) + 0x18) = spell;
            const auto point = *(reinterpret_cast<const std::uint8_t*>(entry) + 0x10);
            auto* conditions = *reinterpret_cast<RE::TESCondition**>(reinterpret_cast<std::byte*>(entry) + 0x20);
            if (id == 0x5535F5 && point == 51 && conditions)
                for (auto* check = conditions[2].head; check; check = check->next)
                    if (static_cast<unsigned>(*check->data.functionData.function) == 854) {
                        check->data.functionData.function = RE::SCRIPT_OUTPUT::kScript_HasMagicEffect;
                        check->data.functionData.param[0] = forms::LookupForm<RE::EffectSetting>(0x6361A1, "SeventySix.esm");
                    }
            if (point != 193) continue;
            RE::TESConditionItem* chance = nullptr;
            for (auto* check = conditions ? conditions[0].head : nullptr; check; check = check->next)
                if (static_cast<unsigned>(*check->data.functionData.function) == 77) chance = check;
            if (id == 0x6F4D1E && !chance) continue;
            retaliation.push_back({perk, spell,
                id == 0x5535F5 ? forms::LookupForm<RE::EffectSetting>(0x6361A0, "SeventySix.esm") : nullptr, chance});
            retained.pop_back();
        }
        perk->perkEntries.clear();
        for (auto* entry : retained) perk->perkEntries.push_back(entry);
    }
    spdlog::info("equipment bonuses: {} incoming-hit spell adapters", retaliation.size());
}

std::vector<RE::SpellItem*> RetaliationSpells(RE::PlayerCharacter& player, RE::Actor& attacker, const RE::HitData& hit)
{
    std::vector<RE::SpellItem*> result;
    const auto* weapon = hit.weapon.object ? hit.weapon.object->As<RE::TESObjectWEAP>() : nullptr;
    const auto* data = hit.weapon.instanceData ? static_cast<const RE::TESObjectWEAP::InstanceData*>(hit.weapon.instanceData.get()) :
        weapon ? &weapon->weaponData : nullptr;
    const auto type = data ? *data->type : RE::WEAPON_TYPE::kHandToHand;
    if (hit.flags.any(RE::HitData::Flag::kExplosion, RE::HitData::Flag::kBash, RE::HitData::Flag::kTimedBash) ||
        (type != RE::WEAPON_TYPE::kHandToHand && !itemrules::IsMeleeWeaponType(type))) return result;
    for (const auto& binding : retaliation) {
        RE::TESConditionItem has{};
        has.data.value = 1;
        has.data.functionData.function = RE::SCRIPT_OUTPUT::kScript_HasPerk;
        has.data.functionData.param[0] = binding.perk;
        if (!has.IsTrue(&player, &player) || (binding.chance && !binding.chance->IsTrue(&player, &player))) continue;
        bool cooling = false;
        if (binding.cooldown) if (auto* effects = attacker.GetActiveEffectList())
            for (const auto& effect : effects->data)
                if (effect && effect->effect && effect->effect->effectSetting == binding.cooldown) cooling = true;
        if (!cooling) result.push_back(binding.spell);
    }
    return result;
}

std::map<std::string, std::uint8_t> EquippedCardRanks()
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* value = forms::LookupForm<RE::ActorValueInfo>(0x900A59, "SeventySix.esm");
    auto ranks = itemeffects::WornCardRanks();
    if (!player || !value) return ranks;
    RE::BGSObjectInstance equipped{nullptr, nullptr};
    player->GetEquippedItem(&equipped, RE::BGSEquipIndex{0});
    auto* weapon = equipped.object ? equipped.object->As<RE::TESObjectWEAP>() : nullptr;
    if (!weapon) return ranks;
    const auto* data = equipped.instanceData ? static_cast<const RE::TESObjectWEAP::InstanceData*>(equipped.instanceData.get()) : &weapon->weaponData;
    if (data->actorValues) for (const auto& entry : *data->actorValues) {
        if (entry.first == value && std::isfinite(entry.second.f) && entry.second.f > 0)
            { ranks["35206C:SeventySix.esm"] = static_cast<std::uint8_t>(std::clamp(entry.second.f, 0.0F, 3.0F)); return ranks; }
    }
    if (auto* mod = LegacyUnique(*weapon)) for (const auto& property : mod->GetBuffer<RE::BGSMod::Property::Mod>(1)) {
        if (property.target == 94 && property.type == RE::BGSMod::Property::TYPE::kPair &&
            property.op == RE::BGSMod::Property::OP::kAdd && property.data.fv.formID == value->formID &&
            std::isfinite(property.data.fv.value) && property.data.fv.value >= 1)
            { ranks["35206C:SeventySix.esm"] = static_cast<std::uint8_t>(std::clamp(property.data.fv.value, 1.0F, 3.0F)); return ranks; }
    }
    return ranks;
}

EquipmentBonuses Read(RE::TESBoundObject& object, const RE::ExtraDataList* extra)
{
    EquipmentBonuses result;
    if (!object.As<RE::TESObjectWEAP>() && !object.As<RE::TESObjectARMO>()) return result;
    for (auto* mod : UniqueMods(object, extra)) {
        result.unique = true;
        RE::BSString description;
        mod->TESDescription::GetDescription(description, mod);
        Add(result, description.c_str(), BonusIcon::kUnique);
        const auto source = SourceBonusForms().find(mod->formID);
        if (source != SourceBonusForms().end()) for (auto* form : source->second) DescribeForm(result, form);
        for (const auto& property : mod->GetBuffer<RE::BGSMod::Property::Mod>(1)) {
            if (property.type == RE::BGSMod::Property::TYPE::kForm &&
                (property.op == RE::BGSMod::Property::OP::kAdd || property.op == RE::BGSMod::Property::OP::kSet))
                DescribeForm(result, property.data.form);
            if (property.target != 94 || property.type != RE::BGSMod::Property::TYPE::kPair ||
                property.op != RE::BGSMod::Property::OP::kAdd) continue;
            auto* value = RE::TESForm::GetFormByID<RE::ActorValueInfo>(property.data.fv.formID);
            if (!value) continue;
            // These effects have no text, so the card names the actor value the mod adds
            // ("Damage to Cryptids"). The magnitude is a curve table the conversion drops.
            // GetFormEditorID, not CommonLib's AVIF formEditorID member: that is the AE offset (0x88); OG keeps it at 0x68.
            const char* editorID = value->GetFormEditorID();
            if (!editorID || !std::string_view{editorID}.ends_with("Rank")) {
                const std::string name{value->GetFullName() ? value->GetFullName() : ""};
                if (!name.empty())
                    Add(result, property.data.fv.value != 0 ? std::format("{} {:+g}%", name, property.data.fv.value) : name, BonusIcon::kUnique);
                continue;
            }
            if (property.data.fv.value == 0) continue;
            std::string text = translations::Translate("$B21_TFA_UniquePerkRank");
            Replace(text, "{rank}", std::format("{:g}", property.data.fv.value));
            Replace(text, "{perk}", value->GetFullName());
            Add(result, std::move(text), BonusIcon::kUnique);
        }
    }
    if (!object.As<RE::TESObjectARMO>()) return result;

    // Membership comes from the converted enchantment's expanded source conditions.
    for (const auto id : {0x551FF8u, 0x5535EEu, 0x6F4DB7u, 0x6D7187u, 0x5535EFu, 0x6D7186u, 0x793E4Eu}) {
        auto* enchantment = forms::LookupForm<RE::EnchantmentItem>(id, "SeventySix.esm");
        if (!enchantment) continue;
        const auto members = Members(*enchantment);
        if (members.empty() || std::ranges::none_of(members, [&](auto* member) { return Contains(object, extra, member); })) continue;
        result.required = static_cast<int>(members.size());
        auto* player = RE::PlayerCharacter::GetSingleton();
        std::set<RE::TESForm*> equipped;
        if (player && player->inventoryList) {
            RE::BSAutoReadLock lock{player->inventoryList->rwLock};
            for (auto& item : player->inventoryList->data) {
                if (!item.object || !item.object->As<RE::TESObjectARMO>()) continue;
                for (auto* stack = item.stackData.get(); stack; stack = stack->nextStack.get()) {
                    if (!stack->IsEquipped()) continue;
                    for (auto* member : members) if (Contains(*item.object, stack->extra.get(), member)) equipped.insert(member);
                }
            }
        }
        result.equipped = static_cast<int>(equipped.size());
        Describe(result, *enchantment, BonusIcon::kSet);
        break;
    }
    if (auto* armor = object.As<RE::TESObjectARMO>(); armor && armor->formEnchanting)
        Describe(result, *armor->formEnchanting, BonusIcon::kNone);
    const auto* mods = extra ? extra->GetByType<RE::BGSObjectInstanceExtra>() : nullptr;
    if (mods && mods->values) for (const auto& attached : mods->GetIndexData()) {
        if (attached.disabled) continue;
        auto* mod = RE::TESForm::GetFormByID<RE::BGSMod::Attachment::Mod>(attached.objectID);
        if (!mod || IsUnique(*mod) || legendaryapi::StarSlot(mod)) continue;
        for (const auto& property : mod->GetBuffer<RE::BGSMod::Property::Mod>(1)) {
            if (property.type != RE::BGSMod::Property::TYPE::kForm || property.op != RE::BGSMod::Property::OP::kAdd || !property.data.form) continue;
            if (auto* enchantment = property.data.form->As<RE::EnchantmentItem>()) Describe(result, *enchantment, BonusIcon::kNone);
        }
    }
    return result;
}
}
