#include "pch.h"
#include "MenuPresentation.h"
#include "AlternateStart.h"

#include "Bc7.h"
#include "CatalogReaderSupport.h"
#include "Fo76Conditions.h"
#include "GameIDs.h"
#include "LeveledListConditions.h"
#include "TalesSettings.h"
#include "MainMenuUiRules.h"
#include "MenuPresentationRules.h"
#include "PhotoGallery.h"
#include "fusionframework/Paths.h"

#include "fusionframework/Hooks.h"
#include <nlohmann/json.hpp>
#include <wincodec.h>
#include <wrl/client.h>
#include "fusionframework/TextureArchive.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <fstream>
#include <functional>
#include <mutex>

namespace b21tfa::menupresentation {
namespace {
using BinkOpen = void* (*)(const char*, std::uint32_t);
using BinkSetSoundTrack = void (*)(std::uint32_t, std::uint32_t*);
constexpr auto kManifest = "Data/F4SE/Plugins/B21_TalesFromAppalachia/menu-presentation.json";
constexpr auto kMediaPrefix = "F4SE/Plugins/B21_TalesFromAppalachia/menu-media/";
std::mutex mediaMutex;
std::mt19937 random{std::random_device{}()};
std::vector<MediaPair> pairs;
std::vector<std::string> loadingBackgrounds;
std::vector<TitleArt> titleArt;
std::string previousId;
BinkOpen originalBinkOpen{};

bool StartsWithMediaRoot(std::string_view path)
{
    return path.starts_with(kMediaPrefix) && path.find("..") == std::string_view::npos &&
        path.find(':') == std::string_view::npos && path.find('\\') == std::string_view::npos;
}

std::filesystem::path LocalPath(const std::filesystem::path& path)
{
    return fusionframework::paths::GameRoot() / "Data" / path;
}

bool ValidMusic(const std::filesystem::path& path)
{
    RE::BSResourceNiBinaryStream stream(path.generic_string().c_str());
    std::array<char, 32> bytes{};
    return stream && stream.read(bytes.data(), bytes.size()) &&
        std::string_view(bytes.data(), 4) == "RIFF" &&
        std::string_view(bytes.data() + 8, 4) == "XWMA";
}

bool ValidBackground(const std::string& path)
{
    return path.starts_with("Textures/interface/loadingmenubackgrounds/") && path.ends_with(".dds") &&
        path.find("..") == std::string::npos && path.find('\\') == std::string::npos &&
        path.find(':') == std::string::npos;
}

bool ValidMedia(const std::filesystem::path& relative, std::string_view header)
{
    if (!StartsWithMediaRoot(relative.generic_string())) return false;
    const auto path = LocalPath(relative);
    std::error_code error;
    if (std::filesystem::is_symlink(path, error) || error ||
        !std::filesystem::is_regular_file(path, error) || error ||
        std::filesystem::file_size(path, error) < 32 || error) return false;
    std::array<char, 12> bytes{};
    std::ifstream stream(path, std::ios::binary);
    return stream.read(bytes.data(), bytes.size()) &&
        std::string_view(bytes.data(), header.size()) == header &&
        (header != "RIFF" || std::string_view(bytes.data() + 8, 4) == "XWMA");
}

// BACUP's rasterized FO76 title Vault Boys; none (an older conversion) keeps the placeholder icons.
std::vector<TitleArt> ReadTitleArt(const nlohmann::json& data)
{
    std::vector<TitleArt> art;
    for (const auto& row : data.value("title_art", nlohmann::json::array())) {
        try {
            const auto path = row.value("path", std::string{});
            const auto box = row.value("selected", std::vector<float>{});
            const auto label = row.value("label", std::string{});
            const int frames = row.value("frames", 1), columns = row.value("columns", 1);
            const float fps = row.value("fps", 30.0F);
            if (!label.empty() && mainmenuui::ValidTitleArtPath(path) && box.size() == 4 &&
                std::ranges::all_of(box, [](float v) { return std::isfinite(v); }) && box[2] > 0 && box[3] > 0 &&
                frames >= 1 && columns >= 1 && columns <= frames && std::isfinite(fps) && fps > 0) {
                art.push_back({label, path, box[0], box[1], box[2], box[3], frames, columns, fps, row.value("loop", true)});
                continue;
            }
        } catch (const std::exception&) {
        }
        spdlog::warn("menu presentation: skipping invalid title art entry {}", row.dump());
    }
    static bool told{};
    if (art.empty() && !std::exchange(told, true)) spdlog::info("menu presentation: the catalog has no FO76 title art; the title menu uses its placeholder art");
    return art;
}

void ReadPairs()
{
    const auto manifest = fusionframework::paths::GameRoot() / kManifest;
    std::ifstream stream(manifest);
    if (!stream) {
        spdlog::warn("menu presentation: media catalog missing: {}", manifest.string());
        return;
    }
    try {
        const auto data = nlohmann::json::parse(stream);
        if (data.value("schema_version", 0) != 1 || !data.contains("media_pairs") ||
            !data["media_pairs"].is_array()) {
            spdlog::warn("menu presentation: unsupported media catalog: {}", manifest.string());
            return;
        }
        auto art = ReadTitleArt(data);
        std::vector<MediaPair> validated;
        for (const auto& row : data["media_pairs"]) {
            const auto music = MusicResource(catalog::ValueOr(row, "music", ""));
            if (!music) continue;
            MediaPair pair{catalog::ValueOr(row, "id", ""), catalog::ValueOr(row, "loop", ""), *music};
            if (pair.id.empty() || !ValidMedia(pair.loop, "KB2") ||
                !ValidMusic(pair.music)) continue;
            if (std::ranges::find_if(validated, [&](const MediaPair& old) { return old.id == pair.id; })
                == validated.end()) validated.push_back(std::move(pair));
        }
        std::vector<std::string> backgrounds;
        for (const auto& row : data.value("loading_backgrounds", nlohmann::json::array()))
            if (row.is_string() && ValidBackground(row.get<std::string>())) backgrounds.push_back(row.get<std::string>());
        std::lock_guard lock(mediaMutex);
        pairs = std::move(validated);
        loadingBackgrounds = std::move(backgrounds);
        titleArt = std::move(art);
        spdlog::info("menu presentation: {} usable media pairs, {} loading backgrounds from {}",
            pairs.size(), loadingBackgrounds.size(), manifest.string());
    } catch (const std::exception& error) {
        spdlog::warn("menu presentation: invalid converted media catalog: {}", error.what());
    }
}

// A new theme for each title menu: [Menus] sMenuMusic, else a random one other than the last.
std::optional<MediaPair> SelectPair()
{
    std::lock_guard lock(mediaMutex);
    if (pairs.empty()) return std::nullopt;
    const auto wanted = settings::Load().GetString("Menus", "sMenuMusic", "mus_maintheme");
    auto index = FindPair(pairs, wanted);
    if (!index && wanted != "random")
        spdlog::warn("menu presentation: menu music {} is not in this conversion; playing a random theme", wanted);
    if (!index) index = ChoosePair(pairs, previousId, random);
    if (!index) return std::nullopt;
    previousId = pairs[*index].id;
    return pairs[*index];
}

bool EndsWithIgnoreCase(std::string_view value, std::string_view suffix)
{
    if (value.size() < suffix.size()) return false;
    value.remove_prefix(value.size() - suffix.size());
    return std::ranges::equal(value, suffix, [](char left, char right) {
        return std::tolower(static_cast<unsigned char>(left)) ==
            std::tolower(static_cast<unsigned char>(right));
    });
}


constexpr auto kSourceBink = "F4SE/Plugins/B21_TalesFromAppalachia/menu-media/Video/bink2w64_fo76.dll";
HMODULE sourceBink{};
bool sourceBinkDisabled{};
BinkOpen sourceBinkOpen{};
BinkSetSoundTrack originalSoundTracks{};
BinkSetSoundTrack sourceSoundTracks{};
bool sourceSoundReady{};
std::mutex movieMutex;
std::vector<void*> sourceMovies;
std::vector<std::uint32_t> movieSoundTracks;

void BinkSoundTracksHook(std::uint32_t count, std::uint32_t* tracks)
{
    originalSoundTracks(count, tracks);
    std::lock_guard lock(movieMutex);
    movieSoundTracks.clear();
    if (count) movieSoundTracks.assign(tracks, tracks + count);
}

bool SourceMovie(void* movie)
{
    std::lock_guard lock(movieMutex);
    return std::ranges::find(sourceMovies, movie) != sourceMovies.end();
}

template <int Tag, class R, class... A>
struct BinkRoute {
    using Fn = R (*)(void*, A...);
    static inline Fn stock{};
    static inline Fn source{};
    static R Call(void* movie, A... args)
    {
        return (source && SourceMovie(movie) ? source : stock)(movie, args...);
    }
};
using BinkPauseRoute = BinkRoute<0, std::int32_t, std::int32_t>;
using BinkSetVolumeRoute = BinkRoute<1, void, std::uint32_t, std::int32_t>;
using BinkDoFrameRoute = BinkRoute<2, std::int32_t>;
using BinkNextFrameRoute = BinkRoute<3, void>;
using BinkWaitRoute = BinkRoute<4, std::int32_t>;
using BinkCopyRoute = BinkRoute<5, std::int32_t, void*, std::int32_t, std::uint32_t, std::uint32_t,
    std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t>;
using BinkShouldSkipRoute = BinkRoute<6, std::int32_t>;
using BinkCloseRoute = BinkRoute<7, void>;

void BinkCloseHook(void* movie)
{
    if (BinkCloseRoute::source && SourceMovie(movie)) {
        BinkCloseRoute::source(movie);
        std::lock_guard lock(movieMutex);
        std::erase(sourceMovies, movie);
        return;
    }
    BinkCloseRoute::stock(movie);
}

void* OpenSourceMovie(const std::string& path, std::uint32_t flags, bool withSound)
{
    if (sourceBinkDisabled) return nullptr;
    if (!sourceBink) {
        const auto library = LocalPath(kSourceBink);
        std::error_code error;
        if (!std::filesystem::is_regular_file(library, error)) return nullptr;
        sourceBink = ::LoadLibraryExW(library.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
        if (!sourceBink) {
            spdlog::warn("menu presentation: could not load {}", library.string());
            return nullptr;
        }
        const auto get = [](const char* name) { return ::GetProcAddress(sourceBink, name); };
        sourceBinkOpen = reinterpret_cast<BinkOpen>(get("BinkOpen"));
        BinkPauseRoute::source = reinterpret_cast<BinkPauseRoute::Fn>(get("BinkPause"));
        BinkSetVolumeRoute::source = reinterpret_cast<BinkSetVolumeRoute::Fn>(get("BinkSetVolume"));
        BinkDoFrameRoute::source = reinterpret_cast<BinkDoFrameRoute::Fn>(get("BinkDoFrame"));
        BinkNextFrameRoute::source = reinterpret_cast<BinkNextFrameRoute::Fn>(get("BinkNextFrame"));
        BinkWaitRoute::source = reinterpret_cast<BinkWaitRoute::Fn>(get("BinkWait"));
        BinkCopyRoute::source = reinterpret_cast<BinkCopyRoute::Fn>(get("BinkCopyToBufferRect"));
        BinkShouldSkipRoute::source = reinterpret_cast<BinkShouldSkipRoute::Fn>(get("BinkShouldSkip"));
        BinkCloseRoute::source = reinterpret_cast<BinkCloseRoute::Fn>(get("BinkClose"));
        sourceSoundTracks = reinterpret_cast<BinkSetSoundTrack>(get("BinkSetSoundTrack"));
    }
    if (!sourceBinkOpen || !BinkPauseRoute::source || !BinkSetVolumeRoute::source || !BinkDoFrameRoute::source ||
        !BinkNextFrameRoute::source || !BinkWaitRoute::source || !BinkCopyRoute::source ||
        !BinkShouldSkipRoute::source || !BinkCloseRoute::source || !sourceSoundTracks) return nullptr;
    if (withSound && !sourceSoundReady) {
        using SoundOpen = void* (*)(std::uintptr_t, std::uintptr_t);
        using SoundSystem = std::int32_t (*)(SoundOpen, std::uintptr_t, std::uintptr_t);
        const auto initialize = reinterpret_cast<SoundSystem>(::GetProcAddress(sourceBink, "BinkSetSoundSystem2"));
        const auto backend = reinterpret_cast<SoundOpen>(::GetProcAddress(sourceBink, "BinkOpenXAudio2"));
        sourceSoundReady = initialize && backend && initialize(backend, 0, 0) != 0;
        if (sourceSoundReady) spdlog::info("menu presentation: FO76 movie audio initialized through XAudio2");
        else spdlog::error("menu presentation: FO76 movie audio initialization failed");
    }
    {
        std::lock_guard lock(movieMutex);
        const auto count = withSound && sourceSoundReady ? static_cast<std::uint32_t>(movieSoundTracks.size()) : 0;
        sourceSoundTracks(count, count ? movieSoundTracks.data() : nullptr);
        if (withSound) {
            for (std::uint32_t i = 0; i < count; ++i)
                spdlog::info("alternate start: FO76 intro audio track {}", movieSoundTracks[i]);
        }
    }
    auto* movie = sourceBinkOpen(path.c_str(), flags);
    if (movie) {
        const auto* header = static_cast<const std::uint32_t*>(movie);
        spdlog::info("menu presentation: FO76 movie {}x{} frames={} flags={:#x}", header[0], header[1], header[2], flags);
        std::lock_guard lock(movieMutex);
        sourceMovies.push_back(movie);
    }
    return movie;
}

bool ConvertedVideo(std::string_view path)
{
    std::string key(path);
    for (auto& ch : key) ch = ch == '\\' ? '/' : static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return key.find("/f4se/plugins/b21_talesfromappalachia/menu-media/video/") != std::string::npos && EndsWithIgnoreCase(key, ".bk2");
}

void* BinkOpenHook(const char* path, std::uint32_t flags)
{
    if (path && EndsWithIgnoreCase(path, "Intro.bk2") && alternatestart::WantsFO76Start()) {
        const auto target = LocalPath("F4SE/Plugins/B21_TalesFromAppalachia/menu-media/Video/Intro.bk2").string();
        if (auto* movie = OpenSourceMovie(target, flags, true)) {
            spdlog::info("alternate start: playing the converted FO76 intro");
            return movie;
        }
        spdlog::error("alternate start: converted FO76 intro unavailable; skipping the Fallout 4 intro");
        return nullptr;
    }
    // Fusion HUD opens the title loop it got from MainMenuMedia by its full path; FO4's Bink can't decode FO76's KB2j.
    if (path && ConvertedVideo(path)) {
        if (auto* movie = OpenSourceMovie(path, flags, false)) {
            spdlog::info("menu presentation: playing converted video through the FO76 Bink runtime");
            return movie;
        }
        spdlog::warn("menu presentation: the FO76 Bink runtime did not open {}", path);
    }
    return originalBinkOpen(path, flags);
}

template <class Fn>
bool HookBinkExport(HMODULE module, const char* name, Fn detour, Fn& original)
{
    const auto target = reinterpret_cast<std::uintptr_t>(::GetProcAddress(module, name));
    return target && fusionframework::hooks::Install({target, reinterpret_cast<void*>(detour),
        reinterpret_cast<void**>(&original)}, "menu presentation");
}

bool InstallBinkHook()
{
    if (originalBinkOpen) return true;
    auto* module = ::GetModuleHandleW(L"bink2w64.dll");
    if (!module) return false;
    // Routes first: once BinkOpen can hand out a FO76 movie, every call on it must be routed.
    const bool routed =
        HookBinkExport(module, "BinkSetSoundTrack", &BinkSoundTracksHook, originalSoundTracks) &&
        HookBinkExport(module, "BinkPause", &BinkPauseRoute::Call, BinkPauseRoute::stock) &&
        HookBinkExport(module, "BinkSetVolume", &BinkSetVolumeRoute::Call, BinkSetVolumeRoute::stock) &&
        HookBinkExport(module, "BinkDoFrame", &BinkDoFrameRoute::Call, BinkDoFrameRoute::stock) &&
        HookBinkExport(module, "BinkNextFrame", &BinkNextFrameRoute::Call, BinkNextFrameRoute::stock) &&
        HookBinkExport(module, "BinkWait", &BinkWaitRoute::Call, BinkWaitRoute::stock) &&
        HookBinkExport(module, "BinkCopyToBufferRect", &BinkCopyRoute::Call, BinkCopyRoute::stock) &&
        HookBinkExport(module, "BinkShouldSkip", &BinkShouldSkipRoute::Call, BinkShouldSkipRoute::stock) &&
        HookBinkExport(module, "BinkClose", &BinkCloseHook, BinkCloseRoute::stock);
    if (!routed) {
        spdlog::warn("menu presentation: Bink routing unavailable; converted video stays with Fallout 4's runtime");
        sourceBinkDisabled = true;
    }
    return HookBinkExport(module, "BinkOpen", &BinkOpenHook, originalBinkOpen);
}

bool DecodesPhoto(const photo_gallery::CatalogEntry& entry)
{
    std::error_code error;
    const auto& path = entry.photo.path;
    if (std::filesystem::is_symlink(path, error) || error ||
        !std::filesystem::is_regular_file(path, error) || error ||
        std::filesystem::file_size(path, error) != entry.photo.size || error ||
        std::filesystem::last_write_time(path, error) != entry.photo.modified || error) return false;
    const auto initialized = ::CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(initialized) && initialized != RPC_E_CHANGED_MODE) return false;
    Microsoft::WRL::ComPtr<IWICImagingFactory> factory;
    Microsoft::WRL::ComPtr<IWICBitmapDecoder> decoder;
    Microsoft::WRL::ComPtr<IWICBitmapFrameDecode> frame;
    Microsoft::WRL::ComPtr<IWICFormatConverter> converter;
    bool valid = false;
    if (SUCCEEDED(::CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(factory.GetAddressOf()))) &&
        SUCCEEDED(factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
            WICDecodeMetadataCacheOnDemand, decoder.GetAddressOf())) &&
        SUCCEEDED(decoder->GetFrame(0, frame.GetAddressOf())) &&
        SUCCEEDED(factory->CreateFormatConverter(converter.GetAddressOf())) &&
        SUCCEEDED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppRGBA,
            WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) {
        UINT width{}, height{};
        if (SUCCEEDED(converter->GetSize(&width, &height)) && width == entry.photo.width &&
            height == entry.photo.height && width <= 8192 && height <= 8192) {
            std::vector<BYTE> row(width * 4);
            valid = true;
            for (UINT y = 0; y < height; ++y) {
                WICRect area{0, static_cast<INT>(y), static_cast<INT>(width), 1};
                if (FAILED(converter->CopyPixels(&area, width * 4,
                    static_cast<UINT>(row.size()), row.data()))) { valid = false; break; }
            }
        }
    }
    converter.Reset();
    frame.Reset();
    decoder.Reset();
    factory.Reset();
    if (initialized == S_OK || initialized == S_FALSE) ::CoUninitialize();
    return valid;
}

