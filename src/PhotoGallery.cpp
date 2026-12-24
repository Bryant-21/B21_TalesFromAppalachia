#include "pch.h"
#include "PhotoGallery.h"
#include "PhotoGalleryFiles.h"
#include "PhotoMode.h"
#include "Paths.h"
#include "TalesSettings.h"
#include "UiText.h"
#include "fusionframework/Config.h"

#include <nlohmann/json.hpp>

#include <chrono>
#include <iterator>
#include <fstream>
#include <deque>
#include <mutex>
#include <unordered_map>
#include <unordered_set>

namespace b21tfa::photo_gallery {
namespace {

using Clock = std::chrono::steady_clock;

struct ScreenshotConfig {
    bool enabled{};
    std::filesystem::path directory;
    std::filesystem::path photoDirectory;
    std::wstring prefix;
    std::int32_t nextIndex{-1};
};

using files::Photo;

std::mutex mutex;
bool installed{};
struct PendingCapture {
    CaptureId id{};
    Source source{Source::ProSnap};
    ScreenshotConfig config;
    files::Snapshot before;
    bool rendererFinished{};
    std::optional<Photo> observed;
    Clock::time_point observedAt{};
    Clock::time_point deadline{};
};
std::deque<PendingCapture> pendingCaptures;
struct Provenance {
    Source source{Source::Legacy};
    std::uintmax_t size{};
    std::filesystem::file_time_type modified{};
};
CaptureId nextCaptureId{};
std::unordered_map<std::wstring, Provenance> confirmed;

const char* SourceName(Source source)
{
    return source == Source::ProSnap ? "prosnap" : source == Source::PhotoMode ? "photomode" : "legacy";
}

Source PhotoSource(const Photo& photo)
{
    const auto found = confirmed.find(files::Key(photo.path));
    return found != confirmed.end() && found->second.size == photo.size && found->second.modified == photo.modified ?
        found->second.source : Source::Legacy;
}

std::filesystem::path Utf8Path(std::string_view value)
{
    if (value.empty()) return {};
    const auto count = ::MultiByteToWideChar(CP_UTF8, 0, value.data(), static_cast<int>(value.size()), nullptr, 0);
    if (count <= 0) return std::filesystem::path{std::string(value)};
    std::wstring wide(static_cast<std::size_t>(count), L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, value.data(), static_cast<int>(value.size()), wide.data(), count);
    return std::filesystem::path{wide};
}

std::string Utf8(const std::filesystem::path& path)
{
    const auto& wide = path.native();
    const auto count = ::WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
    if (count <= 0) return {};
    std::string result(static_cast<std::size_t>(count), '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), result.data(), count, nullptr, nullptr);
    return result;
}

ScreenshotConfig CurrentConfig()
{
    ScreenshotConfig result;
    const auto* enabled = RE::GetINISetting("bScreenshotToFile:Display");
    result.enabled = !enabled || enabled->GetBinary();
    const auto* baseSetting = RE::GetINISetting("sScreenShotBaseName:Display");
    auto base = Utf8Path(baseSetting ? baseSetting->GetString() : "ScreenShot");
    if (base.empty()) base = L"ScreenShot";
    if (base.is_relative()) base = std::filesystem::current_path() / base;
    base = base.lexically_normal();
    result.directory = base.has_parent_path() ? base.parent_path() : std::filesystem::current_path();
    const auto configured = Utf8Path(settings::Load().GetString("PhotoMode", "sPhotoDirectory", ""));
    result.photoDirectory = configured.empty() ? result.directory :
        (configured.is_absolute() ? configured : result.directory / configured).lexically_normal();
    result.prefix = base.filename().native();
    const auto* index = RE::GetINISetting("iScreenShotIndex:Display");
    if (index) result.nextIndex = index->GetInt();
    return result;
}

std::vector<Photo> CatalogPhotos(const ScreenshotConfig& config)
{
    auto photos = files::Scan(config.directory, config.prefix);
    if (files::Key(config.photoDirectory) != files::Key(config.directory)) {
        auto stored = files::Scan(config.photoDirectory, config.prefix);
        photos.insert(photos.end(), std::make_move_iterator(stored.begin()), std::make_move_iterator(stored.end()));
        std::ranges::sort(photos, [](const Photo& left, const Photo& right) {
            return left.modified > right.modified;
        });
    }
    return photos;
}

std::optional<Photo> StorePhoto(const Photo& photo, const ScreenshotConfig& config)
{
    if (files::Key(config.photoDirectory) == files::Key(config.directory)) return photo;
    std::error_code error;
    std::filesystem::create_directories(config.photoDirectory, error);
    if (error) {
        spdlog::warn("photo gallery: destination unavailable: {}", error.message());
        return photo;
    }
    auto target = config.photoDirectory / photo.path.filename();
    for (unsigned suffix = 1; std::filesystem::exists(target, error) && !error; ++suffix)
        target = config.photoDirectory / (photo.path.stem().wstring() + L"_" + std::to_wstring(suffix) +
            photo.path.extension().wstring());
    if (error) return photo;
    std::filesystem::rename(photo.path, target, error);
    if (error) {
        error.clear();
        if (!std::filesystem::copy_file(photo.path, target, std::filesystem::copy_options::none, error) || error) {
            spdlog::warn("photo gallery: could not store confirmed capture: {}", error.message());
            return photo;
        }
    }
    for (const auto& stored : files::Scan(config.photoDirectory, config.prefix)) {
        if (files::Key(stored.path) == files::Key(target)) {
            if (files::Key(photo.path) != files::Key(target))
                std::filesystem::remove(photo.path, error);
            return stored;
        }
    }
    spdlog::warn("photo gallery: stored capture failed PNG validation");
    return std::nullopt;
}

std::filesystem::path ManifestPath()
{
    return paths::data_dir() / L"photo-gallery.json";
}

void LoadManifest()
{
    confirmed.clear();
    std::ifstream stream(ManifestPath());
    if (!stream) return;
    try {
        const auto value = nlohmann::json::parse(stream);
        const auto version = value.value("version", 0);
        if ((version != 1 && version != 2) || !value["captures"].is_array()) return;
        for (const auto& entry : value["captures"]) {
            // V1 had no file identity: an overwritten path cannot be certified retroactively.
            if (version == 1 || !entry.is_object()) continue;
            const auto source = entry.value("source", "legacy");
            if (source != "prosnap" && source != "photomode") continue;
            const auto ticks = entry.at("modified").get<std::filesystem::file_time_type::duration::rep>();
            confirmed.emplace(files::Key(Utf8Path(entry.at("path").get<std::string>())),
                Provenance{source == "prosnap" ? Source::ProSnap : Source::PhotoMode,
                    entry.at("size").get<std::uintmax_t>(),
                    std::filesystem::file_time_type{std::filesystem::file_time_type::duration{ticks}}});
        }
    } catch (const std::exception& error) {
        spdlog::warn("photo gallery: ignored invalid capture catalog: {}", error.what());
    }
}

void SaveManifest()
{
    nlohmann::json captures = nlohmann::json::array();
    for (const auto& [path, stamp] : confirmed) captures.push_back({{"path", Utf8(std::filesystem::path{path})},
        {"source", SourceName(stamp.source)}, {"size", stamp.size}, {"modified", stamp.modified.time_since_epoch().count()}});
    if (!fusionframework::config::WriteFile(ManifestPath(), nlohmann::json{{"version", 2}, {"captures", captures}}.dump(2) + '\n'))
        spdlog::warn("photo gallery: could not persist provenance");
}

std::string PhotoId(const Photo& photo)
{
    const auto value = files::Key(photo.path) + L"|" + std::to_wstring(photo.size) + L"|" +
        std::to_wstring(photo.modified.time_since_epoch().count());
    return std::format("{:016x}", std::hash<std::wstring>{}(value));
}

nlohmann::json Snapshot()
{
    const auto config = CurrentConfig();
    nlohmann::json photos = nlohmann::json::array();
    if (config.enabled) {
        for (const auto& photo : CatalogPhotos(config)) {
            const auto systemTime = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
                photo.modified - std::filesystem::file_time_type::clock::now() + std::chrono::system_clock::now());
            const auto seconds = std::chrono::duration_cast<std::chrono::seconds>(systemTime.time_since_epoch()).count();
            photos.push_back({
                {"id", PhotoId(photo)}, {"path", Utf8(photo.path)}, {"name", Utf8(photo.path.filename())},
                {"size", photo.size}, {"modified", seconds}, {"width", photo.width}, {"height", photo.height},
                {"provenance", PhotoSource(photo) == Source::ProSnap ? "camera" : "legacy"},
                {"captureSource", SourceName(PhotoSource(photo))}
            });
        }
    }
    return {{"version", 1}, {"available", true}, {"captureEnabled", config.enabled},
        {"directory", Utf8(config.directory)}, {"photoDirectory", Utf8(config.photoDirectory)}, {"photos", photos}};
}

void OnMessage(F4SE::MessagingInterface::Message* message)
{
    if (!message || message->type != kMessageType || message->dataLen != sizeof(Query) || !message->data) return;
    Query query{};
    std::memcpy(&query, message->data, sizeof(query));
    if (query.magic != kMessageType || query.version != 1 || query.size != sizeof(Query) ||
        query.operation > kOpenPhotoModeOperation || !query.reply) return;
    std::string reply;
    if (query.operation == kOpenPhotoModeOperation) {
        reply = photomode::OpenFromFusionUI() ? R"({"version":1,"opened":true})" : R"({"version":1,"opened":false})";
    } else if (query.operation == kStatusOperation) {
        reply = R"({"version":1,"available":true,"catalogVersion":1})";
    } else {
        try {
            std::lock_guard lock(mutex);
            reply = Snapshot().dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
        } catch (const std::exception& error) {
            spdlog::error("photo gallery: listing failed: {}", error.what());
            reply = nlohmann::json{{"version", 1}, {"available", true}, {"error", i18n::Text("Photo catalog could not be read.")},
                                   {"photos", nlohmann::json::array()}}.dump();
        }
    }
    query.reply(query.context, reply.c_str(), static_cast<std::uint32_t>(reply.size()));
}

}

bool Install()
{
    std::lock_guard lock(mutex);
    if (installed) return true;
    LoadManifest();
    installed = true;
    return true;
}

void OnPluginMessage(void* message)
{
    if (installed) OnMessage(static_cast<F4SE::MessagingInterface::Message*>(message));
}

std::vector<CatalogEntry> ReadCatalog()
{
    std::lock_guard lock(mutex);
    const auto config = CurrentConfig();
    std::vector<CatalogEntry> result;
    if (config.enabled) for (const auto& photo : CatalogPhotos(config))
        result.push_back({photo, PhotoSource(photo)});
    return result;
}

bool CapturePending()
{
    std::lock_guard lock(mutex);
    return !pendingCaptures.empty();
}

CaptureId BeginCapture(Source source)
{
    std::lock_guard lock(mutex);
    PendingCapture capture;
    capture.config = CurrentConfig();
    if (!capture.config.enabled || source == Source::Legacy || !pendingCaptures.empty()) return 0;
    capture.id = ++nextCaptureId;
    capture.source = source;
    capture.before = files::Stamp(files::Scan(capture.config.directory, capture.config.prefix));
    capture.deadline = Clock::now() + std::chrono::seconds(5);
    pendingCaptures.push_back(std::move(capture));
    return nextCaptureId;
}

void CaptureProcessed(CaptureId id)
{
    std::lock_guard lock(mutex);
    for (auto capture = pendingCaptures.rbegin(); capture != pendingCaptures.rend(); ++capture) {
        if (!capture->rendererFinished && (id ? capture->id == id : capture->source == Source::ProSnap)) {
            capture->rendererFinished = true; break;
        }
    }
}

void CancelCapture(CaptureId id)
{
    std::lock_guard lock(mutex);
    for (auto capture = pendingCaptures.rbegin(); capture != pendingCaptures.rend(); ++capture) {
        if ((!capture->rendererFinished || id) && (id ? capture->id == id : capture->source == Source::ProSnap)) {
            pendingCaptures.erase(std::next(capture).base());
            break;
        }
    }
}

void Update()
{
    std::lock_guard lock(mutex);
    const auto now = Clock::now();
    bool changedManifest = false;
    std::unordered_set<std::wstring> claimed;
    for (auto capture = pendingCaptures.begin(); capture != pendingCaptures.end();) {
        if (now >= capture->deadline) {
            spdlog::warn("photo gallery: no completed PNG appeared after camera capture");
            capture = pendingCaptures.erase(capture);
            continue;
        }
        if (!capture->rendererFinished) { ++capture; continue; }
        std::optional<Photo> candidate;
        const auto photos = files::Scan(capture->config.directory, capture->config.prefix);
        if (capture->observed) {
            const auto observedKey = files::Key(capture->observed->path);
            claimed.insert(observedKey);
            for (const auto& photo : photos) if (files::Key(photo.path) == observedKey) { candidate = photo; break; }
        }
        if (!candidate && capture->config.nextIndex >= 0) {
            const auto expected = files::Key(capture->config.directory /
                (capture->config.prefix + std::to_wstring(capture->config.nextIndex) + L".png"));
            for (const auto& photo : photos) {
                const auto key = files::Key(photo.path);
                const auto prior = capture->before.find(key);
                if (key == expected && !claimed.contains(key) && (prior == capture->before.end() ||
                        prior->second.first != photo.size || prior->second.second != photo.modified)) {
                    candidate = photo;
                    break;
                }
            }
        }
        for (const auto& photo : photos) {
            if (candidate) break;
            const auto key = files::Key(photo.path);
            const auto prior = capture->before.find(key);
            if (!claimed.contains(key) && (prior == capture->before.end() || prior->second.first != photo.size ||
                    prior->second.second != photo.modified)) {
                candidate = photo;
                break;
            }
        }
        if (!candidate) { ++capture; continue; }
        if (!capture->observed || files::Key(capture->observed->path) != files::Key(candidate->path) ||
            capture->observed->size != candidate->size || capture->observed->modified != candidate->modified) {
            capture->observed = std::move(candidate);
            capture->observedAt = now;
            claimed.insert(files::Key(capture->observed->path));
            ++capture;
            continue;
        }
        if (now - capture->observedAt < std::chrono::milliseconds(250)) { ++capture; continue; }
        const auto stored = StorePhoto(*capture->observed, capture->config);
        if (stored) {
            confirmed[files::Key(stored->path)] = {capture->source, stored->size, stored->modified};
            spdlog::info("photo gallery: confirmed {} capture {}", SourceName(capture->source), Utf8(stored->path.filename()));
            changedManifest = true;
        }
        capture = pendingCaptures.erase(capture);
    }
    if (changedManifest) SaveManifest();
}

}
