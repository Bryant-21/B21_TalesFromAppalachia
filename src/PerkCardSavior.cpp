#include "pch.h"
#include "PerkCardSavior.h"
#include "PerkCardUtilityRules.h"
#include "PerkCards.h"
#include "PerkVaultBoy.h"
#include "RespawnHooks.h"
#include "FormLookup.h"
#include "TeamPerkSupport.h"
#include <fstream>
#include <random>

namespace b21tfa::perksavior {
namespace {
perkutility::Catalog rules;
RE::TESNPC* savior{};
std::vector<RE::BGSLocation*> vaults;
bool ready{}, loaded{}, validSave{true}, seen{};
struct Pending {
    std::uint32_t actor{};
} pending;
std::vector<std::pair<unsigned, std::string>> preserved;

bool InVault(RE::PlayerCharacter& player)
{
    for (auto* location : vaults) {
        RE::TESConditionItem check{};
        check.data.value = 1;
        check.data.functionData.function = static_cast<RE::SCRIPT_OUTPUT>(359);
        check.data.functionData.param[0] = location;
        if (check.IsTrue(&player, &player)) return true;
    }
    return false;
}
}
void Install()
{
    if (ready) return;
    try {
        auto source = perkcards::CatalogJson();
        if (source.is_null()) return;
        auto selected = nlohmann::json::array();
        for (const auto& card : source.at("cards"))
            if (card.at("key").get<std::string>() == perkutility::MysteriousSavior) selected.push_back(card);
        source["cards"] = std::move(selected);
        rules = perkutility::Catalog::Read(source);
        if (!rules.saviorReady) return;
        savior = forms::LookupForm<RE::TESNPC>(0x509C3B, "SeventySix.esm");
        for (const auto id : rules.vaultLocations) {
            auto* location = forms::LookupForm<RE::BGSLocation>(id, "SeventySix.esm");
            if (!location) throw std::runtime_error("missing converted Savior vault location");
            vaults.push_back(location);
        }
        ready = savior && respawnhooks::DeathHookReady();
    } catch (const std::exception& error) { spdlog::warn("perk Savior unavailable: {}", error.what()); }
}
bool SupportsCard(std::string_view key) { return ready && key == perkutility::MysteriousSavior; }
bool Rolls(RE::PlayerCharacter& player)
{
    if (!ready || !loaded || !validSave || pending.actor || player.lifeState != 0 || InVault(player)) return false;
    const auto cards = perkcards::EffectiveCardRanks();
    const auto card = cards.find(std::string(perkutility::MysteriousSavior));
    if (card == cards.end() || card->second < 1 || card->second > 3) return false;
    static std::mt19937 random{std::random_device{}()};
    return std::generate_canonical<float, 24>(random) < rules.saviorChance[card->second - 1];
}
RE::Actor* Spawn(RE::PlayerCharacter& player)
{
    auto* cell = player.GetParentCell();
    auto* data = RE::TESDataHandler::GetSingleton();
    if (!savior || !cell || !data) return nullptr;
    RE::NEW_REFR_DATA placement{};
    placement.location = player.GetPosition();
    placement.location.x += 70;
    placement.direction = player.data.angle;
    placement.object = savior;
    placement.interior = cell->IsInterior() ? cell : nullptr;
    placement.world = cell->IsInterior() ? nullptr : cell->worldSpace;
    const auto ref = data->CreateReferenceAtLocation(placement).get();
    auto* actor = ref ? ref->As<RE::Actor>() : nullptr;
    pending.actor = actor ? actor->GetFormID() : 0;
    if (actor) perkvaultboy::Show("MysteriousStranger");
    return actor;
}
void Dismiss()
{
    if (auto* form = pending.actor ? RE::TESForm::GetFormByID(pending.actor) : nullptr)
        if (auto* actor = form->As<RE::Actor>()) actor->MarkAsDeleted();
    pending = {};
}
void BeforeLoad() { loaded = false; }
// A Savior saved mid-revive leaves; respawn stands the player up.
void OnGameLoaded() { loaded = ready && validSave; if (loaded) Dismiss(); }
void Revert() { BeforeLoad(); pending = {}; validSave = true; seen = false; preserved.clear(); }
void Save(const F4SE::SerializationInterface* serial)
{
    if (!validSave) {
        for (const auto& [version, bytes] : preserved)
            if (serial->OpenRecord(kSaveTag, version)) serial->WriteRecordData(bytes.data(), static_cast<unsigned>(bytes.size()));
        return;
    }
    const auto bytes = nlohmann::json{{"actor", pending.actor}}.dump();
    if (serial->OpenRecord(kSaveTag, 2)) serial->WriteRecordData(bytes.data(), static_cast<unsigned>(bytes.size()));
}
bool LoadRecord(const F4SE::SerializationInterface* serial, unsigned type, unsigned version, unsigned length)
{
    if (type != kSaveTag) return false;
    std::string bytes(length, '\0');
    const auto read = serial->ReadRecordData(bytes.data(), length);
    if (read == length && teamsupport::LoadLegacyRecord(serial, version, bytes)) return true;
    if (length > 4096) { validSave = false; return true; }
    preserved.emplace_back(version, bytes);
    if (seen || (version != 1 && version != 2) || read != length) { validSave = false; return true; }
    seen = true;
    try {
        const auto row = nlohmann::json::parse(bytes);
        const auto actor = row.at("actor").get<std::uint32_t>();
        pending.actor = actor ? serial->ResolveFormID(actor).value_or(0) : 0;
        preserved.clear();
    } catch (const std::exception&) { validSave = false; }
    return true;
}
}
