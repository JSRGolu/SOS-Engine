#include "physics/JoltWorld.hpp"
#include "core/Log.hpp"
#include "physics/JoltDebugDraw.hpp"
#include "physics/JoltMath.hpp"
#include "scene/CharacterControllerComponent.hpp"
#include "scene/Components.hpp"
#include "scene/MeshComponent.hpp"
#include "scene/RigidBodyComponent.hpp"
#include "scene/Scene.hpp"
#include "scene/TerrainAsset.hpp"
#include <Jolt/Core/Factory.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Body/BodyActivationListener.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayer.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/ObjectLayer.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Collision/Shape/HeightFieldShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/ShapeCast.h>
#include <Jolt/Physics/PhysicsSettings.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/RegisterTypes.h>
#include <algorithm>
#include <cmath>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>

namespace sos {
namespace {

class JoltRuntime {
    static inline std::mutex mtx_;
    static inline int refs_ = 0;

  public:
    static void acquire() {
        std::lock_guard<std::mutex> lock(mtx_);
        if (refs_++ == 0) {
            JPH::RegisterDefaultAllocator();
            JPH::Factory::sInstance = new JPH::Factory();
            JPH::RegisterTypes();
        }
    }
    static void release() {
        std::lock_guard<std::mutex> lock(mtx_);
        if (--refs_ == 0) {
            JPH::UnregisterTypes();
            delete JPH::Factory::sInstance;
            JPH::Factory::sInstance = nullptr;
        }
    }
};

namespace Layers {
static constexpr JPH::ObjectLayer NON_MOVING = 0;
static constexpr JPH::ObjectLayer MOVING = 1;
static constexpr JPH::ObjectLayer TRIGGER = 2;
static constexpr JPH::ObjectLayer DEBRIS = 3;
static constexpr JPH::ObjectLayer NUM_LAYERS = 4;
} // namespace Layers

namespace BroadPhaseLayers {
static constexpr JPH::BroadPhaseLayer NON_MOVING(0);
static constexpr JPH::BroadPhaseLayer MOVING(1);
static constexpr JPH::uint NUM_LAYERS(2);
} // namespace BroadPhaseLayers

class BPLayerInterfaceImpl final : public JPH::BroadPhaseLayerInterface {
    JPH::BroadPhaseLayer map_[Layers::NUM_LAYERS];

  public:
    BPLayerInterfaceImpl() {
        map_[Layers::NON_MOVING] = BroadPhaseLayers::NON_MOVING;
        map_[Layers::MOVING] = BroadPhaseLayers::MOVING;
        map_[Layers::TRIGGER] = BroadPhaseLayers::MOVING;
        map_[Layers::DEBRIS] = BroadPhaseLayers::MOVING;
    }
    JPH::uint GetNumBroadPhaseLayers() const override { return BroadPhaseLayers::NUM_LAYERS; }
    JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer inLayer) const override {
        return map_[inLayer];
    }
#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
    const char *GetBroadPhaseLayerName(JPH::BroadPhaseLayer inLayer) const override {
        switch (JPH::BroadPhaseLayer::Type(inLayer)) {
        case 0: return "NON_MOVING";
        case 1: return "MOVING";
        default: return "INVALID";
        }
    }
#endif
};

class ObjectVsBroadPhaseLayerFilterImpl final : public JPH::ObjectVsBroadPhaseLayerFilter {
  public:
    bool ShouldCollide(JPH::ObjectLayer inLayer1,
                       JPH::BroadPhaseLayer inLayer2) const override {
        switch (inLayer1) {
        case Layers::NON_MOVING: return inLayer2 == BroadPhaseLayers::MOVING;
        case Layers::MOVING:
        case Layers::TRIGGER:
        case Layers::DEBRIS: return true;
        default: return false;
        }
    }
};

class ObjectLayerPairFilterImpl final : public JPH::ObjectLayerPairFilter {
  public:
    bool ShouldCollide(JPH::ObjectLayer inObject1, JPH::ObjectLayer inObject2) const override {
        switch (inObject1) {
        case Layers::NON_MOVING:
            return inObject2 == Layers::MOVING || inObject2 == Layers::DEBRIS;
        case Layers::MOVING:
            return inObject2 == Layers::NON_MOVING || inObject2 == Layers::MOVING ||
                   inObject2 == Layers::TRIGGER || inObject2 == Layers::DEBRIS;
        case Layers::TRIGGER: return inObject2 == Layers::MOVING;
        case Layers::DEBRIS:
            return inObject2 == Layers::NON_MOVING || inObject2 == Layers::MOVING;
        default: return false;
        }
    }
};

struct RawContactEvent {
    enum class Kind { Enter, Stay, Exit };
    Kind kind;
    bool isTrigger;
    std::uint64_t uuidA;
    std::uint64_t uuidB;
    Vec3 normalOnA{0.0, 1.0, 0.0};
};

class SosContactListener final : public JPH::ContactListener {
    struct BodyMeta {
        std::uint64_t uuid = 0;
        bool isTrigger = false;
        std::uint32_t layer = PhysicsLayer::Default;
        std::uint32_t mask = PhysicsLayer::All;
    };
    std::mutex mtx_;
    std::vector<RawContactEvent> events_;
    std::unordered_map<std::uint32_t, BodyMeta> bodyInfo_;
    std::vector<std::uint32_t> pendingRemovals_;

