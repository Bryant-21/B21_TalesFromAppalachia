#include "pch.h"
#include "UiText.h"
#include "CatalogReaderSupport.h"
#include "FormLookup.h"
#include "DailyOpsPresentation.h"
#include "DailyOpsCues.h"
#include "GameIDs.h"

#include <atomic>
#include <deque>
#include <fstream>
#include <mutex>
#include <nlohmann/json.hpp>
#include <random>
#include <unordered_map>

namespace b21tfa::dailyops::presentation {
namespace {
struct Clip { std::string path, subtitle; };
using Line = std::vector<Clip>;
std::unordered_map<std::uint32_t, std::vector<Line>> topics;
std::deque<Clip> pending;
RE::BSSoundHandle sound;
std::string speakerName, subtitle;
State state;
std::string location;
std::uint32_t target{};
bool occupied{}, active{}, playing{}, heard{}, paused{};
float startup{}, holdProgress{-1};
std::atomic_uint32_t epoch{};
std::recursive_mutex mutex;
std::mt19937 random{std::random_device{}()};

void StopVoice()
{
    if (playing) sound.Stop();
    sound = {};
    playing = heard = paused = false;
    subtitle.clear();
}

void Reset()
{
    std::lock_guard lock(mutex);
    StopVoice();
    pending.clear();
    active = false;
    holdProgress = -1;
}

void VoiceTick(float delta, bool running)
{
    if (playing) {
        if (!running) {
            if (!paused) { sound.Pause(); paused = true; }
            return;
        }
        if (paused) { sound.Play(); paused = false; }
        startup += delta;
        heard = heard || sound.IsPlaying();
        if ((heard && !sound.IsPlaying()) || (!heard && startup > 2.0F)) StopVoice();
    }
    if (!playing && running && !pending.empty()) {
        auto clip = std::move(pending.front());
        pending.pop_front();
        auto* audio = RE::BSAudioManager::GetSingleton();
        if (!audio) return;
        audio->GetSoundHandleByFile(sound, RE::BSResource::ID(clip.path.c_str()), 0, 128);
        if (auto* output = b21tfa::forms::LookupForm<RE::BGSSoundOutput>(0x42C530, "SeventySix.esm"))
            sound.SetOutputModel(output);
        playing = sound.IsValid() && sound.Play();
        startup = 0;
        heard = false;
        if (playing) subtitle = std::move(clip.subtitle);
        else spdlog::warn("Daily Ops radio could not play {}", clip.path);
    }
}

std::string Objective()
{
    switch (state.phase) {
    case Phase::Ready: return i18n::Text("Move into the operation area to start");
    case Phase::Repeater: return i18n::Text("Repair the signal repeater");
    case Phase::Activate:
        return state.mode == Mode::Uplink ? i18n::Format("Activate uplink {}", state.round + 1) : i18n::Text("Disable a radio interceptor");
    case Phase::Defend:
        return i18n::Format("Boost uplink {} - {}", state.round + 1, occupied ? i18n::Text("boosting") : i18n::Text("move closer to boost"));
    case Phase::Hunt: return state.mode == Mode::Uplink ? i18n::Text("Eliminate the marked enemies") : i18n::Text("Eliminate enemies to locate a code carrier");
    case Phase::Carrier: return state.mode == Mode::Uplink || state.round == 2 ? i18n::Text("Eliminate the enemy leader") : i18n::Text("Eliminate the code carrier");
    case Phase::Report: return i18n::Format("Operation complete - leaving in {}:{:02}",
        static_cast<unsigned>(state.lootRemaining) / 60, static_cast<unsigned>(state.lootRemaining) % 60);
    default: return {};
    }
}

// The radio flyout: rolls on with the first line, stays while Dodge talks, rolls off 0.8 s after he stops.
struct Flyout {
    bool on{};
    float age{}, silence{}, offAge{-1};
} flyout;

bool Running(bool gameplay)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    return active && gameplay && player && !player->IsDead(false);
}

// Pausing menus can stop the HUD advancing, so the voice also pauses and resumes on menu changes.
class MenuWatch : public RE::BSTEventSink<RE::MenuOpenCloseEvent> {
public:
    RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent&, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
    {
        const auto* ui = RE::UI::GetSingleton();
        const auto* main = RE::Main::GetSingleton();
        std::lock_guard lock(mutex);
        if (playing) VoiceTick(0, Running(ui && main && main->gameActive && !main->freezeTime && ui->menuMode == 0));
        return RE::BSEventNotifyControl::kContinue;
    }
} menuWatch;
}

