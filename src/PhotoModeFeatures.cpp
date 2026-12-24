#include "pch.h"
#include "PhotoModeFeatures.h"
#include "EmoteRules.h"
#include "FormLookup.h"
#include "GameIDs.h"
#include "Idles.h"
#include "fusionframework/Paths.h"

#include <RE/N/NEW_REFR_DATA.h>
#include <RE/N/NiLight.h>
#include <RE/P/PowerArmor.h>
#include <nlohmann/json.hpp>
#include <atomic>
#include <fstream>
#include <map>
#include <ranges>

namespace b21tfa::photomode::features {
namespace {
using Json = nlohmann::json;
Json catalog;
std::map<std::string, unsigned> selected;
std::vector<std::pair<std::string, RE::BGSKeyword*>> expressions;
RE::BGSKeyword* previousExpression{};
bool changedExpression{};
RE::TESIdleForm* pose{};
struct PoseFormState {
    RE::IDLE_DATA data;
    RE::TESCondition conditions;
    RE::NiFormArray* children;
    RE::TESIdleForm* parent;
    RE::BSFixedString graph, event, clip;
};
std::optional<PoseFormState> originalPose;
bool playing{};
// SetupSpecialIdle only queues the clip load. AnimationFileManagerSingleton::Update finishes it in the actor
// job list, which Main::freezeTime skips, so a frozen world runs until the pose has loaded and blended in.
constexpr float kPoseStartSeconds = 1.0F;
// Main::OnIdle_UpdatePlayer skips the player's animation and scene graph update while frozen, so stops and
// expression changes also get a full-update window rather than a partial Actor::UpdateAnimation call.
constexpr float kSettleSeconds = 0.5F;
// The third-person graph is idle while first person is active. Frozen within frames of the forced swap, it has not
// yet blended a drawn weapon's WPNAssemblyPose back in and the weapon's attachments stay scattered.
constexpr float kViewSwitchSeconds = 1.0F;
float startElapsed{}, worldRun{};
emotes::ThirdPersonWait viewWait;
bool settling{};
std::atomic_uint64_t session{}, poseRequest{};
std::optional<Json> pendingPose;
float poseDelay{};
bool cullWeapon{}, weaponCulled{};
float strength{1};
std::vector<RE::ObjectRefHandle> lights;
std::map<RE::NiLight*, float> dimmers;
struct Cue { float time; unsigned id; };
std::vector<Cue> cues;
std::vector<RE::BSSoundHandle> sounds;
float elapsed{}, duration{};
unsigned nextCue{};

unsigned ID(const Json& row) { return std::stoul(row.at("id").get<std::string>(), nullptr, 16); }

void Expression(RE::BGSKeyword* keyword)
{
    using Change = void (*)(RE::Actor*, RE::BGSKeyword*);
    static REL::Relocation<Change> change{ids::PhotoMode::ChangeFaceExpression};
    change(RE::PlayerCharacter::GetSingleton(), keyword);
}

RE::NiAVObject* WeaponNode()
{
    static const RE::BSFixedString name{"WEAPON"};
    auto* root = RE::PlayerCharacter::GetSingleton()->Get3D(false);
    return root ? root->GetObjectByName(name) : nullptr;
}

void CullWeapon(bool culled)
{
    if (auto* node = WeaponNode(); node && node->GetAppCulled() != culled) node->SetAppCulled(culled);
}

void StopPose()
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* process = player ? player->currentProcess : nullptr;
    if (playing && process) {
        auto* main = RE::Main::GetSingleton();
        const bool frozen = main->freezeTime;
        main->freezeTime = false;
        const bool notified = player->NotifyAnimationGraphImpl("idleStop");
        idles::Stop(*process, player, true, true);
        // Only the non-instant stop cancels a clip that is still loading; left queued, it starts once
        // time runs again and holds the player in the looping pose after Photo Mode closes.
        idles::Stop(*process, player, false, true);
        main->freezeTime = frozen;
        worldRun = std::max(worldRun, kSettleSeconds);
        spdlog::info("PhotoMode: pose {:08X} stopped after {:.2f}s; graph event {}", pose->GetFormID(), startElapsed,
            notified);
    }
    playing = false;
    if (weaponCulled) CullWeapon(false);
    cullWeapon = weaponCulled = false;
    if (pose && originalPose) {
        pose->data = originalPose->data;
        pose->conditions = originalPose->conditions;
        pose->childIdles = originalPose->children;
        pose->parentIdle = originalPose->parent;
        pose->behaviorGraphName = originalPose->graph;
        pose->animEventName = originalPose->event;
        pose->animFileName = originalPose->clip;
    }
    originalPose.reset();
    pose = nullptr;
    for (auto& sound : sounds) if (sound.IsValid()) sound.Stop();
    sounds.clear();
    cues.clear();
}

void RemoveLights()
{
    for (const auto& handle : lights) if (auto ref = handle.get()) {
        ref->Disable();
        ref->MarkAsDeleted();
    }
    lights.clear();
    dimmers.clear();
}

const char* Variant(const Json& row)
{
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (RE::PowerArmor::ActorInPowerArmor(*player)) return "animation_power_armor";
    if (!player->GetWeaponMagicDrawn() && !row.value("animation_unarmed", "").empty()) return "animation_unarmed";
    if (player->GetSex() == RE::SEX::kFemale && !row.value("animation_female", "").empty()) return "animation_female";
    return "animation";
}

std::string Clip(const Json& row) { return row.value(Variant(row), ""); }

std::vector<std::string> Categories(std::string_view kind)
{
    std::vector<std::string> result;
    if (!catalog.contains(kind)) return result;
    for (const auto& row : catalog.at(kind)) {
        if (kind == "poses" && Clip(row).empty()) continue;
        const auto category = row.at("category").get<std::string>();
        if (std::ranges::find(result, category) == result.end()) result.push_back(category);
    }
    return result;
}

std::vector<const Json*> Rows(std::string_view kind)
{
    const auto categories = Categories(kind);
    std::vector<const Json*> result;
    const auto index = selected[std::string(kind)];
    if (index >= categories.size()) return result;
    for (const auto& row : catalog.at(kind))
        if (row.at("category") == categories[index] && (kind != "poses" || !Clip(row).empty())) result.push_back(&row);
    return result;
}

void PlayPose(const Json& row)
{
    StopPose();
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* process = player->currentProcess;
    if (!process) return;
    auto* source = forms::LookupForm<RE::TESIdleForm>(ID(row), "SeventySix.esm");
    if (!source) return;
    pose = source;
    originalPose = PoseFormState{pose->data, pose->conditions, pose->childIdles, pose->parentIdle,
        pose->behaviorGraphName, pose->animEventName, pose->animFileName};
    // Registered FO4 idles, preserving converted conditions and Loose flags for restoration.
    pose->data = {};
    pose->conditions.head = nullptr;
    pose->childIdles = nullptr;
    pose->parentIdle = nullptr;
    const bool armor = RE::PowerArmor::ActorInPowerArmor(*player);
    pose->behaviorGraphName = armor ?
        RE::BSFixedString{"Actors\\PowerArmor\\Behaviors\\PowerArmorBehavior.hkx"} : source->behaviorGraphName;
    // FO4's player graph also consumes FO76's dyn_ActivationCullWeapons (Emotes play through it). Unlike
    // dyn_ActivationLoop it releases a drawn weapon's hand grip, so poses such as Vault Boy keep their hands.
    const bool cullRoute = !armor && std::string_view(originalPose->event.c_str()) == "dyn_ActivationCullWeapons";
    pose->animEventName = cullRoute ? originalPose->event :
        RE::BSFixedString{catalog.at("playback_route").at("event").get<std::string>().c_str()};
    pose->animFileName = Clip(row).c_str();
    auto* main = RE::Main::GetSingleton();
    const bool frozen = main->freezeTime;
    main->freezeTime = false;
    playing = idles::Play(*process, *player, pose);
    main->freezeTime = frozen;
    if (playing) {
        // Poses flagged dyn_ActivationCullWeapons hide a drawn weapon; poses on dyn_ActivationLoop
        // keep it in hand, as do power armor and holstered poses.
        cullWeapon = cullRoute && player->GetWeaponMagicDrawn();
        startElapsed = 0;
        worldRun = std::max(worldRun, kPoseStartSeconds);
        const auto variant = Variant(row);
        duration = row.value(std::string(variant) + "_duration", 0.0F);
        if (row.contains(std::string(variant) + "_sounds"))
            for (const auto& cue : row.at(std::string(variant) + "_sounds")) cues.push_back({cue.at("time"), ID(cue)});
        elapsed = 0;
        nextCue = 0;
    }
    spdlog::info("PhotoMode: pose {} clip {} event {} accepted {}, frozen {}, weapon hidden {}",
        row.at("id").get<std::string>(), pose->animFileName.c_str(), pose->animEventName.c_str(), playing, frozen,
        cullWeapon);
    if (!playing) StopPose();
}

void QueuePose(std::uint64_t epoch, std::optional<Json> row)
{
    const auto request = ++poseRequest;
    F4SE::GetTaskInterface()->AddTask([epoch, request, row = std::move(row)]() mutable {
        if (epoch != session || request != poseRequest) return;
        const bool switching = playing;
        StopPose();
        pendingPose = std::move(row);
        // idleStop has to settle before a replacement clip is submitted.
        if (switching) poseDelay = 0.4F;
        if (pendingPose && poseDelay <= 0 && !settling) {
            auto next = std::move(*pendingPose);
            pendingPose.reset();
            PlayPose(next);
        }
    });
}

void PlaceLights(const Json& style)
{
    RemoveLights();
    auto* player = RE::PlayerCharacter::GetSingleton();
    auto* cell = player->parentCell;
    auto* handler = RE::TESDataHandler::GetSingleton();
    const auto origin = player->GetPosition();
    const float yaw = player->data.angle.z, s = std::sin(yaw), c = std::cos(yaw);
    for (const auto& row : style.at("lights")) {
        auto* base = forms::LookupForm<RE::TESObjectLIGH>(ID(row), "SeventySix.esm");
        if (!base) { spdlog::warn("PhotoMode: converted light {} missing", row.at("id").get<std::string>()); continue; }
        const auto& position = row.at("position");
        const auto& rotation = row.at("rotation");
        const float x = position[0], y = position[1], z = position[2];
        constexpr float radians = 0.01745329252F;
        RE::NEW_REFR_DATA data;
        data.object = base;
        data.location = {origin.x + x * c + y * s, origin.y - x * s + y * c, origin.z + z};
        data.direction = {rotation[0].get<float>() * radians, rotation[1].get<float>() * radians,
            rotation[2].get<float>() * radians + yaw};
        data.initializeScripts = false;
        if (cell->IsInterior()) data.interior = cell;
        else data.world = cell->worldSpace;
        auto handle = handler->CreateReferenceAtLocation(data);
        if (handle.get()) lights.push_back(handle);
    }
}

void Dim(RE::NiAVObject* object)
{
    if (!object) return;
    if (auto* light = object->IsLight()) {
        const auto [it, inserted] = dimmers.try_emplace(light, light->dimmer);
        light->dimmer = it->second * strength;
    } else if (auto* node = object->IsNode()) for (const auto& child : node->children) Dim(child.get());
}
}