  public:
    void setBodyInfo(JPH::BodyID id, std::uint64_t uuid, bool isTrigger,
                     std::uint32_t layer = PhysicsLayer::Default,
                     std::uint32_t mask = PhysicsLayer::All) {
        std::lock_guard<std::mutex> lock(mtx_);
        bodyInfo_[id.GetIndexAndSequenceNumber()] = {uuid, isTrigger, layer, mask};
    }
    void removeBodyInfo(JPH::BodyID id) {
        std::lock_guard<std::mutex> lock(mtx_);
        bodyInfo_.erase(id.GetIndexAndSequenceNumber());
    }
    void queueRemoveBodyInfo(JPH::BodyID id) {
        std::lock_guard<std::mutex> lock(mtx_);
        pendingRemovals_.push_back(id.GetIndexAndSequenceNumber());
    }
    void flushRemovedBodyInfo() {
        std::lock_guard<std::mutex> lock(mtx_);
        for (std::uint32_t key : pendingRemovals_)
            bodyInfo_.erase(key);
        pendingRemovals_.clear();
    }
    void clearBodyInfo() {
        std::lock_guard<std::mutex> lock(mtx_);
        bodyInfo_.clear();
        pendingRemovals_.clear();
        events_.clear();
    }

    void OnContactRemoved(const JPH::SubShapeIDPair &inSubShapePair) override {
        std::lock_guard<std::mutex> lock(mtx_);
        auto itA = bodyInfo_.find(inSubShapePair.GetBody1ID().GetIndexAndSequenceNumber());
        auto itB = bodyInfo_.find(inSubShapePair.GetBody2ID().GetIndexAndSequenceNumber());
        if (itA != bodyInfo_.end() && itB != bodyInfo_.end()) {
            events_.push_back({RawContactEvent::Kind::Exit,
                               itA->second.isTrigger || itB->second.isTrigger,
                               itA->second.uuid, itB->second.uuid});
        }
    }

    JPH::ValidateResult OnContactValidate(const JPH::Body &inBody1, const JPH::Body &inBody2,
                                          JPH::RVec3Arg,
                                          const JPH::CollideShapeResult &) override {
        std::lock_guard<std::mutex> lock(mtx_);
        auto itA = bodyInfo_.find(inBody1.GetID().GetIndexAndSequenceNumber());
        auto itB = bodyInfo_.find(inBody2.GetID().GetIndexAndSequenceNumber());
        if (itA != bodyInfo_.end() && itB != bodyInfo_.end()) {
            if ((itA->second.layer & itB->second.mask) == 0u ||
                (itB->second.layer & itA->second.mask) == 0u) {
                return JPH::ValidateResult::RejectAllContactsForThisBodyPair;
            }
        }
        return JPH::ValidateResult::AcceptAllContactsForThisBodyPair;
    }

    void OnContactAdded(const JPH::Body &inBody1, const JPH::Body &inBody2,
                        const JPH::ContactManifold &inManifold, JPH::ContactSettings &) override {
        std::lock_guard<std::mutex> lock(mtx_);
        std::uint64_t a = inBody1.GetUserData();
        std::uint64_t b = inBody2.GetUserData();
        bool trig = inBody1.IsSensor() || inBody2.IsSensor();
        Vec3 nA = -fromJph(inManifold.mWorldSpaceNormal);
        events_.push_back({RawContactEvent::Kind::Enter, trig, a, b, nA});
    }

    void OnContactPersisted(const JPH::Body &inBody1, const JPH::Body &inBody2,
                            const JPH::ContactManifold &inManifold,
                            JPH::ContactSettings &) override {
        std::lock_guard<std::mutex> lock(mtx_);
        std::uint64_t a = inBody1.GetUserData();
        std::uint64_t b = inBody2.GetUserData();
        bool trig = inBody1.IsSensor() || inBody2.IsSensor();
        Vec3 nA = -fromJph(inManifold.mWorldSpaceNormal);
        events_.push_back({RawContactEvent::Kind::Stay, trig, a, b, nA});
    }

    std::vector<RawContactEvent> drainEvents() {
        std::lock_guard<std::mutex> lock(mtx_);
        std::vector<RawContactEvent> out;
        out.swap(events_);
        return out;
    }
};

class SosQueryBodyFilter final : public JPH::BodyFilter {
    std::uint64_t ignoreUuid_ = 0;
    std::uint32_t layerMask_ = PhysicsLayer::All;
    const std::unordered_map<std::uint32_t, std::uint32_t> &bodyLayers_;

  public:
    SosQueryBodyFilter(std::uint64_t ignoreUuid, std::uint32_t layerMask,
                       const std::unordered_map<std::uint32_t, std::uint32_t> &bodyLayers)
        : ignoreUuid_(ignoreUuid), layerMask_(layerMask), bodyLayers_(bodyLayers) {}

    bool ShouldCollideLocked(const JPH::Body &inBody) const override {
        if (inBody.IsSensor())
            return false;
        if (ignoreUuid_ != 0 && inBody.GetUserData() == ignoreUuid_)
            return false;
        auto it = bodyLayers_.find(inBody.GetID().GetIndexAndSequenceNumber());
        std::uint32_t layer = (it != bodyLayers_.end()) ? it->second : PhysicsLayer::Default;
        return (layer & layerMask_) != 0u;
    }
};

struct BodyEntry {
    JPH::BodyID id{};
    Shape shape = Shape::Box;
    Vec3 half{0.5f, 0.5f, 0.5f};
    Vec3 offset{0.f, 0.f, 0.f};
    double radius = 0.5;
    double segment = 0.0;
    Vec3 scale{1.f, 1.f, 1.f};
    Vec3 lastJoltPos{};
    bool isTrigger = false;
    bool isStatic = false;
    std::uint32_t layer = PhysicsLayer::Default;
};

struct TerrainEntry {
    JPH::BodyID id{};
    JPH::Ref<JPH::HeightFieldShape> shape;
    std::uint64_t layoutVersion = 0;
    Vec3 position{};
    Quat rotation{1.f, 0.f, 0.f, 0.f};
};

struct CharEntry {
    JPH::Ref<JPH::CharacterVirtual> character;
    float radius = 0.4f;
    float height = 1.8f;
    float maxSlopeDeg = 45.0f;
};

} // namespace