// width x height RGBA pixels of source.
std::vector<BYTE> ScaledPixels(IWICImagingFactory& factory, IWICBitmapSource* source, UINT width, UINT height)
{
    Microsoft::WRL::ComPtr<IWICBitmapScaler> scaler;
    Microsoft::WRL::ComPtr<IWICFormatConverter> converter;
    std::vector<BYTE> pixels(static_cast<std::size_t>(width) * height * 4);
    if (SUCCEEDED(factory.CreateBitmapScaler(scaler.GetAddressOf())) &&
        SUCCEEDED(scaler->Initialize(source, width, height, WICBitmapInterpolationModeFant)) &&
        SUCCEEDED(factory.CreateFormatConverter(converter.GetAddressOf())) &&
        SUCCEEDED(converter->Initialize(scaler.Get(), GUID_WICPixelFormat32bppRGBA,
            WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)) &&
        SUCCEEDED(converter->CopyPixels(nullptr, width * 4, static_cast<UINT>(pixels.size()), pixels.data())))
        return pixels;
    return {};
}

using Pixels = Image;

Pixels Decode(const std::function<Pixels(IWICImagingFactory&)>& convert)
{
    const auto initialized = ::CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(initialized) && initialized != RPC_E_CHANGED_MODE) return {};
    Pixels pixels;
    {
        Microsoft::WRL::ComPtr<IWICImagingFactory> factory;
        if (SUCCEEDED(::CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                IID_PPV_ARGS(factory.GetAddressOf()))))
            pixels = convert(*factory.Get());
    }
    if (initialized == S_OK || initialized == S_FALSE) ::CoUninitialize();
    return pixels;
}

