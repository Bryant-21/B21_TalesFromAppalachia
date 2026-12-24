#pragma once

#include <RE/Fallout.h>

namespace b21tfa::fishing {

class Model {
public:
    Model() = default;
    Model(const Model&) = delete;
    Model& operator=(const Model&) = delete;

    bool Load(const RE::TESModel& model, RE::TESObjectCELL& cell);
    void Pose(const RE::NiTransform& transform);
    void Visible(bool visible);
    RE::NiAVObject* Node(const char* name) const;
    RE::NiNode* Root() const { return root_.get(); }
    void Destroy();
    void Forget() { root_.reset(); visibility_ = nullptr; }

private:
    RE::NiPointer<RE::NiNode> root_;
    void* visibility_{};
};

}