struct JoltWorld::Impl {
    BPLayerInterfaceImpl bpInterface;
    ObjectVsBroadPhaseLayerFilterImpl objVsBpFilter;
    ObjectLayerPairFilterImpl objPairFilter;
    SosContactListener contactListener;

    std::unique_ptr<JPH::TempAllocatorImpl> tempAlloc;
    std::unique_ptr<JPH::JobSystemThreadPool> jobSystem;
    std::unique_ptr<JPH::PhysicsSystem> physics;

    std::unordered_map<std::uint64_t, BodyEntry> bodies;
    std::unordered_map<std::uint64_t, TerrainEntry> terrains;
    std::unordered_map<std::uint64_t, CharEntry> characters;
    std::unordered_map<std::uint32_t, std::uint32_t> bodyLayers;

    Impl() {
        JoltRuntime::acquire();
        tempAlloc = std::make_unique<JPH::TempAllocatorImpl>(10 * 1024 * 1024);
        const unsigned threads = std::max(1u, std::thread::hardware_concurrency() > 1
                                                  ? std::thread::hardware_concurrency() - 1
                                                  : 1u);
        jobSystem = std::make_unique<JPH::JobSystemThreadPool>(
            JPH::cMaxPhysicsJobs, JPH::cMaxPhysicsBarriers, int(threads));

        physics = std::make_unique<JPH::PhysicsSystem>();
        physics->Init(4096, 0, 4096, 2048, bpInterface, objVsBpFilter, objPairFilter);
        physics->SetGravity(JPH::Vec3(0.0f, -18.0f, 0.0f));
        physics->SetContactListener(&contactListener);
    }

    ~Impl() {
        clearAll();
        physics.reset();
        jobSystem.reset();
        tempAlloc.reset();
        JoltRuntime::release();
    }

    void clearAll() {
        if (!physics)
            return;
        auto &bi = physics->GetBodyInterface();
        for (auto &[uuid, be] : bodies) {
            if (!be.id.IsInvalid()) {
                bi.RemoveBody(be.id);
                bi.DestroyBody(be.id);
            }
        }
        bodies.clear();

        for (auto &[uuid, te] : terrains) {
            if (!te.id.IsInvalid()) {
                bi.RemoveBody(te.id);
                bi.DestroyBody(te.id);
            }
        }
        terrains.clear();

        characters.clear();
        bodyLayers.clear();
        contactListener.clearBodyInfo();
    }

    JPH::ShapeRefC buildColliderShape(const Entity &e, const ColliderComponent &col,
                                      const Vec3 &scale) {
        Vec3 absS{std::max(0.05f, std::abs(scale.x)), std::max(0.05f, std::abs(scale.y)),
                  std::max(0.05f, std::abs(scale.z))};
        JPH::ShapeRefC base;

        if (col.shape == Shape::Sphere) {
            float maxS = std::max({absS.x, absS.y, absS.z});
            float r = std::max(0.02f, float(col.radius) * maxS);
            base = new JPH::SphereShape(r);
        } else if (col.shape == Shape::Capsule) {
            float rad = std::max(0.02f, float(col.radius) * std::max(absS.x, absS.z));
            float halfSeg = std::max(0.01f, float(col.segment) * absS.y);
            base = new JPH::CapsuleShape(halfSeg, rad);
        } else if ((col.shape == Shape::ConvexHull || col.shape == Shape::Mesh) &&
                   e.has<MeshComponent>()) {
            const auto &mc = e.get<MeshComponent>();
            if (mc.asset && mc.asset->size() >= 3) {
                if (col.shape == Shape::ConvexHull) {
                    JPH::Array<JPH::Vec3> pts;
                    pts.reserve(mc.asset->size());
                    for (const auto &v : *mc.asset)
                        pts.push_back(JPH::Vec3(v.x * absS.x, v.y * absS.y, v.z * absS.z));
                    JPH::ConvexHullShapeSettings hullSettings(pts);
                    auto res = hullSettings.Create();
                    if (res.IsValid())
                        base = res.Get();
                } else {
                    JPH::VertexList verts;
                    JPH::IndexedTriangleList tris;
                    verts.reserve(mc.asset->size());
                    tris.reserve(mc.asset->size() / 3);
                    for (const auto &v : *mc.asset)
                        verts.push_back(JPH::Float3(v.x * absS.x, v.y * absS.y, v.z * absS.z));
                    for (std::size_t i = 0; i + 2 < mc.asset->size(); i += 3) {
                        tris.push_back(JPH::IndexedTriangle(JPH::uint32(i), JPH::uint32(i + 1),
                                                            JPH::uint32(i + 2)));
                    }
                    JPH::MeshShapeSettings meshSettings(verts, tris);
                    auto res = meshSettings.Create();
                    if (res.IsValid())
                        base = res.Get();
                }
            }
        }

        if (!base) {
            Vec3 hx{std::max(0.02f, col.half.x * absS.x), std::max(0.02f, col.half.y * absS.y),
                    std::max(0.02f, col.half.z * absS.z)};
            float convexRadius = std::min({0.05f, hx.x * 0.5f, hx.y * 0.5f, hx.z * 0.5f});
            base = new JPH::BoxShape(toJph(hx), convexRadius);
        }

        if (length(col.offset) > 1e-4f) {
            base = new JPH::RotatedTranslatedShape(toJph(col.offset * absS), JPH::Quat::sIdentity(),
                                                   base);
        }
        return base;
    }

