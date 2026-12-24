#include "pch.h"
#include "FishingPlayer.h"
#include "GameIDs.h"

#include <RE/M/MiddleHighProcessData.h>
#include <RE/N/NEW_REFR_DATA.h>

namespace b21tfa::fishing {
namespace {

std::optional<std::uint32_t> StackID(RE::PlayerCharacter& player, RE::TESObjectWEAP& weapon,
                                   RE::ExtraDataList* extra)
{
    if (!player.inventoryList) return std::nullopt;
    const RE::BSAutoReadLock lock{player.inventoryList->rwLock};
    for (const auto& item : player.inventoryList->data) {
        if (item.object != &weapon) continue;
        std::uint32_t id{};
        for (auto* stack = item.stackData.get(); stack; stack = stack->nextStack.get(), ++id)
            if (stack->count > 0 && stack->extra.get() == extra) return id;
    }
    return std::nullopt;
}

// The stack's own instance, never a copy: after equipping, the engine walks the item's stacks until one holds this
// exact pointer, and a stack without an extra list past the equipped one crashes that walk.
RE::BGSObjectInstance Instance(RE::TESObjectWEAP& weapon, RE::ExtraDataList* extra)
{
    const auto* instance = extra ? extra->GetByType<RE::ExtraInstanceData>() : nullptr;
    return {&weapon, instance ? instance->data.get() : nullptr};
}

}

bool Player::Prepare(const GameData& data, RE::PlayerCharacter& player, const Rod& rod)
{
    auto* camera = RE::PlayerCamera::GetSingleton();
    auto* equip = RE::ActorEquipManager::GetSingleton();
    if (rod_ || !camera || !equip || !player.parentCell || !player.parentCell->IsAttached()) return false;
    if (!camera->QCameraEquals(RE::CameraStates::kFirstPerson) &&
        !camera->QCameraEquals(RE::CameraStates::k3rdPerson)) return false;
    const auto stackID = StackID(player, *data.FishingRod(), rod.extra.get());
    if (!stackID) return false;
    previousCamera_ = camera->QCameraEquals(RE::CameraStates::kFirstPerson) ?
        RE::CameraStates::kFirstPerson : RE::CameraStates::k3rdPerson;
    previousDrawn_ = player.GetWeaponMagicDrawn();
    RE::BGSObjectInstance equipped{nullptr, nullptr};
    player.GetEquippedItem(&equipped, RE::BGSEquipIndex{0});
    previousWeapon_ = equipped.object ? equipped.object->As<RE::TESObjectWEAP>() : nullptr;
    if (previousWeapon_ && player.inventoryList) {
        const RE::BSAutoReadLock lock{player.inventoryList->rwLock};
        bool found{};
        for (const auto& item : player.inventoryList->data) {
            if (item.object != previousWeapon_) continue;
            for (auto* stack = item.stackData.get(); stack; stack = stack->nextStack.get()) {
                if (stack->count > 0 && stack->IsEquipped()) {
                    previousExtra_ = stack->extra;
                    found = true;
                    break;
                }
            }
        }
        if (!found) { Forget(); return false; }
    }
    rod_ = data.FishingRod();
    rodExtra_ = rod.extra;
    cell_ = player.parentCell;
    const auto instance = Instance(*rod_, rod.extra.get());
    if (!equip->EquipObject(&player, instance, *stackID, 1, nullptr, false, true, false, true, false)) {
        Restore(player);
        return false;
    }
    player.DrawWeaponMagicHands(true);
    RE::NEW_REFR_DATA reference;
    reference.object = data.Furniture();
    reference.location = player.GetPosition();
    reference.direction = {0.0f, 0.0f, player.data.angle.z};
    reference.initializeScripts = false;
    if (cell_->IsInterior()) reference.interior = cell_;
    else reference.world = cell_->worldSpace;
    furniture_ = RE::TESDataHandler::GetSingleton()->CreateReferenceAtLocation(reference);
    if (!furniture_.get()) { Restore(player); return false; }
    return true;
}

bool Player::Enter(RE::PlayerCharacter& player)
{
    if (entered_) return OccupiesFurniture(player);
    const auto furniture = furniture_.get();
    if (!furniture || !furniture->Get3D() || !player.Get3D() || !HasRod(player)) return false;
    auto* camera = RE::PlayerCamera::GetSingleton();
    if (!camera) return false;
    if (camera->QCameraEquals(RE::CameraStates::kFirstPerson)) {
        using ForceCamera = void (*)(RE::PlayerCamera*);
        static REL::Relocation<ForceCamera> forceThird{ids::PlayerCamera::ForceThirdPerson};
        forceThird(camera);
        changedCamera_ = changedCamera_ || camera->QCameraEquals(RE::CameraStates::k3rdPerson);
        // The camera switch rebuilds the player view; enter furniture on a later update.
        return false;
    }
    if (!camera->QCameraEquals(RE::CameraStates::k3rdPerson)) return false;
    entered_ = player.PutActorInChairBedQuick(furniture.get(), 0);
    return entered_ && OccupiesFurniture(player);
}

bool Player::OccupiesFurniture(const RE::PlayerCharacter& player) const
{
    const auto* middle = player.currentProcess ? player.currentProcess->middleHigh : nullptr;
    return furniture_ && middle && (middle->currentFurniture == furniture_ || middle->occupiedFurniture == furniture_);
}

bool Player::HasRod(RE::PlayerCharacter& player) const
{
    RE::BGSObjectInstance equipped{nullptr, nullptr};
    player.GetEquippedItem(&equipped, RE::BGSEquipIndex{0});
    return rod_ && equipped.object == rod_;
}

void Player::Exit(RE::PlayerCharacter& player)
{
    if (OccupiesFurniture(player)) player.InitiateGetUpPackage();
}

void Player::Restore(RE::PlayerCharacter& player)
{
    if (!rod_) return;
    if (OccupiesFurniture(player)) {
        using Clear = void (*)(RE::AIProcess*, RE::Actor&, RE::SIT_SLEEP_STATE);
        static REL::Relocation<Clear> clear{ids::AIProcess::ClearFurniture};
        clear(player.currentProcess, player, RE::SIT_SLEEP_STATE::kNormal);
    }
    if (auto furniture = furniture_.get()) {
        furniture->Disable();
        furniture->MarkAsDeleted();
    }
    if (auto* camera = RE::PlayerCamera::GetSingleton(); (entered_ || changedCamera_) && camera &&
        (camera->QCameraEquals(RE::CameraStates::kFurniture) ||
         camera->QCameraEquals(RE::CameraStates::kFirstPerson) ||
         camera->QCameraEquals(RE::CameraStates::k3rdPerson)))
        camera->SetState(camera->GetState(previousCamera_).get());
    auto* equip = RE::ActorEquipManager::GetSingleton();
    RE::BGSObjectInstance current{nullptr, nullptr};
    player.GetEquippedItem(&current, RE::BGSEquipIndex{0});
    if (equip && (!current.object || current.object == rod_)) {
        if (current.object == rod_ && previousWeapon_ != rod_) {
            if (const auto stackID = StackID(player, *rod_, rodExtra_.get()))
                equip->UnequipObject(&player, &current, 1, nullptr, *stackID, false, true, false, true, nullptr);
        }
        if (previousWeapon_ && previousWeapon_ != rod_) {
            if (const auto stackID = StackID(player, *previousWeapon_, previousExtra_.get())) {
                const auto instance = Instance(*previousWeapon_, previousExtra_.get());
                equip->EquipObject(&player, instance, *stackID, 1, nullptr, false, true, false, true, false);
            }
        }
        player.DrawWeaponMagicHands(previousDrawn_);
    }
    Forget();
}

void Player::Forget()
{
    furniture_.reset();
    cell_ = nullptr;
    rod_ = nullptr;
    rodExtra_.reset();
    previousWeapon_ = nullptr;
    previousExtra_.reset();
    changedCamera_ = false;
    entered_ = false;
}

}