Pixels PhotoImage(const photo_gallery::CatalogEntry& entry)
{
    const auto& source = entry.photo.path;
    auto pixels = Decode([&](IWICImagingFactory& factory) {
        Microsoft::WRL::ComPtr<IWICBitmapDecoder> decoder;
        Microsoft::WRL::ComPtr<IWICBitmapFrameDecode> frame;
        UINT width{}, height{};
        if (FAILED(factory.CreateDecoderFromFilename(source.c_str(), nullptr, GENERIC_READ,
                WICDecodeMetadataCacheOnDemand, decoder.GetAddressOf())) ||
            FAILED(decoder->GetFrame(0, frame.GetAddressOf())) ||
            FAILED(frame->GetSize(&width, &height)) || width == 0 || height == 0) return Pixels{};
        const double fit = std::min({1.0, 1920.0 / width, 1080.0 / height});
        Pixels pixels{std::max(1U, static_cast<UINT>(width * fit)), std::max(1U, static_cast<UINT>(height * fit))};
        pixels.rgba = ScaledPixels(factory, frame.Get(), pixels.width, pixels.height);
        return pixels;
    });
    // u8string: string() throws on a name outside the ANSI code page.
    if (pixels.rgba.empty()) spdlog::warn("loading screen: could not decode {}", reinterpret_cast<const char*>(source.u8string().c_str()));
    return pixels;
}
}

