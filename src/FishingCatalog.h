#pragma once

#include "FishingWater.h"
#include "FishingLine.h"
#include "FishingBobberMotion.h"

#include "FishingSimulation.h"
#include "PluginCatalogRules.h"
#include <charconv>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>
#include <nlohmann/json.hpp>

namespace b21tfa::fishing {

inline std::uint32_t HexID(std::string_view text)
{
    std::uint32_t value{};
    const auto result = std::from_chars(text.data(), text.data() + text.size(), value, 16);
    if (result.ec != std::errc{} || result.ptr != text.data() + text.size())
        throw std::runtime_error("Invalid fishing FormID: " + std::string(text));
    return value;
}

struct Field {
    std::string signature;
    std::vector<std::uint8_t> bytes;

    std::uint32_t Unsigned(std::size_t offset = 0, std::size_t width = 4) const
    {
        if (width > 4 || offset > bytes.size() || width > bytes.size() - offset)
            throw std::runtime_error("Truncated fishing field: " + signature);
        std::uint32_t value{};
        for (std::size_t i = 0; i < width; ++i) value |= static_cast<std::uint32_t>(bytes[offset + i]) << (8 * i);
        return value;
    }

    float Float(std::size_t offset = 0) const
    {
        const auto value = std::bit_cast<float>(Unsigned(offset));
        if (!std::isfinite(value)) throw std::runtime_error("Nonfinite fishing field: " + signature);
        return value;
    }
};

struct Record {
    std::uint32_t sourceID{};
    std::string formKey;
    std::string signature;
    std::string editorID;
    std::uint32_t version{};
    std::vector<Field> fields;

    const Field* Find(std::string_view name) const
    {
        for (const auto& field : fields) if (field.signature == name) return &field;
        return nullptr;
    }

    const Field& Require(std::string_view name) const
    {
        if (const auto* field = Find(name)) return *field;
        throw std::runtime_error(editorID + " is missing " + std::string(name));
    }
};

struct TargetForm {
    std::string plugin;
    std::uint32_t objectID{};
};

struct Condition {
    std::uint8_t flags{};
    std::uint32_t comparison{};
    std::uint16_t function{};
    std::uint32_t parameter1{};
    std::uint32_t parameter2{};
    std::uint32_t runOn{};
    std::uint32_t reference{};
};

inline Condition ReadCondition(const Field& field)
{
    if (field.bytes.size() != 32) throw std::runtime_error("Unsupported fishing condition size");
    return {field.bytes[0], field.Unsigned(4), static_cast<std::uint16_t>(field.Unsigned(8, 2)),
            field.Unsigned(12), field.Unsigned(16), field.Unsigned(20), field.Unsigned(24)};
}

struct ListEntry {
    std::uint32_t form{};
    float objectValue{};
    float quantity{1.0f};
    float level{1.0f};
    std::vector<Condition> conditions;
};

struct CatchList {
    std::uint16_t flags{};
    std::vector<Condition> conditions;
    std::vector<ListEntry> entries;
};

class Catalog {
public:
    static std::string CanonicalKey(const b21tfa::catalog::FormKey& key)
    {
        char id[9]{};
        std::snprintf(id, sizeof id, "%X", key.id);
        return key.plugin + ':' + id;
    }

