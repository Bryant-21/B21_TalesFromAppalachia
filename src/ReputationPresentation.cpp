#include "pch.h"
#include "fusionframework/ReputationAPI.h"
#include "CatalogReaderSupport.h"
#include "HudOverlayRules.h"
#include "ScaleformTranslations.h"
#include "ReputationPresentation.h"
#include "ReputationQueue.h"

#include <array>
#include <atomic>
#include <mutex>
#include <nlohmann/json.hpp>
#include <optional>
#include <vector>

// Fusion Framework's reputation module owns the FO76 reputations (the converted AVs Tales' reward scripts write, their tiers and the
// changes); Tales only presents them with FO76's meter. The art and sounds come from each faction's catalog `display`.
namespace b21tfa::reputation {
namespace {
using Json = nlohmann::json;

struct Faction {
    std::uint32_t index{};
    std::string code;
    std::string name;
    std::vector<std::string> labels;
};

const FusionReputationAPI* api{};
std::vector<Faction> factions;
std::array<RE::BGSSoundDescriptorForm*, 3> soundDescriptors{};
std::uint64_t cursor{};
NotificationQueue notifications;
std::recursive_mutex mutex;
std::atomic_bool loaded{};
bool bound{};

class Audio {
public:
    void Clear()
    {
        if (sound_.IsValid()) sound_.Stop();
        sound_ = {};
        sequence_ = 0;
        paused_ = false;
    }