const fusionframework::archives::TextureArchiveIndex& SeventySixTextures()
{
    static const auto index = [] {
        std::vector<std::filesystem::path> archives;
        // Wide names and no-throw increments: Data may hold files outside the ANSI code page, where string() throws.
        std::error_code error;
        for (std::filesystem::directory_iterator file(LocalPath(""), error), end; !error && file != end; file.increment(error)) {
            auto name = file->path().filename().wstring();
            std::ranges::transform(name, name.begin(), [](wchar_t ch) { return static_cast<wchar_t>(std::towlower(ch)); });
            if (name.starts_with(L"seventysix") && name.ends_with(L".ba2")) archives.push_back(file->path());
        }
        if (error) spdlog::warn("loading screen: Data folder scan stopped early: {}", error.message());
        fusionframework::archives::TextureArchiveIndex built;
        built.Build(archives);
        return built;
    }();
    return index;
}

namespace {
Pixels BackgroundImage(const std::string& path)
{
    constexpr std::size_t kDdsHeader = 148;
    const auto dds = SeventySixTextures().ReadDds(path);
    std::uint32_t height{}, width{}, format{};
    if (dds && dds->size() > kDdsHeader) {
        std::memcpy(&height, dds->data() + 12, 4);
        std::memcpy(&width, dds->data() + 16, 4);
        std::memcpy(&format, dds->data() + 128, 4);
    }
    // These ship as BC7 (DXGI 98/99), the only format decoded here.
    if (format != 98 && format != 99) {
        spdlog::warn("loading screen: {} is not a BC7 texture in a SeventySix archive", path);
        return {};
    }
    auto pixels = Decode([&](IWICImagingFactory& factory) {
            const std::size_t top = static_cast<std::size_t>((width + 3) / 4) * ((height + 3) / 4) * 16;
            const auto* blocks = reinterpret_cast<const std::uint8_t*>(dds->data()) + kDdsHeader;
            const auto size = dds->size() - kDdsHeader;
            if (size < top) return Pixels{};
            const auto decoded = bc7::Decode(blocks, size, width, height);
            Microsoft::WRL::ComPtr<IWICBitmap> bitmap;
            if (decoded.empty() || FAILED(factory.CreateBitmapFromMemory(width, height,
                    GUID_WICPixelFormat32bppRGBA, width * 4U, static_cast<UINT>(decoded.size()),
                    const_cast<BYTE*>(decoded.data()), bitmap.GetAddressOf()))) return Pixels{};
            // Stored square, to be stretched across a 16:9 screen.
            return Pixels{1920, 1080, ScaledPixels(factory, bitmap.Get(), 1920, 1080)};
        });
    if (pixels.rgba.empty()) spdlog::warn("loading screen: could not decode {}", path);
    return pixels;
}

}

