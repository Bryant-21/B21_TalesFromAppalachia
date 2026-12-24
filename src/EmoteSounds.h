#pragma once

#include <cstdint>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <string_view>

namespace b21tfa::emotes {

class SoundPlayback {
public:
    struct Started {
        std::uint64_t generation;
        std::uintptr_t owner;
        std::string name;
    };

    void Begin(std::uintptr_t owner, std::uintptr_t idle) {
        std::lock_guard lock(mutex_);
        ++generation_;
        owner_ = owner;
        idle_ = idle;
    }

    std::optional<Started> Capture(std::uintptr_t owner, std::uintptr_t idle,
        std::string_view tag, std::string_view name) {
        if ((tag != "SoundPlay" && tag != "SoundPlayAt") || name.empty()) return std::nullopt;
        std::lock_guard lock(mutex_);
        if (!owner_ || !idle_ || owner != owner_ || idle != idle_) return std::nullopt;
        return Started{generation_, owner_, std::string{name}};
    }

    template <class StopSound>
    void Complete(const Started& started, StopSound stop) {
        {
            std::lock_guard lock(mutex_);
            if (started.generation == generation_ && started.owner == owner_) {
                sounds_.insert(started.name);
                return;
            }
        }
        // Animation dispatch can finish after cancellation has drained the session.
        stop(started.owner, started.name);
    }

    template <class StopSound>
    void Stop(StopSound stop) {
        std::uintptr_t owner;
        std::set<std::string> sounds;
        {
            std::lock_guard lock(mutex_);
            owner = owner_;
            owner_ = idle_ = 0;
            ++generation_;
            sounds.swap(sounds_);
        }
        for (const auto& name : sounds) stop(owner, name);
    }

private:
    std::mutex mutex_;
    std::uint64_t generation_{};
    std::uintptr_t owner_{};
    std::uintptr_t idle_{};
    std::set<std::string> sounds_;
};

}