    void Update(const std::optional<Presentation>& presentation, bool gameplay)
    {
        if (!gameplay) {
            if (!paused_ && sound_.IsValid() && sound_.IsPlaying()) sound_.Pause();
            paused_ = true;
            return;
        }
        if (!presentation) {
            Clear();
            return;
        }
        if (sequence_ != presentation->change.sequence) {
            Clear();
            sequence_ = presentation->change.sequence;
            const auto cue = presentation->levelUp ? 2U : presentation->change.after > presentation->change.before ? 0U : 1U;
            auto* audio = RE::BSAudioManager::GetSingleton();
            if (audio && soundDescriptors[cue] &&
                audio->GetSoundHandle(sound_, soundDescriptors[cue], 0.0F, 0x10)) sound_.Play();
        } else if (paused_) {
            if (sound_.IsValid() && sound_.IsPaused()) sound_.Play();
            paused_ = false;
        }
    }

private:
    RE::BSSoundHandle sound_;
    std::uint32_t sequence_{};
    bool paused_{};
};

// KR fills its factions at its own kGameDataReady, so Tales binds at the first load.
void Bind()
{
    bound = true;
    for (std::uint32_t index = 0; index < api->count(); ++index) {
        const auto display = Json::parse(api->getDisplay(index), nullptr, false);
        if (!display.is_object()) continue;
        Faction faction{index, display.value("code", ""), display.value("name", "")};
        if (faction.code != "Crater" && faction.code != "Foundation") continue;  // FO76's meter has art for these two
        for (const auto& label : display.value("labels", Json::array()))
            if (label.is_string()) faction.labels.push_back(label.get<std::string>());
        FusionReputationFaction state{sizeof(FusionReputationFaction)};
        if (!api->get(index, &state) || state.model != FUSIONREP_MODEL_TIERS ||
            faction.labels.size() != static_cast<std::size_t>(state.tierCount)) {
            spdlog::warn("reputation presentation: skipping {}: its KR catalog entry does not match FO76's meter", faction.code);
            continue;
        }
        const auto sounds = display.value("sounds", Json::object());
        for (const auto& [cue, name] : std::array<std::pair<unsigned, const char*>, 3>{{
                 {0, "increase"}, {1, "decrease"}, {2, "level_up"}}}) {
            if (const auto found = sounds.find(name); found != sounds.end() && !soundDescriptors[cue])
                soundDescriptors[cue] = catalog::ResolveFormKey<RE::BGSSoundDescriptorForm>(*found);
        }
        factions.push_back(std::move(faction));
    }
    spdlog::info("reputation presentation: factions={} sounds={}", factions.size(),
        std::ranges::count_if(soundDescriptors, [](auto* sound) { return sound != nullptr; }));
}

void Collect()
{
    FusionReputationChange change{sizeof(FusionReputationChange)};
    while (api->nextChange(cursor, &change)) {
        cursor = change.sequence;
        if (change.kind != FUSIONREP_CHANGE_REPUTATION) continue;
        for (std::size_t slot = 0; slot < factions.size(); ++slot) {
            if (factions[slot].index != change.index) continue;
            notifications.Push({slot, change.before, change.after,
                {static_cast<std::size_t>(change.tierBefore), change.progressBefore},
                {static_cast<std::size_t>(change.tierAfter), change.progressAfter}});
            break;
        }
        change = {sizeof(FusionReputationChange)};
    }
}

Audio audio;
std::uint32_t shownSequence{};
float shownAge{};
}

std::optional<fusionui::screens::hud::ReputationUpdate> AdvanceHUD(float delta, bool gameplay)
{
    gameplay = gameplay && loaded;
    // BeforeLoad clears the queue and the sound from the main thread.
    std::lock_guard lock(mutex);
    if (gameplay) Collect();
    std::optional<Presentation> presentation;
    std::string code, name;
    std::vector<std::string> labels;
    if (auto current = notifications.Current(gameplay); current && current->faction < factions.size()) {
        const auto& faction = factions[current->faction];
        presentation = Present(*current);
        code = faction.code;
        name = faction.name;
        labels = faction.labels;
    }
    audio.Update(presentation, gameplay);
    if (!presentation) return std::nullopt;
    if (shownSequence != presentation->change.sequence) {
        shownSequence = presentation->change.sequence;
        shownAge = 0;
        spdlog::info("reputation presentation: {} {:+g} ({} -> {}, tier {} -> {})", code,
            presentation->change.after - presentation->change.before, presentation->change.before, presentation->change.after,
            presentation->tierStart, presentation->tierEnd);
    } else if (gameplay) {
        shownAge += std::clamp(delta, 0.0F, 0.1F);
    }
    const auto titleKey = "$" + code + "Reputation";
    auto view = hudoverlays::ReputationView(*presentation, code, translations::TranslateOr(titleKey, (name + " Reputation").c_str()),
        translations::TranslateOr("$ReputationCurrentStanding", "CURRENT STANDING: {1}"), labels, translations::TranslateOr("$REPUTATIONINCREASED", "REPUTATION INCREASED!"));
    view.age = shownAge;
    if (shownAge >= fusionui::screens::hud::ReputationLife(view)) notifications.Complete(presentation->change.sequence);
    return view;
}

bool Install()
{
    if (api) return true;
    const auto getAPI = reinterpret_cast<FusionFramework_GetReputationAPI_t>(
        ::GetProcAddress(::GetModuleHandleW(L"FusionFramework.dll"), "FusionFramework_GetReputationAPI"));
    const auto* found = getAPI ? getAPI() : nullptr;
    if (!FUSIONREP_HAS(found, lastChange)) {
        spdlog::error("reputation presentation: Fusion Framework has no reputation API or an older one");
        return false;
    }
    api = found;
    return true;
}

std::vector<Standing> Snapshot()
{
    std::vector<Standing> result;
    if (!loaded) return result;
    std::lock_guard lock(mutex);
    for (const auto& faction : factions) {
        FusionReputationFaction state{sizeof(FusionReputationFaction)};
        if (!api->get(faction.index, &state)) continue;
        const auto tier = static_cast<std::size_t>(state.tierIndex);
        result.push_back({faction.code, faction.name, tier < faction.labels.size() ? faction.labels[tier] : std::string{},
            state.value, state.tierProgress, state.tierRemaining, state.tierIndex + 1 == state.tierCount, state.tierIndex});
    }
    return result;
}

void BeforeLoad()
{
    loaded = false;
    std::lock_guard lock(mutex);
    notifications.Clear();
    audio.Clear();
    shownSequence = 0;
}

void OnGameLoaded()
{
    if (!api) return;
    BeforeLoad();
    {
        std::lock_guard lock(mutex);
        if (!bound) Bind();
        // What the load restored is not news.
        cursor = api->lastChange();
    }
    loaded = !factions.empty();
}
}
