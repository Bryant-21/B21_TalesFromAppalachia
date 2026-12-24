#include "pch.h"
#include "MenuRefs.h"
#include "PerkCardCrafting.h"
#include "PerkCardCraftingRules.h"
#include "PerkCardCraftingCatalog.h"
#include "PerkCardCraftingNative.h"
#include "PerkCards.h"
#include "FormLookup.h"
#include "CndBridge.h"
#include "ItemRules.h"
#include "fusionframework/ItemInstance.h"

#include <RE/W/WorkbenchMenuBase.h>
#include "fusionframework/Hooks.h"
#include <fstream>
#include <optional>
#include <utility>
#include <vector>

namespace b21tfa::perkcrafting {
namespace {
using Requirements = RE::BSTArray<RE::BSTTuple<RE::TESForm*, RE::BGSTypedFormValuePair::SharedVal>>;
using AddFn = void (*)(RE::TESObjectREFR*, RE::TESBoundObject*, RE::BSTSmartPointer<RE::ExtraDataList>,
    std::uint32_t, RE::TESObjectREFR*, const RE::INSTANCE_FILTER*, RE::TESObjectREFR*);
using BuildFn = void (*)(RE::WorkbenchMenuBase*, bool);

struct Material {
    struct SourceCost { std::uint32_t normal{}, reduced{}; };
    RE::TESForm* object{};
    RecipeValue<std::uint32_t> count;
    std::optional<SourceCost> sourceCost;
};

struct Recipe {
    RE::BGSConstructibleObject* form{};
    RE::TESForm* created{};
    Requirements* required{};
    RecipeValue<std::uint32_t> quantity;
    std::vector<Material> materials;
    Item item;
    bool workshop{};
};

struct Craft {
    RE::TESBoundObject* object{};
    Item item;
    Ranks ranks;
};

std::vector<Recipe> recipes;
std::vector<RE::BGSKeyword*> ammoKeywords, chemKeywords, armorKeywords, powerArmorKeywords;
AddFn originalAdd{};
BuildFn originalBuild{};
bool installed{};
bool armorCostsReady{}, powerArmorCostsReady{};
bool armorHealthReady{}, powerArmorHealthReady{};
thread_local Craft crafting;

void Keywords(std::vector<RE::BGSKeyword*>& output, std::uint32_t id)
{
    for (const auto* plugin : {"Fallout4.esm", "SeventySix.esm"})
        if (auto* keyword = forms::LookupForm<RE::BGSKeyword>(id, plugin)) output.push_back(keyword);
}

bool HasAny(RE::TESForm* form, const std::vector<RE::BGSKeyword*>& keywords)
{
    auto* keywordForm = form ? form->As<RE::BGSKeywordForm>() : nullptr;
    if (!keywordForm) return false;
    return std::any_of(keywords.begin(), keywords.end(), [&](const auto* keyword) {
        return keywordForm->HasKeyword(keyword);
    });
}

Item ReadItem(RE::TESForm* form)
{
    return {HasAny(form,ammoKeywords), HasAny(form,chemKeywords),
        HasAny(form,armorKeywords), HasAny(form,powerArmorKeywords)};
}

bool IsWorkshop(const RE::BGSConstructibleObject& recipe)
{
    const auto* keyword = recipe.benchKeyword;
    const auto* editorID = keyword ? keyword->GetFormEditorID() : nullptr;
    return editorID && std::string_view{editorID}.starts_with("WorkshopWorkbench");
}

bool Current(const Recipe& recipe)
{
    if (recipe.form->createdItem != recipe.created || recipe.form->requiredItems != recipe.required) return false;
    if (!recipe.required) return recipe.materials.empty();
    if (recipe.required->size() != recipe.materials.size()) return false;
    for (std::uint32_t i = 0; i < recipe.required->size(); ++i)
        if ((*recipe.required)[i].first != recipe.materials[i].object) return false;
    return true;
}

void LoadRecipes()
{
    Keywords(ammoKeywords,0x0F4AE8);
    Keywords(chemKeywords,0x0F4AE7);
    Keywords(chemKeywords,0x0F4AEB);
    Keywords(chemKeywords,0x3078BD);
    Keywords(chemKeywords,0x06FA1B);
    Keywords(armorKeywords,0x0F4AE9);
    Keywords(powerArmorKeywords,0x04D8A1);
    auto* data = RE::TESDataHandler::GetSingleton();
    if (!data) return;
    for (auto* form : data->GetFormArray<RE::BGSConstructibleObject>()) {
        if (!form || form->IsDeleted() || !form->createdItem) continue;
        const auto item = ReadItem(form->createdItem);
        const auto workshop = IsWorkshop(*form);
        if (!item.ammunition && !item.chem && !item.armor && !item.powerArmor && !workshop) continue;
        Recipe recipe{form,form->createdItem,form->requiredItems,RecipeValue<std::uint32_t>{form->data.numConstructed},
            {},item,workshop};
        if (recipe.required)
            for (const auto& material : *recipe.required)
                recipe.materials.push_back({material.first,RecipeValue<std::uint32_t>{material.second.i},{}});
        recipes.push_back(std::move(recipe));
    }
}

RE::TESForm* Target(const CraftingCatalog& catalog, std::uint32_t source)
{
    const auto found = catalog.source.targets.find(source);
    return found == catalog.source.targets.end() ? nullptr : forms::LookupForm(found->second.objectID,found->second.plugin);
}

void LoadSourceCosts()
{
    bool armorIncomplete{}, powerIncomplete{}, armorHealthIncomplete{}, powerHealthIncomplete{};
    try {
        for (const auto& document : cnd::ConditionDocuments()) {
            try {
                const auto catalog = CraftingCatalog::Read(document);
                for (const auto& source : catalog.recipes) {
                    const auto object = catalog.source.equipment.find(source.object);
                    if (object == catalog.source.equipment.end() || !object->second.armor) continue;
                    auto* form = Target(catalog,source.form);
                    const auto found = std::find_if(recipes.begin(),recipes.end(),[&](const auto& recipe) { return recipe.form == form; });
                    if (found == recipes.end()) continue;
                    auto& recipe = *found;
                    bool valid = recipe.created == Target(catalog,source.object) && recipe.required &&
                        recipe.materials.size() == source.components.size() && object->second.level <= 65535;
                    auto* created = recipe.created->As<RE::TESBoundObject>();
                    if (itemrules::IsEligibleEquipment(created)) {
                        const auto health = cnd::CraftedMaximum(created,nullptr).has_value();
                        (recipe.item.powerArmor ? powerArmorHealthReady : armorHealthReady) |= health;
                        (recipe.item.powerArmor ? powerHealthIncomplete : armorHealthIncomplete) |= !health;
                    }
                    std::vector<Material::SourceCost> costs;
                    if (valid) for (const auto& material : recipe.materials) {
                        const auto component = std::find_if(source.components.begin(),source.components.end(),[&](const auto& entry) {
                            return Target(catalog,entry.form) == material.object;
                        });
                        if (component == source.components.end()) { valid = false; break; }
                        const auto level = static_cast<std::uint16_t>(object->second.level);
                        const auto normal = catalog.Cost(*component,level);
                        const auto reduced = catalog.Cost(*component,level / 2);
                        if (!normal || !reduced) { valid = false; break; }
                        costs.push_back({*normal,*reduced});
                    }
                    if (!valid) {
                        (recipe.item.powerArmor ? powerIncomplete : armorIncomplete) = true;
                        spdlog::warn("perk crafting: source material mapping incomplete for {:08X}",recipe.form->GetFormID());
                        continue;
                    }
                    for (std::size_t i = 0; i < costs.size(); ++i) recipe.materials[i].sourceCost = costs[i];
                    (recipe.item.powerArmor ? powerArmorCostsReady : armorCostsReady) = true;
                }
            } catch (const std::exception& error) {
                spdlog::warn("perk crafting: rejected catalog document: {}",error.what());
            }
        }
    } catch (const std::exception& error) {
        spdlog::error("perk crafting: source cost catalog enumeration failed: {}",error.what());
    }
    armorCostsReady = armorCostsReady && !armorIncomplete;
    powerArmorCostsReady = powerArmorCostsReady && !powerIncomplete;
    armorHealthReady = armorHealthReady && !armorHealthIncomplete;
    powerArmorHealthReady = powerArmorHealthReady && !powerHealthIncomplete;
}

void AddInventoryItem(RE::TESObjectREFR* owner, RE::TESBoundObject* object,
    RE::BSTSmartPointer<RE::ExtraDataList> extra, std::uint32_t count,
    RE::TESObjectREFR* oldContainer, const RE::INSTANCE_FILTER* filter, RE::TESObjectREFR* overrideRef)
{
    if (owner == RE::PlayerCharacter::GetSingleton() && object && object == crafting.object) {
        if (const auto maximum = cnd::CraftedMaximum(object,extra.get())) {
            const auto prior = itemrules::InstanceHealth(extra.get());
            const auto health = CraftedHealth(crafting.item,crafting.ranks,*maximum,prior);
            if (health != prior) {
                if (!extra) extra.reset(new RE::ExtraDataList());
                extra->SetHealthPerc(health);
            }
        }
    }
    originalAdd(owner,object,std::move(extra),count,oldContainer,filter,overrideRef);
}

void BuildConfirmed(RE::WorkbenchMenuBase* menu, bool ownerIsWorkbench)
{
    Refresh();
    const auto prior = crafting;
    const auto* choice = menu->QCurrentModChoiceData();
    if (choice && choice->recipe && choice->object && choice->recipe->createdItem == choice->object &&
        choice->object->As<RE::TESObjectARMO>()) {
        const auto ranks = CardRanks(perkcards::EffectiveCardRanks());
        crafting = {choice->object,ReadItem(choice->object),ranks};
    } else crafting = {};
    originalBuild(menu,ownerIsWorkbench);
    crafting = prior;
}

class MenuWatch : public RE::BSTEventSink<RE::MenuOpenCloseEvent> {
    RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent& event,
        RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
    {
        if (event.opening && (event.menuName == "CookingMenu" || event.menuName == "WorkshopMenu"))
            F4SE::GetTaskInterface()->AddTask([] { Refresh(); });
        return RE::BSEventNotifyControl::kContinue;
    }
};
}

bool Install()
{
    if (installed) return true;
    auto* ui = RE::UI::GetSingleton();
    if (!ui || !RE::TESDataHandler::GetSingleton() || !F4SE::GetTaskInterface()) return false;
    if (!fusionframework::hooks::Install({RE::ID::TESObjectREFR::AddInventoryItem,
            reinterpret_cast<void*>(&AddInventoryItem),reinterpret_cast<void**>(&originalAdd)},"perk crafting")) return false;
    REL::Relocation<std::uintptr_t> cooking{RE::VTABLE::CookingMenu[0]};
    originalBuild = reinterpret_cast<BuildFn>(cooking.write_vfunc(0x17,&BuildConfirmed));
    LoadRecipes();
    LoadSourceCosts();
    if (std::any_of(recipes.begin(),recipes.end(),[](const auto& recipe) { return recipe.workshop; }))
        for (const auto id : {0x393F4Au,0x3DF404u})
            if (auto* perk = forms::LookupForm<RE::BGSPerk>(id,"SeventySix.esm")) {
                const auto removed = RemoveContractorEntryPoints(perk->perkEntries);
                spdlog::info("perk crafting: removed {} erroneous telekinesis entries from Contractor {:06X}",removed,id);
            }
    static MenuWatch watch;
    ui->RegisterSink<RE::MenuOpenCloseEvent>(&watch);
    installed = true;
    spdlog::info("perk crafting: {} recipes bound; armor costs/condition={}/{}, power armor costs/condition={}/{}",
        recipes.size(),armorCostsReady,armorHealthReady,powerArmorCostsReady,powerArmorHealthReady);
    return true;
}

bool SupportsCard(std::string_view card)
{
    if (!installed) return false;
    if (card == "3BB50F:SeventySix.esm") return !ammoKeywords.empty();
    if (card == "3BD59C:SeventySix.esm") return !chemKeywords.empty();
    if (card == "3440D9:SeventySix.esm") return armorCostsReady && armorHealthReady && !armorKeywords.empty();
    if (card == "3440DB:SeventySix.esm") return powerArmorCostsReady && powerArmorHealthReady && !powerArmorKeywords.empty();
    if (card == "3E21E4:SeventySix.esm")
        return std::any_of(recipes.begin(),recipes.end(),[](const auto& recipe) { return recipe.workshop; });
    return false;
}

void Refresh()
{
    if (!installed) return;
    const auto ranks = CardRanks(perkcards::EffectiveCardRanks());
    const auto menuPointer = menurefs::Get("CookingMenu");
    auto* menu = static_cast<RE::WorkbenchMenuBase*>(menuPointer.get());
    bool menuChanged{};
    for (auto& recipe : recipes) {
        if (!Current(recipe)) continue;
        recipe.form->data.numConstructed = static_cast<std::uint16_t>(recipe.quantity.Apply(
            recipe.form->data.numConstructed,[&](auto base) { return ReturnQuantity(base,recipe.item,ranks); }));
        if (recipe.required)
            for (std::uint32_t i = 0; i < recipe.required->size(); ++i) {
                auto& current = (*recipe.required)[i].second.i;
                const auto prior = current;
                auto& material = recipe.materials[i];
                if (material.sourceCost && !material.count.Owns(current)) material.sourceCost.reset();
                current = material.count.Apply(current,[&](auto base) {
                    if (material.sourceCost) {
                        base = ReducedCreationLevel(recipe.item,ranks) ? material.sourceCost->reduced : material.sourceCost->normal;
                    }
                    return recipe.workshop ? WorkshopMaterialCount(base,ranks.contractor) : base;
                });
                if (menu && current != prior) for (auto& choice : menu->modChoiceArray) {
                    if (choice.recipe != recipe.form || !choice.requiredItems || choice.requiredItems == recipe.required) continue;
                    for (auto& requirement : *choice.requiredItems)
                        if (requirement.first == material.object && requirement.second.i == prior) {
                            requirement.second.i = current;
                            menuChanged = true;
                        }
                }
            }
    }
    if (menuChanged) menu->UpdateMenu();
}

void BeforeLoad()
{
    for (auto& recipe : recipes) {
        if (!Current(recipe)) continue;
        recipe.form->data.numConstructed = static_cast<std::uint16_t>(recipe.quantity.Restore(recipe.form->data.numConstructed));
        if (recipe.required)
            for (std::uint32_t i = 0; i < recipe.required->size(); ++i) {
                auto& current = (*recipe.required)[i].second.i;
                current = recipe.materials[i].count.Restore(current);
            }
    }
    crafting = {};
}
}
