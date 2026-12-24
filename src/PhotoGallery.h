#pragma once

#include <cstdint>
#include "PhotoGalleryFiles.h"

namespace b21tfa::photo_gallery {

inline constexpr std::uint32_t kMessageType = 0x42325047U;
inline constexpr std::uint32_t kStatusOperation = 0;
inline constexpr std::uint32_t kCatalogOperation = 1;
// Fusion Map's Photo Mode button (FO76 map: T / Y): Photo Mode opens once the map has closed.
inline constexpr std::uint32_t kOpenPhotoModeOperation = 2;

struct Query {
    std::uint32_t magic{kMessageType};
    std::uint32_t version{1};
    std::uint32_t size{40};
    std::uint32_t operation{kCatalogOperation};
    std::uint32_t reserved{};
    void (*reply)(void*, const char*, std::uint32_t){};
    void* context{};
};
static_assert(sizeof(Query) == 40);

enum class Source { Legacy, ProSnap, PhotoMode };
struct CatalogEntry {
    files::Photo photo;
    Source source{Source::Legacy};
};
using CaptureId = std::uint64_t;
std::vector<CatalogEntry> ReadCatalog();
bool Install();
void OnPluginMessage(void* message);  // an F4SE::MessagingInterface::Message*, from Main.cpp's listener
CaptureId BeginCapture(Source source = Source::ProSnap);
void CaptureProcessed(CaptureId id = 0);
void CancelCapture(CaptureId id = 0);
bool CapturePending();
void Update();

}
