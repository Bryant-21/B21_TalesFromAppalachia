#include "pch.h"
#include "InfestationMap.h"
#include "InfestationRules.h"
#include "fusionframework/TalesMapContract.h"

#include <fstream>
#include <unordered_map>

namespace b21tfa::infestations::map {
namespace {
using Json = nlohmann::json;
constexpr auto kRoot = "Data/F4SE/Plugins/FusionMap";
bool installed{};
std::uint32_t session{};
std::string lastPayload;
Json layers = Json::array();
std::unordered_map<std::string, Projection> projections;

Json Read(const std::filesystem::path& path)
{
    std::ifstream file(path);
    return file ? Json::parse(file, nullptr, false) : Json();
}

const Projection& ProjectionFor(std::string_view world)
{
    const std::string key(world);
    if (const auto found = projections.find(key); found != projections.end()) return found->second;
    Projection result;
    std::error_code error;
    for (const auto& folder : std::filesystem::directory_iterator(std::filesystem::path(kRoot) / "maps", error)) {
        const auto pack = Read(folder.path() / "map.json");
        if (!pack.is_object() || _stricmp(pack.value("worldspace", "").c_str(), key.c_str()) != 0) continue;
        result = ParseProjection(pack.value("calibration", Json::object()));
        if (result.mode != Projection::Mode::None) break;
    }
    if (result.mode == Projection::Mode::None) spdlog::warn("infestations: no calibrated Fusion Map pack for {}", key);
    return projections.emplace(key, result).first->second;
}

void Dispatch(Json data)
{
    data["op"] = "infestations";
    data["version"] = fusionframework::tales_map::kVersion;
    auto payload = data.dump(-1, ' ', false, Json::error_handler_t::replace);
    if (payload == lastPayload) return;
    fusionframework::tales_map::Message message{fusionframework::tales_map::kMessageType, fusionframework::tales_map::kVersion,
        payload.c_str(), static_cast<std::uint32_t>(payload.size()), 0, nullptr};
    auto* messaging = F4SE::GetMessagingInterface();
    if (messaging && messaging->Dispatch(fusionframework::tales_map::kMessageType, &message, sizeof(message), "FusionMap") &&
        message.accepted == 1) lastPayload = std::move(payload);
}
}

bool Install()
{
    const auto presentation = Read(std::filesystem::path(kRoot) / "infestations/presentation.json");
    if (!presentation.is_object() || presentation.value("version", 0U) != kContractVersion) {
        spdlog::warn("infestations: converted map presentation is missing; fog is disabled");
        return false;
    }
    for (const auto& layer : presentation.value("fog", Json::object()).value("layers", Json::array())) {
        const auto file = layer.value("file", "");
        const double scale = layer.value("scale", 0.0), period = layer.value("period", 0.0);
        if (file.empty() || std::filesystem::path(file).filename().string() != file ||
            std::filesystem::path(file).extension() != ".dds" ||
            !std::filesystem::is_regular_file(std::filesystem::path(kRoot) / "infestations" / file) ||
            !std::isfinite(scale) || scale <= 0 || !std::isfinite(period) || period <= 0) continue;
        layers.push_back({{"src", "infestations/" + file}, {"scale", scale}, {"period", period}});
    }
    if (layers.empty()) {
        spdlog::warn("infestations: converted fog art is missing; fog is disabled");
        return false;
    }
    installed = true;
    return true;
}

void Update(std::string_view world, std::span<const Fog> fogs)
{
    if (!installed) return;
    const auto& projection = ProjectionFor(world);
    auto rows = Json::array();
    for (const auto& fog : fogs) {
        const auto center = projection.Pixel(fog.x, fog.y);
        const auto radius = projection.Radius(fog.x, fog.y, fog.radius);
        const auto site = projection.Pixel(fog.siteX, fog.siteY);
        if (!center || !radius || !site || !std::isfinite(center->first) || !std::isfinite(*radius)) continue;
        Json row{{"id", fog.id}, {"px", center->first}, {"py", center->second}, {"r", *radius},
            {"discovered", fog.discovered}, {"name", fog.name}};
        if (fog.discovered) row.update({{"sx", site->first}, {"sy", site->second}});
        rows.push_back(std::move(row));
    }
    Dispatch({{"session", session}, {"world", world}, {"layers", layers}, {"fogs", rows}});
}

void ClearSession()
{
    ++session;
    lastPayload.clear();
    Dispatch({{"session", session}, {"world", ""}, {"layers", Json::array()}, {"fogs", Json::array()}});
}
}
