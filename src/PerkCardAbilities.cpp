#include "pch.h"
#include "FormLookup.h"
#include "PerkCardAbilities.h"
#include "PerkCardCatalog.h"
#include <cstring>

namespace b21tfa::perkcards {
namespace {
std::vector<std::pair<std::string, std::uint32_t>> SourceSpells(const nlohmann::json& source, const nlohmann::json& card, std::size_t rank)
{
    const auto& fields = source.at("effect_records").at(card.at("ranks").at(rank).at("source_perk").get<std::string>()).at("fields");
    std::vector<std::pair<std::string, std::uint32_t>> result;
    bool ability{};
    bool selectedSpell{};
    for (const auto& field : fields) {
        const auto signature = field.at("signature").get<std::string>();
        const auto hex = field.at("hex").get<std::string>();
        if (signature == "PRKE") { ability = hex.starts_with("01"); selectedSpell = false; }
        else if (signature == "PRKF") { ability = false; selectedSpell = false; }
        else if (signature == "EPFT") selectedSpell = hex == "05";
        else if ((signature == "DATA" && ability) || (signature == "EPFD" && selectedSpell)) {
            if (hex.size() != 8) throw std::runtime_error("invalid source perk ability width");
            const auto id = ReadObjectID(hex.substr(4, 2) + hex.substr(2, 2) + hex.substr(0, 2));
            if (hex.substr(6, 2) != "00") throw std::runtime_error("unsupported source perk ability master");
            result.emplace_back(std::format("{:06X}:{}", id, source.at("source_plugin").get<std::string>()), selectedSpell ? 2 : 1);
        }
    }
    return result;
}

template<class T> T* Resolve(std::string_view key)
{
    if (key.size() < 8 || key[6] != ':') return nullptr;
    return forms::LookupForm<T>(ReadObjectID(key.substr(0, 6)), std::string(key.substr(7)));
}

template<class T> T Member(const void* object, std::size_t offset)
{
    T result;
    std::memcpy(&result, static_cast<const std::byte*>(object) + offset, sizeof(result));
    return result;
}

std::set<std::pair<std::uint32_t, RE::SpellItem*>> BoundSpells(const RE::BGSPerk& perk)
{
    std::set<std::pair<std::uint32_t, RE::SpellItem*>> result;
    for (auto* entry : perk.perkEntries) {
        if (!entry) continue;
        const auto* vtable = Member<std::uintptr_t*>(entry, 0);
        const auto type = reinterpret_cast<std::uint32_t(*)(const void*)>(vtable[4])(entry);
        RE::SpellItem* spell{};
        // OG and AE InitItem confirm the same pointer offsets.
        if (type == 1) spell = Member<RE::SpellItem*>(entry, 0x10);
        else if (type == 2) {
            const auto* data = reinterpret_cast<void*(*)(const void*)>(vtable[2])(entry);
            if (!data) continue;
            const auto* dataVtable = Member<std::uintptr_t*>(data, 0);
            if (reinterpret_cast<std::uint32_t(*)(const void*)>(dataVtable[1])(data) != 5) continue;
            spell = Member<RE::SpellItem*>(data, 0x18);
        }
        if (spell) result.emplace(type, spell);
    }
    return result;
}
}

std::size_t ValidateCardAbilities(const nlohmann::json& source, Catalog& catalog,
    std::span<const std::string_view> nativeOwned)
{
    std::size_t rejected{};
    const auto* manifest = source.contains("ability_materialization") && source.at("ability_materialization").is_object()
        ? &source.at("ability_materialization") : nullptr;
    for (const auto& entry : source.at("cards")) {
        if (!entry.contains("key") || !entry.at("key").is_string()) continue;
        const auto key = entry.at("key").get<std::string>();
        if (std::ranges::find(nativeOwned, key) != nativeOwned.end()) continue;
        const auto found = catalog.cards.find(key);
        if (found == catalog.cards.end()) continue;
        try {
            const auto abilities = SourceSpells(source, entry, 0);
            bool hasSpells = !abilities.empty();
            for (std::size_t index = 1; index < entry.at("ranks").size(); ++index)
                hasSpells |= !SourceSpells(source, entry, index).empty();
            if (!hasSpells) continue;
            if (!manifest || manifest->at("version") != 1)
                throw std::runtime_error("conversion lacks rank ability materialization");
            const auto& ranks = manifest->at("cards").at(key);
            if (!ranks.is_array() || ranks.size() != found->second.ranks.size() || ranks.size() != entry.at("ranks").size())
                throw std::runtime_error("incomplete rank ability materialization");
            for (std::size_t index = 0; index < ranks.size(); ++index) {
                auto inherited = SourceSpells(source, entry, index);
                const auto hasSelected = std::ranges::any_of(inherited, [](const auto& spell) { return spell.second == 2; });
                for (const auto& spell : abilities) {
                    if (spell.second == 1 || !hasSelected) inherited.push_back(spell);
                }
                std::set<std::string> expected;
                std::set<std::pair<std::uint32_t, RE::SpellItem*>> expectedEntries;
                for (const auto& [ability, type] : inherited) {
                    const auto& target = source.at("target_forms").at(ability);
                    if (target.at("signature") != "SPEL" || target.at("plugin") != source.at("output_plugin"))
                        throw std::runtime_error("perk spell aliases a different game's spell");
                    const auto spellKey = target.at("object_id").get<std::string>() + ":" + target.at("plugin").get<std::string>();
                    auto* spell = Resolve<RE::SpellItem>(spellKey);
                    if (!spell) throw std::runtime_error("converted perk spell is missing");
                    expected.insert(spellKey);
                    expectedEntries.emplace(type, spell);
                }
                const auto& binding = ranks.at(index);
                if (binding.at("perk") != found->second.ranks[index].perk ||
                    binding.at("spells").get<std::set<std::string>>() != expected)
                    throw std::runtime_error("rank ability binding differs from source");
                auto* perk = Resolve<RE::BGSPerk>(found->second.ranks[index].perk);
                if (!perk || BoundSpells(*perk) != expectedEntries)
                    throw std::runtime_error("converted rank has no inherited ability entries");
            }
        } catch (const std::exception& error) {
            for (auto& rank : found->second.ranks) rank.available = false;
            ++rejected;
            spdlog::warn("perk cards: {} unavailable: {}", key, error.what());
        }
    }
    return rejected;
}
std::size_t ValidateCardConsumers(const nlohmann::json& source, Catalog& catalog, const ConsumerReady& ready)
{
    std::size_t rejected{};
    const auto& records = source.at("effect_records");
    for (const auto& row : source.at("cards")) {
        if (!row.contains("key") || !row.at("key").is_string()) continue;
        const auto key = row.at("key").get<std::string>();
        const auto found = catalog.cards.find(key);
        if (found == catalog.cards.end()) continue;
        auto& card = found->second;
        bool valid = true;
        try {
            for (unsigned index = 0; index < row.at("ranks").size() && index < card.ranks.size(); ++index) {
                const auto& record = records.at(row.at("ranks")[index].at("source_perk").get<std::string>());
                std::map<unsigned, unsigned> foreign;
                unsigned entries{};
                bool entry{};
                for (const auto& field : record.at("fields")) {
                    const auto tag = field.at("signature").get<std::string>();
                    const auto raw = field.at("hex").get<std::string>();
                    if (tag == "PRKE") { ++entries; entry = raw.starts_with("02"); }
                    else if (tag == "PRKF") entry = false;
                    else if (tag == "DATA" && entry && raw.size() >= 2) {
                        const auto point = static_cast<unsigned>(std::stoul(raw.substr(0, 2), nullptr, 16));
                        if (point > 157) ++foreign[point];
                    }
                }
                if (!index && !entries) valid &= ready(key, 0, 1, nullptr, 0);
                const auto* perk = Resolve<RE::BGSPerk>(card.ranks[index].perk);
                for (const auto& [point, count] : foreign) valid &= ready(key, point, index + 1, perk, count);
            }
        } catch (const std::exception& error) {
            valid = false;
            spdlog::warn("perk cards: {} source effect record unreadable: {}", key, error.what());
        }
        if (!valid) {
            for (auto& rank : card.ranks) rank.available = false;
            ++rejected;
            spdlog::warn("perk cards: {} unavailable: required source consumer or binding missing", key);
        }
    }
    return rejected;
}

}