    void syncEntities(Scene &scene) {
        auto &bi = physics->GetBodyInterface();
        std::unordered_set<std::uint64_t> seenBodies;
        std::unordered_set<std::uint64_t> seenTerrains;
        std::unordered_set<std::uint64_t> seenChars;

        for (const auto &e : scene.entities()) {
            if (!e.active())
                continue;
            const std::uint64_t uuid = e.id();
            WorldTransform wt = scene.worldTransform(e, false);
            const auto &tr = e.transform();
            Quat wq = tr.orientation ? *tr.orientation : eulerToQuat(tr.rotation);
            Vec3 scl = e.transform().scale;

            // 1. ColliderComponent / RigidBodyComponent
            const auto *col = e.tryGet<ColliderComponent>();
            auto *rb = const_cast<Entity &>(e).tryGet<RigidBodyComponent>();
            if (col || rb) {
                seenBodies.insert(uuid);
                ColliderComponent defCol{};
                const ColliderComponent &c = col ? *col : defCol;

                bool isStatic = false;
                if (!rb)
                    isStatic = true;
                else if (rb->motion == MotionType::Static || rb->inverseMass <= 1e-9)
                    isStatic = true;
                if (c.isTrigger && !rb)
                    isStatic = true;

                auto it = bodies.find(uuid);
                bool recreate = (it == bodies.end());
                if (!recreate) {
                    const BodyEntry &be = it->second;
                    if (be.shape != c.shape || length(be.half - c.half) > 1e-4f ||
                        length(be.offset - c.offset) > 1e-4f ||
                        std::abs(be.radius - c.radius) > 1e-4 ||
                        std::abs(be.segment - c.segment) > 1e-4 ||
                        length(be.scale - scl) > 1e-4f || be.isTrigger != c.isTrigger ||
                        be.isStatic != isStatic) {
                        recreate = true;
                    }
                }

                if (recreate) {
                    if (it != bodies.end() && !it->second.id.IsInvalid()) {
                        contactListener.removeBodyInfo(it->second.id);
                        bodyLayers.erase(it->second.id.GetIndexAndSequenceNumber());
                        bi.RemoveBody(it->second.id);
                        bi.DestroyBody(it->second.id);
                    }
                    JPH::ShapeRefC shape = buildColliderShape(e, c, scl);
                    JPH::EMotionType jMotion = JPH::EMotionType::Static;
                    JPH::ObjectLayer jLayer = Layers::NON_MOVING;
                    if (!isStatic && rb) {
                        jMotion = (rb->motion == MotionType::Kinematic)
                                      ? JPH::EMotionType::Kinematic
                                      : JPH::EMotionType::Dynamic;
                        jLayer = c.isTrigger ? Layers::TRIGGER : Layers::MOVING;
                    } else if (c.isTrigger) {
                        jLayer = Layers::TRIGGER;
                    }

                    JPH::BodyCreationSettings bcs(shape, toJphR(wt.position), toJph(wq), jMotion,
                                                  jLayer);
                    bcs.mIsSensor = c.isTrigger;
                    bcs.mCollideKinematicVsNonDynamic = (jMotion == JPH::EMotionType::Kinematic);
                    bcs.mUserData = uuid;
                    if (rb) {
                        bcs.mFriction = float(rb->friction);
                        bcs.mRestitution = float(rb->restitution);
                        bcs.mGravityFactor = float(rb->gravity);
                        bcs.mLinearDamping = rb->linearDamping;
                        bcs.mAngularDamping = rb->angularDamping;
                        if (rb->mass > 0.0f && jMotion == JPH::EMotionType::Dynamic) {
                            bcs.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
                            bcs.mMassPropertiesOverride.mMass = rb->mass;
                        }
                        JPH::EAllowedDOFs dofs = JPH::EAllowedDOFs::All;
                        if (rb->lockRotationX) dofs &= ~JPH::EAllowedDOFs::RotationX;
                        if (rb->lockRotationY) dofs &= ~JPH::EAllowedDOFs::RotationY;
                        if (rb->lockRotationZ) dofs &= ~JPH::EAllowedDOFs::RotationZ;
                        bcs.mAllowedDOFs = dofs;
                    }

                    JPH::BodyID bid = bi.CreateAndAddBody(
                        bcs, jMotion == JPH::EMotionType::Static ? JPH::EActivation::DontActivate
                                                                 : JPH::EActivation::Activate);
                    if (rb && jMotion == JPH::EMotionType::Dynamic)
                        bi.SetLinearVelocity(bid, toJph(rb->velocity));

                    BodyEntry entry;
                    entry.id = bid;
                    entry.shape = c.shape;
                    entry.half = c.half;
                    entry.offset = c.offset;
                    entry.radius = c.radius;
                    entry.segment = c.segment;
                    entry.scale = scl;
                    entry.lastJoltPos = wt.position;
                    entry.isTrigger = c.isTrigger;
                    entry.isStatic = isStatic;
                    entry.layer = c.layer;
                    bodies[uuid] = entry;
                    bodyLayers[bid.GetIndexAndSequenceNumber()] = c.layer;
                    contactListener.setBodyInfo(bid, uuid, c.isTrigger, c.layer, c.mask);
                    if (rb)
                        rb->joltBodyId = bid.GetIndexAndSequenceNumber();
                } else {
                    BodyEntry &be = it->second;
                    bodyLayers[be.id.GetIndexAndSequenceNumber()] = c.layer;
                    be.layer = c.layer;
                    contactListener.setBodyInfo(be.id, uuid, c.isTrigger, c.layer, c.mask);
                    if (isStatic || (rb && rb->motion == MotionType::Kinematic)) {
                        bi.SetPositionAndRotation(be.id, toJphR(wt.position), toJph(wq),
                                                  JPH::EActivation::DontActivate);
                        be.lastJoltPos = wt.position;
                    } else if (length(wt.position - be.lastJoltPos) > 1e-4f) {
                        bi.SetPositionAndRotation(be.id, toJphR(wt.position), toJph(wq),
                                                  JPH::EActivation::Activate);
                        be.lastJoltPos = wt.position;
                    }
                }
            }

            // 2. TerrainComponent (1:1 HeightFieldShape with ZERO resampling!)
            auto *tc = const_cast<Entity &>(e).tryGet<TerrainComponent>();
            if (tc && tc->asset && tc->asset->valid()) {
                auto &ta = *tc->asset;
                seenTerrains.insert(uuid);
                auto it = terrains.find(uuid);
                if (it == terrains.end() || it->second.layoutVersion != ta.layoutVersion) {
                    if (it != terrains.end() && !it->second.id.IsInvalid()) {
                        contactListener.removeBodyInfo(it->second.id);
                        bodyLayers.erase(it->second.id.GetIndexAndSequenceNumber());
                        bi.RemoveBody(it->second.id);
                        bi.DestroyBody(it->second.id);
                    }

                    JPH::HeightFieldShapeSettings hfSettings(
                        ta.heights.data(),
                        JPH::Vec3(-ta.halfWidth(), 0.0f, -ta.halfDepth()),
                        JPH::Vec3(ta.cellSize, 1.0f, ta.cellSize),
                        JPH::uint32(ta.width));
                    hfSettings.mBlockSize = 2;
                    hfSettings.mMinHeightValue = -500.0f;
                    hfSettings.mMaxHeightValue = 500.0f;

                    auto shapeRes = hfSettings.Create();
                    if (shapeRes.IsValid()) {
                        JPH::Ref<JPH::HeightFieldShape> hfShape =
                            static_cast<JPH::HeightFieldShape *>(shapeRes.Get().GetPtr());
                        JPH::BodyCreationSettings bcs(hfShape, toJphR(wt.position), toJph(wq),
                                                      JPH::EMotionType::Static, Layers::NON_MOVING);
                        bcs.mUserData = uuid;
                        JPH::BodyID bid = bi.CreateAndAddBody(bcs, JPH::EActivation::DontActivate);

                        TerrainEntry te;
                        te.id = bid;
                        te.shape = hfShape;
                        te.layoutVersion = ta.layoutVersion;
                        te.position = wt.position;
                        te.rotation = wq;
                        terrains[uuid] = te;
                        bodyLayers[bid.GetIndexAndSequenceNumber()] = PhysicsLayer::World;
                        contactListener.setBodyInfo(bid, uuid, false);
                        ta.clearPhysicsDirtyRect();
                    }
                } else {
                    TerrainEntry &te = it->second;
                    if (length(te.position - wt.position) > 1e-4f) {
                        te.position = wt.position;
                        bi.SetPositionAndRotation(te.id, toJphR(wt.position), toJph(wq),
                                                  JPH::EActivation::DontActivate);
                    }
                    if (ta.physicsDirtyRect.dirty && te.shape) {
                        const int bs = int(te.shape->GetBlockSize());
                        const int sc = int(te.shape->GetSampleCount());
                        int sx = (ta.physicsDirtyRect.minX / bs) * bs;
                        int sz = (ta.physicsDirtyRect.minZ / bs) * bs;
                        int ex = ((ta.physicsDirtyRect.maxX + bs) / bs) * bs;
                        int ez = ((ta.physicsDirtyRect.maxZ + bs) / bs) * bs;
                        sx = std::clamp(sx, 0, sc - bs);
                        sz = std::clamp(sz, 0, sc - bs);
                        ex = std::clamp(ex, sx + bs, sc);
                        ez = std::clamp(ez, sz + bs, sc);
                        int w = ex - sx;
                        int h = ez - sz;
                        if (w >= bs && h >= bs) {
                            te.shape->SetHeights(JPH::uint(sx), JPH::uint(sz), JPH::uint(w),
                                                 JPH::uint(h),
                                                 &ta.heights[std::size_t(sz) * std::size_t(sc) +
                                                             std::size_t(sx)],
                                                 sc, *tempAlloc);
                            bi.NotifyShapeChanged(te.id, JPH::Vec3::sZero(), false,
                                                  JPH::EActivation::DontActivate);
                        }
                        ta.clearPhysicsDirtyRect();
                    }
                }
            }

            // 3. CharacterControllerComponent
            const auto *cc = e.tryGet<CharacterControllerComponent>();
            if (cc) {
                seenChars.insert(uuid);
                auto it = characters.find(uuid);
                if (it == characters.end() || std::abs(it->second.radius - cc->radius) > 1e-3f ||
                    std::abs(it->second.height - cc->height) > 1e-3f) {
                    float halfCyl = std::max(0.05f, cc->height * 0.5f - cc->radius);
                    JPH::Ref<JPH::Shape> cap = new JPH::CapsuleShape(halfCyl, cc->radius);
                    JPH::Ref<JPH::Shape> offsetCap = new JPH::RotatedTranslatedShape(
                        JPH::Vec3(0.0f, halfCyl + cc->radius, 0.0f), JPH::Quat::sIdentity(), cap);

                    JPH::CharacterVirtualSettings cvs;
                    cvs.mShape = offsetCap;
                    cvs.mMaxSlopeAngle = JPH::DegreesToRadians(cc->maxSlopeAngleDeg);
                    cvs.mSupportingVolume =
                        JPH::Plane(JPH::Vec3::sAxisY(), -cc->radius);

                    CharEntry ce;
                    ce.character = new JPH::CharacterVirtual(
                        &cvs, toJphR(wt.position), JPH::Quat::sIdentity(), 0, physics.get());
                    ce.radius = cc->radius;
                    ce.height = cc->height;
                    ce.maxSlopeDeg = cc->maxSlopeAngleDeg;
                    characters[uuid] = ce;
                }
            }
        }

        for (auto it = bodies.begin(); it != bodies.end();) {
            if (!seenBodies.count(it->first)) {
                if (!it->second.id.IsInvalid()) {
                    contactListener.queueRemoveBodyInfo(it->second.id);
                    bodyLayers.erase(it->second.id.GetIndexAndSequenceNumber());
                    bi.RemoveBody(it->second.id);
                    bi.DestroyBody(it->second.id);
                }
                it = bodies.erase(it);
            } else {
                ++it;
            }
        }
        for (auto it = terrains.begin(); it != terrains.end();) {
            if (!seenTerrains.count(it->first)) {
                if (!it->second.id.IsInvalid()) {
                    contactListener.queueRemoveBodyInfo(it->second.id);
                    bodyLayers.erase(it->second.id.GetIndexAndSequenceNumber());
                    bi.RemoveBody(it->second.id);
                    bi.DestroyBody(it->second.id);
                }
                it = terrains.erase(it);
            } else {
                ++it;
            }
        }
        for (auto it = characters.begin(); it != characters.end();) {
            if (!seenChars.count(it->first))
                it = characters.erase(it);
            else
                ++it;
        }
    }
};

