#include "pch.h"
#include "CampMapMarker.h"
#include "CampWorldIdentity.h"
#include "TalesSettings.h"
#include "UiText.h"
#include "VendorMapMarkerRules.h"
#include "fusionframework/PlayerUpdate.h"

#include <algorithm>
#include <array>
#include <optional>
#include <string>
#include <cstring>
#include <string_view>

namespace b21tfa::mapmarker {
namespace {

constexpr const char* kMarkerLabel = "C.A.M.P.";
constexpr const char* kTentMarkerID = "b21_survival_tent";
constexpr const char* kTentMarkerIcon = "b21_SurvivalTent";

bool g_loggedNoWorldspace{ false };
bool g_loggedNoMessaging{ false };
bool g_loggedNoReceiver{ false };

void LogOnce(bool& a_flag, const char* a_message)
{
    if (!a_flag) {
        a_flag = true;
        spdlog::warn("{}", a_message);
    }
}

// std::strncpy trips MSVC's C4996 "unsafe CRT" deprecation; a_dest is left zero-initialized
// by RegisterMessage's brace-init, so a bounded memcpy plus an explicit terminator gives the
// same guarantee without it.
void CopyBounded(char* a_dest, std::size_t a_destSize, std::string_view a_src)
{
    const std::size_t n = std::min(a_src.size(), a_destSize - 1);
    std::memcpy(a_dest, a_src.data(), n);
    a_dest[n] = '\0';
}

void Push(std::uint32_t a_worldspaceFormID, float a_x, float a_y, float a_z,
          std::string_view a_id, std::string_view a_label, std::string_view a_icon)
{
    auto* world = RE::TESForm::GetFormByID<RE::TESWorldSpace>(a_worldspaceFormID);
    if (!world) {
        LogOnce(g_loggedNoWorldspace, "map marker: worldspace is unavailable");
        return;
    }
    auto* messaging = F4SE::GetMessagingInterface();
    if (!messaging) {
        LogOnce(g_loggedNoMessaging, "map marker: no MessagingInterface; marker not pushed");
        return;
    }

    RegisterMessage msg{};
    msg.magic = kMessageMagic;
    msg.version = kMessageVersion;
    msg.size = sizeof(msg);
    msg.op = kOpRegister;
    msg.worldspaceFormID = a_worldspaceFormID;
    msg.x = a_x;
    msg.y = a_y;
    msg.z = a_z;
    CopyBounded(msg.id, sizeof(msg.id), a_id);
    CopyBounded(msg.label, sizeof(msg.label), a_label);
    CopyBounded(msg.icon, sizeof(msg.icon), a_icon);

    if (!messaging->Dispatch(kMessageType, &msg, sizeof(msg), "FusionMap")) {
        LogOnce(g_loggedNoReceiver,
                "map marker: FusionMap not installed; marker not pushed");
        return;
    }
    spdlog::info("map marker: pushed \"{}\" at ({:.1f}, {:.1f}, {:.1f})", a_id,
                 a_x, a_y, a_z);
}

void Clear(std::string_view a_id)
{
    auto* messaging = F4SE::GetMessagingInterface();
    if (!messaging) return;
    RegisterMessage msg{};
    msg.magic = kMessageMagic;
    msg.version = kMessageVersion;
    msg.size = sizeof(msg);
    msg.op = kOpClear;
    CopyBounded(msg.id, sizeof(msg.id), a_id);
    messaging->Dispatch(kMessageType, &msg, sizeof(msg), "FusionMap");
}

constexpr const char* kVendorIcon = "map.vendor.traveling";

struct Vendor
{
    const char* id;
    std::uint32_t npc;                  // SeventySix.esm NPC_, names the marker when no copy is loaded
    std::array<std::uint32_t, 4> refs;  // SeventySix.esm ACHRs; the first enabled, living one is the vendor
    std::uint32_t aliasQuest{};         // B21_TalesFromAppalachia.esm quest whose alias 0 holds the vendor
    std::optional<vendormarkers::Spot> stop;  // where the vendor stands when no copy is loaded
    bool known{};
    std::optional<vendormarkers::Spot> sent;
};

struct Seen
{
    vendormarkers::Spot spot;
    float z{};
    std::string label;
};

// Minerva's four copies are not persistent, so they exist only while their cell is loaded. The rotation quest's
// alias makes the copy it holds persistent; with the alias empty she stays on the copy the data leaves enabled,
// at Fort Atlas.
std::array g_vendors{
    Vendor{ "b21_vendor_minerva", 0x5FFDEC, { 0x60A306, 0x60A307, 0x60A308, 0x65B0CC }, 0x00083D,
            vendormarkers::Spot{ 0x25DA15, 83767.94F, 72048.58F } },
    Vendor{ "b21_vendor_grahm", 0x17F096, { 0x44D49E } },
};
float g_sincePoll{};

std::optional<Seen> Visible(RE::Actor* a_actor)
{
    if (!a_actor || a_actor->IsDisabled() || a_actor->IsDeleted() || a_actor->IsDead(false)) return std::nullopt;
    // Unloaded persistent actors still report their last position; one walking between cells has no parent cell
    // (both vendors travel only in Appalachia), and an interior has no world to draw them on.
    auto* world = a_actor->GetParentCell() ? a_actor->GetWorldSpace()
                                           : RE::TESDataHandler::GetSingleton()->LookupForm<RE::TESWorldSpace>(0x25DA15, "SeventySix.esm");
    if (!world) return std::nullopt;
    return Seen{ { world->GetFormID(), a_actor->GetPositionX(), a_actor->GetPositionY() }, a_actor->GetPositionZ(),
                 a_actor->GetDisplayFullName() };
}

std::optional<Seen> Present(const Vendor& a_vendor)
{
    auto* data = RE::TESDataHandler::GetSingleton();
    if (auto* quest = a_vendor.aliasQuest ? data->LookupForm<RE::TESQuest>(a_vendor.aliasQuest, "B21_TalesFromAppalachia.esm") : nullptr) {
        if (const auto held = quest->GetAliasedRef(0).get(); held && held->As<RE::Actor>())
            return Visible(held->As<RE::Actor>());
    }
    for (const auto ref : a_vendor.refs) {
        if (auto* actor = ref ? data->LookupForm<RE::Actor>(ref, "SeventySix.esm") : nullptr; actor && !actor->IsDisabled())
            return Visible(actor);
    }
    auto* world = a_vendor.stop ? data->LookupForm<RE::TESWorldSpace>(a_vendor.stop->world, "SeventySix.esm") : nullptr;
    auto* npc = world ? data->LookupForm<RE::TESNPC>(a_vendor.npc, "SeventySix.esm") : nullptr;
    if (!npc) return std::nullopt;
    return Seen{ { world->GetFormID(), a_vendor.stop->x, a_vendor.stop->y }, 0, std::string(RE::TESFullName::GetFullName(*npc)) };
}

void PollVendors(RE::PlayerCharacter*, float a_delta)
{
    g_sincePoll += a_delta;
    if (g_sincePoll < 2.0F) return;
    g_sincePoll = 0;
    const bool shown = settings::Load().GetBool("Vendors", "bTravelingVendorsOnMap", false);
    for (auto& vendor : g_vendors) {
        const auto seen = shown ? Present(vendor) : std::nullopt;
        const auto now = seen ? std::optional{ seen->spot } : std::nullopt;
        switch (vendormarkers::Decide(vendor.known, vendor.sent, now)) {
        case vendormarkers::Action::kRegister:
            Push(now->world, now->x, now->y, seen->z, vendor.id, seen->label, kVendorIcon);
            break;
        case vendormarkers::Action::kClear:
            Clear(vendor.id);
            break;
        case vendormarkers::Action::kNone:
            continue;
        }
        vendor.known = true;
        vendor.sent = now;
    }
}

} // namespace

void InstallTravelingVendors()
{
    if (!RE::TESDataHandler::GetSingleton()->LookupLoadedModByName("SeventySix.esm")) return;
    fusionframework::player::OnUpdate(900, &PollVendors);
}

void ResetTravelingVendors()
{
    for (auto& vendor : g_vendors) vendor.known = false;
    g_sincePoll = 2.0F;
}

void PushCamp(session::Placement a_placement, bool legacy)
{
    auto* world = RE::TESForm::GetFormByID<RE::TESWorldSpace>(a_placement.worldspaceFormID);
    auto* file = world ? world->GetFile(0) : nullptr;
    if (!file) {
        LogOnce(g_loggedNoWorldspace, "camp map marker: worldspace has no source plugin");
        return;
    }
    const auto markerID = CampMarkerID(file->filename, world->GetLocalFormID(), legacy);

    Push(a_placement.worldspaceFormID, a_placement.x, a_placement.y, a_placement.z,
         markerID, kMarkerLabel, {});
}

void PushSurvivalTent(std::uint32_t a_worldspaceFormID, float a_x, float a_y, float a_z)
{
    Push(a_worldspaceFormID, a_x, a_y, a_z, kTentMarkerID, i18n::Text("Survival Tent").c_str(),
         kTentMarkerIcon);
}

} // namespace b21tfa::mapmarker
