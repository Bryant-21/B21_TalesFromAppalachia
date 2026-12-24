#include "pch.h"
#include "CampSnap.h"
#include "CampSnapRules.h"
#include "FormLookup.h"
#include "GameIDs.h"
#include "PluginCatalog.h"

#include <RE/W/Workshop.h>
#include "fusionframework/Hooks.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <limits>

namespace b21tfa::campsnap {
namespace {

// The AE 1.11.240 addHit and its lambda use the same offsets.

// BSConnectPoint::Parent.
struct ConnectPoint : RE::BSIntrusiveRefCounted {
    RE::BSFixedString parentName;  // 08
    RE::BSFixedString name;        // 10
    RE::NiQuaternion rot{1.0f, 0.0f, 0.0f, 0.0f};  // 18
    RE::NiPoint3 pos;              // 28
    float scale{1.0f};             // 34

    F4_HEAP_REDEFINE_NEW(ConnectPoint);
};
static_assert(sizeof(ConnectPoint) == 0x38);

using PointPtr = RE::BSTSmartPointer<ConnectPoint>;

// Workshop::MatchingConnectPoint. The game allocates these with operator new(0x70) and frees them.
struct MatchingConnectPoint {
    RE::ObjectRefHandle reference;  // 00
    PointPtr connectPoint;       // 08 the held item's point
    PointPtr snappedToPoint;     // 10 the hit reference's point
    std::uint64_t pad18;         // 18
    RE::NiTransform transform;   // 20 snapped-to point, world space
    float distance;              // 60 squared
    float zRotationDelta;        // 64
    std::uint64_t pad68;         // 68
};
static_assert(offsetof(MatchingConnectPoint, transform) == 0x20 && offsetof(MatchingConnectPoint, distance) == 0x60 &&
              sizeof(MatchingConnectPoint) == 0x70);

// Workshop::hknpClosestConnectPointCollector fields.
constexpr std::ptrdiff_t kDetectTransform = 0x400;  // const NiTransform*: the held item, world space
constexpr std::ptrdiff_t kParentPointLocation = 0x408;
constexpr std::ptrdiff_t kWorld = 0x418;  // const bhkWorld*
constexpr std::ptrdiff_t kCandidates = 0x420;
constexpr std::ptrdiff_t kClosest = 0x440;
constexpr std::ptrdiff_t kItemPoint = 0x560;
constexpr std::ptrdiff_t kWorkshopItem = 0x568;
constexpr std::ptrdiff_t kRejectedReferences = 0x570;
constexpr std::ptrdiff_t kMatchingReferences = 0x574;
constexpr std::ptrdiff_t kRadiusSquared = 0x578;
constexpr std::ptrdiff_t kItemZRotate = 0x57C;
constexpr std::ptrdiff_t kBhkWorldNP = 0x60;     // bhkWorld::spWorldNP
constexpr std::ptrdiff_t kHitBodyId = 0x40;      // hknpCollisionResult::m_hitBodyInfo.m_bodyId
constexpr std::ptrdiff_t kPlacementSnapPoints = 0x38;  // PlacementItemData::SnapPointsA
constexpr std::ptrdiff_t kPlacementDropProxies = 0x08;  // PlacementItemData::DropProxyA (BSTArray<hknpShape*>, size at +0x10)
constexpr std::ptrdiff_t kPlacementDropProxyIndex = 0xB0;
constexpr std::size_t kGetNumHitsSlot = 5;
constexpr std::size_t kAddHitSlot = 3;
constexpr float kOccupiedRadius = 4.0f;
constexpr float kPi = 3.14159265358979f;

template <class T>
T& Field(void* object, std::ptrdiff_t offset)
{
    return *reinterpret_cast<T*>(static_cast<std::byte*>(object) + offset);
}

// What the module knows about one snap template: a connect point per node and its node type.
struct TemplatePoints {
    std::vector<PointPtr> points;
    std::vector<std::string> types;
};

Catalog catalog;
std::unordered_map<std::string, TemplatePoints> pointsByTemplate;
std::unordered_map<RE::TESFormID, const TemplatePoints*> pointsByForm;
std::unordered_map<const ConnectPoint*, const std::string*> typeOfPoint;

using SetFn = void (*)(RE::Workshop::PlacementItemData*, RE::TESObjectREFR&);
using AddHitFn = void (*)(void*, const void*);
using SpecialPointFn = bool (*)(const RE::TESObjectREFR*, const RE::BSFixedString*, PointPtr*);
SetFn originalSet{};
AddHitFn originalAddHit{};
SpecialPointFn originalSpecialPoint{};

const TemplatePoints* PointsFor(const RE::TESObjectREFR& ref)
{
    const auto* base = ref.GetObjectReference();
    if (!base) return nullptr;
    const auto found = pointsByForm.find(base->GetFormID());
    return found == pointsByForm.end() ? nullptr : found->second;
}

Mat3 ToMath(const RE::NiMatrix3& m)
{
    // FO4 stores the transpose of the column-vector rotation (CampSnapRules.h).
    return {{{m.entry[0].x, m.entry[1].x, m.entry[2].x}, {m.entry[0].y, m.entry[1].y, m.entry[2].y},
             {m.entry[0].z, m.entry[1].z, m.entry[2].z}}};
}

RE::NiMatrix3 ToEngine(const Mat3& r)
{
    const auto t = Transposed(r);
    RE::NiMatrix3 out;
    for (int i = 0; i < 3; ++i) out.entry[i] = RE::NiPoint4(t[i][0], t[i][1], t[i][2], 0.0f);
    return out;
}

Vec3 WorldPoint(const RE::NiTransform& transform, const ConnectPoint& point)
{
    return Apply(ToMath(transform.rotate), transform.scale, {transform.translate.x, transform.translate.y, transform.translate.z},
                 {point.pos.x, point.pos.y, point.pos.z});
}

Mat3 PointRotation(const ConnectPoint& point) { return QuatToMatrix({point.rot.w, point.rot.x, point.rot.y, point.rot.z}); }

RE::TESObjectREFR* FindBodyIdRef(void* worldNP, std::uint32_t bodyId)
{
    using Fn = RE::TESObjectREFR* (*)(void*, std::uint32_t);
    static REL::Relocation<Fn> fn{ids::CampSnap::FindBodyIdRef};
    return fn(worldNP, bodyId);
}

// SnappedReferencePointStatus: a status word (3 = occupied by something that is not a reference)
// and the occupant's connect point, which the caller releases.
struct SnappedStatus {
    std::uint32_t status{4};
    ConnectPoint* foundPoint{};
};

bool HasType(const std::vector<std::string>& types, const std::string& type) { return std::ranges::find(types, type) != types.end(); }

// GetSnappedReference returns the first reference whose collision touches the point. That is any neighbour:
// the next floor tile on a shared edge, ground for a deposit node. Like FO76, a node is taken only by a piece
// with a point of the held point's own kind there (another wall on a wall edge); FO4's intersection test still
// refuses a second piece in the same spot when the first reference found is only a neighbour.
bool Occupied(const RE::TESObjectREFR* hitRef, Vec3 pointWS, const void* world, const std::vector<std::string>& itemTypes)
{
    using Fn = RE::TESObjectREFR* (*)(const RE::TESObjectREFR*, RE::NiPoint3*, const void*, SnappedStatus*, float);
    static REL::Relocation<Fn> fn{ids::CampSnap::GetSnappedReference};
    RE::NiPoint3 point{pointWS[0], pointWS[1], pointWS[2]};
    SnappedStatus status;
    auto* occupant = fn(hitRef, &point, world, &status, kOccupiedRadius);
    const PointPtr found{status.foundPoint};
    if (status.foundPoint) (void)status.foundPoint->DecRef();
    if (!occupant) return false;
    if (const auto* points = PointsFor(*occupant)) {
        const auto* root = occupant->Get3D();
        if (!root) return false;
        for (std::size_t i = 0; i < points->points.size(); ++i)
            if (HasType(itemTypes, points->types[i]) &&
                DistanceSquared(WorldPoint(root->world, *points->points[i]), pointWS) <= kOccupiedRadius * kOccupiedRadius)
                return true;
        return false;
    }
    const auto* types = found ? AliasTypes(catalog, found->name.c_str()) : nullptr;
    return types && std::ranges::any_of(*types, [&](const auto& type) { return HasType(itemTypes, type); });
}

// Feeds FO76 matches into the collector exactly as the stock per-point lambda does.
class Matcher
{
public:
    Matcher(void* collector, RE::TESObjectREFR* hitRef, const RE::NiTransform& hitTransform, const std::vector<std::string>& itemTypes) :
        collector_(collector), hitRef_(hitRef), hitTransform_(hitTransform), itemTypes_(itemTypes)
    {}

