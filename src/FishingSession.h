#pragma once

#include "FishingSimulation.h"
#include <optional>
#include <string_view>

namespace b21tfa::fishing {

enum class State : std::uint32_t {
    none, entering, waiting, throwing, bobbering, minigame, success, reward, failure, returning, stopping
};
enum class CastOutcome { caught, escaped, missedBite, earlyHook, cancelled };

struct SessionEvent {
    std::string_view animation;
    BobEvent bob{BobEvent::none};
    std::optional<CastOutcome> result;
};

class Session {
public:
    State state{State::none};
    Minigame game;
    Bobber bobber;

    void Enter() { state = State::entering; }

    SessionEvent Cast(Fish fish, Settings settings, Modifiers modifiers, bool large, bool displayFish)
    {
        if (state != State::waiting) return {};
        game = {};
        game.fish = fish;
        game.settings = settings;
        game.modifiers = modifiers;
        bobber = {};
        bobber.settings = settings;
        bobber.modifiers = modifiers;
        large_ = large;
        displayFish_ = displayFish;
        state = State::throwing;
        return {"CastingStart"};
    }

    SessionEvent Select(Random& random)
    {
        if (state == State::bobbering) {
            if (bobber.Hook()) {
                game.Hook(random);
                state = State::minigame;
                return {"HookedStart"};
            }
            state = State::returning;
            return {"CastingExit", BobEvent::none, CastOutcome::earlyHook};
        }
        if (state == State::reward) {
            state = State::returning;
            return {"CatchExit"};
        }
        return {};
    }

    void Animation(std::string_view name, Random& random)
    {
        if ((name == "idlechairsitting" || name == "furnitureIdleSlave") &&
            (state == State::entering || state == State::returning || state == State::failure)) {
            state = State::waiting;
        } else if (name == "CastingIdle" && state == State::throwing) {
            game.Cast(random);
            bobber.Cast(random);
            state = State::bobbering;
        } else if (name == "CatchIdle" && state == State::success) {
            state = State::reward;
        }
    }

    SessionEvent Advance(float seconds, const Input& input, Random& random)
    {
        if (state == State::bobbering) {
            const auto event = bobber.Advance(seconds, random);
            if (event == BobEvent::missed) {
                state = State::returning;
                return {"CastingExit", event, CastOutcome::missedBite};
            }
            return {{}, event};
        }
        if (state != State::minigame) return {};
        game.Advance(seconds, input, random);
        if (game.result == CatchResult::caught) {
            state = displayFish_ ? State::success : State::returning;
            return {displayFish_ ? (large_ ? "LargeCatchSuccess" : "CatchSuccess") : "CatchFailed",
                    BobEvent::none, CastOutcome::caught};
        }
        if (game.result == CatchResult::escaped) {
            state = State::failure;
            return {"CatchFailed", BobEvent::none, CastOutcome::escaped};
        }
        return {};
    }

    SessionEvent Stop()
    {
        if (state == State::none || state == State::stopping) return {};
        const bool castPending = state == State::throwing || state == State::bobbering || state == State::minigame;
        state = State::stopping;
        return {"standStart", BobEvent::none, castPending ? std::optional{CastOutcome::cancelled} : std::nullopt};
    }

private:
    bool large_{};
    bool displayFish_{};
};

}