void Begin(bool forcedThirdPerson)
{
    End();
    // As Emotes: the forced third-person graph swap needs running frames before poses or a freeze.
    viewWait.Begin(forcedThirdPerson);
    settling = forcedThirdPerson;
    selected.clear();
    strength = 1;
    expressions.clear();
    previousExpression = nullptr;
    auto* player = RE::PlayerCharacter::GetSingleton();
    if (const auto keywords = RE::BGSKeyword::GetTypedKeywords())
        for (auto* keyword : (*keywords)[std::to_underlying(RE::KeywordType::kAnimFaceArchetype)]) {
            if (player->HasKeywordHelper(keyword, nullptr)) previousExpression = keyword;
            const char* editorID = keyword->formEditorID.c_str();
            const std::string name{editorID ? editorID : ""};
            constexpr std::string_view offered[]{"Afraid", "Amused", "Angry", "Awed", "Concerned", "Confident", "Disgust",
                "Flirting", "Friendly", "Happy", "Impressed", "Irritated", "Neutral", "Puzzled", "Sad", "SinisterSmile",
                "Somber", "Stern", "Surprised", "Thinking", "Tired", "Worried"};
            if (keyword->GetFormID() < 0x1000000 && name.starts_with("AnimFaceArchetype") &&
                std::ranges::find(offered, std::string_view(name).substr(17)) != std::end(offered))
                expressions.emplace_back("$B21_PM_Expression" + name.substr(17), keyword);
        }
    std::ranges::sort(expressions, {}, &decltype(expressions)::value_type::first);
    catalog = Json::object();
    std::ifstream stream(fusionframework::paths::GameRoot() / "Data/F4SE/Plugins/B21_TalesFromAppalachia/photo-mode.json");
    if (!stream) { spdlog::warn("PhotoMode: generated photo-mode.json missing; run BACUP UI integration"); return; }
    try {
        const auto read = Json::parse(stream);
        if (read.at("schema_version") != 1 || read.at("source_plugin") != "SeventySix.esm")
            throw std::runtime_error("catalog contract changed");
        catalog = read;
        spdlog::info("PhotoMode: {} poses, {} frames, {} textures, {} lighting styles", catalog.at("poses").size(),
            catalog.at("frames").size(), catalog.at("textures").size(), catalog.at("lights").size());
    } catch (const std::exception& error) { spdlog::error("PhotoMode catalog: {}", error.what()); }
}