    void Offer(const PointPtr& point)
    {
        ++matching_;
        const auto pointWS = WorldPoint(hitTransform_, *point);
        const auto& location = Field<RE::NiPoint3>(collector_, kParentPointLocation);
        if (DistanceSquared(pointWS, {location.x, location.y, location.z}) > Field<float>(collector_, kRadiusSquared) * 2.0f ||
            Occupied(hitRef_, pointWS, Field<const void*>(collector_, kWorld), itemTypes_)) {
            ++rejected_;
            return;
        }
        const auto* detect = Field<const RE::NiTransform*>(collector_, kDetectTransform);
        auto& itemPoint = Field<PointPtr>(collector_, kItemPoint);
        if (!detect || !itemPoint) return;
        const float distance = DistanceSquared(pointWS, WorldPoint(*detect, *itemPoint));
        const auto pointRotation = PointRotation(*point);
        const auto rotation = Multiply(ToMath(hitTransform_.rotate), pointRotation);
        const float yaw = std::atan2(pointRotation[1][0], pointRotation[0][0]);
        const float zDelta = std::fabs(-yaw - kPi - Field<float>(collector_, kItemZRotate));

        auto& closest = Field<MatchingConnectPoint>(collector_, kClosest);
        MatchingConnectPoint* target = nullptr;
        if (distance < closest.distance) {
            target = &closest;
        } else if (distance == closest.distance && closest.snappedToPoint && closest.snappedToPoint->name != point->name) {
            auto& candidates = Field<RE::BSTArray<MatchingConnectPoint*>>(collector_, kCandidates);
            for (const auto* candidate : candidates)
                if (candidate && candidate->snappedToPoint && candidate->snappedToPoint->name == point->name) return;
            auto* memory = RE::malloc(sizeof(MatchingConnectPoint));
            if (!memory || reinterpret_cast<std::uintptr_t>(memory) % 16) {
                if (memory) RE::free(memory);
                return;
            }
            target = new (memory) MatchingConnectPoint{};
            candidates.push_back(target);
        } else {
            return;
        }
        target->transform.rotate = ToEngine(rotation);
        target->transform.translate = {pointWS[0], pointWS[1], pointWS[2]};
        target->transform.scale = 1.0f;
        target->reference = hitRef_->GetHandle();
        target->connectPoint = itemPoint;
        target->snappedToPoint = point;
        target->distance = distance;
        target->zRotationDelta = zDelta;
    }

