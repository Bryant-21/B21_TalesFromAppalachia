#include "pch.h"
#include "FishingScene.h"
#include "GameIDs.h"

#include <RE/N/NEW_REFR_DATA.h>

namespace b21tfa::fishing {
namespace {

WaterPoint Point(const RE::NiPoint3& value) { return {value.x, value.y, value.z}; }
RE::NiPoint3 Point(WaterPoint value) { return {value.x, value.y, value.z}; }

RE::NiTransform AttachmentWorld(const RE::NiAVObject& node)
{
    // Culled bobber attachments can retain an old world transform while the rod keeps animating.
    return node.parent ? node.parent->world * node.local : node.world;
}

struct alignas(16) SplashData {
    RE::BGSExplosion* explosionBase{};
    RE::TESObjectCELL* cell{};
    RE::TESObjectREFR* owner{};
    RE::TESObjectREFR* explodedRef{};
    RE::TESObjectREFR* spawnRef{};
    RE::MagicItem* spell{};
    RE::EffectItem* effect{};
    RE::MagicCaster* caster{};
    RE::NiPoint3 origin{};
    RE::NiMatrix3 rotation{};
    float scale{1.0f};
};
static_assert(sizeof(SplashData) == 0x90);
static_assert(offsetof(SplashData, origin) == 0x40);
static_assert(offsetof(SplashData, rotation) == 0x50);
static_assert(offsetof(SplashData, scale) == 0x80);

RE::NiAVObject* Attachment(RE::NiAVObject* root, const char* name)
{
    if (!root) return nullptr;
    const RE::BSFixedString key{name};
    if (auto* existing = root->GetObjectByName(key)) return existing;
    auto* node = root->IsNode();
    if (!node) return nullptr;
    using Find = RE::NiNode* (*)(RE::NiNode*, const RE::BSFixedString&, const char*, const char*, void (*)(RE::NiAVObject*, const char*));
    static REL::Relocation<Find> find{ids::BSConnectPoint::FindOrCreateNode};
    return find(node, key, nullptr, nullptr, nullptr);
}

RE::NiTransform Transform(const BobberPose& pose)
{
    RE::NiMatrix3 rotation;
    rotation.FromEulerAnglesXYZ(Point(pose.rotation));
    return {rotation, Point(pose.position), 1.0f};
}

}

bool Scene::Open(const GameData& data, RE::PlayerCharacter& player, const Rod& rod, WaterPoint surface)
{
    Destroy();
    lineBase_ = data.Form<RE::BGSBendableSpline>(data.Rules().DefaultObject("FishingLine_DO"));
    if (!lineBase_ || !rod.bobber || !player.parentCell || !bobber_.Load(*rod.bobber, *player.parentCell)) return false;
    auto* water = Attachment(bobber_.Root(), "WaterNode");
    if (!water) { Destroy(); return false; }
    data_ = &data;
    surface_ = surface;
    waterOffset_ = Point(water->local.translate);
    lineMotion_ = {data.Rules().LineGeometry()};
    bobberMotion_ = {data.Rules().BobberGeometry()};
    catchDuration_ = 0.5f;
    if (const auto* setting = data.Rules().Find("fFishCatchLerpTime")) catchDuration_ = setting->Require("DATA").Float();
    return true;
}

bool Scene::Animation(std::string_view event, RE::PlayerCharacter& player)
{
    if (event == "CullBobber") {
        auto* anchor = Attachment(player.Get3D(false), "P-RodBobber");
        if (!anchor) return false;
        const auto world = AttachmentWorld(*anchor);
        RE::NiPoint3 angles;
        world.rotate.ToEulerAnglesXYZ(angles);
        bobberMotion_.Release({Point(world.translate), Point(angles)});
        catchSplash_ = "FishingBobberLandInWaterSplash";
        spdlog::info("fishing: cast release ({}, {}, {}) water ({}, {}, {}) parent={}",
            world.translate.x, world.translate.y, world.translate.z, surface_.x, surface_.y, surface_.z,
            anchor->parent ? anchor->parent->name.c_str() : "none");
    } else if (event == "UncullBobber") {
        bobberMotion_.Hide();
        bobber_.Visible(false);
        line_.Destroy();
    } else if (event == "RetractBobber") {
        bobberMotion_.Retract(surface_, waterOffset_);
        Splash(player, catchSplash_);
    }
    return true;
}

void Scene::Splash(RE::PlayerCharacter& player, std::string_view name)
{
    if (!data_ || !player.parentCell || !player.parentCell->IsAttached()) return;
    auto* base = data_->Form<RE::BGSExplosion>(data_->Rules().DefaultObject(name));
    if (!base) { spdlog::warn("fishing: missing converted splash {}", name); return; }
    SplashData effect;
    effect.explosionBase = base;
    effect.cell = player.parentCell;
    effect.origin = Point(surface_);
    effect.rotation.MakeIdentity();
    using Spawn = RE::Explosion* (*)(SplashData&);
    static REL::Relocation<Spawn> spawn{ids::Explosion::SpawnExplosion};
    spawn(effect);
}

void Scene::StopWaterEffects()
{
    if (auto effect = struggle_.get()) {
        effect->Disable();
        effect->MarkAsDeleted();
    }
    struggle_.reset();
}

bool Scene::ShowCatch(RE::AlchemyItem& item, RE::PlayerCharacter& player)
{
    fish_.Destroy();
    catchElapsed_ = 0;
    if (!player.parentCell || !fish_.Load(item, *player.parentCell)) return false;
    auto* grab = Attachment(fish_.Root(), "FishGrabPoint");
    if (!grab) { fish_.Destroy(); return false; }
    fishGrab_ = grab->local.translate;
    return true;
}

bool Scene::Advance(float seconds, RE::PlayerCharacter& player, const Session& session, const Input& input)
{
    auto* anchor = Attachment(player.Get3D(false), "P-RodBobber");
    if (!anchor) {
        if (session.state == State::bobbering || session.state == State::minigame)
            throw std::runtime_error("Fishing rod has no bobber attachment");
        return false;
    }
    if (session.state == State::bobbering && !bobberMotion_.visible) {
        spdlog::warn("fishing: cast completed without bobber release; showing the bobber at the water");
    }
    const auto rodWorld = AttachmentWorld(*anchor);
    const auto landed = bobberMotion_.Advance(seconds, session, input, surface_, waterOffset_, player.data.angle.z,
                                              Point(rodWorld.translate));
    player.SetGraphVariableFloat("fHookLean", bobberMotion_.lean);
    player.SetGraphVariableFloat("fHookLeanLeft", std::max(-bobberMotion_.lean, 0.0f));
    player.SetGraphVariableFloat("fHookLeanRight", std::max(bobberMotion_.lean, 0.0f));
    bobber_.Pose(Transform(bobberMotion_.pose));
    bobber_.Visible(bobberMotion_.visible);
    if (landed) {
        Splash(player, "FishingBobberLandInWaterSplash");
        const auto& world = bobber_.Root()->world.translate;
        spdlog::info("fishing: bobber landed model=({}, {}, {}) waterZ={} offsetZ={}",
            world.x, world.y, world.z, surface_.z, waterOffset_.z);
    }
    if (session.state == State::minigame && data_ && player.parentCell) {
        auto position = Point(bobberMotion_.pose.position);
        position.z = surface_.z;
        if (!struggle_.get()) {
            auto* base = data_->Form<RE::BGSMovableStatic>(data_->Rules().DefaultObject("FishingBobberStruggleSplash"));
            if (base) {
                RE::NEW_REFR_DATA effect;
                effect.object = base;
                effect.location = position;
                effect.direction = {};
                effect.initializeScripts = false;
                if (player.parentCell->IsInterior()) effect.interior = player.parentCell;
                else effect.world = player.parentCell->worldSpace;
                struggle_ = RE::TESDataHandler::GetSingleton()->CreateReferenceAtLocation(effect);
            }
        } else struggle_.get()->SetLocationOnReference(position);
    } else StopWaterEffects();
    auto end = bobberMotion_.pose.position;
    if (auto* lineNode = bobber_.Node("LineAttachNode")) end = Point(lineNode->world.translate);
    bool showLine = bobberMotion_.visible;
    if (session.state == State::waiting || session.state == State::none || session.state == State::stopping) fish_.Destroy();
    if (fish_.Root() && (session.state == State::success || session.state == State::reward || session.state == State::returning)) {
        if (auto* hand = Attachment(player.Get3D(false), "AnimObjectL1")) {
            if (hand->world.translate.z > surface_.z) catchElapsed_ += seconds;
            catchElapsed_ = std::clamp(catchElapsed_, 0.0f, catchDuration_);
            const auto fraction = catchElapsed_ / catchDuration_;
            // Engine NiMatrix3 entries are columns; CommonLib's vector operator treats them as rows.
            const auto offset = hand->world.rotate.Transpose() * fishGrab_;
            const RE::NiPoint3 position{surface_.x + (hand->world.translate.x - surface_.x) * fraction - offset.x,
                                       surface_.y + (hand->world.translate.y - surface_.y) * fraction - offset.y,
                                       hand->world.translate.z - offset.z};
            fish_.Pose({hand->world.rotate, position, 1.0f});
            fish_.Visible(true);
            end = Point(position);
            end.z = std::max(end.z, surface_.z - bobberMotion_.settings.realDip);
            showLine = true;
        }
    }
    if (session.state == State::reward || session.state == State::returning) showLine = false;
    if (showLine && player.parentCell && lineBase_) {
        if (auto shape = lineMotion_.Advance(Point(rodWorld.translate), end, session, bobberMotion_.throwElapsed, seconds)) {
            if (!line_.Exists()) line_.Create(*lineBase_, *player.parentCell, *shape);
            else line_.Update(*shape);
        } else line_.Destroy();
    } else line_.Destroy();
    return landed;
}

void Scene::Destroy()
{
    StopWaterEffects();
    fish_.Destroy();
    bobber_.Destroy();
    line_.Destroy();
    lineBase_ = nullptr;
    data_ = nullptr;
}

void Scene::Forget()
{
    struggle_.reset();
    fish_.Forget();
    bobber_.Forget();
    line_.Forget();
    lineBase_ = nullptr;
    data_ = nullptr;
}

}