    // Documents apply in load order, later wins per form.
    // Field bytes reference source FormIDs through `settings.source_masters`, so every document must share
    // the master list of the document that supplied it last.
    static Catalog Decode(const std::vector<nlohmann::json>& documents)
    {
        namespace cat = b21tfa::catalog;
        nlohmann::json settings = nlohmann::json::object();
        std::map<std::string, nlohmann::json> rows;
        std::map<std::string, nlohmann::json> targetRows;
        const auto keyOfForm = [](const nlohmann::json& entry, const std::string&) -> std::optional<std::string> {
            const auto form = entry.find("form");
            if (form == entry.end() || !form->is_string()) return std::nullopt;
            const auto key = cat::ParseFormKey(form->get<std::string>());
            return key ? std::optional<std::string>(CanonicalKey(*key)) : std::nullopt;
        };
        const auto keyOfMap = [](const nlohmann::json&, const std::string& mapKey) -> std::optional<std::string> {
            const auto key = cat::ParseFormKey(mapKey);
            return key ? std::optional<std::string>(CanonicalKey(*key)) : std::nullopt;
        };
        std::size_t accepted = 0;
        for (const auto& document : documents) {
            if (document.value("version", 0) != 1) continue;
            ++accepted;
            if (const auto found = document.find("settings"); found != document.end()) cat::MergeSettings(settings, *found);
            if (const auto found = document.find("records"); found != document.end()) cat::MergeSection(rows, *found, keyOfForm);
            if (const auto found = document.find("target_forms"); found != document.end()) cat::MergeSection(targetRows, *found, keyOfMap);
        }
        if (!accepted) throw std::runtime_error("Unsupported fishing catalog version");
        Catalog result;
        result.sourcePlugin_ = settings.at("source_plugin").get<std::string>();
        result.masters_ = settings.at("source_masters").get<std::vector<std::string>>();
        result.mappingAvailable_ = settings.at("mapping_available").get<bool>();
        result.weatherKeywordsPreserved_ = cat::ValueOr(settings, "weather_keywords_preserved", false);
        std::size_t fishCount{};
        // An unreadable or duplicate record, or a malformed target, costs only that form.
        for (const auto& [mergedKey, row] : rows) {
            try {
                Record record{HexID(row.at("source_form_id").get<std::string>()), row.at("form"),
                              row.at("signature"), row.at("editor_id"), row.at("form_version"), {}};
                if (cat::ParseFormKey(record.formKey) != cat::ParseFormKey(result.SourceKey(record.sourceID)))
                    throw std::runtime_error("Fishing identity mismatch");
                for (const auto& raw : row.at("fields")) {
                    const auto hex = raw.at("hex").get<std::string>();
                    if (hex.size() % 2) throw std::runtime_error("Odd fishing field hex length");
                    Field field{raw.at("signature"), {}};
                    field.bytes.reserve(hex.size() / 2);
                    for (std::size_t i = 0; i < hex.size(); i += 2)
                        field.bytes.push_back(static_cast<std::uint8_t>(HexID(std::string_view(hex).substr(i, 2))));
                    record.fields.push_back(std::move(field));
                }
                if (result.records_.contains(record.sourceID)) throw std::runtime_error("Duplicate fishing FormID");
                if (!record.editorID.empty() && !result.editorIDs_.emplace(record.editorID, record.sourceID).second)
                    throw std::runtime_error("Duplicate fishing EditorID: " + record.editorID);
                if (record.signature == "FISH") ++fishCount;
                result.records_.emplace(record.sourceID, std::move(record));
            } catch (const std::exception& error) {
                result.skipped.push_back(mergedKey + ": " + error.what());
            }
        }
        if (const auto expected = cat::ValueOr(settings, "fish_count", fishCount); fishCount != expected)
            result.skipped.push_back("fish_count: catalog lists " + std::to_string(expected) + " fish, " +
                                     std::to_string(fishCount) + " read");
        for (const auto& [key, row] : targetRows) {
            if (!row.is_string()) continue;
            const auto target = cat::ParseFormKey(row.get<std::string>());
            if (!target || target->id > 0xFFFFFFu) {
                result.skipped.push_back(key + ": invalid mapped fishing form");
                continue;
            }
            result.targets_.emplace(key, TargetForm{target->plugin, target->id});
        }
        return result;
    }

    std::string SourceKey(std::uint32_t raw) const
    {
        const auto master = raw >> 24;
        const auto& plugin = master == masters_.size() || master == 0xFF ? sourcePlugin_ : masters_.at(master);
        char digits[7]{};
        constexpr char hex[] = "0123456789ABCDEF";
        for (unsigned i = 0; i < 6; ++i) digits[5 - i] = hex[(raw >> (i * 4)) & 15];
        return plugin + ':' + digits;
    }

