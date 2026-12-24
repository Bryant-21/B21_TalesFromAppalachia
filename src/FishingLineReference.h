#pragma once

#include "FishingLine.h"
#include <RE/Fallout.h>

namespace b21tfa::fishing {

class LineReference {
public:
    LineReference() = default;
    LineReference(const LineReference&) = delete;
    LineReference& operator=(const LineReference&) = delete;

    bool Create(RE::BGSBendableSpline& base, RE::TESObjectCELL& cell, const LineShape& shape);
    bool Update(const LineShape& shape);
    bool Exists() const { return static_cast<bool>(reference_.get()); }
    void Destroy();
    void Forget() { reference_.reset(); }

private:
    RE::ObjectRefHandle reference_;
};

}