JoltWorld::JoltWorld() : impl_(std::make_unique<Impl>()) {}
JoltWorld::~JoltWorld() = default;

void JoltWorld::setGravity(Vec3 g) {
    if (impl_ && impl_->physics)
        impl_->physics->SetGravity(toJph(g));
}

Vec3 JoltWorld::gravity() const {
    return (impl_ && impl_->physics) ? fromJph(impl_->physics->GetGravity()) : Vec3{0, -18, 0};
}

void JoltWorld::clear() {
    if (impl_)
        impl_->clearAll();
}

void JoltWorld::syncBodies(Scene &scene) {
    if (impl_)
        impl_->syncEntities(scene);
}

void JoltWorld::step(double fixedDt, Scene &scene) {
    if (!impl_ || !impl_->physics || fixedDt <= 0.0)
        return;

    impl_->syncEntities(scene);

    const float dt = float(fixedDt);
    const JPH::Vec3 grav = impl_->physics->GetGravity();

    // Update virtual characters before PhysicsSystem::Update
    for (auto &[uuid, ce] : impl_->characters) {
        Entity e = scene.find(uuid);
        auto *cc = e ? e.tryGet<CharacterControllerComponent>() : nullptr;
        if (!cc || !ce.character)
            continue;

        bool onGround = ce.character->GetGroundState() ==
                        JPH::CharacterVirtual::EGroundState::OnGround;
        Vec3 curVel = cc->velocity;
        curVel.x = cc->wishVelocity.x;
        curVel.z = cc->wishVelocity.z;
        if (onGround) {
            if (curVel.y < 0.0f)
                curVel.y = 0.0f;
            if (cc->jumpRequested) {
                curVel.y = cc->jumpSpeed;
                cc->jumpRequested = false;
            }
        } else {
            curVel.y += grav.GetY() * cc->gravityScale * dt;
            cc->jumpRequested = false;
        }
        ce.character->SetLinearVelocity(toJph(curVel));

        JPH::CharacterVirtual::ExtendedUpdateSettings updSettings;
        updSettings.mWalkStairsStepUp = JPH::Vec3(0.0f, cc->stepUpHeight, 0.0f);
        ce.character->ExtendedUpdate(
            dt, grav * cc->gravityScale, updSettings,
            impl_->physics->GetDefaultBroadPhaseLayerFilter(Layers::MOVING),
            impl_->physics->GetDefaultLayerFilter(Layers::MOVING), {}, {}, *impl_->tempAlloc);

        e.transform().position = fromJphR(ce.character->GetPosition());
        cc->velocity = fromJph(ce.character->GetLinearVelocity());
        cc->grounded =
            ce.character->GetGroundState() == JPH::CharacterVirtual::EGroundState::OnGround;
    }

    impl_->physics->Update(dt, 1, impl_->tempAlloc.get(), impl_->jobSystem.get());
    impl_->contactListener.flushRemovedBodyInfo();

    // Write back dynamic body transforms
    const auto &bi = impl_->physics->GetBodyInterface();
    for (auto &[uuid, be] : impl_->bodies) {
        if (be.isStatic)
            continue;
        Entity e = scene.find(uuid);
        auto *rb = e ? e.tryGet<RigidBodyComponent>() : nullptr;
        if (!rb || rb->motion != MotionType::Dynamic)
            continue;

        JPH::RVec3 pos;
        JPH::Quat rot;
        bi.GetPositionAndRotation(be.id, pos, rot);
        e.transform().position = fromJphR(pos);
        be.lastJoltPos = e.transform().position;
        Quat q = fromJph(rot);
        e.transform().orientation = q;
        e.transform().rotation = quatToEuler(q);
        rb->velocity = fromJph(bi.GetLinearVelocity(be.id));
        rb->grounded = false;
    }

    // Drain thread-safe contact/trigger events on main thread -> ground state + Behavior callbacks
    auto evs = impl_->contactListener.drainEvents();
    auto updateGrounded = [&](std::uint64_t id, const Vec3 &n) {
        if (n.y <= 0.5)
            return;
        Entity e = scene.find(id);
        if (auto *rb = e ? e.tryGet<RigidBodyComponent>() : nullptr)
            rb->grounded = true;
    };
    for (const auto &ev : evs) {
        if (!ev.isTrigger &&
            (ev.kind == RawContactEvent::Kind::Enter || ev.kind == RawContactEvent::Kind::Stay)) {
            updateGrounded(ev.uuidA, ev.normalOnA);
            updateGrounded(ev.uuidB, -ev.normalOnA);
        }
    }
    auto dispatchPair = [&](std::uint64_t selfId, std::uint64_t otherId,
                            RawContactEvent::Kind kind, bool isTrigger) {
        Entity self = scene.find(selfId);
        Entity other = scene.find(otherId);
        if (!self)
            return;
        if (kind != RawContactEvent::Kind::Exit && !other)
            return;
        Entity *otherPtr = other ? &other : nullptr;
        for (std::size_t i = 0;; ++i) {
            Entity curSelf = scene.find(selfId);
            auto *bc = curSelf ? curSelf.tryGet<BehaviorComponent>() : nullptr;
            if (!bc || i >= bc->instances.size())
                break;
            Behavior *beh = bc->instances[i].get();
            if (!beh)
                continue;
            if (isTrigger) {
                if (kind == RawContactEvent::Kind::Enter) beh->onTriggerEnter(otherPtr);
                else if (kind == RawContactEvent::Kind::Stay) beh->onTriggerStay(otherPtr);
                else beh->onTriggerExit(otherPtr);
            } else {
                if (kind == RawContactEvent::Kind::Enter) beh->onCollisionEnter(otherPtr);
                else if (kind == RawContactEvent::Kind::Stay) beh->onCollisionStay(otherPtr);
                else beh->onCollisionExit(otherPtr);
            }
        }
    };
    for (const auto &ev : evs) {
        dispatchPair(ev.uuidA, ev.uuidB, ev.kind, ev.isTrigger);
        dispatchPair(ev.uuidB, ev.uuidA, ev.kind, ev.isTrigger);
    }
}