void End()
{
    ++session;
    ++poseRequest;
    pendingPose.reset();
    poseDelay = 0;
    StopPose();
    worldRun = 0;
    settling = false;
    RemoveLights();
    if (changedExpression && RE::PlayerCharacter::GetSingleton()) Expression(previousExpression);
    changedExpression = false;
}

void Update(float delta)
{
    if (std::isfinite(delta) && delta > 0) {
        const float step = std::min(delta, 0.1F);
        if (settling) {
            const auto view = viewWait.Advance(step, RE::PlayerCharacter::GetSingleton()->Is3rdPersonVisible());
            settling = view == emotes::ThirdPersonWait::Step::wait;
            if (view == emotes::ThirdPersonWait::Step::play) worldRun = std::max(worldRun, kViewSwitchSeconds);
            if (!settling) spdlog::info("PhotoMode: forced third-person body visible {}",
                view == emotes::ThirdPersonWait::Step::play);
        }
        worldRun = std::max(0.0F, worldRun - step);
        poseDelay = std::max(0.0F, poseDelay - step);
        if (pendingPose && poseDelay <= 0.0001F && !settling) {
            auto next = std::move(*pendingPose);
            pendingPose.reset();
            PlayPose(next);
        }
    }
    if (playing && std::isfinite(delta) && delta > 0) startElapsed += std::min(delta, 0.1F);
    if (playing && cullWeapon) {
        CullWeapon(true);
        weaponCulled = true;
    }
    for (const auto& handle : lights) if (auto ref = handle.get()) Dim(ref->Get3D());
    std::erase_if(sounds, [](auto& sound) { return !sound.IsPlaying(); });
    if (playing && std::isfinite(delta) && delta >= 0) {
        elapsed += std::min(delta, 0.1F);
        while (nextCue < cues.size() && cues[nextCue].time <= elapsed) {
            const auto cue = cues[nextCue++];
            auto* form = forms::LookupForm<RE::BGSSoundDescriptorForm>(cue.id, "SeventySix.esm");
            auto* audio = RE::BSAudioManager::GetSingleton();
            RE::BSSoundHandle sound;
            if (form && audio && audio->GetSoundHandle(sound, form, 0.0F, 0x10)) {
                sound.SetPosition(RE::PlayerCharacter::GetSingleton()->GetPosition());
                sound.Play();
                sounds.push_back(sound);
            }
        }
        if (duration > 0 && elapsed >= duration) { elapsed = std::fmod(elapsed, duration); nextCue = 0; }
    }
}

