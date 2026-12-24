#pragma once

namespace b21tfa::experience {
// What to do with the cached GFx value of Fallout 4's experience meter, which lives in HUDMenu's
// movie. kHide/kShow on HUDMenu (console tm, other mods) destroys that movie and builds a new one,
// so the cached value can outlive it: touching or even releasing it then reads freed memory.
enum class Disposal {
    kNone,     // nothing cached
    kRestore,  // movie is live HUDMenu's: put the alpha back, then release
    kRelease,  // movie is still alive but closing: release without restoring
    kForget,   // movie may be gone: drop the value without any Scaleform call
};

class MeterLease {
public:
    void Hold(const void* movie)
    {
        movie_ = movie;
        held_ = movie != nullptr;
    }

    bool Held() const { return held_; }

    Disposal Restore(const void* liveMovie) { return Take(liveMovie, Disposal::kRestore); }
    Disposal HUDClosed(const void* liveMovie) { return Take(liveMovie, Disposal::kRelease); }

    // A new HUDMenu can be allocated where the old movie was, so an identity check can't catch a
    // missed close; anything still held when HUDMenu opens belongs to a dead movie.
    Disposal HUDOpened() { return Take(nullptr, Disposal::kForget); }

private:
    Disposal Take(const void* liveMovie, Disposal whileAlive)
    {
        if (!held_) return Disposal::kNone;
        held_ = false;
        return liveMovie && liveMovie == movie_ ? whileAlive : Disposal::kForget;
    }

    const void* movie_{};
    bool held_{};
};
}
