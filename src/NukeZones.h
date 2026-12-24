#pragma once

namespace b21tfa::nukes {
inline constexpr std::uint32_t kSaveTag = 0x4E414654;
bool RegisterPapyrus();
void Install();
void BeforeLoad();
void OnGameLoaded();
void Revert();
bool UnsafeRespawn(std::uint32_t world, float x, float y);
// True when a live blast zone overlaps the circle; pending population restoration does not count.
bool OverlapsZone(std::uint32_t world, float x, float y, float radius);
// 849 GetIsInRegion on NukeRegionA/B/C: inside that region's silo blast zone. Safe from rolls on any thread.
bool InNukeRegion(std::uint32_t region, std::uint32_t world, float x, float y);
// From the leveled-list ForRef roll: the ref picked its template or item while inside a live zone.
void NoteRoll(RE::TESObjectREFR* ref);
void Save(const F4SE::SerializationInterface* serial);
bool LoadRecord(const F4SE::SerializationInterface* serial, std::uint32_t type,
    std::uint32_t version, std::uint32_t length);
}
