#include "pch.h"
#include "FishingModel.h"
#include "GameIDs.h"

#include <RE/B/BSModelDB.h>
#include <RE/L/LOADED_CELL_DATA.h>
#include <RE/N/NiCloningProcess.h>
#include <RE/N/NiUpdateData.h>

namespace b21tfa::fishing {

bool Model::Load(const RE::TESModel& model, RE::TESObjectCELL& cell)
{
    Destroy();
    const auto* path = model.GetModel();
    if (!path || !*path || !cell.IsAttached() || !cell.loadedData || !cell.loadedData->cell3D) return false;
    const auto& children = cell.loadedData->cell3D->children;
    constexpr auto dynamicIndex = static_cast<std::uint16_t>(RE::TESObjectCELL::CELLNODE::kDynamic);
    auto* parent = children.size() > dynamicIndex && children[dynamicIndex] ? children[dynamicIndex]->IsNode() : nullptr;
    static REL::Relocation<void**> visibility{RE::ID::BSPrecomputedVisibility::MultiCellVisibilityData::Singleton};
    if (!parent || !*visibility) return false;
    RE::BSModelDB::DBTraits::ArgsType args{};
    args.prepareAfterLoad = true;
    args.performProcess = true;
    args.loadTextures = true;
    RE::NiPointer<RE::NiNode> source;
    if (RE::BSModelDB::Demand(path, &source, args) != RE::BSResource::ErrorCode::kNone || !source) return false;
    RE::NiCloningProcess cloning{};
    cloning.copyType = RE::NiCloningProcess::CopyType::kCopyExact;
    cloning.scale = {1.0f, 1.0f, 1.0f};
    RE::NiPointer<RE::NiObject> copy{source->CreateClone(cloning)};
    // NiObject::Clone calls ProcessClone on the source after its virtual CreateClone.
    source->ProcessClone(cloning);
    if (!copy || !copy->IsNode()) return false;
    root_.reset(copy->IsNode());
    root_->SetAppCulled(true);
    parent->AttachChild(root_.get(), true);
    visibility_ = *visibility;
    // Like BSTempEffectParticle, temporary clones must join the dynamic visibility query.
    using Register = void (*)(void*, RE::NiAVObject*);
    static REL::Relocation<Register> registerObject{ids::MultiCellVisibility::RegisterDynamicObject};
    registerObject(visibility_, root_.get());
    return true;
}

void Model::Pose(const RE::NiTransform& transform)
{
    if (!root_ || !root_->parent) return;
    root_->local = root_->parent->world.Invert() * transform;
    RE::NiUpdateData update;
    root_->Update(update);
}

void Model::Visible(bool visible)
{
    if (root_) root_->SetAppCulled(!visible);
}

RE::NiAVObject* Model::Node(const char* name) const
{
    return root_ ? root_->GetObjectByName(RE::BSFixedString{name}) : nullptr;
}

void Model::Destroy()
{
    if (root_ && visibility_) {
        using Unregister = void (*)(void*, RE::NiAVObject*);
        static REL::Relocation<Unregister> unregisterObject{ids::MultiCellVisibility::UnregisterDynamicObject};
        unregisterObject(visibility_, root_.get());
    }
    if (root_ && root_->parent) root_->parent->DetachChild(root_.get());
    Forget();
}

}
