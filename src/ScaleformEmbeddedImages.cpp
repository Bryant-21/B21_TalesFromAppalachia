#include "pch.h"
#include "ScaleformEmbeddedImages.h"

#include <atomic>

namespace b21tfa::scaleformimages {
namespace {
using CreateImageFn = void* (*)(void*, void*, void*);
CreateImageFn gatedCreateImage, ungatedCreateImage;
std::atomic_uint32_t permits{};

void* CreateImage(void* creator, void* info, void* source)
{
    return (permits ? ungatedCreateImage : gatedCreateImage)(creator, info, source);
}
}

// FO4 rejects embedded SWF images outside pause menus. Its missing-image fill becomes a solid
// green panel under the HUD tint. Only the converted menus holding a permit bypass that gate.
bool Install()
{
    if (gatedCreateImage) return true;
    REL::Relocation<std::uintptr_t> vtable{RE::VTABLE::BSScaleformImageLoader[0]};
    const auto gate = *reinterpret_cast<std::uintptr_t*>(vtable.address() + 4 * sizeof(void*));
    const auto* code = reinterpret_cast<const std::uint8_t*>(gate);
    static constexpr std::uint8_t kGate[]{0x48, 0x8B, 0x05, 0, 0, 0, 0, 0x83, 0xB8, 0xE0, 0x01, 0, 0, 0, 0x0F, 0x87};
    for (std::size_t i = 0; i < std::size(kGate); ++i) {
        if ((i < 3 || i > 6) && code[i] != kGate[i]) {
            spdlog::warn("Scaleform: unrecognized image loader gate; embedded bitmap repair unavailable");
            return false;
        }
    }
    std::int32_t displacement{};
    std::memcpy(&displacement, code + 16, sizeof(displacement));
    ungatedCreateImage = reinterpret_cast<CreateImageFn>(gate + 20 + displacement);
    gatedCreateImage = reinterpret_cast<CreateImageFn>(vtable.write_vfunc(4, &CreateImage));
    return true;
}

Permit::Permit() { ++permits; }
Permit::~Permit() { --permits; }
}