    // The stock lambda's per-reference tally, for references the stock pass did not count.
    void Finish(bool countedByStock)
    {
        if (!matching_ || countedByStock) return;
        ++Field<std::uint32_t>(collector_, kMatchingReferences);
        if (rejected_ == matching_) ++Field<std::uint32_t>(collector_, kRejectedReferences);
    }

private:
    void* collector_;
    RE::TESObjectREFR* hitRef_;
    const RE::NiTransform& hitTransform_;
    const std::vector<std::string>& itemTypes_;
    std::uint32_t matching_{};
    std::uint32_t rejected_{};
};

void OfferNifPoints(Matcher& matcher, RE::NiAVObject& root, const std::string& itemType)
{
    static const RE::BSFixedString kParents{"CPA"};  // BSConnectPoint::Parents
    auto* extra = root.GetExtraData(kParents);
    if (!extra) return;
    const auto& points = Field<RE::BSTArray<PointPtr>>(extra, 0x18);
    for (const auto& point : points) {
        if (!point) continue;
        const auto* types = AliasTypes(catalog, point->name.c_str());
        if (types && AnyCanSnap(catalog, {itemType}, *types)) matcher.Offer(point);
    }
}

void AddHit(void* collector, const void* hit)
{
    // Outside Snap, Fusion HUD's placement mode skips the addHit this one wraps, so no hit arrives and the catalog stays out.
    const auto numHits = [&] { return (*reinterpret_cast<int (***)(void*)>(collector))[kGetNumHitsSlot](collector); };
    const int hitsBefore = numHits();
    const auto matchingBefore = Field<std::uint32_t>(collector, kMatchingReferences);
    originalAddHit(collector, hit);
    if (numHits() <= hitsBefore) return;

    const auto& itemPoint = Field<PointPtr>(collector, kItemPoint);
    if (!itemPoint) return;
    const auto injected = typeOfPoint.find(itemPoint.get());
    const std::string* itemType = injected == typeOfPoint.end() ? nullptr : injected->second;
    const auto* itemAliases = itemType ? nullptr : AliasTypes(catalog, itemPoint->name.c_str());
    if (!itemType && !itemAliases) return;

    const auto* world = Field<const void*>(collector, kWorld);
    if (!world) return;
    auto* worldNP = *reinterpret_cast<void* const*>(static_cast<const std::byte*>(world) + kBhkWorldNP);
    auto* ref = worldNP ? FindBodyIdRef(worldNP, *reinterpret_cast<const std::uint32_t*>(static_cast<const std::byte*>(hit) + kHitBodyId)) : nullptr;
    if (!ref || ref == Field<const RE::TESObjectREFR*>(collector, kWorkshopItem)) return;
    auto* root = ref->Get3D();
    if (!root) return;

    const std::vector<std::string> itemTypes = itemType ? std::vector<std::string>{*itemType} : *itemAliases;
    Matcher matcher(collector, ref, root->world, itemTypes);
    if (const auto* target = PointsFor(*ref)) {
        for (std::size_t i = 0; i < target->points.size(); ++i) {
            const auto& type = target->types[i];
            if (itemType ? CanSnap(catalog, *itemType, type) : AnyCanSnap(catalog, *itemAliases, {type}))
                matcher.Offer(target->points[i]);
        }
    } else if (itemType) {
        OfferNifPoints(matcher, *root, *itemType);
    }
    matcher.Finish(Field<std::uint32_t>(collector, kMatchingReferences) != matchingBefore);
}

void PlacementSet(RE::Workshop::PlacementItemData* data, RE::TESObjectREFR& ref)
{
    originalSet(data, ref);
    auto* proxies = Field<const void**>(data, kPlacementDropProxies);
    auto& proxyCount = Field<std::uint32_t>(data, kPlacementDropProxies + 0x10);
    auto& proxyIndex = Field<std::uint32_t>(data, kPlacementDropProxyIndex);
    const std::vector<const void*> built(proxies, proxies + (proxies ? proxyCount : 0));
    if (const auto usable = UsableDropProxy(built, proxyIndex)) {
        proxyIndex = *usable;
    } else if (proxyCount) {
        // Every slot is null, so nothing is dropped by hiding them.
        proxyCount = 0;
        spdlog::warn("CampSnap: {:08X} has no workshop drop proxy; it places without ground casts", ref.GetFormID());
    }
    auto& snapPoints = Field<RE::BSTArray<PointPtr>>(data, kPlacementSnapPoints);
    for (auto it = snapPoints.begin(); it != snapPoints.end();)
        it = typeOfPoint.contains(it->get()) ? snapPoints.erase(it) : std::next(it);
    if (const auto* points = PointsFor(ref))
        for (const auto& point : points->points) snapPoints.push_back(point);
}

const PointPtr* FindPoint(const TemplatePoints& points, std::string_view fo4Name)
{
    const auto* types = AliasTypes(catalog, fo4Name);
    if (!types) return nullptr;
    for (std::size_t i = 0; i < points.points.size(); ++i)
        if (HasType(*types, points.types[i])) return &points.points[i];
    return nullptr;
}

std::unordered_map<RE::TESFormID, PointPtr> bottomOrigins;

// FO4 foundations rest on their bottom (vanilla ShackMidFloor01Foundation: P-WS-Origin z -224 = bounds min,
// P-WS-SinkMax z -14), so they rise as high as their whole height. FO76's origin node sits halfway down
// (Wrhs foundation: -128 of 256), which left them low. A piece with a sink limit rests on its bounds' bottom.
const PointPtr* BottomOrigin(const RE::TESObjectREFR& ref, const TemplatePoints& points)
{
    const auto* base = ref.GetObjectReference();
    if (!base || !FindPoint(points, "P-WS-SinkMax")) return nullptr;
    auto& origin = bottomOrigins[base->GetFormID()];
    if (!origin) {
        origin = PointPtr{new ConnectPoint};
        if (const auto* fo76 = FindPoint(points, "P-WS-Origin")) {
            (*origin).rot = (*fo76)->rot;
            (*origin).pos = (*fo76)->pos;
        }
        origin->name = "P-WS-Origin";
        origin->pos.z = static_cast<float>(base->boundData.boundMin.z);
    }
    return &origin;
}

// P-WS-Origin, -SinkMax, -Rotation and -ForwardCast set a piece's resting height, sink depth and pivot, and FO4
// reads them only from the mesh. Source FO76 meshes have none, so foundations sat flush and could not rise;
// the template's default nodes (fo4_aliases) stand in for them.
bool SpecialSnapPoint(const RE::TESObjectREFR* ref, const RE::BSFixedString* name, PointPtr* point)
{
    if (originalSpecialPoint(ref, name, point)) return true;
    const auto* points = ref && name ? PointsFor(*ref) : nullptr;
    if (!points) return false;
    const auto* found = AliasBase(name->c_str()) == "p-ws-origin" ? BottomOrigin(*ref, *points) : nullptr;
    if (!found) found = FindPoint(*points, name->c_str());
    if (!found) return false;
    *point = *found;
    return true;
}

void BuildPoints()
{
    static const RE::BSFixedString kParentName{"WorkshopConnectPoints"};
    for (const auto& [key, nodes] : catalog.templates) {
        auto& entry = pointsByTemplate[key];
        for (const auto& node : nodes) {
            PointPtr point{new ConnectPoint};
            point->parentName = kParentName;
            point->name = InjectedName(node.id).c_str();
            const auto q = EulerDegreesToQuat(node.rotDegrees);
            point->rot = RE::NiQuaternion(q.w, q.x, q.y, q.z);
            point->pos = {node.pos[0], node.pos[1], node.pos[2]};
            entry.points.push_back(point);
            entry.types.push_back(node.type);
        }
    }
    for (const auto& [key, entry] : pointsByTemplate)
        for (std::size_t i = 0; i < entry.points.size(); ++i) typeOfPoint.emplace(entry.points[i].get(), &entry.types[i]);
}

bool InstallHooks()
{
    const std::array<fusionframework::hooks::Hook, 2> snapHooks{{
        {RE::ID::Workshop::PlacementItemData::Set, reinterpret_cast<void*>(&PlacementSet), reinterpret_cast<void**>(&originalSet)},
        {ids::CampSnap::GetSpecialSnapPoint, reinterpret_cast<void*>(&SpecialSnapPoint), reinterpret_cast<void**>(&originalSpecialPoint)},
    }};
    if (catalog.forms.empty()) return true;
    if (!fusionframework::hooks::Install(snapHooks, "CampSnap")) return false;
    REL::Relocation<std::uintptr_t> collector{RE::VTABLE::Workshop__hknpClosestConnectPointCollector[0]};
    originalAddHit = reinterpret_cast<AddHitFn>(collector.write_vfunc(kAddHitSlot, &AddHit));
    return true;
}

}  // namespace

bool Install()
{
    static bool installed{};
    if (installed) return true;
    std::size_t skipped{};
    catalog = BuildCatalog(catalog::LoadDocuments(kFeature), &skipped);
    BuildPoints();
    std::size_t unresolved{};
    for (const auto& entry : catalog.forms) {
        const auto id = forms::LookupFormID(entry.form.id, entry.form.plugin);
        const auto found = pointsByTemplate.find(entry.templateKey);
        if (!id || found == pointsByTemplate.end()) {
            ++unresolved;
            continue;
        }
        pointsByForm.insert_or_assign(id, &found->second);
    }
    if (!InstallHooks()) return false;
    installed = true;
    spdlog::info("CampSnap: {} forms, {} templates, {} node types, {} FO4 aliases ({} unresolved forms, {} bad rows)",
                 pointsByForm.size(), pointsByTemplate.size(), catalog.nodeTypes.size(), catalog.aliases.size(), unresolved, skipped);
    return true;
}

}  // namespace b21tfa::campsnap