namespace {
// BACUP's LoadingScreens catalog: FO76's loading screens, which FO4 can't show as records (their art is a 2D image).
struct Screen {
    std::string background, text;
    leveled::List list;  // its conditions; `table` keys its compiled items by their address
    leveled::ConditionTable table;
    bool usable{};
};
constexpr int kScreensVersion = 1;
std::mutex screensMutex;
std::vector<Screen> screens;  // filled once (kGameDataReady), then only read
const leveled::Catalog noConditionForms;

bool LocationFunction(const leveled::Condition& condition)
{
    return condition.function == 359 || condition.function == 844;
}

// Usable: art Tales can read and conditions it answers as FO76 does. 359 GetInCurrentLocation (and 844, which Tales
// reads as 359) is answered against the destination, so its location must resolve and it must run on the player.
bool Usable(Screen& screen)
{
    if (!ValidBackground(screen.background)) return false;
    if (!leveled::UnsupportedFunctions(screen.list, noConditionForms).empty()) return false;
    for (const auto& condition : screen.list.conditions) {
        if (!LocationFunction(condition)) continue;
        const auto& param = condition.params[0];
        if (condition.runOn != leveled::RunOn::Subject || condition.swap || !condition.global.empty() || !param ||
            !param->form || !leveled::ResolveForm<RE::BGSLocation>(*param->form))
            return false;
    }
    std::string reason;
    if (!screen.table.Compile(screen.list, noConditionForms, reason)) {
        spdlog::warn("loading screen: {} unusable: {}", screen.list.source, reason);
        return false;
    }
    return true;
}

void ReadScreens()
{
    std::lock_guard lock(screensMutex);
    if (!screens.empty()) return;
    for (const auto& document : catalog::KnownDocuments("LoadingScreens", kScreensVersion))
        for (const auto& row : catalog::ValueOr(document.json, "screens", nlohmann::json::array())) {
            auto& screen = screens.emplace_back();
            screen.background = catalog::ValueOr(row, "background", "");
            screen.text = catalog::ValueOr(row, "text", "");
            screen.list.source = catalog::ValueOr(row, "source", "");
            screen.list.conditions = leveled::detail::ParseConditions(catalog::ValueOr(row, "conditions", nlohmann::json::array()));
        }
    std::size_t usable = 0;
    for (auto& screen : screens) usable += (screen.usable = Usable(screen)) ? 1 : 0;
    if (!screens.empty()) spdlog::info("loading screen: {} of {} FO76 loading screens usable", usable, screens.size());
}

// FO4's GetInCurrentLocation (BGSLocation::IsRefAtLocation): the location or any parent of it.
bool InLocation(const RE::BGSLocation* destination, const RE::BGSLocation* location)
{
    for (auto* at = destination; at; at = at->parentLoc)
        if (at == location) return true;
    return false;
}

// An FO76 screen for a load into `destination`, chosen as FO4's PopulateLoadScreens chooses its own: its player
// conditions read with the player at the destination. nullopt without a catalog; an empty background when no screen
// qualifies.
std::optional<Screen*> ChooseScreen(const RE::BGSLocation* destination)
{
    std::lock_guard lock(screensMutex);
    if (screens.empty()) return std::nullopt;
    const leveled::RollContext context{RE::PlayerCharacter::GetSingleton()};
    std::vector<ScreenState> states;
    states.reserve(screens.size());
    for (auto& screen : screens) {
        if (!screen.usable) {
            states.push_back(ScreenState::Failed);
            continue;
        }
        if (screen.list.conditions.empty()) {
            states.push_back(ScreenState::Unconditioned);
            continue;
        }
        leveled::ConditionEvaluator evaluator(noConditionForms, [&](const leveled::Condition& condition, bool) -> std::optional<bool> {
            if (!LocationFunction(condition)) return screen.table.Passes(std::span(&condition, 1), noConditionForms, context);
            auto* location = leveled::ResolveForm<RE::BGSLocation>(*condition.params[0]->form);
            if (!location) return std::nullopt;
            return leveled::Compare(condition.op, InLocation(destination, location) ? 1.0f : 0.0f, condition.value);
        });
        states.push_back(evaluator.Evaluate(screen.list.conditions) ? ScreenState::Passed : ScreenState::Failed);
    }
    const auto candidates = LoadScreenCandidates(states);
    if (candidates.empty()) return nullptr;
    std::uniform_int_distribution<std::size_t> pick(0, candidates.size() - 1);
    std::lock_guard randomLock(mediaMutex);
    return &screens[candidates[pick(random)]];
}
}