    const Record* Find(std::uint32_t id) const
    {
        const auto it = records_.find(id);
        return it == records_.end() ? nullptr : &it->second;
    }

    const Record* Find(std::string_view editorID) const
    {
        const auto it = editorIDs_.find(std::string(editorID));
        return it == editorIDs_.end() ? nullptr : Find(it->second);
    }

    const TargetForm* Target(std::uint32_t id) const
    {
        if (!mappingAvailable_ || !id) return nullptr;
        const auto key = b21tfa::catalog::ParseFormKey(SourceKey(id));
        if (!key) return nullptr;
        const auto it = targets_.find(CanonicalKey(*key));
        return it == targets_.end() ? nullptr : &it->second;
    }

    // "form: why" for each record, target or count check the decoder skipped.
    std::vector<std::string> skipped;

    bool MappingAvailable() const { return mappingAvailable_; }
    bool WeatherKeywordsPreserved() const { return weatherKeywordsPreserved_; }
    const auto& Records() const { return records_; }

    std::uint32_t DefaultObject(std::string_view name) const
    {
        const auto* record = Find(name);
        if (!record || record->signature != "DFOB") throw std::runtime_error("Missing fishing default object: " + std::string(name));
        return record->Require("DATA").Unsigned();
    }

    // The XP a catch pays: the first matching
    // keyword wins, so an axolotl or local legend pays its own value rather than its size's. A catch without
    // ObjectTypeFish is junk and pays GenericCatchXPGlobal.
    const Record* CatchExperienceGlobal(const Record& fish) const
    {
        struct Row { std::string_view keyword, xp, glowingXP; };
        static constexpr Row rows[]{
            {"Fishing_FishType_Axolotl", "XP_Fishing_FishCaught_Axolotl", "XP_Fishing_FishCaught_Axolotl"},
            {"Fishing_FishType_LocalLegend", "XP_Fishing_FishCaught_LocalLegend", "XP_Fishing_FishCaught_LocalLegend"},
            {"Fishing_FishSize_Small", "XP_Fishing_FishCaught_Small", "XP_Fishing_FishCaught_Small_Glowing"},
            {"Fishing_FishSize_Medium", "XP_Fishing_FishCaught_Medium", "XP_Fishing_FishCaught_Medium_Glowing"},
            {"Fishing_FishSize_Large", "XP_Fishing_FishCaught_Large", "XP_Fishing_FishCaught_Large_Glowing"}};
        const auto has = [&](std::string_view keyword) {
            const auto* record = Find(keyword);
            if (!record) return false;
            for (const auto& field : fish.fields)
                if (field.signature == "KWDA")
                    for (std::size_t offset = 0; offset + 4 <= field.bytes.size(); offset += 4)
                        if (field.Unsigned(offset) == record->sourceID) return true;
            return false;
        };
        if (!has("ObjectTypeFish")) return Find("XP_Fishing_FishCaught_Junk");
        const bool glowing = has("Fishing_FishType_Glowing");
        for (const auto& row : rows)
            if (has(row.keyword)) return Find(glowing ? row.glowingXP : row.xp);
        return nullptr;
    }

    Fish Parameters(const Record& record) const
    {
        if (record.signature != "FISH") throw std::runtime_error("Expected a FISH rule record");
        Fish fish{record.Require("FISP").Float(), record.Require("FIDS").Float(), record.Require("FIES").Float(),
                  static_cast<int>(record.Require("FILS").Unsigned(0, 1)), static_cast<int>(record.Require("FIHS").Unsigned(0, 1)),
                  record.Require("FILD").Float(), record.Require("FIHD").Float(), record.Require("FIJS").Float(),
                  record.Require("FILJ").Float(), record.Require("FIHJ").Float(),
                  record.Require("FILA").Float(), record.Require("FIHA").Float()};
        if (fish.startProgress < 0.0f || fish.startProgress > 1.0f || fish.drawInSpeed < 0.0f ||
            fish.escapeSpeed < 0.0f || fish.minStamina > 127 || fish.maxStamina > 127 ||
            fish.minJumpDelay < 0.0f || fish.maxJumpDelay < 0.0f || fish.jumpSpeed < 0.0f ||
            fish.minJumpDistance < 0.0f || fish.maxJumpDistance < 0.0f ||
            fish.minInitialAngleDistance < 0.0f || fish.maxInitialAngleDistance < 0.0f)
            throw std::runtime_error("Invalid fishing parameters: " + record.editorID);
        return fish;
    }

