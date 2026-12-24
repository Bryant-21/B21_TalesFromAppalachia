#include "pch.h"
#include "CompanionProgression.h"
#include "CurrencyNotifications.h"
#include "HotkeyCatalog.h"
#include "HudProvider/Adapters.h"
#include "PetMenu.h"
#include "Pets.h"
#include "PipboyTabs76/core/CollectionsRows.h"
#include "ScaleformTranslations.h"
#include "UiText.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <string>

// The FO76 STAT tabs (COLLECTIONS, PETS, COMPANIONS) on Fusion HUD's provider tabs: Tales serves the rows, detail lines
// and hints, Fusion HUD draws them and sends the cursor and keys back.
namespace b21tfa::fusionhudprovider {
namespace {
using Json = nlohmann::json;

// Indexed by pets::Species (dog, cat, radhog, deathclaw); the groups are listed A-Z.
constexpr std::array kSpecies{"DOG", "CAT", "RADHOG", "DEATHCLAW"};
constexpr std::array<std::size_t, kSpecies.size()> kSpeciesOrder{1, 3, 0, 2};
std::array<bool, kSpecies.size()> g_collapsed{};

// Species group rows; a pet's id is its home reference's form id, never this low.
std::uint32_t GroupId(std::size_t group) { return static_cast<std::uint32_t>(group) + 1; }

std::string Text(std::string_view key, const char* english) { return translations::TranslateOr(key, english); }

void Row(FUSIONHUD_PipboyTabSink* sink, std::uint32_t id, const std::string& text, int indent = 0, bool header = false)
{
    const FUSIONHUD_PipboyTabRow row{sizeof(row), id, text.c_str(), indent, header ? 1 : 0};
    sink->row(sink->host, &row);
}

void Line(FUSIONHUD_PipboyTabSink* sink, const std::string& text, float meter = -1, float marker = -1, const std::string& value = {})
{
    const FUSIONHUD_PipboyTabLine line{sizeof(line), text.c_str(), meter, marker, value.c_str()};
    sink->line(sink->host, &line);
}

void Hint(FUSIONHUD_PipboyTabSink* sink, const char* action, const char* key, const char* gamepad, const std::string& label,
          std::uint32_t keyCode, std::uint32_t padCode)
{
    const FUSIONHUD_PipboyTabHint hint{sizeof(hint), action, key, gamepad, label.c_str(), keyCode, padCode, 1};
    sink->hint(sink->host, &hint);
}

float Fraction(double value, double start, double end) { return end > start ? static_cast<float>(std::clamp((value - start) / (end - start), 0.0, 1.0)) : 1.0F; }

void Collections(std::uint32_t selected, FUSIONHUD_PipboyTabSink* sink)
{
    const auto rows = pipboytabs::core::BuildCollectionRows(currency::Snapshot());
    for (std::uint32_t i = 0; i < rows.size(); ++i)
        Row(sink, i, std::format("{}  {}", translations::Translate(rows[i].name), rows[i].amount));
    if (selected >= rows.size()) return;
    const auto& row = rows[selected];
    Line(sink, translations::Translate(row.name));
    const auto limit = row.max ? std::to_string(row.max) : Text("$B21_TFA_Unlimited", "UNLIMITED");
    Line(sink, std::format("{}: {} / {}", Text("$B21_TFA_Capacity", "CAPACITY"), row.amount, limit),
         row.max ? std::min(1.0F, static_cast<float>(row.amount) / static_cast<float>(row.max)) : -1.0F);
}

const Json* PetOf(const Json& pets, std::uint32_t id)
{
    for (const auto& pet : pets)
        if (pet.value("id", 0U) == id) return &pet;
    return nullptr;
}

void Pets(std::uint32_t selected, FUSIONHUD_PipboyTabSink* sink)
{
    const auto state = pets::Snapshot();
    const auto& pets = state.contains("pets") && state["pets"].is_array() ? state["pets"] : Json::array();
    const bool progression = state.value("progressionAvailable", false);
    for (const auto group : kSpeciesOrder) {
        std::vector<const Json*> members;
        for (const auto& pet : pets)
            if (pet.value("species", 99U) == group) members.push_back(&pet);
        if (members.empty()) continue;
        Row(sink, GroupId(group), Text(std::format("$B21_TFA_PetSpecies_{}", kSpecies[group]), kSpecies[group]), 0, true);
        if (g_collapsed[group]) continue;
        std::ranges::sort(members, [](const Json* a, const Json* b) {
            return std::ranges::lexicographical_compare(a->value("name", std::string{}), b->value("name", std::string{}), {},
                                                        [](unsigned char c) { return std::tolower(c); }, [](unsigned char c) { return std::tolower(c); });
        });
        for (const auto* pet : members)
            Row(sink, pet->value("id", 0U),
                pet->value("world", false) ? pet->value("name", std::string{}) + " *" :
                pet->value("stored", false) ? i18n::Format("{} (stored)", pet->value("name", std::string{})) : pet->value("name", std::string{}), 1);
    }
    const auto* pet = PetOf(pets, selected);
    if (!pet && !pets.empty()) pet = &pets.front();
    if (!pet) {
        Line(sink, i18n::Text("Build a pet home in your CAMP to adopt a pet."));
        return;
    }
    const auto hp = pet->value("hp", 0.0), maxHP = pet->value("maxHP", 0.0);
    const auto xp = pet->value("xp", 0.0), start = pet->value("xpStart", 0.0), next = pet->value("xpNext", 0.0);
    const auto level = pet->value("level", 1U);
    // The selected pet's 3D preview draws above its stats; these gaps keep the lines below it.
    for (int gap = 0; gap < 5; ++gap) Line(sink, {});
    Line(sink, pet->value("name", std::string{}));
    Line(sink, i18n::Text("HP"), maxHP > 0 ? Fraction(hp, 0, maxHP) : 0.0F, -1, std::format("{}", std::ceil(hp)));
    if (progression)
        Line(sink, i18n::Format("LEVEL {}", level), Fraction(xp, start, next), -1, next > start ? std::to_string(level + 1) : i18n::Text("MAX"));
    else
        Line(sink, i18n::Format("LEVEL {}", level));
    if (PetOf(pets, selected)) {
        const auto hint = [&](const char* action, const char* id, const std::string& label) {
            const std::string pad = std::string(id) + "Pad";
            Hint(sink, action, hotkeys::Name(id).c_str(), hotkeys::Name(pad).c_str(), label, hotkeys::ButtonCode(id), hotkeys::ButtonCode(pad));
        };
        hint("menu", "PetManage", i18n::Text("Manage pet"));
        const bool world = pet->value("world", false);
        hint(world ? "dismiss" : "assign", "PetAssign", world ? i18n::Text("Dismiss") : i18n::Text("Assign"));
        if (progression) hint("progression", "PetProgression", i18n::Text("Pet Progression"));
    }
}

void PetAction(std::string_view action, std::uint32_t row)
{
    if (action == "hide") return pets::Request("close_preview", 0);
    for (std::size_t group = 0; group < kSpecies.size(); ++group)
        if (row == GroupId(group)) {
            if (action == "toggle") g_collapsed[group] = !g_collapsed[group];
            return;
        }
    if (action == "select") pets::Request("preview", row);
    else if (action == "menu") pets::menu::Open(row);
    else if (action == "assign" || action == "dismiss" || action == "progression") pets::Request(std::string{action}, row);
}

std::string CompanionLabel(const Json& labels, const char* name)
{
    return labels.contains(name) ? labels[name].get<std::string>() : std::string{"$B21_TFA_Companion"} + name;
}

void Companions(std::uint32_t selected, FUSIONHUD_PipboyTabSink* sink)
{
    const auto state = companionprogression::Snapshot();
    const auto& labels = state.contains("labels") ? state["labels"] : Json::object();
    const auto label = [&labels](const char* name) { return CompanionLabel(labels, name); };
    const auto& members = state.contains("companions") && state["companions"].is_array() ? state["companions"] : Json::array();
    const Json* member{};
    for (const auto& companion : members) {
        const auto id = companion.value("id", 0U);
        Row(sink, id, std::format("{}  {} {}", companion.value("name", std::string{}), label("Level"), companion.value("level", 1U)));
        if (id == selected || !member) member = &companion;
    }
    if (!member) {
        Line(sink, label("Empty"));
        return;
    }
    const auto hp = member->value("hp", 0.0), maxHP = member->value("maxHP", 0.0);
    const auto xp = member->value("xp", 0.0), start = member->value("xpStart", 0.0), next = member->value("xpNext", 0.0);
    Line(sink, member->value("name", std::string{}));
    Line(sink, std::format("{} {} / {}", label("HP"), std::ceil(hp), std::ceil(maxHP)), maxHP > 0 ? Fraction(hp, 0, maxHP) : 0.0F);
    Line(sink,
         std::format("{} {}   {}", label("Level"), member->value("level", 1U),
                     next > start ? std::format("{} / {} {}", std::floor(xp - start), std::ceil(next - start), label("XP")) : label("Max")),
         Fraction(xp, start, next));
    const auto& affinity = member->contains("affinity") ? (*member)["affinity"] : Json{};
    if (affinity.is_object()) {
        const auto value = affinity.value("value", 0.0), low = affinity.value("min", 0.0), high = affinity.value("max", 0.0);
        const auto zero = low < 0 && high > 0 ? Fraction(0, low, high) : -1.0F;
        Line(sink, std::format("{} {} / {}", label("Affinity"), std::round(value), std::round(high)), high > low ? Fraction(value, low, high) : -1.0F, zero);
    } else {
        Line(sink, std::format("{} {}", label("Affinity"), label("NotTracked")));
    }
    Line(sink, label("Bonuses") + "\n" +
                   i18n::Format("+{} {}   +{}% DMG", member->value("healthBonus", 0), label("HP"), member->value("damageBonus", 0)) + "\n" +
                   i18n::Format("+{} DR  +{} ER  +{} CW", member->value("resistanceBonus", 0), member->value("energyBonus", 0),
                                member->value("carryBonus", 0)));
    std::string perks = label("Perks");
    for (const auto& perk : member->value("perks", Json::array()))
        perks += perk.value("unlocked", false) ? std::format("\n+ {}", perk.value("name", std::string{}))
                                               : std::format("\n{} {}: {}", label("Level"), perk.value("level", 0), perk.value("name", std::string{}));
    const auto shared = member->value("shared", std::string{});
    perks += std::format("\n{}: {}", label("Shared"), shared.empty() ? "-" : shared);
    Line(sink, perks);
}
}

void PipboyTabs(FUSIONHUD_PipboyTabListSink* sink)
{
    const auto add = [sink](const char* id, const std::string& label) {
        const FUSIONHUD_PipboyTab tab{sizeof(tab), id, label.c_str()};
        sink->add(sink->host, &tab);
    };
    add("collections", Text("$B21_TFA_Collections", "COLLECTIONS"));
    add("pets", Text("$B21_TFA_Pets", "PETS"));
    if (companionprogression::Enabled()) add("companions", Text("$B21_TFA_CompanionTitle", "COMPANIONS"));
}

void PipboyTab(const char* tab, uint32_t selected, FUSIONHUD_PipboyTabSink* sink)
{
    const std::string_view id{tab ? tab : ""};
    if (id == "collections") Collections(selected, sink);
    else if (id == "pets") Pets(selected, sink);
    else if (id == "companions") Companions(selected, sink);
}

void PipboyTabAction(const char* tab, const char* action, uint32_t row)
{
    if (tab && action && std::string_view{tab} == "pets") PetAction(action, row);
}
}