std::optional<fusionui::screens::hud::RadioFlyout> AdvanceHUD(float delta, bool gameplay)
{
    std::lock_guard lock(mutex);
    const bool running = Running(gameplay);
    if (!running) SetHoldProgress(-1);
    VoiceTick(delta, running);
    const float step = running ? std::clamp(delta, 0.0F, 0.1F) : 0.0F;
    if (playing) {
        if (!flyout.on || flyout.offAge >= 0) flyout = {.on = true};
        else flyout.age += step;
        flyout.silence = 0;
    } else if (flyout.on) {
        flyout.age += step;
        flyout.silence += step;
        if (flyout.silence >= fusionui::screens::hud::kRadioLinger) {
            flyout.offAge = flyout.offAge < 0 ? 0.0F : flyout.offAge + step;
            if (flyout.offAge >= fusionui::screens::hud::kRadioRollOff) flyout = {};
        }
    }
    if (!active) flyout = {};
    if (!flyout.on) return std::nullopt;
    fusionui::screens::hud::RadioFlyout view{.speaker = speakerName, .speaking = playing && running, .age = flyout.age, .offAge = flyout.offAge};
    const auto* subtitles = RE::GetINISetting("bGeneralSubtitles:Interface");
    if (playing && (!subtitles || subtitles->GetBinary())) view.subtitle = subtitle;
    return view;
}

void Install()
{
    std::lock_guard lock(mutex);
    if (auto* ui = RE::UI::GetSingleton()) ui->RegisterSink<RE::MenuOpenCloseEvent>(&menuWatch);
    topics.clear();
    try {
        const auto documents = b21tfa::catalog::KnownDocuments("DailyOps", 1);
        if (documents.empty()) throw std::runtime_error("No DailyOps catalog document");
        std::map<std::string, nlohmann::json> voice;
        for (const auto& document : documents)
            if (const auto found = document.json.find("voice"); found != document.json.end())
                b21tfa::catalog::MergeSection(voice, *found, [](const nlohmann::json&, const std::string& topic) -> std::optional<std::string> {
                    return topic.empty() ? std::nullopt : std::optional{topic};
                });
        // Fallout 4 frees a quest's DIAL/INFO children unless the quest runs, and the Tales controller never
        // starts the converted Uplink/Decryption quests, so their radio responses must be loaded explicitly.
        using LoadChildData = void (*)(RE::TESQuest*);
        static REL::Relocation<LoadChildData> loadChildData{ids::Quest::LoadAllChildData};
        for (const auto questID : {0x5A77D4U, 0x5F0897U})
            if (auto* quest = b21tfa::forms::LookupForm<RE::TESQuest>(questID, "SeventySix.esm")) loadChildData(quest);
        if (auto* speaker = b21tfa::forms::LookupForm<RE::TESForm>(0x5CC197, "SeventySix.esm"))
            speakerName = RE::TESFullName::GetFullName(*speaker);
        if (speakerName.empty()) speakerName = "Dodge";
        std::size_t playable{}, unresolved{};
        for (const auto& [key, topic] : voice) {
            const auto topicKey = b21tfa::catalog::ParseFormKey(key);
            if (!topicKey) continue;
            auto& lines = topics[topicKey->id];
            for (const auto& variant : b21tfa::catalog::ValueOr(topic, "variants", nlohmann::json::array())) {
                // One unreadable variant costs only that line.
                try {
                    auto* info = b21tfa::catalog::ResolveFormKey<RE::TESTopicInfo>(variant.at("info"));
                    if (!info) { ++unresolved; continue; }
                    auto* response = info->responses.head;
                    Line line;
                    for (const auto& clip : variant.at("clips")) {
                        auto path = clip.at("path").get<std::string>();
                        if (!path.starts_with("Sound/FX/B21/TalesFromAppalachia/DailyOps/") || path.find("..") != std::string::npos)
                            throw std::runtime_error("Invalid radio asset path");
                        if (!response) throw std::runtime_error("Radio response count differs from converted dialogue");
                        const char* text = response->GetResponseText();
                        line.push_back({std::move(path), text ? text : ""});
                        response = response->pNext;
                    }
                    if (!line.empty()) { lines.push_back(std::move(line)); ++playable; }
                } catch (const std::exception& error) {
                    spdlog::warn("Daily Ops radio: {} variant skipped: {}", key, error.what());
                }
            }
        }
        spdlog::info("Daily Ops radio: loaded {} lines across {} topics; {} responses unresolved",
            playable, topics.size(), unresolved);
    } catch (const std::exception& error) {
        topics.clear();
        spdlog::warn("Daily Ops radio: {}", error.what());
    }
}

