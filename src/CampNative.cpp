#include "pch.h"
#include "FormLookup.h"
#include "CampNative.h"
#include "CampMapMarker.h"
#include "Stash.h"
#include "GameIDs.h"
#include "PapyrusCompat.h"

#include <RE/B/BGSPrimitive.h>
#include <RE/E/ExtraMapMarker.h>
#include <RE/M/MapMarkerData.h>

namespace b21tfa::campnative {
namespace {
constexpr auto kPlugin = "B21_TalesFromAppalachia.esm";
constexpr auto kScript = "B21:B21_TFA_CampNative";
constexpr float kRadians = 0.017453292519943295F;
using VM = RE::BSScript::IVirtualMachine;
using Refs = std::vector<RE::TESObjectREFR*>;

void AddExtraCopy(RE::ExtraDataList* destination, RE::BSExtraData* source)
{
    using Function = void (*)(RE::ExtraDataList*, RE::BSExtraData*);
    static REL::Relocation<Function> function{ ids::ExtraDataList::AddExtraCopy };
    function(destination, source);
}

bool InWorld(RE::TESWorldSpace* world)
{
    const auto* player = RE::PlayerCharacter::GetSingleton();
    const auto* cell = player ? player->GetParentCell() : nullptr;
    return world && cell && !cell->IsInterior() && cell->worldSpace == world;
}

template <class T>
void Return(VM& vm, std::uint32_t stack, T result)
{
    RE::BSScript::Variable value;
    RE::BSScript::PackVariable(value, std::move(result));
    vm.ReturnFromLatent(stack, value);
}

bool PackReferences(VM& vm, const Refs& refs, RE::BSScript::Variable& value)
{
    RE::BSTSmartPointer<RE::BSScript::ObjectTypeInfo> type;
    if (!vm.GetScriptObjectType(RE::BSScript::GetVMTypeID<RE::TESObjectREFR>(), type) || !type) {
        return false;
    }
    RE::BSScript::TypeInfo arrayType{ type.get() };
    arrayType.SetArray(true);
    RE::BSTSmartPointer<RE::BSScript::Array> array;
    if (!vm.CreateArray(arrayType, static_cast<std::uint32_t>(refs.size()), array) || !array) {
        return false;
    }
    for (std::uint32_t i = 0; i < refs.size(); ++i) {
        if (!papyrus::PackForm(vm, RE::BSScript::GetVMTypeID<RE::TESObjectREFR>(), refs[i], array->elements[i])) {
            return false;
        }
    }
    value = std::move(array);
    return true;
}

void ReturnReferences(VM& vm, std::uint32_t stack, const Refs& refs)
{
    RE::BSScript::Variable value;
    if (!PackReferences(vm, refs, value)) {
        spdlog::error("camp: failed to bind created references to Papyrus; discarding incomplete CAMP");
        for (auto* ref : refs) {
            ref->MarkAsDeleted();
        }
    }
    vm.ReturnFromLatent(stack, value);
}

bool CreateCamp(VM& vm, std::uint32_t stack, std::monostate,
                RE::TESWorldSpace* world, float x, float y, float z, float yaw)
{
    const auto worldID = world ? world->GetFormID() : 0;
    F4SE::GetTaskInterface()->AddTask([&vm, stack, worldID, x, y, z, yaw] {
        if (!vm.IsWaitingOnLatent(stack)) {
            return;
        }
        Refs refs;
        auto* world = RE::TESForm::GetFormByID<RE::TESWorldSpace>(worldID);
        auto* dh = RE::TESDataHandler::GetSingleton();
        if (!dh || !InWorld(world)) {
            ReturnReferences(vm, stack, refs);
            return;
        }
        constexpr std::array<std::uint32_t, 7> templates{
            0, 0xFFF022, 0xFFF061, 0xFFF062, 0xFFF028, 0xFFF031, 0xFFF032
        };
        for (std::size_t i = 0; i < templates.size(); ++i) {
            auto* source = templates[i] ? b21tfa::forms::LookupForm<RE::TESObjectREFR>(templates[i], kPlugin) : nullptr;
            RE::NEW_REFR_DATA data;
            data.object = i == 0 ? b21tfa::forms::LookupForm<RE::TESObjectCONT>(0xFFF064, kPlugin) :
                                  source ? source->GetObjectReference() : nullptr;
            if (!data.object) {
                break;
            }
            data.world = world;
            data.location = { x, y, z };
            data.direction = { 0.0F, 0.0F, yaw * kRadians };
            data.forcePersist = true;
            data.initiallyDisabled = true;
            if (i == 1) {
                auto* primitive = source->extraList ? source->extraList->GetPrimitive() : nullptr;
                if (!primitive) {
                    break;
                }
                const RE::NiColorA color{ 0.0F, 1.0F, 0.0F, 0.15F };
                data.addPrimitive = reinterpret_cast<RE::BGSPrimitive*>(RE::BGSPrimitive::CreateAbstract(
                    primitive->type.get(), &primitive->radii, &color));
                if (!data.addPrimitive) {
                    break;
                }
            }
            if (i == 4) {
                if (!source->extraList) {
                    break;
                }
                // Copy only marker data; reference links and persistent-cell extras belong to the source.
                data.extra.reset(new RE::ExtraDataList());
                AddExtraCopy(data.extra.get(), source->extraList->GetByType<RE::ExtraMapMarker>());
                auto* marker = data.extra->GetByType<RE::ExtraMapMarker>();
                if (!marker || !marker->mapMarkerData) {
                    break;
                }
                auto* markerData = marker->mapMarkerData;
                markerData->flags = RE::MapMarkerData::Flag::kNone;
                markerData->originalFlags = RE::MapMarkerData::Flag::kNone;
            }
            const auto handle = dh->CreateReferenceAtLocation(data);
            const auto ref = handle.get();
            if (!ref) {
                break;
            }
            refs.push_back(ref.get());
        }
        auto* areaLink = b21tfa::forms::LookupForm<RE::BGSKeyword>(0x0B91E6, "Fallout4.esm");
        auto* storageLink = b21tfa::forms::LookupForm<RE::BGSKeyword>(0x02682F, "Fallout4.esm");
        if (refs.size() == templates.size() && areaLink && storageLink) {
            refs[1]->SetLinkedRef(refs[0], areaLink);
            refs[5]->SetLinkedRef(refs[0], storageLink);
            refs[6]->SetLinkedRef(refs[0], storageLink);
            spdlog::info("camp: created workshop {:08X} in world {:08X}", refs[0]->GetFormID(), worldID);
        } else {
            for (auto* ref : refs) {
                ref->MarkAsDeleted();
            }
            refs.clear();
            spdlog::error("camp: reference creation failed in world {:08X}", worldID);
        }
        ReturnReferences(vm, stack, refs);
    });
    return true;
}

bool MoveAnchor(VM& vm, std::uint32_t stack, std::monostate, RE::TESObjectREFR* workshop,
                RE::TESWorldSpace* world, float x, float y, float z, float yaw)
{
    const auto handle = workshop ? workshop->GetHandle() : RE::ObjectRefHandle{};
    const auto worldID = world ? world->GetFormID() : 0;
    F4SE::GetTaskInterface()->AddTask([&vm, stack, handle, worldID, x, y, z, yaw] {
        if (!vm.IsWaitingOnLatent(stack)) {
            return;
        }
        const auto ref = handle.get();
        auto* world = RE::TESForm::GetFormByID<RE::TESWorldSpace>(worldID);
        const bool valid = ref && InWorld(world) && ref->CanBeMoved();
        if (valid) {
            ref->SetLocationOnReference({ x, y, z });
            ref->MoveRefToNewSpace(nullptr, world);
            ref->SetAngleOnReference({ 0.0F, 0.0F, yaw * kRadians });
            ref->Update3DPosition(true);
            ref->MoveHavok(true);
        }
        Return(vm, stack, valid);
    });
    return true;
}

void SyncStorage(std::monostate, RE::TESObjectREFR* workshop, RE::TESObjectREFR* scrap, RE::TESObjectREFR* ammoStore)
{
    stash::SyncCamp(workshop, scrap, ammoStore);
}

void PublishCamp(std::monostate, RE::TESObjectREFR* workshop, bool legacy)
{
    if (!workshop) {
        return;
    }
    const auto handle = workshop->GetHandle();
    F4SE::GetTaskInterface()->AddTask([handle, legacy] {
        const auto ref = handle.get();
        if (!ref) {
            return;
        }
        const auto* cell = ref->GetParentCell();
        const auto* world = cell ? cell->worldSpace : nullptr;
        if (world) {
            const auto p = ref->GetPosition();
            mapmarker::PushCamp({ p.x, p.y, p.z, 0.0F, world->GetFormID() }, legacy);
        }
    });
}

bool Bind(VM* vm)
{
    // Latent dispatch returns a start flag; ReturnFromLatent supplies the declared script result.
    auto* createCamp = new RE::BSScript::NativeFunction(kScript, "CreateCamp", CreateCamp, true);
    createCamp->retType = RE::BSScript::GetTypeInfo<Refs>().value_or(nullptr);
    if (!vm->BindNativeMethod(createCamp)) {
        spdlog::error("camp: failed to bind CreateCamp");
        return false;
    }
    vm->SetCallableFromTasklets(kScript, "CreateCamp", false);
    vm->BindNativeMethod(kScript, "MoveAnchor", MoveAnchor, false, true);
    vm->BindNativeMethod(kScript, "SyncStorage", SyncStorage);
    vm->BindNativeMethod(kScript, "PublishCamp", PublishCamp);
    return true;
}
}

bool RegisterPapyrus()
{
    return F4SE::GetPapyrusInterface()->Register(Bind);
}
}