    Settings GameSettings() const
    {
        Settings settings;
        const auto value = [&](const char* name, float& destination) {
            if (const auto* record = Find(name)) destination = record->Require("DATA").Float();
        };
        value("fFishingBaseReelSize", settings.reelSizeDegrees);
        value("fFishingBaseReelRotationSpeed", settings.rotationSpeed);
        value("fFishingFishJumpReelModifier", settings.jumpInReelMultiplier);
        value("fFishOutOfStamindDashDistanceMultiplier", settings.exhaustedJumpMultiplier);
        value("fFishOutOfStamindDashDelayMultiplier", settings.exhaustedDelayMultiplier);
        value("fFishOutOfStaminaReelInSpeedMultiplier", settings.exhaustedReelMultiplier);
        value("fMinigameStartDelaySeconds", settings.startDelay);
        value("fFishingMinBobDelay", settings.minBobDelay);
        value("fFishingMaxBobDelay", settings.maxBobDelay);
        value("fFishingBobDiveDuration", settings.diveDuration);
        value("fFishingRealSubmergeDuration", settings.submergedDuration);
        value("fFishingBobRiseDuration", settings.riseDuration);
        value("fFishingFakeBobRiseDiveDuration", settings.fakeDiveRiseDuration);
        value("fFishingFakeSubmergeDuration", settings.fakeSubmergedDuration);
        value("fJoystickDeadzone", settings.joystickDeadzone);
        if (const auto* record = Find("iFishingMinFakeBops")) settings.minFakeBobs = static_cast<int>(record->Require("DATA").Unsigned());
        if (const auto* record = Find("iFishingMaxFakeBops")) settings.maxFakeBobs = static_cast<int>(record->Require("DATA").Unsigned());
        return settings;
    }

    WaterSettings WaterGeometry() const
    {
        WaterSettings settings;
        const auto value = [&](const char* name, float& destination) {
            if (const auto* record = Find(name)) destination = record->Require("DATA").Float();
        };
        value("fFishingLineDistance", settings.lineDistance);
        value("fFishingLineDownDistance", settings.downDistance);
        value("fFishingHeightCheckStart", settings.heightOffset);
        value("fFishingDepthCheckRadius", settings.depthRadius);
        return settings;
    }

    float MouseRadius() const
    {
        const auto* setting = Find("fMaxMouseJoystickRadius");
        const auto radius = setting ? setting->Require("DATA").Float() : 500.0f;
        if (radius <= 0) throw std::runtime_error("Fishing mouse radius must be positive");
        return radius;
    }

    LineSettings LineGeometry() const
    {
        LineSettings settings;
        const auto value = [&](const char* name, float& destination) {
            if (const auto* record = Find(name)) destination = record->Require("DATA").Float();
        };
        value("fFishingMaxSplineLength", settings.maxLength);
        value("fDefaultFishingLineThickness", settings.thickness);
        value("fDefaultFishingLineSlack", settings.defaultSlack);
        value("fFishingBobberThrowDuration", settings.castTightDuration);
        return settings;
    }

    BobberMotionSettings BobberGeometry() const
    {
        BobberMotionSettings settings;
        const auto value = [&](const char* name, float& destination) {
            if (const auto* record = Find(name)) destination = record->Require("DATA").Float();
        };
        value("fFishingBobberThrowDuration", settings.throwDuration);
        value("fFishingFakeBopDipDistance", settings.fakeDip);
        value("fFishingRealBopDipDistance", settings.realDip);
        value("fFishingBobberSwayRadius", settings.swayRadius);
        value("fFishingBobberRetractSpeed", settings.retractSpeed);
        value("fFishingBobberFailRetractSpeed", settings.failRetractSpeed);
        value("fFishingLeanSpeed", settings.leanSpeed);
        return settings;
    }