void Clear()
{
    ++epoch;
    Reset();
    std::lock_guard lock(mutex);
    flyout = {};
}

void Transition(const State& previous, const State& next)
{
    const auto cues = RadioCues(previous, next);
    if (cues.empty()) return;
    const auto token = epoch.load();
    F4SE::GetTaskInterface()->AddTask([token, cues, complete = next.phase == Phase::Report] {
        std::lock_guard lock(mutex);
        if (token != epoch) return;
        if (complete) { StopVoice(); pending.clear(); }
        for (auto cue : cues) {
            const auto found = topics.find(cue);
            if (found == topics.end() || found->second.empty()) continue;
            const auto& variants = found->second;
            const auto& line = variants[std::uniform_int_distribution<std::size_t>(0, variants.size() - 1)(random)];
            for (const auto& clip : line) pending.push_back(clip);
        }
    });
}

void Publish(const State& next, std::string site, bool boosting, std::uint32_t kills)
{
    const auto token = next.phase == Phase::Idle ? ++epoch : epoch.load();
    F4SE::GetTaskInterface()->AddTask([token, next, site = std::move(site), boosting, kills] {
        std::lock_guard lock(mutex);
        if (token != epoch) return;
        if (next.phase == Phase::Idle) { Reset(); return; }
        state = next;
        location = site;
        occupied = boosting;
        target = kills;
        active = true;
    });
}

void SetHoldProgress(float progress)
{
    std::lock_guard lock(mutex);
    holdProgress = progress;
}

float HUDHoldProgress()
{
    std::lock_guard lock(mutex);
    return active ? holdProgress : -1.0F;
}

std::optional<questtracker::Quest> HUDQuest()
{
    std::lock_guard lock(mutex);
    if (!active) return std::nullopt;
    questtracker::Quest quest;
    // No form has ID 0, so the operation never shares a tracker row with a quest.
    quest.title = state.mode == Mode::Uplink ? i18n::Format("Uplink: {}", location) : i18n::Format("Decryption: {}", location);
    quest.type = questtracker::DisplayType::kOther;
    quest.timer = static_cast<float>(state.elapsed);
    questtracker::Objective objective;
    objective.id = static_cast<std::uint32_t>(state.phase);
    objective.title = Objective();
    if (state.phase == Phase::Hunt && target) objective.title += std::format(" ({}/{})", state.kills, target);
    objective.progress = state.phase == Phase::Defend ? state.progress : -1.0F;
    quest.objectives.push_back(std::move(objective));
    return quest;
}
}
