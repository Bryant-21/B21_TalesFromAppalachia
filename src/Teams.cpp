#include "pch.h"
#include "Teams.h"
#include "CompanionProgression.h"
#include "FormLookup.h"
#include "PapyrusCompat.h"
#include "PerkCardSupport.h"
#include "PerkCards.h"
#include "PerkWeight.h"
#include "ScaleformTranslations.h"
#include "TeamPerkPassives.h"
#include "TeamPerkSupport.h"

#include "fusionframework/Api.h"
#include "fusionframework/PlayerUpdate.h"
#include "fusionframework/contracts/B21Teams.h"

#include <algorithm>
#include <atomic>
#include <cstring>

namespace b21tfa::teams {
namespace {
constexpr auto kPlugin = "B21_TalesFromAppalachia.esm";
enum Tag : std::uint32_t { kMutated = 1, kGhoul = 2 };

const B21Teams_Api* api{};
RE::TESQuest* allyQuest{};
RE::BGSKeyword* allyKeyword{};
RE::ActorValueInfo* mutationCount{};
RE::BGSKeyword *ghoul4{}, *ghoul76{}, *playerGhoul{}, *mutationKeyword{};
std::atomic_bool loaded{};
float refreshSeconds{};

bool IsMutated(RE::Actor* actor)
{
    if (mutationCount && actor->GetActorValue(*mutationCount) > 0) return true;
    auto* effects = actor->GetActiveEffectList();
    if (!effects || !mutationKeyword) return false;
    for (const auto& item : effects->data) {
        const auto* active = item.get();
        if (!active || active->flags.any(RE::ActiveEffect::Flags::kInactive, RE::ActiveEffect::Flags::kDispelled,
            RE::ActiveEffect::Flags::kWornOff) || (active->duration > 0 && active->elapsedSeconds >= active->duration)) continue;
        if ((active->spell && active->spell->HasKeyword(mutationKeyword)) ||
            (active->effect && active->effect->effectSetting && active->effect->effectSetting->HasKeyword(mutationKeyword))) return true;
    }
    return false;
}

std::uint32_t Tags(RE::Actor* actor)
{
    const bool ghoul = (ghoul4 && actor->HasKeyword(ghoul4)) || (ghoul76 && actor->HasKeyword(ghoul76)) ||
        (playerGhoul && actor->HasKeyword(playerGhoul));
    return (IsMutated(actor) ? kMutated : 0) | (ghoul ? kGhoul : 0);
}

// FO76 allies keep their ALLY menu and go back to their settlement through the ally runtime.
bool OwnsAlly(RE::Actor* actor) { return allyKeyword && actor->HasKeyword(allyKeyword); }

void CallAllyRuntime(RE::Actor* actor, const char* method, std::int32_t order = -1)
{
    auto* game = RE::GameVM::GetSingleton();
    const auto vm = game ? game->GetVM() : nullptr;
    if (!vm || !allyQuest) return;
    const auto handle = vm->GetObjectHandlePolicy().GetHandleForObject(RE::BSScript::GetVMTypeID<RE::TESQuest>(), allyQuest);
    std::vector<RE::BSScript::Variable> values(order < 0 ? 1 : 2);
    if (!papyrus::PackForm(*vm, RE::BSScript::GetVMTypeID<RE::Actor>(), actor, values[0])) return;
    if (order >= 0) values[1] = order;
    vm->DispatchMethodCall(handle, "B21:B21_TFA_AllyRuntime", method, [values](RE::BSScrapArray<RE::BSScript::Variable>& out) {
        out.assign(values.begin(), values.end());
        return true;
    }, RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor>{});
}

void ReleaseAlly(RE::Actor* actor) { CallAllyRuntime(actor, "LeaveTeam"); }

void OrderAlly(RE::Actor* actor, std::int32_t kind, RE::TESObjectREFR*)
{
    if (kind == B21Teams_Follow || kind == B21Teams_Wait || kind == B21Teams_Come)
        CallAllyRuntime(actor, "TeamOrder", kind);
}

void HudRow(std::uint32_t formID, B21Teams_HudRow* out)
{
    const auto card = perkcards::SharedCompanionCard(formID);
    const auto length = std::min(card.size(), sizeof(out->subtitle) - 1);
    std::memcpy(out->subtitle, card.data(), length);
    out->subtitle[length] = '\0';
    const auto progress = companionprogression::HUDProgress(formID);
    out->level = static_cast<std::int32_t>(progress.level);
    out->levelUp = progress.levelUp >= 0;
}

const B21Teams_Hooks hooks{sizeof(B21Teams_Hooks), Tags, OwnsAlly, ReleaseAlly, HudRow, OrderAlly};

// Tales' perk cards and team perks run on the player update whether or not B21_Teams is installed; B21_Teams
// listens on the same player update for its roster.
void Update(RE::PlayerCharacter* player, float delta)
{
    if (!loaded || !std::isfinite(delta) || delta <= 0 || delta > 1) return;
    if (auto* ui = RE::UI::GetSingleton(); ui && (ui->menuMode || ui->itemMenuMode.load_unchecked())) return;
    if (auto* main = RE::Main::GetSingleton(); main && (!main->gameActive || main->freezeTime)) return;
    refreshSeconds -= delta;
    if (refreshSeconds <= 0) {
        companionprogression::Refresh();
        perkcards::RefreshCompanionShares();
        perkweights::Refresh();
        refreshSeconds = .25F;
    }
    teamperks::Update(player, delta);
    teamsupport::Update(player, delta);
    perksupport::Update(player, delta);
}

bool Bind(RE::BSScript::IVirtualMachine* vm)
{
    constexpr auto script = "B21:B21_TFA_TeamNative";
    vm->BindNativeMethod(script, "Enabled", +[](std::monostate) { return api && api->enabled(); });
    vm->BindNativeMethod(script, "Notice", +[](std::monostate, std::string key, RE::Actor* actor) {
        const auto id = actor ? actor->GetFormID() : 0;
        if (auto* tasks = F4SE::GetTaskInterface()) tasks->AddTask([key = std::move(key), id] {
            auto text = translations::Translate(key);
            auto* who = id ? RE::TESForm::GetFormByID<RE::Actor>(id) : nullptr;
            const char* name = who ? who->GetDisplayFullName() : nullptr;
            if (const auto at = text.find("<Name>"); at != std::string::npos) text.replace(at, 6, name ? name : "");
            RE::SendHUDMessage::ShowHUDMessage(text.c_str(), nullptr, true, false);
        });
    });
    vm->BindNativeMethod(script, "ExpectArrival", +[](std::monostate) { ExpectArrival(); });
    return true;
}
}

void Install()
{
    static bool installed{};
    if (installed) return;
    installed = true;
    allyQuest = forms::LookupForm<RE::TESQuest>(0xFFF100, kPlugin);
    allyKeyword = forms::LookupForm<RE::BGSKeyword>(0xFFF101, kPlugin);
    mutationCount = forms::LookupForm<RE::ActorValueInfo>(0x6C2DBA, "SeventySix.esm");
    ghoul4 = forms::LookupForm<RE::BGSKeyword>(0x0EAFB7, "Fallout4.esm");
    ghoul76 = forms::LookupForm<RE::BGSKeyword>(0x0EAFB7, "SeventySix.esm");
    playerGhoul = forms::LookupForm<RE::BGSKeyword>(0x79CCE5, "SeventySix.esm");
    mutationKeyword = forms::LookupForm<RE::BGSKeyword>(0x3808CE, "SeventySix.esm");
    fusionframework::player::OnUpdate(380, Update);
    api = fusionframework::api::Find<B21Teams_Api>(kB21TeamsApi);
    if (!FUSIONFRAMEWORK_API_HAS(api, registerHooks)) {
        api = nullptr;
        spdlog::warn("companion team: B21_Teams is not installed; Tales sees no team");
        return;
    }
    api->registerHooks(&hooks);
    spdlog::info("companion team: B21_Teams found; ally, tag, HUD row and order hooks registered");
}

void BeforeLoad()
{
    loaded = false;
    refreshSeconds = 0;
}

void OnGameLoaded()
{
    loaded = true;
}

bool RegisterPapyrus()
{
    auto* papyrus = F4SE::GetPapyrusInterface();
    return papyrus && papyrus->Register(Bind);
}

std::vector<Member> Members()
{
    std::vector<Member> members;
    if (!api) return members;
    std::vector<B21Teams_Member> rows(16);
    for (;;) {
        const auto count = api->members(rows.data(), static_cast<std::uint32_t>(rows.size()));
        if (count <= rows.size()) {
            rows.resize(count);
            break;
        }
        rows.resize(count);
    }
    for (const auto& row : rows) members.push_back({row.formID, (row.tags & kMutated) != 0, (row.tags & kGhoul) != 0});
    return members;
}

bool HasMembers() { return api && api->hasMembers(); }

bool IsMember(std::uint32_t formID) { return api && api->isMember(formID); }

void ExpectArrival()
{
    if (api) api->expectArrival();
}
}