std::optional<RayHit> JoltWorld::raycast(const Scene &scene, const Ray &ray, double maxDistance,
                                         std::uint32_t layerMask,
                                         std::uint64_t ignoreEntity) const {
    if (!impl_ || !impl_->physics || maxDistance <= 0.0)
        return std::nullopt;
    const_cast<JoltWorld *>(this)->syncBodies(const_cast<Scene &>(scene));

    Vec3 dir = unit(ray.direction, {0, -1, 0});
    JPH::RRayCast jRay(toJphR(ray.origin), toJph(dir * float(maxDistance)));
    JPH::RayCastResult hit;
    SosQueryBodyFilter bFilter(ignoreEntity, layerMask, impl_->bodyLayers);

    if (!impl_->physics->GetNarrowPhaseQuery().CastRay(jRay, hit, {}, {}, bFilter))
        return std::nullopt;

    JPH::BodyLockRead lock(impl_->physics->GetBodyLockInterface(), hit.mBodyID);
    Vec3 hitNormal{0, 1, 0};
    std::uint64_t uuid = 0;
    if (lock.Succeeded()) {
        const JPH::Body &b = lock.GetBody();
        uuid = b.GetUserData();
        hitNormal = fromJph(b.GetWorldSpaceSurfaceNormal(hit.mSubShapeID2,
                                                         jRay.GetPointOnRay(hit.mFraction)));
    }
    double dist = double(hit.mFraction) * maxDistance;
    return RayHit{uuid, ray.origin + dir * float(dist), hitNormal, dist};
}

