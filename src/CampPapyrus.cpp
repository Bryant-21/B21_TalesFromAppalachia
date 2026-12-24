#include "pch.h"
#include "FormLookup.h"
#include "CampPapyrus.h"
#include "PapyrusCompat.h"

// The only place native code calls into Papyrus.
//
// PlaceCampAt is a method on the quest's script, not a global, so the call goes through
// IVirtualMachine::DispatchMethodCall(objHandle, objName, funcName, arguments, callback) -
// the runtime adapter forwards the prepared arguments to vtable slot 2E
// (?DispatchMethodCall@VirtualMachine@Internal@BSScript@@UEAA_N_KAEBVBSFixedString@@1...).
// objName is the Papyrus script name, and the handle comes from the VM's own handle policy
// (?GetHandleForObject@HandlePolicy@GameScript@@UEBA_KIPEBX@Z), keyed by form type.
//
// The dispatch is asynchronous: it queues a Papyrus stack. A true return means the call was
// accepted, not that the script ran.

namespace b21tfa::papyrus {
namespace {

constexpr const char*   kModPlugin{ "B21_TalesFromAppalachia.esm" };
constexpr std::uint32_t kControllerQuestObjectID{ 0xFFF026 };

constexpr const char* kControllerScript{ "B21:B21_TFA_CampController" };
constexpr const char* kPlaceFunction{ "PlaceCampAtInWorld" };

bool g_loggedNoVM{ false };
bool g_loggedNoQuest{ false };
bool g_loggedNoHandle{ false };
bool g_loggedRejected{ false };

void LogOnce(bool& a_flag, const char* a_message)
{
    if (!a_flag) {
        a_flag = true;
        spdlog::error("{}", a_message);
    }
}

} // namespace

void DispatchPlacement(session::Placement a_placement)
{
    auto*      game = RE::GameVM::GetSingleton();
    const auto vm = game ? game->GetVM() : nullptr;
    if (!vm) {
        LogOnce(g_loggedNoVM, "camp papyrus: no Papyrus VM; placement not dispatched");
        return;
    }

    // Looked up per confirm rather than cached: a per-call hash lookup costs nothing at human
    // placement frequency.
    auto* dataHandler = RE::TESDataHandler::GetSingleton();
    auto* quest = dataHandler ? b21tfa::forms::LookupForm<RE::TESQuest>(kControllerQuestObjectID, kModPlugin)
                              : nullptr;
    if (!quest) {
        LogOnce(g_loggedNoQuest,
                "camp papyrus: controller quest FFF026 not found in B21_TalesFromAppalachia.esm; "
                "placement not dispatched");
        return;
    }

    auto&      handles = vm->GetObjectHandlePolicy();
    const auto handle =
        handles.GetHandleForObject(RE::BSScript::GetVMTypeID<RE::TESQuest>(), quest);
    if (handle == handles.EmptyHandle()) {
        LogOnce(g_loggedNoHandle,
                "camp papyrus: controller quest has no VM handle; placement not dispatched");
        return;
    }

    const RE::BSTThreadScrapFunction<bool(RE::BSScrapArray<RE::BSScript::Variable>&)> arguments{
        [vm, a_placement](RE::BSScrapArray<RE::BSScript::Variable>& out) {
            RE::BSScrapArray<RE::BSScript::Variable> values{5};
            auto* world = RE::TESForm::GetFormByID<RE::TESWorldSpace>(a_placement.worldspaceFormID);
            if (!PackForm(*vm, RE::BSScript::GetVMTypeID<RE::TESWorldSpace>(), world, values[0])) {
                spdlog::error("camp papyrus: failed to bind placement worldspace {:08X}", a_placement.worldspaceFormID);
                return false;
            }
            values[1] = a_placement.x;
            values[2] = a_placement.y;
            values[3] = a_placement.z;
            values[4] = a_placement.angleZ;
            out = std::move(values);
            return true;
        }};
    if (!vm->DispatchMethodCall(handle, kControllerScript, kPlaceFunction, arguments,
                                RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor>{})) {
        LogOnce(g_loggedRejected,
                "camp papyrus: PlaceCampAtInWorld rejected by the VM; is B21:B21_TFA_CampController "
                "attached to quest FFF026?");
        return;
    }

    spdlog::info("camp papyrus: PlaceCampAtInWorld({:08X}, {:.1f}, {:.1f}, {:.1f}, {:.1f} deg) dispatched",
                 a_placement.worldspaceFormID, a_placement.x, a_placement.y, a_placement.z, a_placement.angleZ);
}

} // namespace b21tfa::papyrus