Pixels LoadingImage(const RE::BGSLocation* destination, std::string& text)
{
    const auto config = settings::Load();
    const bool photos = config.GetBool("Menus", "bPhotoLoadingScreens", false);
    const bool backgrounds = config.GetBool("Menus", "bFO76LoadingScreens", true);
    if (photos) {
        const auto catalog = photo_gallery::ReadCatalog();
        if (const auto photo = ChoosePhoto(catalog, DecodesPhoto, random)) {
            if (auto pixels = PhotoImage(*photo); !pixels.rgba.empty()) return pixels;
        } else spdlog::info("loading screen: no usable photo among {} catalogued", catalog.size());
    }
    if (backgrounds) {
        if (const auto screen = ChooseScreen(destination)) {
            if (!*screen) return {};
            text = (*screen)->text;
            return BackgroundImage((*screen)->background);
        }
        bool read;
        {
            std::lock_guard lock(mediaMutex);
            read = !loadingBackgrounds.empty();
        }
        // The first loading screen can open before Install reads the catalog.
        if (!read) ReadPairs();
        std::optional<std::string> texture;
        {
            std::lock_guard lock(mediaMutex);
            if (!loadingBackgrounds.empty()) {
                std::uniform_int_distribution<std::size_t> pick(0, loadingBackgrounds.size() - 1);
                texture = loadingBackgrounds[pick(random)];
            }
        }
        if (!texture) spdlog::info("loading screen: the catalog lists no FO76 backgrounds");
        else return BackgroundImage(*texture);
    }
    return {};
}

bool InstallEarly()
{
    return InstallBinkHook();
}

void Install()
{
    ReadPairs();
    ReadScreens();
    InstallBinkHook();
}

MainMenuMedia PickMainMenuMedia()
{
    bool read;
    {
        std::lock_guard lock(mediaMutex);
        read = !pairs.empty() || !titleArt.empty();
    }
    // The first title menu loads before Install reads the catalog.
    if (!read) ReadPairs();
    MainMenuMedia media{.pair = SelectPair()};
    std::lock_guard lock(mediaMutex);
    media.art = titleArt;
    return media;
}

}
