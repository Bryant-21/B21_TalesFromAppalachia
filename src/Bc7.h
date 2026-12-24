#pragma once

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

// BC7 decoding. FO76 interface textures are BC7, which Fallout 4's Scaleform cannot display, so
// Tales converts them to plain pixels first.
namespace b21tfa::bc7 {
namespace detail {
struct Mode {
    std::uint8_t subsets, partitionBits, rotationBits, selectorBits, colorBits, alphaBits,
        endpointPBits, sharedPBits, indexBits, index2Bits;
};
inline constexpr Mode kModes[8]{
    {3, 4, 0, 0, 4, 0, 1, 0, 3, 0}, {2, 6, 0, 0, 6, 0, 0, 1, 3, 0}, {3, 6, 0, 0, 5, 0, 0, 0, 2, 0},
    {2, 6, 0, 0, 7, 0, 1, 0, 2, 0}, {1, 0, 2, 1, 5, 6, 0, 0, 2, 3}, {1, 0, 2, 0, 7, 8, 0, 0, 2, 2},
    {1, 0, 0, 0, 7, 7, 1, 0, 4, 0}, {2, 6, 0, 0, 5, 5, 1, 0, 2, 0}};

// Bit i is pixel i's subset.
inline constexpr std::uint16_t kPartitions2[64]{
    0xCCCC, 0x8888, 0xEEEE, 0xECC8, 0xC880, 0xFEEC, 0xFEC8, 0xEC80, 0xC800, 0xFFEC, 0xFE80, 0xE800, 0xFFE8,
    0xFF00, 0xFFF0, 0xF000, 0xF710, 0x008E, 0x7100, 0x08CE, 0x008C, 0x7310, 0x3100, 0x8CCE, 0x088C, 0x3110,
    0x6666, 0x366C, 0x17E8, 0x0FF0, 0x718E, 0x399C, 0xAAAA, 0xF0F0, 0x5A5A, 0x33CC, 0x3C3C, 0x55AA, 0x9696,
    0xA55A, 0x73CE, 0x13C8, 0x324C, 0x3BDC, 0x6996, 0xC33C, 0x9966, 0x0660, 0x0272, 0x04E4, 0x4E40, 0x2720,
    0xC936, 0x936C, 0x39C6, 0x639C, 0x9336, 0x9CC6, 0x817E, 0xE718, 0xCCF0, 0x0FCC, 0x7744, 0xEE22};
// Bits 2i..2i+1 are pixel i's subset.
inline constexpr std::uint32_t kPartitions3[64]{
    0xAA685050, 0x6A5A5040, 0x5A5A4200, 0x5450A0A8, 0xA5A50000, 0xA0A05050, 0x5555A0A0, 0x5A5A5050,
    0xAA550000, 0xAA555500, 0xAAAA5500, 0x90909090, 0x94949494, 0xA4A4A4A4, 0xA9A59450, 0x2A0A4250,
    0xA5945040, 0x0A425054, 0xA5A5A500, 0x55A0A0A0, 0xA8A85454, 0x6A6A4040, 0xA4A45000, 0x1A1A0500,
    0x0050A4A4, 0xAAA59090, 0x14696914, 0x69691400, 0xA08585A0, 0xAA821414, 0x50A4A450, 0x6A5A0200,
    0xA9A58000, 0x5090A0A8, 0xA8A09050, 0x24242424, 0x00AA5500, 0x24924924, 0x24499224, 0x50A50A50,
    0x500AA550, 0xAAAA4444, 0x66660000, 0xA5A0A5A0, 0x50A050A0, 0x69286928, 0x44AAAA44, 0x66666600,
    0xAA444444, 0x54A854A8, 0x95809580, 0x96969600, 0xA85454A8, 0x80959580, 0xAA141414, 0x96960000,
    0xAAAA1414, 0xA05050A0, 0xA0A5A5A0, 0x96000000, 0x40804080, 0xA9A8A9A8, 0xAAAAAA44, 0x2A4A5254};
inline constexpr std::uint8_t kAnchor2[64]{
    15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 2, 8, 2, 2, 8, 8, 15, 2, 8, 2, 2,
    8, 8, 2, 2, 15, 15, 6, 8, 2, 8, 15, 15, 2, 8, 2, 2, 2, 15, 15, 6, 6, 2, 6, 8, 15, 15, 2, 2, 15, 15,
    15, 15, 15, 2, 2, 15};
inline constexpr std::uint8_t kAnchor3Second[64]{
    3, 3, 15, 15, 8, 3, 15, 15, 8, 8, 6, 6, 6, 5, 3, 3, 3, 3, 8, 15, 3, 3, 6, 10, 5, 8, 8, 6, 8, 5, 15, 15,
    8, 15, 3, 5, 6, 10, 8, 15, 15, 3, 15, 5, 15, 15, 15, 15, 3, 15, 5, 5, 5, 8, 5, 10, 5, 10, 8, 13, 15,
    12, 3, 3};
inline constexpr std::uint8_t kAnchor3Third[64]{
    15, 8, 8, 3, 15, 15, 3, 8, 15, 15, 15, 15, 15, 15, 15, 8, 15, 8, 15, 3, 15, 8, 15, 8, 3, 15, 6, 10, 15,
    15, 10, 8, 15, 3, 15, 10, 10, 8, 9, 10, 6, 15, 8, 15, 3, 6, 6, 8, 15, 3, 15, 15, 15, 15, 15, 15, 15,
    15, 15, 15, 3, 15, 15, 8};

inline constexpr std::uint8_t kWeights2[4]{0, 21, 43, 64};
inline constexpr std::uint8_t kWeights3[8]{0, 9, 18, 27, 37, 46, 55, 64};
inline constexpr std::uint8_t kWeights4[16]{0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64};

class Bits {
    const std::uint8_t* data;
    unsigned position{};
public:
    explicit Bits(const std::uint8_t* block) : data(block) {}
    unsigned Read(unsigned count)
    {
        unsigned value = 0;
        for (unsigned i = 0; i < count; ++i, ++position)
            value |= ((data[position >> 3] >> (position & 7)) & 1U) << i;
        return value;
    }
};

inline std::uint8_t Expand(unsigned value, unsigned bits)
{
    value <<= 8 - bits;
    return static_cast<std::uint8_t>(value | (value >> bits));
}

inline std::uint8_t Interpolate(unsigned from, unsigned to, unsigned index, unsigned bits)
{
    const unsigned weight = bits == 2 ? kWeights2[index] : bits == 3 ? kWeights3[index] : kWeights4[index];
    return static_cast<std::uint8_t>(((64 - weight) * from + weight * to + 32) >> 6);
}

inline unsigned Subset(const Mode& mode, unsigned partition, unsigned pixel)
{
    if (mode.subsets == 2) return (kPartitions2[partition] >> pixel) & 1U;
    if (mode.subsets == 3) return (kPartitions3[partition] >> (2 * pixel)) & 3U;
    return 0;
}

inline bool Anchor(const Mode& mode, unsigned partition, unsigned pixel)
{
    if (pixel == 0) return true;
    if (mode.subsets == 2) return pixel == kAnchor2[partition];
    if (mode.subsets == 3) return pixel == kAnchor3Second[partition] || pixel == kAnchor3Third[partition];
    return false;
}
}

// One 16-byte block to 4x4 RGBA pixels, row by row. Reserved blocks (first byte 0) decode to zero.
inline void DecodeBlock(const std::uint8_t* block, std::uint8_t* rgba)
{
    using namespace detail;
    unsigned modeIndex = 0;
    while (modeIndex < 8 && !(block[0] & (1U << modeIndex))) ++modeIndex;
    if (modeIndex == 8) {
        for (unsigned i = 0; i < 64; ++i) rgba[i] = 0;
        return;
    }
    const auto& mode = kModes[modeIndex];
    Bits bits(block);
    bits.Read(modeIndex + 1);
    const unsigned partition = bits.Read(mode.partitionBits);
    const unsigned rotation = bits.Read(mode.rotationBits);
    const unsigned selector = bits.Read(mode.selectorBits);
    const unsigned endpoints = mode.subsets * 2U;
    unsigned values[6][4]{};  // [endpoint][channel]
    for (unsigned channel = 0; channel < 3; ++channel)
        for (unsigned e = 0; e < endpoints; ++e) values[e][channel] = bits.Read(mode.colorBits);
    for (unsigned e = 0; e < endpoints; ++e) values[e][3] = mode.alphaBits ? bits.Read(mode.alphaBits) : 255;
    unsigned colorBits = mode.colorBits, alphaBits = mode.alphaBits;
    if (mode.endpointPBits || mode.sharedPBits) {
        unsigned pbits[6]{};
        if (mode.endpointPBits)
            for (unsigned e = 0; e < endpoints; ++e) pbits[e] = bits.Read(1);
        else
            for (unsigned s = 0; s < mode.subsets; ++s) pbits[2 * s] = pbits[2 * s + 1] = bits.Read(1);
        for (unsigned e = 0; e < endpoints; ++e)
            for (unsigned channel = 0; channel < (mode.alphaBits ? 4U : 3U); ++channel)
                values[e][channel] = (values[e][channel] << 1) | pbits[e];
        ++colorBits;
        if (alphaBits) ++alphaBits;
    }
    for (unsigned e = 0; e < endpoints; ++e) {
        for (unsigned channel = 0; channel < 3; ++channel) values[e][channel] = Expand(values[e][channel], colorBits);
        if (alphaBits) values[e][3] = Expand(values[e][3], alphaBits);
    }
    unsigned primary[16]{}, secondary[16]{};
    for (unsigned pixel = 0; pixel < 16; ++pixel)
        primary[pixel] = bits.Read(mode.indexBits - (Anchor(mode, partition, pixel) ? 1U : 0U));
    if (mode.index2Bits)
        for (unsigned pixel = 0; pixel < 16; ++pixel) secondary[pixel] = bits.Read(mode.index2Bits - (pixel == 0 ? 1U : 0U));
    for (unsigned pixel = 0; pixel < 16; ++pixel) {
        const unsigned subset = Subset(mode, partition, pixel);
        const auto& from = values[2 * subset];
        const auto& to = values[2 * subset + 1];
        unsigned colorIndex = primary[pixel], colorIndexBits = mode.indexBits;
        unsigned alphaIndex = primary[pixel], alphaIndexBits = mode.indexBits;
        if (mode.index2Bits) {
            alphaIndex = secondary[pixel];
            alphaIndexBits = mode.index2Bits;
            if (selector) {
                std::swap(colorIndex, alphaIndex);
                std::swap(colorIndexBits, alphaIndexBits);
            }
        }
        auto* out = rgba + 4 * pixel;
        for (unsigned channel = 0; channel < 3; ++channel)
            out[channel] = Interpolate(from[channel], to[channel], colorIndex, colorIndexBits);
        out[3] = Interpolate(from[3], to[3], alphaIndex, alphaIndexBits);
        if (rotation) std::swap(out[3], out[rotation - 1]);
    }
}

// A width x height BC7 surface (blocks row by row) to RGBA pixels.
inline std::vector<std::uint8_t> Decode(const std::uint8_t* data, std::size_t size, unsigned width, unsigned height)
{
    const unsigned across = (width + 3) / 4, down = (height + 3) / 4;
    std::vector<std::uint8_t> pixels(static_cast<std::size_t>(width) * height * 4);
    if (size < static_cast<std::size_t>(across) * down * 16) return {};
    std::uint8_t block[64];
    for (unsigned by = 0; by < down; ++by)
        for (unsigned bx = 0; bx < across; ++bx) {
            DecodeBlock(data + (static_cast<std::size_t>(by) * across + bx) * 16, block);
            for (unsigned y = 0; y < 4 && by * 4 + y < height; ++y)
                for (unsigned x = 0; x < 4 && bx * 4 + x < width; ++x)
                    for (unsigned channel = 0; channel < 4; ++channel)
                        pixels[((static_cast<std::size_t>(by) * 4 + y) * width + bx * 4 + x) * 4 + channel] =
                            block[(y * 4 + x) * 4 + channel];
        }
    return pixels;
}
}
