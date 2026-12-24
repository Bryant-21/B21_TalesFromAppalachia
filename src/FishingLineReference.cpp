#include "pch.h"
#include "FishingLineReference.h"

#include <RE/N/NEW_REFR_DATA.h>
#include <RE/T/TaskQueueInterface.h>

namespace b21tfa::fishing {
namespace {

RE::NiPoint3 Point(WaterPoint value) { return {value.x, value.y, value.z}; }

void SetShape(RE::ExtraDataList& extra, const LineShape& shape)
{
    const auto halfExtents = Point(shape.halfExtents);
    // The spline expects a signed endpoint vector, despite the "half extents" API name.
    // The engine returns void; CommonLib's bool declaration reads an undefined return register.
    using Set = void (*)(RE::ExtraDataList*, const float*, const float*, const RE::NiPoint3*, const bool*);
    static REL::Relocation<Set> set{RE::ID::ExtraDataList::SetBendableSplineInfo};
    set(&extra, &shape.thickness, &shape.slack, &halfExtents, nullptr);
}

}

bool LineReference::Create(RE::BGSBendableSpline& base, RE::TESObjectCELL& cell, const LineShape& shape)
{
    Destroy();
    auto* handler = RE::TESDataHandler::GetSingleton();
    if (!handler || !cell.IsAttached()) return false;
    RE::NEW_REFR_DATA data;
    data.object = &base;
    data.location = Point(shape.center);
    data.direction = {0.0f, 0.0f, 0.0f};
    data.initializeScripts = false;
    if (cell.IsInterior()) data.interior = &cell;
    else data.world = cell.worldSpace;
    data.extra.reset(new RE::ExtraDataList());
    SetShape(*data.extra, shape);
    reference_ = handler->CreateReferenceAtLocation(data);
    return static_cast<bool>(reference_.get());
}

bool LineReference::Update(const LineShape& shape)
{
    auto reference = reference_.get();
    if (!reference || !reference->extraList || !reference->Get3D()) return false;
    auto* tasks = RE::TaskQueueInterface::GetSingleton();
    if (!tasks) return false;
    SetShape(*reference->extraList, shape);
    reference->SetLocationOnReference(Point(shape.center));
    reference->SetAngleOnReference({0.0f, 0.0f, 0.0f});
    tasks->QueueRebuildBendableSpline(*reference, false, nullptr);
    return true;
}

void LineReference::Destroy()
{
    if (auto reference = reference_.get()) {
        reference->Disable();
        reference->MarkAsDeleted();
    }
    Forget();
}

}
