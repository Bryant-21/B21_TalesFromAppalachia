#pragma once

#include "ItemRules.h"
#include "fusionframework/ConditionCatalog.h"
#include "PerkCardCraftingRules.h"

namespace b21tfa::perkcrafting {

struct SourceCreationRecipe {
    struct Component { std::uint32_t form{}, count{}, curve{}; };
    std::uint32_t form{}, object{};
    std::vector<Component> components;
};

class CraftingCatalog {
public:
    itemrules::ConditionCatalog source;
    std::vector<SourceCreationRecipe> recipes;
    std::unordered_map<std::uint32_t, std::unordered_map<std::uint32_t, std::uint32_t>> levelCurves;

    static CraftingCatalog Read(const nlohmann::json& document)
    {
        if (document.at("settings").value("crafting_cost_schema", 0) != 1)
            throw std::runtime_error("Missing source crafting component curve metadata; reconvert source catalog");
        CraftingCatalog result;
        result.source = itemrules::ConditionCatalog::Read(document);
        for (const auto& record : document.at("records")) {
            const auto kind = record.at("signature").get<std::string>();
            if (kind != "COBJ" && kind != "CMPO") continue;
            const auto id = itemrules::ParseHex(record.at("source_form_id").get<std::string>());
            SourceCreationRecipe recipe{.form = id};
            for (const auto& saved : record.at("fields")) {
                itemrules::SourceField field{saved.at("signature").get<std::string>(), {}};
                const auto hex = saved.at("hex").get<std::string>();
                if (hex.size() % 2) throw std::runtime_error("Odd source crafting field length");
                for (std::size_t i = 0; i < hex.size(); i += 2)
                    field.bytes.push_back(static_cast<std::uint8_t>(itemrules::ParseHex(std::string_view{hex}.substr(i,2))));
                if (kind == "COBJ") {
                    if (field.signature == "CNAM") recipe.object = field.Unsigned();
                    if (field.signature == "FVPA") {
                        if (field.bytes.size() % 12) throw std::runtime_error("Invalid source crafting components");
                        for (std::size_t i = 0; i < field.bytes.size(); i += 12)
                            recipe.components.push_back({field.Unsigned(i),field.Unsigned(i+4),field.Unsigned(i+8)});
                    }
                } else if (field.signature == "ILAC") {
                    if (field.bytes.size() % 8) throw std::runtime_error("Invalid source component level curves");
                    for (std::size_t i = 0; i < field.bytes.size(); i += 8)
                        result.levelCurves[id].emplace(field.Unsigned(i),field.Unsigned(i+4));
                }
            }
            if (recipe.object && !recipe.components.empty()) result.recipes.push_back(std::move(recipe));
        }
        return result;
    }

    std::optional<std::uint32_t> Cost(const SourceCreationRecipe::Component& component, std::uint16_t level) const
    {
        constexpr std::uint32_t armorSignature = 0x4f4d5241;
        std::optional<float> leveled;
        if (level) {
            const auto found = levelCurves.find(component.form);
            if (found != levelCurves.end()) {
                const auto curve = found->second.find(armorSignature);
                if (curve != found->second.end()) leveled = source.Curve(curve->second,static_cast<float>(level));
            }
        }
        return CreationMaterialCount(component.count,source.Curve(component.curve,static_cast<float>(component.count)),leveled);
    }
};

}
