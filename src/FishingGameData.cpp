#include "pch.h"
#include "FormLookup.h"
#include "FishingGameData.h"

#include <RE/B/BGSObjectInstanceExtra.h>
#include <RE/H/hknpBody.h>
#include <RE/T/TESConditionItem.h>

namespace b21tfa::fishing {
namespace {

float QuestCondition(RE::PlayerCharacter* player, RE::TESQuest* quest,
                     RE::SCRIPT_OUTPUT function, std::uint32_t parameter)
{
    RE::TESConditionItem condition{};
    condition.data.value = 1.0f;
    condition.data.object = RE::CONDITIONITEMOBJECT::kSelf;
    condition.data.functionData.function = function;
    condition.data.functionData.param[0] = quest;
    condition.data.functionData.param[1] = reinterpret_cast<void*>(static_cast<std::uintptr_t>(parameter));
    return condition.IsTrue(player, player) ? 1.0f : 0.0f;
}

}

GameData::GameData(Catalog catalog, const std::vector<nlohmann::json>& regionLedger) : catalog_(std::move(catalog))
{
    if (!catalog_.MappingAvailable() || !catalog_.WeatherKeywordsPreserved())
        throw std::runtime_error("Fishing needs a regenerated catalog with mapped forms and source weather keywords");
    (void)catalog_.MouseRadius();
    rod_ = Form<RE::TESObjectWEAP>(catalog_.DefaultObject("FishingRod_DO"));
    furniture_ = Form<RE::TESFurniture>(catalog_.DefaultObject("FishingFurniture_DO"));
    if (!rod_ || !furniture_) throw std::runtime_error("Converted fishing rod or furniture is missing");
    for (const auto& [id, record] : catalog_.Records()) {
        if (record.signature == "OMOD") {
            if (auto* mod = Form<RE::BGSMod::Attachment::Mod>(id)) sourceMods_.emplace(mod->GetFormID(), id);
        } else if (record.signature == "WTHR") {
            auto* weather = Form<RE::TESWeather>(id);
            if (!weather) {
                spdlog::warn("fishing: weather {} is not mapped; its fish ignore it", record.editorID);
                continue;
            }
            auto& keywords = weatherKeywords_[weather];
            for (const auto& field : record.fields) {
                if (field.signature != "KWDA") continue;
                for (std::size_t offset = 0; offset < field.bytes.size(); offset += 4) keywords.insert(field.Unsigned(offset));
            }
        }
    }
    regions_ = RegionKeywords(catalog_);
    std::vector<std::string> skipped;
    for (const auto& row : ReadRegionLedger(catalog_, regionLedger, skipped)) {
        const auto key = b21tfa::catalog::ParseFormKey(row.place);
        auto* place = key ? b21tfa::forms::LookupForm(key->id, key->plugin) : nullptr;
        if (place && (place->Is(RE::ENUM_FORM_ID::kWRLD) || place->Is(RE::ENUM_FORM_ID::kLCTN))) ledger_[place] = row.region;
        else if (!place) spdlog::info("fishing: region ledger place {} is not loaded", row.place);
        else spdlog::warn("fishing: region ledger place {} is not a worldspace or location", row.place);
    }
    for (const auto& row : skipped) spdlog::warn("fishing: region ledger row names no FO76 region: {}", row);
    spdlog::info("fishing: {} regions, {} region ledger places", regions_.size(), ledger_.size());
}

std::uint32_t GameData::CastRegion(RE::PlayerCharacter& player, Random& random) const
{
    auto* cell = player.parentCell;
    if (regions_.empty() || !cell) return 0;
    const auto* file = cell->GetFile(0);
    if (file && _stricmp(file->GetFilename().data(), "SeventySix.esm") == 0) return 0;
    for (auto* location = player.GetCurrentLocation(); location; location = location->parentLoc)
        for (const auto id : regions_)
            if (auto* keyword = Form<RE::BGSKeyword>(id); keyword && location->HasKeyword(keyword)) return 0;
    for (auto* location = player.GetCurrentLocation(); location; location = location->parentLoc)
        if (const auto row = ledger_.find(location); row != ledger_.end()) return row->second;
    if (const auto row = ledger_.find(cell->IsInterior() ? nullptr : cell->worldSpace); row != ledger_.end())
        return row->second;
    return regions_[random.Integer(0, static_cast<int>(regions_.size()))];
}

std::vector<Bait> GameData::InventoryBait(RE::PlayerCharacter& player) const
{
    std::vector<Bait> result;
    std::unordered_set<std::uint32_t> seen;
    const auto visit = [&](auto&& self, std::uint32_t id) -> void {
        if (!seen.insert(id).second) return;
        const auto* record = catalog_.Find(id);
        if (record && record->signature == "FLST") {
            for (const auto& field : record->fields) if (field.signature == "LNAM") self(self, field.Unsigned());
        } else {
            auto* item = Form<RE::TESBoundObject>(id);
            if (!item) throw std::runtime_error("Unmapped fishing bait: " + catalog_.SourceKey(id));
            const auto count = player.GetInventoryObjectCount(item);
            if (count > 0) result.push_back({id, item, static_cast<std::uint32_t>(count)});
        }
    };
    visit(visit, catalog_.DefaultObject("FishingBaitMasterList_DO"));
    return result;
}

std::optional<Rod> GameData::InventoryRod(RE::PlayerCharacter& player) const
{
    auto* inventory = player.inventoryList;
    if (!inventory) return std::nullopt;
    RE::BSAutoReadLock lock{inventory->rwLock};
    RE::BGSInventoryItem::Stack* selected{};
    std::uint32_t selectedID{};
    for (auto& item : inventory->data) {
        if (item.object != rod_) continue;
        std::uint32_t stackID{};
        for (auto* stack = item.stackData.get(); stack; stack = stack->nextStack.get(), ++stackID) {
            if (!stack->count) continue;
            if (!selected || stack->IsEquipped()) { selected = stack; selectedID = stackID; }
            if (stack->IsEquipped()) break;
        }
    }
    if (!selected) return std::nullopt;
    std::vector<std::uint32_t> mods;
    auto* instance = selected->extra ? selected->extra->GetByType<RE::BGSObjectInstanceExtra>() : nullptr;
    if (instance && instance->values) {
        for (const auto& attached : instance->GetIndexData()) {
            if (attached.disabled) continue;
            const auto found = sourceMods_.find(attached.objectID);
            if (found != sourceMods_.end()) mods.push_back(found->second);
        }
    }
    const auto* bobber = catalog_.BobberForMods(mods);
    return Rod{catalog_.RodModifiers(mods), selected->extra,
               bobber ? Form<RE::BGSMod::Attachment::Mod>(bobber->sourceID) : nullptr, selectedID};
}

std::optional<float> GameData::GlobalValue(std::uint32_t sourceID) const
{
    if (auto* global = Form<RE::TESGlobal>(sourceID)) return global->GetValue();
    return std::nullopt;
}

Modifiers GameData::PlayerModifiers(RE::PlayerCharacter& player) const
{
    const auto value = [&](const char* name) {
        const auto* record = catalog_.Find(name);
        auto* info = record ? Form<RE::ActorValueInfo>(record->sourceID) : nullptr;
        if (!info) throw std::runtime_error("Unmapped fishing actor value: " + std::string(name));
        const auto result = player.GetActorValue(*info);
        if (!std::isfinite(result)) throw std::runtime_error("Non-finite fishing actor value: " + std::string(name));
        return result;
    };
    Modifiers result;
    result.reelSize = value("Fishing_ReelSizeMultiplier");
    result.rotationSpeed = value("Fishing_ReelRotationSpeedMultiplier");
    result.drawInSpeed = value("Fishing_ReelCatchSpeedMultiplier");
    result.escapeSpeed = value("Fishing_ReelEscapeSpeedMultiplier");
    result.bobTime = value("Fishing_BobberPreMinigameTimeMultiplier");
    result.fewerFakeBobs = value("Fishing_MaxBopModifier");
    return result;
}

WaterTarget GameData::WaterTargetFor(RE::PlayerCharacter& player, RE::TESObjectREFR** surface) const
{
    if (surface) *surface = nullptr;
    bool surfacePicked{};
    auto* cell = player.parentCell;
    if (!cell || !cell->IsAttached() || !cell->GetbhkWorld()) return {};
    constexpr auto layers = [] {
        std::uint64_t mask{};
        for (auto layer : {RE::COL_LAYER::kStatic, RE::COL_LAYER::kAnimStatic, RE::COL_LAYER::kTransparent,
                RE::COL_LAYER::kClutter, RE::COL_LAYER::kTrees, RE::COL_LAYER::kProps, RE::COL_LAYER::kWater,
                RE::COL_LAYER::kTerrain, RE::COL_LAYER::kGround, RE::COL_LAYER::kInvisibleWall,
                RE::COL_LAYER::kClutterLarge, RE::COL_LAYER::kCollisionBox})
            mask |= 1ULL << std::to_underlying(layer);
        return mask;
    }();
    const auto origin = player.GetPosition();
    return FindWater({origin.x, origin.y, origin.z}, player.data.angle.z, catalog_.WaterGeometry(),
        [&](WaterPoint start, WaterPoint end, WaterLayers selected) -> std::optional<WaterHit> {
            RE::bhkPickData pick;
            pick.SetStartEnd({start.x, start.y, start.z}, {end.x, end.y, end.z});
            pick.allowFailedPicks = false;
            pick.customCollideLayers = selected == WaterLayers::all ? layers :
                layers & ~(1ULL << std::to_underlying(RE::COL_LAYER::kWater));
            (void)cell->Pick(pick);
            const auto rayLength = pick.castQuery.m_ray.m_direction.w;
            if (pick.pickFailed || !pick.result.hitResult.val() || !std::isfinite(rayLength) || rayLength <= 0)
                return std::nullopt;
            // Computed here: calling the GetHitFraction overload crashes.
            const auto fraction = pick.result.fraction.val() / rayLength;
            if (!std::isfinite(fraction) || fraction < 0 || fraction > 1) return std::nullopt;
            const auto* body = pick.GetBody();
            if (!body) return std::nullopt;
            const bool water = (body->m_collisionFilterInfo & 0x7F) == static_cast<std::uint32_t>(RE::COL_LAYER::kWater);
            // The first pick is the surface probe; placed water reports its activator, cell water none.
            if (surface && !surfacePicked && water) *surface = RE::TESObjectREFR::FindReferenceFor3D(pick.GetNiAVObject());
            surfacePicked = true;
            return WaterHit{{start.x + (end.x - start.x) * fraction, start.y + (end.y - start.y) * fraction,
                start.z + (end.z - start.z) * fraction}, water};
        });
}

bool GameData::WeatherHasKeyword(RE::TESWeather* weather, std::uint32_t keyword) const
{
    const auto found = weatherKeywords_.find(weather);
    if (found != weatherKeywords_.end()) return found->second.contains(keyword);
    if (!weather) return false;
    const auto* rule = catalog_.Find(keyword);
    if (!rule) return false;
    const auto flags = weather->weatherData[std::to_underlying(RE::TESWeather::WeatherData::kFlags)];
    if (rule->editorID == "s_wt_StormRain")
        return (flags & std::to_underlying(RE::TESWeather::WeatherDataFlags::kRainy)) != 0;
    if (rule->editorID != "s_wt_StormRad") return false;
    auto* forms = RE::TESDataHandler::GetSingleton();
    if (!forms) return false;
    for (const auto id : {0x222394u, 0x2392A3u, 0x1C3D5Eu, 0x24A3C0u})
        if (weather == b21tfa::forms::LookupForm<RE::TESWeather>(id, "Fallout4.esm")) return true;
    for (const auto id : {0x0074C6u, 0x0247B6u})
        if (weather == b21tfa::forms::LookupForm<RE::TESWeather>(id, "DLCCoast.esm")) return true;
    return weather == b21tfa::forms::LookupForm<RE::TESWeather>(0x000A4F, "DLCworkshop02.esm");
}

std::optional<float> GameData::EngineValue(const Condition& condition, const Environment& environment) const
{
    auto* player = environment.player;
    if (!player) return std::nullopt;
    switch (condition.function) {
    case 14:
        if (auto* value = Form<RE::ActorValueInfo>(condition.parameter1)) return player->GetActorValue(*value);
        return std::nullopt;
    case 359: {
        auto* requested = Form<RE::BGSLocation>(condition.parameter1);
        if (!requested) return std::nullopt;
        for (auto* location = player->GetCurrentLocation(); location; location = location->parentLoc)
            if (location == requested) return 1.0f;
        return 0.0f;
    }
    case 737: return WeatherHasKeyword(environment.weather, condition.parameter1) ? 1.0f : 0.0f;
    case 936: return WeatherHasKeyword(environment.campWeather, condition.parameter1) ? 1.0f : 0.0f;
    case 5007: return environment.campWeather ? 1.0f : 0.0f;
    case 917:
    case 5004: {
        auto* quest = Form<RE::TESQuest>(condition.parameter1);
        if (!quest) return std::nullopt;
        return QuestCondition(player, quest, condition.function == 917 ? RE::SCRIPT_OUTPUT::kScript_GetStageDone :
            RE::SCRIPT_OUTPUT::kScript_GetQuestRunning, condition.parameter2);
    }
    case 8007: {
        if (environment.region && std::ranges::find(regions_, condition.parameter1) != regions_.end())
            return condition.parameter1 == environment.region ? 1.0f : 0.0f;
        auto* keyword = Form<RE::BGSKeyword>(condition.parameter1);
        if (!keyword) return std::nullopt;
        for (auto* location = player->GetCurrentLocation(); location; location = location->parentLoc)
            if (location->HasKeyword(keyword)) return 1.0f;
        return 0.0f;
    }
    default: return std::nullopt;
    }
}

}
