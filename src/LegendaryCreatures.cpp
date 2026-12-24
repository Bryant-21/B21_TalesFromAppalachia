#include "LegendaryCreatures.h"

#include "FormLookup.h"
#include "LegendaryApi.h"
#include "LegendaryCreatureRules.h"
#include "NukeZones.h"

#include "fusionframework/PlayerUpdate.h"

#include <RE/E/ExtraLeveledCreature.h>

#include <random>

namespace b21tfa::legendarycreatures {
namespace {
constexpr std::string_view kSeventySix{"SeventySix.esm"};
constexpr float kCheckSeconds = 1.0F;

struct Records {
    RE::ActorValueInfo* epicRank{};
    RE::ActorValueInfo* levelRoll{};
    RE::ActorValueInfo* locationRoll{};
    // FO76's race ability that lets a species turn legendary. Races remapped to Fallout 4's carry its copy.
    std::array<RE::SpellItem*, 2> abilities{};
    std::array<RE::BGSKeyword*, 4> disallowed{};
    RE::BGSKeyword* critter{};
    RE::BGSKeyword* turret{};
    RE::TESRace* vertibird{};
    RE::TESRace* megasloth{};
    std::array<RE::TESFormID, 3> nukeRegions{};
    RE::TESGlobal* minimumLevel{};
    std::array<RE::TESGlobal*, 5> byLevel{};
    RE::TESGlobal* location{};
    std::array<RE::TESGlobal*, 6> stars{};
    std::array<RE::TESGlobal*, 3> scorchbeastStars{};
    RE::TESRace* scorchbeast{};
    RE::BGSKeyword* scorchbeastQueen{};
    std::uint32_t plugin{};  // SeventySix.esm's load-order byte
} records;

float clock{};

std::mt19937& Engine()
{
    static std::mt19937 engine{std::random_device{}()};
    return engine;
}

float Die() { return static_cast<float>(std::uniform_int_distribution{1, 100}(Engine())); }
float Unit() { return std::uniform_real_distribution{0.0F, 1.0F}(Engine()); }

Chances CurrentChances()
{
    Chances out{records.minimumLevel->GetValue(), {}, records.location->GetValue()};
    std::ranges::transform(records.byLevel, out.byLevel.begin(), [](auto* global) { return global->GetValue(); });
    return out;
}

StarTable CurrentStars()
{
    const auto& g = records.stars;
    return {{g[0]->GetValue(), 0, 0}, {g[1]->GetValue(), g[2]->GetValue(), 0},
        {g[3]->GetValue(), g[4]->GetValue(), g[5]->GetValue()}};
}

bool Converted(const RE::TESForm* form) { return form && form->GetFormID() >> 24 == records.plugin; }

bool InAppalachia(const RE::Actor& actor)
{
    const auto* cell = actor.GetParentCell();
    return cell && (cell->worldSpace ? Converted(cell->worldSpace) : Converted(cell));
}

bool UsesConvertedNpc(const RE::TESForm* form)
{
    for (int depth = 0; form && depth < 8; ++depth) {
        if (Converted(form)) return true;
        const auto* npc = form->As<RE::TESNPC>();
        form = npc ? npc->baseTemplateForm : nullptr;
    }
    return false;
}

// Also true for another mod's own NPC or list built from FO76's: a spawned actor's base is temporary, and the
// engine keeps what it was made from beside it.
bool IsFo76Creature(const RE::Actor& actor, const RE::TESNPC& npc)
{
    if (Converted(actor.race) || UsesConvertedNpc(&npc)) return true;
    const auto* made = actor.extraList ? actor.extraList->GetByType<RE::ExtraLeveledCreature>() : nullptr;
    return made && (UsesConvertedNpc(made->originalBase) || std::ranges::any_of(made->templates, UsesConvertedNpc));
}

bool InBlastZone(const RE::Actor& actor)
{
    const auto* world = actor.GetParentCell()->worldSpace;
    return world && std::ranges::any_of(records.nukeRegions, [&](auto region) {
        return nukes::InNukeRegion(region, world->GetFormID(), actor.GetPositionX(), actor.GetPositionY());
    });
}

bool Excluded(RE::Actor& actor, RE::TESNPC& npc)
{
    const auto* race = actor.race;
    if (std::ranges::any_of(records.disallowed, [&](auto* keyword) { return npc.HasKeyword(keyword) || race->HasKeyword(keyword); }))
        return true;
    // Followers, workshop settlers and essential bystanders are left alone.
    const bool teammate = (actor.niFlags.flags & (1u << 26)) != 0;
    return teammate || actor.IsChild() || npc.IsEssential() || npc.IsProtected() ||
        actor.boolFlags.any(RE::Actor::BOOL_FLAGS::kEssential, RE::Actor::BOOL_FLAGS::kProtected);
}

bool IsEnemy(RE::Actor& actor)
{
    const auto* race = actor.race;
    if (race == records.vertibird || race->HasKeyword(records.turret) || race->HasKeyword(records.critter)) return false;
    // Megasloths attack whoever comes close, but the engine calls them hostile only from then on.
    return race == records.megasloth || actor.GetHostileToActor(RE::PlayerCharacter::GetSingleton());
}

bool MayTurnLegendary(RE::Actor& actor)
{
    const auto* race = actor.race;
    auto* npc = actor.GetNPC();
    if (!race || !npc) return false;
    return MayTurnLegendary(Candidate{
        .appalachia = InAppalachia(actor),
        .fo76Creature = IsFo76Creature(actor, *npc),
        .ability = race->spellData && std::ranges::any_of(records.abilities,
            [&](auto* ability) { return race->spellData->GetIndex(ability).has_value(); }),
        .enemy = IsEnemy(actor),
        .excluded = Excluded(actor, *npc)});
}

// The stars FO76's rules give this actor now, 0 for none. The first call rolls its dice.
int Roll(RE::Actor& actor, const Chances& chances, const StarTable& stars)
{
    const int level = actor.GetLevel();
    if (level <= 0) return 0;
    const bool first = actor.GetActorValue(*records.levelRoll) <= 0;
    if (first) {
        actor.SetActorValue(*records.levelRoll, Die());
        actor.SetActorValue(*records.locationRoll, Die());
    }
    if (first && actor.race == records.scorchbeast && !actor.GetNPC()->HasKeyword(records.scorchbeastQueen)) {
        const auto& own = records.scorchbeastStars;
        if (const int rank = Stars(own[0]->GetValue(), {own[1]->GetValue(), own[2]->GetValue(), 0}, Unit())) return rank;
    }
    const Spawn spawn{level, actor.GetActorValue(*records.levelRoll), actor.GetActorValue(*records.locationRoll), InBlastZone(actor)};
    return TurnsLegendary(chances, spawn) ? Stars(stars, level, Unit()) : 0;
}

void Check(RE::Actor& actor, RE::ActorValueInfo& starRank, const Chances& chances, const StarTable& stars)
{
    if (actor.IsPlayerRef() || actor.IsDead(false)) return;
    // Any other value means B21_Legendary or a Tales spawner has already decided.
    const float stored = actor.GetActorValue(starRank);
    int rank = static_cast<int>(actor.GetActorValue(*records.epicRank));
    if (stored > 0 || (stored < 0 && rank <= 0)) return;
    if (rank <= 0) {
        if (!MayTurnLegendary(actor)) return;
        rank = Roll(actor, chances, stars);
        if (rank <= 0) return;
        actor.SetActorValue(*records.epicRank, static_cast<float>(rank));
        spdlog::info("legendary creatures: actor {:08X} (base {:08X}, level {}) turned legendary, {} star(s)",
            actor.GetFormID(), actor.GetNPC()->GetFormID(), actor.GetLevel(), rank);
    }
    legendaryapi::ForceRank(&actor, std::clamp(rank, 1, 5));
}

void Update(RE::PlayerCharacter*, float)
{
    const auto* timer = RE::BSTimer::GetSingleton();
    if (!timer || (clock += timer->realTimeDelta) < kCheckSeconds) return;
    clock = 0;
    auto* processes = RE::ProcessLists::GetSingleton();
    const auto* api = legendaryapi::Api();
    if (!processes || !legendaryapi::Ready() || !FUSIONFRAMEWORK_API_HAS(api, rankValue) || !api->rankValue) return;
    auto* starRank = api->rankValue();
    if (!starRank) return;
    const auto chances = CurrentChances();
    const auto stars = CurrentStars();
    const std::vector<RE::ActorHandle> handles(processes->highActorHandles.begin(), processes->highActorHandles.end());
    for (const auto& handle : handles)
        if (const auto actor = handle.get()) Check(*actor, *starRank, chances, stars);
}

template <class T>
bool Find(T*& form, std::uint32_t id, std::string_view plugin = kSeventySix)
{
    form = forms::LookupForm<T>(id, plugin);
    if (!form) spdlog::error("legendary creatures: {:06X} missing from {}", id, plugin);
    return form != nullptr;
}

template <class T, std::size_t N>
bool Find(std::array<T*, N>& list, const std::array<std::uint32_t, N>& ids)
{
    bool found = true;
    for (std::size_t i = 0; i < N; ++i) found &= Find(list[i], ids[i]);
    return found;
}
}

void Install()
{
    auto& r = records;
    bool found = Find(r.epicRank, 0x2129A2) & Find(r.levelRoll, 0x4960B9) & Find(r.locationRoll, 0x4960BF) &
        Find(r.abilities[0], 0x1CCDA3) & Find(r.abilities[1], 0x1CCDA3, "Fallout4.esm") &
        Find(r.disallowed, {0x4FC5B6, 0x51B044, 0x498B3B, 0x405D1D}) & Find(r.critter, 0x5F1197) &
        Find(r.turret, 0x0B2BF3, "Fallout4.esm") & Find(r.vertibird, 0x0D77E3, "Fallout4.esm") &
        Find(r.megasloth, 0x13BA06) & Find(r.minimumLevel, 0x4960B7) &
        Find(r.byLevel, {0x4960C4, 0x4960C5, 0x4960C6, 0x4960C7, 0x4960C8}) & Find(r.location, 0x4960C9) &
        Find(r.stars, {0x7BB0DE, 0x7BB0E0, 0x7BB0E1, 0x7BB0E3, 0x7BB0E4, 0x7BB0E5}) &
        Find(r.scorchbeastStars, {0x56EFCF, 0x56EFD0, 0x56EFD1}) & Find(r.scorchbeast, 0x019D95) &
        Find(r.scorchbeastQueen, 0x206A66);
    if (!found) {
        spdlog::error("legendary creatures: off; Appalachia's enemies stay ordinary");
        return;
    }
    r.nukeRegions = {forms::LookupFormID(0x0219E2, kSeventySix), forms::LookupFormID(0x0219DD, kSeventySix),
        forms::LookupFormID(0x0219E3, kSeventySix)};
    r.plugin = r.epicRank->GetFormID() >> 24;
    fusionframework::player::OnUpdate(320, Update);
    const auto chances = CurrentChances();
    spdlog::info("legendary creatures: from level {:.0f}, {:.0f}% of {}/{}/{}/{}/{}% by level, all of it in a blast zone",
        chances.minimumLevel, chances.location, chances.byLevel[0], chances.byLevel[1], chances.byLevel[2],
        chances.byLevel[3], chances.byLevel[4]);
}
}