    Modifiers RodModifiers(std::span<const std::uint32_t> mods) const
    {
        Modifiers result;
        for (const auto id : mods) {
            const auto* mod = Find(id);
            if (!mod || mod->signature != "OMOD") continue;
            const auto& data = mod->Require("DATA");
            const std::size_t start = 28 + static_cast<std::size_t>(data.Unsigned(20)) * 4 +
                                      static_cast<std::size_t>(data.Unsigned()) * 7;
            const auto count = data.Unsigned(4);
            if (start > data.bytes.size() || count > (data.bytes.size() - start) / 24)
                throw std::runtime_error("Truncated fishing OMOD: " + mod->editorID);
            for (std::size_t i = 0; i < count; ++i) {
                const auto offset = start + i * 24;
                if (data.Unsigned(offset) != 6 || data.Unsigned(offset + 8) != 94) continue;
                if (data.Unsigned(offset + 4) != 2) throw std::runtime_error("Unsupported fishing actor-value operation");
                const auto* actorValue = Find(data.Unsigned(offset + 12));
                if (!actorValue) throw std::runtime_error("Missing fishing actor value");
                const auto amount = data.Float(offset + 16);
                const auto& name = actorValue->editorID;
                if (name == "Fishing_ReelSizeMultiplier") result.reelSize += amount;
                else if (name == "Fishing_ReelRotationSpeedMultiplier") result.rotationSpeed += amount;
                else if (name == "Fishing_ReelCatchSpeedMultiplier") result.drawInSpeed += amount;
                else if (name == "Fishing_ReelEscapeSpeedMultiplier") result.escapeSpeed += amount;
                else if (name == "Fishing_BobberPreMinigameTimeMultiplier") result.bobTime += amount;
                else if (name == "Fishing_MaxBopModifier") result.fewerFakeBobs += amount;
            }
        }
        return result;
    }

    const Record* BobberForMods(std::span<const std::uint32_t> mods) const
    {
        const auto keyword = DefaultObject("FishingBobberKWD_DO");
        const Record* selected{};
        for (const auto id : mods) {
            const auto* mod = Find(id);
            if (!mod || mod->signature != "OMOD" || mod->Require("DATA").Unsigned(16) != keyword) continue;
            if (selected) throw std::runtime_error("Fishing rod has multiple active bobber mods");
            selected = mod;
        }
        return selected;
    }

    CatchList List(const Record& record) const
    {
        if (record.signature != "LVLI" || record.version < 174) throw std::runtime_error("Unsupported fishing list format");
        const auto& flags = record.Require("LVLF");
        CatchList result{static_cast<std::uint16_t>(flags.Unsigned(0, flags.bytes.size())), {}, {}};
        ListEntry* entry{};
        for (const auto& field : record.fields) {
            if (field.signature == "LVLO") {
                if (field.bytes.size() != 4) throw std::runtime_error("Unsupported fishing entry format");
                result.entries.push_back({field.Unsigned()});
                entry = &result.entries.back();
            } else if (field.signature == "CTDA") {
                (entry ? entry->conditions : result.conditions).push_back(ReadCondition(field));
            } else if (entry && field.signature == "LVOV") entry->objectValue = field.Float();
            else if (entry && field.signature == "LVIV") entry->quantity = field.Float();
            else if (entry && field.signature == "LVLV") entry->level = field.Float();
        }
        return result;
    }

private:
    std::string sourcePlugin_;
    std::vector<std::string> masters_;
    bool mappingAvailable_{};
    bool weatherKeywordsPreserved_{};
    std::unordered_map<std::uint32_t, Record> records_;
    std::unordered_map<std::string, std::uint32_t> editorIDs_;
    std::unordered_map<std::string, TargetForm> targets_;
};

}