std::optional<SweepHit> JoltWorld::sphereCast(const Scene &scene, const Ray &ray, double radius,
                                              double maxDistance, std::uint32_t layerMask,
                                              std::uint64_t ignoreEntity) const {
    if (!impl_ || !impl_->physics || maxDistance <= 0.0 || radius <= 0.0)
        return std::nullopt;
    const_cast<JoltWorld *>(this)->syncBodies(const_cast<Scene &>(scene));

    Vec3 dir = unit(ray.direction, {0, -1, 0});
    JPH::SphereShape sphere{float(radius)};
    JPH::RShapeCast shapeCast = JPH::RShapeCast::sFromWorldTransform(
        &sphere, JPH::Vec3::sReplicate(1.0f), JPH::RMat44::sTranslation(toJphR(ray.origin)),
        toJph(dir * float(maxDistance)));

    JPH::ClosestHitCollisionCollector<JPH::CastShapeCollector> collector;
    SosQueryBodyFilter bFilter(ignoreEntity, layerMask, impl_->bodyLayers);
    JPH::ShapeCastSettings settings;
    impl_->physics->GetNarrowPhaseQuery().CastShape(shapeCast, settings, JPH::RVec3::sZero(),
                                                    collector, {}, {}, bFilter);
    if (!collector.HadHit())
        return std::nullopt;

    const auto &res = collector.mHit;
    std::uint64_t uuid = 0;
    {
        JPH::BodyLockRead lock(impl_->physics->GetBodyLockInterface(), res.mBodyID2);
        if (lock.Succeeded())
            uuid = lock.GetBody().GetUserData();
    }
    double dist = double(res.mFraction) * maxDistance;
    Vec3 n = unit(-fromJph(res.mPenetrationAxis), {0, 1, 0});
    return SweepHit{uuid, fromJph(res.mContactPointOn2), n, dist, res.mFraction <= 1e-6f};
}

