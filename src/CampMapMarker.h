#pragma once

#include <cstdint>

#include "CampSession.h"

namespace b21tfa::mapmarker {

// ======================= FusionMap wire contract =======================
// Mirrors Fusion Map's src/map/DynamicMarkers.h exactly. Do not #include that
// header - this plugin must build and load with or without FusionMap installed, and
// the two mods are independent git repos. Re-registering the same id replaces the marker in
// place; there is no move op, so a camp that relocates just re-sends.
inline constexpr std::uint32_t kMessageType    = 0x42324D4BU;
inline constexpr std::uint32_t kMessageMagic   = 0x42324D4BU;
inline constexpr std::uint32_t kMessageVersion = 1U;
inline constexpr std::uint32_t kOpRegister     = 0U;
inline constexpr std::uint32_t kOpClear        = 1U;

struct RegisterMessage
{
    std::uint32_t magic;             // kMessageMagic
    std::uint32_t version;           // kMessageVersion
    std::uint32_t size;              // sizeof(RegisterMessage) == 256
    std::uint32_t op;                // kOpRegister | kOpClear
    std::uint32_t worldspaceFormID;  // RUNTIME FormID of the marker's WRLD, non-zero
    float         x, y, z;           // live world coords, must be finite
    char          id[64];            // opaque, NUL-terminated, non-empty
    char          label[96];         // UTF-8
    char          icon[64];          // SVG basename, may be empty
};
static_assert(sizeof(RegisterMessage) == 256);
// ===================== end FusionMap wire contract =====================

// Pushes the confirmed camp placement to FusionMap over F4SE messaging so the camp
// shows up on the full-screen map. Safe to call whether or not FusionMap is
// installed - a missing receiver is logged once and otherwise silent, never an error.
void PushCamp(session::Placement a_placement, bool legacy);

// Publishes the single player Survival Tent. Re-registering the fixed id moves the marker.
void PushSurvivalTent(std::uint32_t a_worldspaceFormID, float a_x, float a_y, float a_z);

// Minerva and Grahm follow their actors on the map while they are present. Register at kGameDataReady;
// ResetTravelingVendors after every load so the next frame re-sends both.
void InstallTravelingVendors();
void ResetTravelingVendors();

} // namespace b21tfa::mapmarker
