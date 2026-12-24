#pragma once

#include "FishingGameData.h"

namespace b21tfa::fishing {

class Player {
public:
    bool Prepare(const GameData& data, RE::PlayerCharacter& player, const Rod& rod);
    bool Enter(RE::PlayerCharacter& player);
    bool OccupiesFurniture(const RE::PlayerCharacter& player) const;
    bool HasRod(RE::PlayerCharacter& player) const;
    RE::TESObjectCELL* Cell() const { return cell_; }
    void Exit(RE::PlayerCharacter& player);
    void Restore(RE::PlayerCharacter& player);
    void Forget();

private:
    RE::ObjectRefHandle furniture_;
    RE::TESObjectCELL* cell_{};
    RE::TESObjectWEAP* rod_{};
    RE::BSTSmartPointer<RE::ExtraDataList> rodExtra_;
    RE::TESObjectWEAP* previousWeapon_{};
    RE::BSTSmartPointer<RE::ExtraDataList> previousExtra_;
    RE::CameraState previousCamera_{RE::CameraStates::k3rdPerson};
    bool previousDrawn_{};
    bool changedCamera_{};
    bool entered_{};
};

}