std::optional<SweepHit> JoltWorld::capsuleCast(const Scene &scene, const Ray &ray, double radius,
                                               double halfSegment, double maxDistance,
                                               std::uint32_t layerMask,
                                               std::uint64_t ignoreEntity) const {
    if (!impl_ || !impl_->physics || maxDistance <= 0.0 || radius <= 0.0)
        return std::nullopt;
    const_cast<JoltWorld *>(this)->syncBodies(const_cast<Scene &>(scene));

    Vec3 dir = unit(ray.direction, {0, -1, 0});
    JPH::CapsuleShape cap(std::max(0.01f, float(halfSegment)), float(radius));
    JPH::RShapeCast shapeCast = JPH::RShapeCast::sFromWorldTransform(
        &cap, JPH::Vec3::sReplicate(1.0f), JPH::RMat44::sTranslation(toJphR(ray.origin)),
        toJph(dir * float(maxDistance)));

    JPH::ClosestHitCollisionCollector<JPH::CastShapeCollector> collector;
    SosQueryBodyFilter bFilter(ignoreEntity, layerMask, impl_->bodyLayers);
    JPH::ShapeCastSettings settings;
    impl_->physics->GetNarrowPhaseQuery().CastShape(shapeCast, settings, JPH::RVec3::sZero(),
                                                    collector, {}, {}, bFilter);
    if (!collector.HadHit())
        return std::nullopt;

    const auto &res = collector.mHit;
    std::uint64_t uuid = 0;
    {
        JPH::BodyLockRead lock(impl_->physics->GetBodyLockInterface(), res.mBodyID2);
        if (lock.Succeeded())
            uuid = lock.GetBody().GetUserData();
    }
    double dist = double(res.mFraction) * maxDistance;
    Vec3 n = unit(-fromJph(res.mPenetrationAxis), {0, 1, 0});
    return SweepHit{uuid, fromJph(res.mContactPointOn2), n, dist, res.mFraction <= 1e-6f};
}

std::vector<std::uint64_t> JoltWorld::overlapSphere(const Scene &scene, Vec3 center,
                                                    double radius, std::uint32_t layerMask,
                                                    std::uint64_t ignoreEntity) const {
    std::vector<std::uint64_t> out;
    if (!impl_ || !impl_->physics || radius <= 0.0)
        return out;
    const_cast<JoltWorld *>(this)->syncBodies(const_cast<Scene &>(scene));

    JPH::SphereShape sphere{float(radius)};
    JPH::AllHitCollisionCollector<JPH::CollideShapeCollector> collector;
    SosQueryBodyFilter bFilter(ignoreEntity, layerMask, impl_->bodyLayers);
    JPH::CollideShapeSettings settings;
    impl_->physics->GetNarrowPhaseQuery().CollideShape(
        &sphere, JPH::Vec3::sReplicate(1.0f), JPH::RMat44::sTranslation(toJphR(center)), settings,
        JPH::RVec3::sZero(), collector, {}, {}, bFilter);
    for (const auto &h : collector.mHits) {
        JPH::BodyLockRead lock(impl_->physics->GetBodyLockInterface(), h.mBodyID2);
        if (lock.Succeeded() && lock.GetBody().GetUserData() != 0)
            out.push_back(lock.GetBody().GetUserData());
    }
    return out;
}

std::vector<std::uint64_t> JoltWorld::overlapBox(const Scene &scene, Vec3 center,
                                                 Vec3 halfExtents, std::uint32_t layerMask,
                                                 std::uint64_t ignoreEntity) const {
    std::vector<std::uint64_t> out;
    if (!impl_ || !impl_->physics)
        return out;
    const_cast<JoltWorld *>(this)->syncBodies(const_cast<Scene &>(scene));

    JPH::BoxShape box(toJph(halfExtents));
    JPH::AllHitCollisionCollector<JPH::CollideShapeCollector> collector;
    SosQueryBodyFilter bFilter(ignoreEntity, layerMask, impl_->bodyLayers);
    JPH::CollideShapeSettings settings;
    impl_->physics->GetNarrowPhaseQuery().CollideShape(
        &box, JPH::Vec3::sReplicate(1.0f), JPH::RMat44::sTranslation(toJphR(center)), settings,
        JPH::RVec3::sZero(), collector, {}, {}, bFilter);
    for (const auto &h : collector.mHits) {
        JPH::BodyLockRead lock(impl_->physics->GetBodyLockInterface(), h.mBodyID2);
        if (lock.Succeeded() && lock.GetBody().GetUserData() != 0)
            out.push_back(lock.GetBody().GetUserData());
    }
    return out;
}

void JoltWorld::drawDebug(DebugDraw &dbg, Vec3 cameraPos) const {
    if (!impl_ || !impl_->physics)
        return;
    JoltDebugDraw jdd(dbg);
    jdd.SetCameraPos(toJphR(cameraPos));
    JPH::BodyManager::DrawSettings settings;
    settings.mDrawShape = true;
    settings.mDrawShapeWireframe = true;
    impl_->physics->DrawBodies(settings, &jdd);
}

} // namespace sos