bool WorldMustRun()
{
    return settling || worldRun > 0;
}

std::vector<std::string> Options(std::string_view name)
{
    if (name == "Pose Category") return Categories("poses");
    if (name == "Frame Category") return Categories("frames");
    if (name == "Texture Category") return Categories("textures");
    std::vector<std::string> result{"$NONE"};
    if (name == "Expression") for (const auto& [label, keyword] : expressions) result.push_back(label);
    else if (name == "Vanity Light Style" && catalog.contains("lights"))
        for (const auto& row : catalog.at("lights")) result.push_back(row.at("name"));
    else {
        const auto kind = name == "Pose" ? "poses" : name == "Frame" ? "frames" : "textures";
        for (const auto* row : Rows(kind)) result.push_back(row->at("name"));
    }
    return result;
}

bool Select(std::string_view name, unsigned index)
{
    const auto epoch = session.load();
    const auto options = Options(name);
    if (index >= options.size()) return false;
    if (name == "Pose Category" || name == "Frame Category" || name == "Texture Category") {
        const auto kind = name == "Pose Category" ? "poses" : name == "Frame Category" ? "frames" : "textures";
        selected[kind] = index;
        if (name == "Pose Category") QueuePose(epoch, std::nullopt);
    } else if (name == "Pose") {
        QueuePose(epoch, index ? std::optional<Json>{*Rows("poses")[index - 1]} : std::nullopt);
    } else if (name == "Expression") {
        auto* keyword = index ? expressions[index - 1].second : previousExpression;
        F4SE::GetTaskInterface()->AddTask([epoch, keyword, index] {
            if (epoch != session) return;
            Expression(keyword);
            changedExpression = index != 0;
            worldRun = std::max(worldRun, kSettleSeconds);
        });
    } else if (name == "Vanity Light Style") {
        const auto style = index ? std::optional<Json>{catalog.at("lights")[index - 1]} : std::nullopt;
        F4SE::GetTaskInterface()->AddTask([epoch, style] {
            if (epoch != session) return;
            RemoveLights();
            if (style) PlaceLights(*style);
        });
    }
    return true;
}

void Strength(float value)
{
    F4SE::GetTaskInterface()->AddTask([epoch = session.load(), value] {
        if (epoch == session) strength = std::clamp(value, 0.0F, 3.0F);
    });
}

std::optional<Overlay> GetOverlay(std::string_view name, unsigned index)
{
    const auto rows = Rows(name == "Frame" ? "frames" : "textures");
    if (!index || index > rows.size()) return std::nullopt;
    const auto& row = *rows[index - 1];
    return Overlay{row.at("path"), 0, 0, row.at("stage_width"), row.at("stage_height"), row.at("x"), row.at("y"),
        name == "Frame" || row.at("flags").get<unsigned>() != 0};
}
}
