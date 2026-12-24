#pragma once

namespace b21tfa::groundmode {

// Registers the SetGroundMode Papyrus native. Returns false if F4SE's Papyrus interface
// is unavailable, in which case the director's calls no-op and the beast keeps the flying
// race — it still flies and lands, it just never chases on foot.
bool Install();

} // namespace b21tfa::groundmode
