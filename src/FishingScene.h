#pragma once

#include "FishingGameData.h"
#include "FishingLineReference.h"
#include "FishingModel.h"

namespace b21tfa::fishing {

class Scene {
public:
    bool Open(const GameData& data, RE::PlayerCharacter& player, const Rod& rod, WaterPoint surface);
    bool Animation(std::string_view event, RE::PlayerCharacter& player);
    bool ShowCatch(RE::AlchemyItem& item, RE::PlayerCharacter& player);
    void Splash(RE::PlayerCharacter& player, std::string_view name);
    void SetCatchSplash(std::string_view name) { catchSplash_ = name; }
    void StopWaterEffects();
    bool Advance(float seconds, RE::PlayerCharacter& player, const Session& session, const Input& input);
    void Destroy();
    void Forget();
    WaterPoint Surface() const { return surface_; }

private:
    const GameData* data_{};
    Model bobber_;
    Model fish_;
    LineReference line_;
    LineMotion lineMotion_;
    BobberMotion bobberMotion_;
    RE::BGSBendableSpline* lineBase_{};
    RE::ObjectRefHandle struggle_;
    std::string_view catchSplash_{"FishingBobberLandInWaterSplash"};
    WaterPoint surface_;
    WaterPoint waterOffset_;
    RE::NiPoint3 fishGrab_;
    float catchElapsed_{};
    float catchDuration_{0.5f};
};

}
