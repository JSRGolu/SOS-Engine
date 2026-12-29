#include "physics/JoltWorld.hpp"
#include "assets/ModelLoader.hpp"
#include "core/Log.hpp"
#include "core/Profile.hpp"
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
#include <Jolt/Physics/Body/BodyLock.h>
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
#include <limits>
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

Vec3 extractWorldScale(const WorldTransform &wt) {
    return {length(wt.col0), length(wt.col1), length(wt.col2)};
}

Quat extractWorldRotation(const WorldTransform &wt) {
    const float sx = length(wt.col0);
    const float sy = length(wt.col1);
    const float sz = length(wt.col2);
    if (!std::isfinite(sx) || !std::isfinite(sy) || !std::isfinite(sz) || sx < 1e-6f ||
        sy < 1e-6f || sz < 1e-6f) {
        return Quat{1.f, 0.f, 0.f, 0.f};
    }
    Vec3 c0 = wt.col0 / sx;
    Vec3 c1 = wt.col1 / sy;
    c1 = c1 - c0 * dot(c0, c1);
    const float l1 = length(c1);
    if (!std::isfinite(l1) || l1 < 1e-6f)
        return Quat{1.f, 0.f, 0.f, 0.f};
    c1 = c1 / l1;
    Vec3 c2 = cross(c0, c1);
    const float l2 = length(c2);
    if (!std::isfinite(l2) || l2 < 1e-6f)
        return Quat{1.f, 0.f, 0.f, 0.f};
    c2 = c2 / l2;

    const glm::mat3 rotMat(c0, c1, c2);
    const Quat q = glm::quat_cast(rotMat);
    const float lenSq = q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z;
    if (!std::isfinite(lenSq) || lenSq < 1e-12f)
        return Quat{1.f, 0.f, 0.f, 0.f};
    return glm::normalize(q);
}

bool quatsDiffer(const Quat &a, const Quat &b) {
    const Quat na = glm::normalize(a);
    const Quat nb = glm::normalize(b);
    return std::abs(glm::dot(na, nb)) < 0.99999f;
}

std::uint64_t makeBodyPairKey(JPH::BodyID b1, JPH::BodyID b2) {
    std::uint32_t a = b1.GetIndexAndSequenceNumber();
    std::uint32_t b = b2.GetIndexAndSequenceNumber();
    if (a > b)
        std::swap(a, b);
    return (std::uint64_t(a) << 32u) | std::uint64_t(b);
}

struct UuidPair {
    std::uint64_t a = 0;
    std::uint64_t b = 0;
    bool isTrigger = false;
    bool operator==(const UuidPair &o) const = default;
};

struct UuidPairHash {
    std::size_t operator()(const UuidPair &p) const noexcept {
        std::size_t h1 = std::hash<std::uint64_t>{}(p.a);
        std::size_t h2 = std::hash<std::uint64_t>{}(p.b);
        std::size_t h3 = std::hash<bool>{}(p.isTrigger);
        return h1 ^ (h2 * 0x9e3779b97f4a7c15ULL + 0x9e3779b9ULL + (h1 << 6) + (h1 >> 2)) ^
               (h3 << 1);
    }
};

struct RawContactEvent {
    enum class Kind { Enter, Stay, Exit };
    Kind kind;
    bool isTrigger;
    std::uint64_t uuidA;
    std::uint64_t uuidB;
    Vec3 normalOnA{0.0, 1.0, 0.0};
    Vec3 point{0.0, 0.0, 0.0};
    float impulse = 0.0f;
};

class SosContactListener final : public JPH::ContactListener {
  public:
    struct BodyMeta {
        std::uint64_t uuid = 0;
        bool isTrigger = false;
        bool isCharInnerBody = false;
        std::uint32_t layer = PhysicsLayer::Default;
        std::uint32_t mask = PhysicsLayer::All;
    };

  private:
    mutable std::mutex mtx_;
    std::vector<RawContactEvent> events_;
    std::unordered_map<std::uint32_t, BodyMeta> bodyInfo_;
    std::unordered_map<std::uint64_t, int> pairSubshapeCounts_;
    std::vector<std::uint32_t> pendingRemovals_;

    void erasePairCountsForBodyLocked(std::uint32_t bodyIdxSeq) {
        for (auto it = pairSubshapeCounts_.begin(); it != pairSubshapeCounts_.end();) {
            const std::uint32_t hi = std::uint32_t(it->first >> 32u);
            const std::uint32_t lo = std::uint32_t(it->first & 0xFFFFFFFFu);
            if (hi == bodyIdxSeq || lo == bodyIdxSeq)
                it = pairSubshapeCounts_.erase(it);
            else
                ++it;
        }
    }

  public:
    void setBodyInfo(JPH::BodyID id, std::uint64_t uuid, bool isTrigger,
                     std::uint32_t layer = PhysicsLayer::Default,
                     std::uint32_t mask = PhysicsLayer::All, bool isCharInnerBody = false) {
        std::lock_guard<std::mutex> lock(mtx_);
        bodyInfo_[id.GetIndexAndSequenceNumber()] = {uuid, isTrigger, isCharInnerBody, layer, mask};
    }
    bool getBodyInfo(JPH::BodyID id, BodyMeta &out) const {
        std::lock_guard<std::mutex> lock(mtx_);
        auto it = bodyInfo_.find(id.GetIndexAndSequenceNumber());
        if (it == bodyInfo_.end())
            return false;
        out = it->second;
        return true;
    }
    void removeBodyInfo(JPH::BodyID id) {
        std::lock_guard<std::mutex> lock(mtx_);
        const std::uint32_t key = id.GetIndexAndSequenceNumber();
        bodyInfo_.erase(key);
        erasePairCountsForBodyLocked(key);
    }
    void queueRemoveBodyInfo(JPH::BodyID id) {
        std::lock_guard<std::mutex> lock(mtx_);
        pendingRemovals_.push_back(id.GetIndexAndSequenceNumber());
    }
    void flushRemovedBodyInfo() {
        std::lock_guard<std::mutex> lock(mtx_);
        for (std::uint32_t key : pendingRemovals_) {
            bodyInfo_.erase(key);
            erasePairCountsForBodyLocked(key);
        }
        pendingRemovals_.clear();
    }
    void clearBodyInfo() {
        std::lock_guard<std::mutex> lock(mtx_);
        bodyInfo_.clear();
        pairSubshapeCounts_.clear();
        pendingRemovals_.clear();
        events_.clear();
    }

    void OnContactRemoved(const JPH::SubShapeIDPair &inSubShapePair) override {
        std::lock_guard<std::mutex> lock(mtx_);
        const std::uint64_t key =
            makeBodyPairKey(inSubShapePair.GetBody1ID(), inSubShapePair.GetBody2ID());
        auto cntIt = pairSubshapeCounts_.find(key);
        if (cntIt == pairSubshapeCounts_.end())
            return;
        if (--(cntIt->second) > 0)
            return;
        pairSubshapeCounts_.erase(cntIt);

        auto itA = bodyInfo_.find(inSubShapePair.GetBody1ID().GetIndexAndSequenceNumber());
        auto itB = bodyInfo_.find(inSubShapePair.GetBody2ID().GetIndexAndSequenceNumber());
        if (itA != bodyInfo_.end() && itB != bodyInfo_.end()) {
            const bool trig = itA->second.isTrigger || itB->second.isTrigger;
            if (!trig && (itA->second.isCharInnerBody || itB->second.isCharInnerBody))
                return;
            events_.push_back({RawContactEvent::Kind::Exit, trig, itA->second.uuid,
                               itB->second.uuid, Vec3{0.0f, 1.0f, 0.0f}, Vec3{0.0f, 0.0f, 0.0f},
                               0.0f});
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

    static Vec3 manifoldPoint(const JPH::ContactManifold &m, const JPH::Body &b1) {
        if (!m.mRelativeContactPointsOn1.empty())
            return fromJph(m.GetWorldSpaceContactPointOn1(0));
        return fromJph(b1.GetCenterOfMassPosition());
    }

    static float estimateImpactImpulse(const JPH::Body &b1, const JPH::Body &b2,
                                       const JPH::ContactManifold &m) {
        const JPH::Vec3 relVel = b1.GetLinearVelocity() - b2.GetLinearVelocity();
        const float normalSpeed = std::abs(relVel.Dot(m.mWorldSpaceNormal));
        float invMassSum = 0.0f;
        if (!b1.IsStatic() && b1.GetMotionPropertiesUnchecked())
            invMassSum += b1.GetMotionPropertiesUnchecked()->GetInverseMass();
        if (!b2.IsStatic() && b2.GetMotionPropertiesUnchecked())
            invMassSum += b2.GetMotionPropertiesUnchecked()->GetInverseMass();
        const float effMass = invMassSum > 1e-6f ? (1.0f / invMassSum) : 1.0f;
        return normalSpeed * effMass;
    }

    void OnContactAdded(const JPH::Body &inBody1, const JPH::Body &inBody2,
                        const JPH::ContactManifold &inManifold, JPH::ContactSettings &) override {
        std::lock_guard<std::mutex> lock(mtx_);
        auto itA = bodyInfo_.find(inBody1.GetID().GetIndexAndSequenceNumber());
        auto itB = bodyInfo_.find(inBody2.GetID().GetIndexAndSequenceNumber());
        const bool charSolid =
            (itA != bodyInfo_.end() && itA->second.isCharInnerBody) ||
            (itB != bodyInfo_.end() && itB->second.isCharInnerBody);
        const bool trig = inBody1.IsSensor() || inBody2.IsSensor();
        if (!trig && charSolid)
            return;

        const std::uint64_t key = makeBodyPairKey(inBody1.GetID(), inBody2.GetID());
        const int count = ++pairSubshapeCounts_[key];
        const std::uint64_t a = inBody1.GetUserData();
        const std::uint64_t b = inBody2.GetUserData();
        const Vec3 nA = -fromJph(inManifold.mWorldSpaceNormal);
        const Vec3 pt = manifoldPoint(inManifold, inBody1);
        const float imp = estimateImpactImpulse(inBody1, inBody2, inManifold);
        events_.push_back(
            {count == 1 ? RawContactEvent::Kind::Enter : RawContactEvent::Kind::Stay, trig, a, b,
             nA, pt, imp});
    }

    void OnContactPersisted(const JPH::Body &inBody1, const JPH::Body &inBody2,
                            const JPH::ContactManifold &inManifold,
                            JPH::ContactSettings &) override {
        std::lock_guard<std::mutex> lock(mtx_);
        auto itA = bodyInfo_.find(inBody1.GetID().GetIndexAndSequenceNumber());
        auto itB = bodyInfo_.find(inBody2.GetID().GetIndexAndSequenceNumber());
        const bool charSolid =
            (itA != bodyInfo_.end() && itA->second.isCharInnerBody) ||
            (itB != bodyInfo_.end() && itB->second.isCharInnerBody);
        const bool trig = inBody1.IsSensor() || inBody2.IsSensor();
        if (!trig && charSolid)
            return;

        const std::uint64_t a = inBody1.GetUserData();
        const std::uint64_t b = inBody2.GetUserData();
        const Vec3 nA = -fromJph(inManifold.mWorldSpaceNormal);
        const Vec3 pt = manifoldPoint(inManifold, inBody1);
        const float imp = estimateImpactImpulse(inBody1, inBody2, inManifold);
        events_.push_back({RawContactEvent::Kind::Stay, trig, a, b, nA, pt, imp});
    }

    std::vector<RawContactEvent> drainEvents() {
        std::lock_guard<std::mutex> lock(mtx_);
        std::vector<RawContactEvent> out;
        out.swap(events_);
        return out;
    }
};

class SosCharacterContactListener final : public JPH::CharacterContactListener {
    const SosContactListener &bodyLookup_;
    std::mutex mtx_;
    std::unordered_map<UuidPair, Vec3, UuidPairHash> curSolidPairs_;

    void recordSolidPair(std::uint64_t uuidChar, std::uint64_t uuidOther,
                         const Vec3 &normalTowardChar) {
        if (uuidChar == 0 || uuidOther == 0 || uuidChar == uuidOther)
            return;
        UuidPair key{std::min(uuidChar, uuidOther), std::max(uuidChar, uuidOther), false};
        Vec3 nA = (uuidChar < uuidOther) ? normalTowardChar : -normalTowardChar;
        std::lock_guard<std::mutex> lock(mtx_);
        curSolidPairs_[key] = nA;
    }

  public:
    explicit SosCharacterContactListener(const SosContactListener &bodyLookup)
        : bodyLookup_(bodyLookup) {}

    void beginStep() {
        std::lock_guard<std::mutex> lock(mtx_);
        curSolidPairs_.clear();
    }

    std::unordered_map<UuidPair, Vec3, UuidPairHash> takeSolidPairs() {
        std::lock_guard<std::mutex> lock(mtx_);
        std::unordered_map<UuidPair, Vec3, UuidPairHash> out;
        out.swap(curSolidPairs_);
        return out;
    }

    bool OnContactValidate(const JPH::CharacterVirtual *inCharacter,
                           const JPH::BodyID &inBodyID2,
                           const JPH::SubShapeID &) override {
        SosContactListener::BodyMeta charMeta{};
        SosContactListener::BodyMeta otherMeta{};
        if (!bodyLookup_.getBodyInfo(inBodyID2, otherMeta))
            return true;
        // Character-vs-character collision is handled via CharacterVsCharacterCollisionSimple
        if (otherMeta.isCharInnerBody)
            return false;
        if (bodyLookup_.getBodyInfo(inCharacter->GetInnerBodyID(), charMeta)) {
            if ((charMeta.layer & otherMeta.mask) == 0u ||
                (otherMeta.layer & charMeta.mask) == 0u) {
                return false;
            }
        }
        return true;
    }

    bool OnCharacterContactValidate(const JPH::CharacterVirtual *inCharacter,
                                    const JPH::CharacterVirtual *inOtherCharacter,
                                    const JPH::SubShapeID &) override {
        SosContactListener::BodyMeta charMeta{};
        SosContactListener::BodyMeta otherMeta{};
        if (bodyLookup_.getBodyInfo(inCharacter->GetInnerBodyID(), charMeta) &&
            bodyLookup_.getBodyInfo(inOtherCharacter->GetInnerBodyID(), otherMeta)) {
            if ((charMeta.layer & otherMeta.mask) == 0u ||
                (otherMeta.layer & charMeta.mask) == 0u) {
                return false;
            }
        }
        return true;
    }

    void OnContactAdded(const JPH::CharacterVirtual *inCharacter,
                        const JPH::BodyID &inBodyID2, const JPH::SubShapeID &,
                        JPH::RVec3Arg, JPH::Vec3Arg inContactNormal,
                        JPH::CharacterContactSettings &ioSettings) override {
        SosContactListener::BodyMeta otherMeta{};
        if (!bodyLookup_.getBodyInfo(inBodyID2, otherMeta))
            return;
        if (otherMeta.isTrigger) {
            ioSettings.mCanPushCharacter = false;
            ioSettings.mCanReceiveImpulses = false;
            return;
        }
        recordSolidPair(inCharacter->GetUserData(), otherMeta.uuid, -fromJph(inContactNormal));
    }

    void OnCharacterContactAdded(const JPH::CharacterVirtual *inCharacter,
                                 const JPH::CharacterVirtual *inOtherCharacter,
                                 const JPH::SubShapeID &, JPH::RVec3Arg,
                                 JPH::Vec3Arg inContactNormal,
                                 JPH::CharacterContactSettings &) override {
        recordSolidPair(inCharacter->GetUserData(), inOtherCharacter->GetUserData(),
                        -fromJph(inContactNormal));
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

std::vector<float> buildJoltHeightBuffer(const TerrainAsset &ta, std::uint32_t &outSampleCount,
                                         float &outMinH, float &outMaxH) {
    const int maxDim = std::max(ta.width, ta.height);
    const int N = std::max(4, ((maxDim + 1) / 2) * 2);
    outSampleCount = std::uint32_t(N);
    std::vector<float> buf(std::size_t(N) * std::size_t(N),
                           JPH::HeightFieldShapeConstants::cNoCollisionValue);

    float mn = std::numeric_limits<float>::max();
    float mx = std::numeric_limits<float>::lowest();
    bool anySolid = false;

    for (int z = 0; z < ta.height; ++z) {
        for (int x = 0; x < ta.width; ++x) {
            const float h = ta.heightAt(x, z);
            const bool isCellH =
                (x < ta.width - 1 && z < ta.height - 1) ? ta.isCellHole(x, z) : false;
            const bool isLegacyHole = ta.isHoleSample(x, z);
            if (isCellH || isLegacyHole || !std::isfinite(h)) {
                buf[std::size_t(z) * std::size_t(N) + std::size_t(x)] =
                    JPH::HeightFieldShapeConstants::cNoCollisionValue;
            } else {
                const float clampedH = std::clamp(h, -1e6f, 1e6f);
                buf[std::size_t(z) * std::size_t(N) + std::size_t(x)] = clampedH;
                mn = std::min(mn, clampedH);
                mx = std::max(mx, clampedH);
                anySolid = true;
            }
        }
    }
    if (!anySolid) {
        outMinH = 0.0f;
        outMaxH = 0.0f;
    } else {
        outMinH = mn;
        outMaxH = mx;
    }
    return buf;
}

struct BodyEntry {
    JPH::BodyID id{};
    Shape shape = Shape::Box;
    Vec3 half{0.5f, 0.5f, 0.5f};
    Vec3 offset{0.f, 0.f, 0.f};
    double radius = 0.5;
    double segment = 0.0;
    Vec3 scale{1.f, 1.f, 1.f};
    const void *meshAssetPtr = nullptr;
    std::string gltfPath;
    Vec3 lastJoltPos{};
    Quat lastJoltRot{1.f, 0.f, 0.f, 0.f};
    Vec3 lastJoltVel{};
    Vec3 kinematicTargetPos{};
    Quat kinematicTargetRot{1.f, 0.f, 0.f, 0.f};
    bool hasKinematicTarget = false;
    bool externalKinematicMove = false;
    bool writeBackKinematic = false;
    bool wasKinematicMoving = false;
    float lastMass = 1.0f;
    double lastFriction = 0.55;
    double lastRestitution = 0.0;
    double lastGravity = 1.0;
    float lastLinearDamping = 0.05f;
    float lastAngularDamping = 0.05f;
    MotionType lastMotion = MotionType::Dynamic;
    bool lockRotX = false;
    bool lockRotY = false;
    bool lockRotZ = false;
    bool isTrigger = false;
    bool isStatic = false;
    bool skipNextVelSync = false;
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
    JPH::BodyID innerBodyId{};
    float radius = 0.4f;
    float height = 1.8f;
    float maxSlopeDeg = 45.0f;
    Vec3 lastJoltPos{};
};

} // namespace

struct JoltWorld::Impl {
    BPLayerInterfaceImpl bpInterface;
    ObjectVsBroadPhaseLayerFilterImpl objVsBpFilter;
    ObjectLayerPairFilterImpl objPairFilter;
    SosContactListener contactListener;
    SosCharacterContactListener charContactListener;
    JPH::CharacterVsCharacterCollisionSimple charVsCharCollision;

    std::unique_ptr<JPH::TempAllocatorImpl> tempAlloc;
    std::unique_ptr<JPH::JobSystemThreadPool> jobSystem;
    std::unique_ptr<JPH::PhysicsSystem> physics;

    std::unordered_map<std::uint64_t, BodyEntry> bodies;
    std::unordered_map<std::uint64_t, TerrainEntry> terrains;
    std::unordered_map<std::uint64_t, CharEntry> characters;
    std::unordered_map<std::uint32_t, std::uint32_t> bodyLayers;
    std::unordered_map<UuidPair, Vec3, UuidPairHash> prevCharSolidPairs;

    Impl() : charContactListener(contactListener) {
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
            (void)uuid;
            if (!be.id.IsInvalid()) {
                bi.RemoveBody(be.id);
                bi.DestroyBody(be.id);
            }
        }
        bodies.clear();

        for (auto &[uuid, te] : terrains) {
            (void)uuid;
            if (!te.id.IsInvalid()) {
                bi.RemoveBody(te.id);
                bi.DestroyBody(te.id);
            }
        }
        terrains.clear();

        for (auto &[uuid, ce] : characters) {
            (void)uuid;
            if (ce.character)
                charVsCharCollision.Remove(ce.character);
        }
        characters.clear();
        charVsCharCollision.mCharacters.clear();
        prevCharSolidPairs.clear();
        bodyLayers.clear();
        contactListener.clearBodyInfo();
    }

    bool anyLiveSynced(const Scene &scene) const {
        for (const auto &[uuid, be] : bodies) {
            (void)be;
            if (scene.find(uuid))
                return true;
        }
        for (const auto &[uuid, te] : terrains) {
            (void)te;
            if (scene.find(uuid))
                return true;
        }
        for (const auto &[uuid, ce] : characters) {
            (void)ce;
            if (scene.find(uuid))
                return true;
        }
        return false;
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
        } else if (col.shape == Shape::ConvexHull || col.shape == Shape::Mesh) {
            if (e.has<MeshComponent>()) {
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
            } else if (const auto *gm = e.tryGet<GltfModelComponent>(); gm && !gm->path.empty()) {
                auto geo = ModelLoader::extractGltfGeometry(gm->path);
                if (geo && geo->valid && geo->positions.size() >= 3) {
                    if (col.shape == Shape::ConvexHull) {
                        JPH::Array<JPH::Vec3> pts;
                        pts.reserve(geo->positions.size());
                        for (const auto &v : geo->positions)
                            pts.push_back(JPH::Vec3(v.x * absS.x, v.y * absS.y, v.z * absS.z));
                        JPH::ConvexHullShapeSettings hullSettings(pts);
                        auto res = hullSettings.Create();
                        if (res.IsValid())
                            base = res.Get();
                    } else if (geo->indices.size() >= 3) {
                        JPH::VertexList verts;
                        JPH::IndexedTriangleList tris;
                        verts.reserve(geo->positions.size());
                        tris.reserve(geo->indices.size() / 3);
                        for (const auto &v : geo->positions)
                            verts.push_back(JPH::Float3(v.x * absS.x, v.y * absS.y, v.z * absS.z));
                        for (std::size_t i = 0; i + 2 < geo->indices.size(); i += 3) {
                            const auto i0 = geo->indices[i];
                            const auto i1 = geo->indices[i + 1];
                            const auto i2 = geo->indices[i + 2];
                            if (i0 < verts.size() && i1 < verts.size() && i2 < verts.size())
                                tris.push_back(JPH::IndexedTriangle(i0, i1, i2));
                        }
                        if (!tris.empty()) {
                            JPH::MeshShapeSettings meshSettings(verts, tris);
                            auto res = meshSettings.Create();
                            if (res.IsValid())
                                base = res.Get();
                        }
                    }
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

    void syncEntities(Scene &scene, bool forStep) {
        auto &bi = physics->GetBodyInterface();
        const bool wasEmpty = bodies.empty() && terrains.empty() && characters.empty();
        int createdCount = 0;
        bool terrainRebuilt = false;

        std::unordered_set<std::uint64_t> seenBodies;
        std::unordered_set<std::uint64_t> seenTerrains;
        std::unordered_set<std::uint64_t> seenChars;

        for (const auto &e : scene.entities()) {
            if (!e.active())
                continue;
            const std::uint64_t uuid = e.id();
            const WorldTransform wt = scene.worldTransform(e, false);
            const Quat wq = extractWorldRotation(wt);
            const Vec3 scl = extractWorldScale(wt);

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

                const MotionType desiredMotion =
                    isStatic ? MotionType::Static : (rb ? rb->motion : MotionType::Static);
                const bool lockX = rb && rb->lockRotationX;
                const bool lockY = rb && rb->lockRotationY;
                const bool lockZ = rb && rb->lockRotationZ;
                const auto *mc =
                    (c.shape == Shape::ConvexHull || c.shape == Shape::Mesh) ? e.tryGet<MeshComponent>()
                                                                             : nullptr;
                const void *meshPtr = (mc && mc->asset) ? mc->asset.get() : nullptr;
                const auto *gm =
                    (!meshPtr && (c.shape == Shape::ConvexHull || c.shape == Shape::Mesh))
                        ? e.tryGet<GltfModelComponent>()
                        : nullptr;
                const std::string gltfPath = gm ? gm->path : std::string{};

                auto it = bodies.find(uuid);
                bool recreate = (it == bodies.end());
                if (!recreate) {
                    const BodyEntry &be = it->second;
                    if (be.shape != c.shape || length(be.half - c.half) > 1e-4f ||
                        length(be.offset - c.offset) > 1e-4f ||
                        std::abs(be.radius - c.radius) > 1e-4 ||
                        std::abs(be.segment - c.segment) > 1e-4 ||
                        length(be.scale - scl) > 1e-4f || be.isTrigger != c.isTrigger ||
                        be.isStatic != isStatic || be.lastMotion != desiredMotion ||
                        be.lockRotX != lockX || be.lockRotY != lockY || be.lockRotZ != lockZ ||
                        be.meshAssetPtr != meshPtr || be.gltfPath != gltfPath) {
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
                        if (lockX) dofs &= ~JPH::EAllowedDOFs::RotationX;
                        if (lockY) dofs &= ~JPH::EAllowedDOFs::RotationY;
                        if (lockZ) dofs &= ~JPH::EAllowedDOFs::RotationZ;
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
                    entry.meshAssetPtr = meshPtr;
                    entry.gltfPath = gltfPath;
                    entry.lastJoltPos = wt.position;
                    entry.lastJoltRot = wq;
                    entry.lastJoltVel =
                        (rb && jMotion == JPH::EMotionType::Dynamic) ? rb->velocity : Vec3{};
                    entry.kinematicTargetPos = wt.position;
                    entry.kinematicTargetRot = wq;
                    entry.lastMass = rb ? rb->mass : 1.0f;
                    entry.lastFriction = rb ? rb->friction : 0.55;
                    entry.lastRestitution = rb ? rb->restitution : 0.0;
                    entry.lastGravity = rb ? rb->gravity : 1.0;
                    entry.lastLinearDamping = rb ? rb->linearDamping : 0.05f;
                    entry.lastAngularDamping = rb ? rb->angularDamping : 0.05f;
                    entry.lastMotion = desiredMotion;
                    entry.lockRotX = lockX;
                    entry.lockRotY = lockY;
                    entry.lockRotZ = lockZ;
                    entry.isTrigger = c.isTrigger;
                    entry.isStatic = isStatic;
                    entry.layer = c.layer;
                    bodies[uuid] = entry;
                    bodyLayers[bid.GetIndexAndSequenceNumber()] = c.layer;
                    contactListener.setBodyInfo(bid, uuid, c.isTrigger, c.layer, c.mask, false);
                    if (rb)
                        rb->joltBodyId = bid.GetIndexAndSequenceNumber();
                    ++createdCount;
                } else {
                    BodyEntry &be = it->second;
                    bodyLayers[be.id.GetIndexAndSequenceNumber()] = c.layer;
                    be.layer = c.layer;
                    contactListener.setBodyInfo(be.id, uuid, c.isTrigger, c.layer, c.mask, false);
                    if (rb)
                        rb->joltBodyId = be.id.GetIndexAndSequenceNumber();

                    const bool xformChanged =
                        length(wt.position - be.lastJoltPos) > 1e-4f ||
                        quatsDiffer(wq, be.lastJoltRot);

                    if (isStatic) {
                        if (xformChanged) {
                            bi.SetPositionAndRotation(be.id, toJphR(wt.position), toJph(wq),
                                                      JPH::EActivation::DontActivate);
                            be.lastJoltPos = wt.position;
                            be.lastJoltRot = wq;
                        }
                    } else if (rb && rb->motion == MotionType::Kinematic) {
                        if (forStep) {
                            if (xformChanged) {
                                if (length(wt.position - be.lastJoltPos) > 2.0f) {
                                    bi.SetPositionAndRotation(be.id, toJphR(wt.position),
                                                              toJph(wq), JPH::EActivation::Activate);
                                    bi.SetLinearAndAngularVelocity(be.id, JPH::Vec3::sZero(),
                                                                   JPH::Vec3::sZero());
                                    be.lastJoltPos = wt.position;
                                    be.lastJoltRot = wq;
                                    be.hasKinematicTarget = false;
                                    be.wasKinematicMoving = false;
                                } else {
                                    be.kinematicTargetPos = wt.position;
                                    be.kinematicTargetRot = wq;
                                    be.hasKinematicTarget = true;
                                }
                            }
                        } else if (xformChanged) {
                            bi.SetPositionAndRotation(be.id, toJphR(wt.position), toJph(wq),
                                                      JPH::EActivation::DontActivate);
                            be.lastJoltPos = wt.position;
                            be.lastJoltRot = wq;
                            be.hasKinematicTarget = false;
                        }
                    } else {
                        if (xformChanged) {
                            bi.SetPositionAndRotation(be.id, toJphR(wt.position), toJph(wq),
                                                      JPH::EActivation::Activate);
                            be.lastJoltPos = wt.position;
                            be.lastJoltRot = wq;
                        }
                        if (rb) {
                            if (be.skipNextVelSync) {
                                be.skipNextVelSync = false;
                            } else if (length(rb->velocity - be.lastJoltVel) > 1e-4f) {
                                bi.SetLinearVelocity(be.id, toJph(rb->velocity));
                                be.lastJoltVel = rb->velocity;
                            }
                            if (std::abs(rb->gravity - be.lastGravity) > 1e-5) {
                                bi.SetGravityFactor(be.id, float(rb->gravity));
                                be.lastGravity = rb->gravity;
                            }
                            const bool massChanged =
                                rb->mass > 0.0f && std::abs(rb->mass - be.lastMass) > 1e-5f;
                            const bool dampChanged =
                                std::abs(rb->linearDamping - be.lastLinearDamping) > 1e-5f ||
                                std::abs(rb->angularDamping - be.lastAngularDamping) > 1e-5f;
                            if (massChanged || dampChanged) {
                                JPH::BodyLockWrite lock(physics->GetBodyLockInterface(), be.id);
                                if (lock.Succeeded()) {
                                    JPH::Body &body = lock.GetBody();
                                    if (JPH::MotionProperties *mp = body.GetMotionProperties()) {
                                        mp->SetLinearDamping(std::max(0.0f, rb->linearDamping));
                                        mp->SetAngularDamping(std::max(0.0f, rb->angularDamping));
                                        if (massChanged && body.GetShape()) {
                                            JPH::MassProperties mprop =
                                                body.GetShape()->GetMassProperties();
                                            mprop.ScaleToMass(rb->mass);
                                            mp->SetMassProperties(mp->GetAllowedDOFs(), mprop);
                                        }
                                    }
                                }
                                be.lastLinearDamping = rb->linearDamping;
                                be.lastAngularDamping = rb->angularDamping;
                                if (massChanged)
                                    be.lastMass = rb->mass;
                            }
                        }
                    }

                    if (rb) {
                        if (std::abs(rb->friction - be.lastFriction) > 1e-5) {
                            bi.SetFriction(be.id, float(rb->friction));
                            be.lastFriction = rb->friction;
                        }
                        if (std::abs(rb->restitution - be.lastRestitution) > 1e-5) {
                            bi.SetRestitution(be.id, float(rb->restitution));
                            be.lastRestitution = rb->restitution;
                        }
                    }
                }
            }

            // 2. TerrainComponent (1:1 HeightFieldShape with non-square/odd padding & hole safety)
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

                    std::uint32_t sampleCount = 4u;
                    float minH = 0.0f;
                    float maxH = 0.0f;
                    std::vector<float> heightBuf =
                        buildJoltHeightBuffer(ta, sampleCount, minH, maxH);

                    JPH::HeightFieldShapeSettings hfSettings(
                        heightBuf.data(),
                        JPH::Vec3(-ta.halfWidth(), 0.0f, -ta.halfDepth()),
                        JPH::Vec3(ta.cellSize, 1.0f, ta.cellSize),
                        sampleCount);
                    hfSettings.mBlockSize = 2;
                    hfSettings.mMinHeightValue = std::min(minH - 50.0f, -500.0f);
                    hfSettings.mMaxHeightValue = std::max(maxH + 50.0f, 500.0f);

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
                        bodyLayers[bid.GetIndexAndSequenceNumber()] = tc->layer;
                        contactListener.setBodyInfo(bid, uuid, false, tc->layer, tc->mask, false);
                        ta.clearPhysicsDirtyRect();
                        terrainRebuilt = true;
                        ++createdCount;
                    }
                } else {
                    TerrainEntry &te = it->second;
                    bodyLayers[te.id.GetIndexAndSequenceNumber()] = tc->layer;
                    contactListener.setBodyInfo(te.id, uuid, false, tc->layer, tc->mask, false);
                    if (length(te.position - wt.position) > 1e-4f ||
                        quatsDiffer(te.rotation, wq)) {
                        te.position = wt.position;
                        te.rotation = wq;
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
                        const int w = ex - sx;
                        const int h = ez - sz;
                        if (w >= bs && h >= bs) {
                            std::vector<float> subBuf(
                                std::size_t(w) * std::size_t(h),
                                JPH::HeightFieldShapeConstants::cNoCollisionValue);
                            for (int rz = 0; rz < h; ++rz) {
                                const int gz = sz + rz;
                                if (gz >= ta.height)
                                    continue;
                                for (int rx = 0; rx < w; ++rx) {
                                    const int gx = sx + rx;
                                    if (gx >= ta.width)
                                        continue;
                                    const bool isCellH =
                                        (gx < ta.width - 1 && gz < ta.height - 1)
                                            ? ta.isCellHole(gx, gz)
                                            : false;
                                    const float hv = ta.heightAt(gx, gz);
                                    subBuf[std::size_t(rz) * std::size_t(w) + std::size_t(rx)] =
                                        (isCellH || ta.isHoleSample(gx, gz) || !std::isfinite(hv))
                                            ? JPH::HeightFieldShapeConstants::cNoCollisionValue
                                            : std::clamp(hv, -1e6f, 1e6f);
                                }
                            }
                            te.shape->SetHeights(JPH::uint(sx), JPH::uint(sz), JPH::uint(w),
                                                 JPH::uint(h), subBuf.data(), w, *tempAlloc);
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
                const bool recreateChar =
                    it == characters.end() ||
                    std::abs(it->second.radius - cc->radius) > 1e-3f ||
                    std::abs(it->second.height - cc->height) > 1e-3f;
                if (recreateChar) {
                    if (it != characters.end()) {
                        if (!it->second.innerBodyId.IsInvalid()) {
                            contactListener.removeBodyInfo(it->second.innerBodyId);
                            bodyLayers.erase(it->second.innerBodyId.GetIndexAndSequenceNumber());
                        }
                        if (it->second.character)
                            charVsCharCollision.Remove(it->second.character);
                    }

                    const float rad = std::max(0.05f, cc->radius);
                    const float halfCyl = std::max(0.05f, cc->height * 0.5f - rad);
                    JPH::Ref<JPH::Shape> cap = new JPH::CapsuleShape(halfCyl, rad);
                    JPH::Ref<JPH::Shape> offsetCap = new JPH::RotatedTranslatedShape(
                        JPH::Vec3(0.0f, halfCyl + rad, 0.0f), JPH::Quat::sIdentity(), cap);

                    JPH::CharacterVirtualSettings cvs;
                    cvs.mShape = offsetCap;
                    cvs.mInnerBodyShape = offsetCap;
                    cvs.mInnerBodyLayer = Layers::MOVING;
                    cvs.mMaxSlopeAngle = JPH::DegreesToRadians(cc->maxSlopeAngleDeg);
                    cvs.mSupportingVolume = JPH::Plane(JPH::Vec3::sAxisY(), -rad);

                    CharEntry ce;
                    ce.character = new JPH::CharacterVirtual(
                        &cvs, toJphR(wt.position), JPH::Quat::sIdentity(), uuid, physics.get());
                    ce.character->SetListener(&charContactListener);
                    ce.character->SetCharacterVsCharacterCollision(&charVsCharCollision);
                    charVsCharCollision.Add(ce.character);

                    const JPH::BodyID innerId = ce.character->GetInnerBodyID();
                    ce.innerBodyId = innerId;
                    if (!innerId.IsInvalid()) {
                        bi.SetUserData(innerId, uuid);
                        bodyLayers[innerId.GetIndexAndSequenceNumber()] = cc->layer;
                        contactListener.setBodyInfo(innerId, uuid, false, cc->layer, cc->mask,
                                                    true);
                    }

                    ce.radius = cc->radius;
                    ce.height = cc->height;
                    ce.maxSlopeDeg = cc->maxSlopeAngleDeg;
                    ce.lastJoltPos = wt.position;
                    characters[uuid] = ce;
                    ++createdCount;
                } else {
                    CharEntry &ce = it->second;
                    if (!ce.innerBodyId.IsInvalid()) {
                        bodyLayers[ce.innerBodyId.GetIndexAndSequenceNumber()] = cc->layer;
                        contactListener.setBodyInfo(ce.innerBodyId, uuid, false, cc->layer,
                                                    cc->mask, true);
                    }
                    if (std::abs(ce.maxSlopeDeg - cc->maxSlopeAngleDeg) > 1e-3f) {
                        ce.character->SetMaxSlopeAngle(JPH::DegreesToRadians(cc->maxSlopeAngleDeg));
                        ce.maxSlopeDeg = cc->maxSlopeAngleDeg;
                    }
                    if (length(wt.position - ce.lastJoltPos) > 1e-4f) {
                        ce.character->SetPosition(toJphR(wt.position));
                        ce.lastJoltPos = wt.position;
                    }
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
            if (!seenChars.count(it->first)) {
                if (!it->second.innerBodyId.IsInvalid()) {
                    contactListener.queueRemoveBodyInfo(it->second.innerBodyId);
                    bodyLayers.erase(it->second.innerBodyId.GetIndexAndSequenceNumber());
                }
                if (it->second.character)
                    charVsCharCollision.Remove(it->second.character);
                it = characters.erase(it);
            } else {
                ++it;
            }
        }

        if (terrainRebuilt ||
            (wasEmpty && (!bodies.empty() || !terrains.empty() || !characters.empty())) ||
            createdCount >= 8) {
            physics->OptimizeBroadPhase();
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
    SOS_PROFILE_SCOPE_N("JoltWorld::syncBodies");
    if (impl_)
        impl_->syncEntities(scene, false);
}

void JoltWorld::setLinearVelocity(std::uint64_t entityId, Vec3 velocity) {
    if (!impl_ || !impl_->physics || entityId == 0)
        return;
    if (auto it = impl_->bodies.find(entityId);
        it != impl_->bodies.end() && !it->second.id.IsInvalid()) {
        impl_->physics->GetBodyInterface().SetLinearVelocity(it->second.id, toJph(velocity));
        it->second.lastJoltVel = velocity;
        it->second.skipNextVelSync = true;
    } else if (auto cit = impl_->characters.find(entityId);
               cit != impl_->characters.end() && cit->second.character) {
        cit->second.character->SetLinearVelocity(toJph(velocity));
    }
}

void JoltWorld::addForce(std::uint64_t entityId, Vec3 force) {
    if (!impl_ || !impl_->physics || entityId == 0)
        return;
    if (auto it = impl_->bodies.find(entityId);
        it != impl_->bodies.end() && !it->second.id.IsInvalid() && !it->second.isStatic) {
        impl_->physics->GetBodyInterface().AddForce(it->second.id, toJph(force),
                                                    JPH::EActivation::Activate);
    }
}

void JoltWorld::addImpulse(std::uint64_t entityId, Vec3 impulse) {
    if (!impl_ || !impl_->physics || entityId == 0)
        return;
    if (auto it = impl_->bodies.find(entityId);
        it != impl_->bodies.end() && !it->second.id.IsInvalid() && !it->second.isStatic) {
        impl_->physics->GetBodyInterface().AddImpulse(it->second.id, toJph(impulse));
    }
}

void JoltWorld::moveKinematic(std::uint64_t entityId, Vec3 targetPos, Quat targetRot, double dt) {
    if (!impl_ || !impl_->physics || entityId == 0 || dt <= 0.0)
        return;
    if (auto it = impl_->bodies.find(entityId);
        it != impl_->bodies.end() && !it->second.id.IsInvalid() && !it->second.isStatic) {
        impl_->physics->GetBodyInterface().MoveKinematic(it->second.id, toJphR(targetPos),
                                                         toJph(targetRot), float(dt));
        it->second.kinematicTargetPos = targetPos;
        it->second.kinematicTargetRot = targetRot;
        it->second.hasKinematicTarget = false;
        it->second.externalKinematicMove = true;
        it->second.writeBackKinematic = true;
    }
}

void JoltWorld::step(double fixedDt, Scene &scene) {
    SOS_PROFILE_SCOPE_N("JoltWorld::step");
    if (!impl_ || !impl_->physics || fixedDt <= 0.0)
        return;

    impl_->syncEntities(scene, true);

    const float dt = float(fixedDt);
    const JPH::Vec3 grav = impl_->physics->GetGravity();
    auto &bi = impl_->physics->GetBodyInterface();

    // Move kinematic bodies via velocity so dynamic bodies get pushed cleanly
    for (auto &[uuid, be] : impl_->bodies) {
        (void)uuid;
        if (be.isStatic || be.lastMotion != MotionType::Kinematic)
            continue;
        if (be.hasKinematicTarget) {
            bi.MoveKinematic(be.id, toJphR(be.kinematicTargetPos), toJph(be.kinematicTargetRot),
                             dt);
            be.hasKinematicTarget = false;
            be.externalKinematicMove = false;
            be.wasKinematicMoving = true;
        } else if (be.externalKinematicMove) {
            be.externalKinematicMove = false;
            be.wasKinematicMoving = true;
        } else if (be.wasKinematicMoving) {
            bi.SetLinearAndAngularVelocity(be.id, JPH::Vec3::sZero(), JPH::Vec3::sZero());
            be.wasKinematicMoving = false;
        }
    }

    // Update virtual characters before PhysicsSystem::Update
    impl_->charContactListener.beginStep();
    for (auto &[uuid, ce] : impl_->characters) {
        Entity e = scene.find(uuid);
        auto *cc = e ? e.tryGet<CharacterControllerComponent>() : nullptr;
        if (!cc || !ce.character)
            continue;

        const bool onGround =
            ce.character->GetGroundState() == JPH::CharacterVirtual::EGroundState::OnGround;
        const Vec3 groundVel = onGround ? fromJph(ce.character->GetGroundVelocity()) : Vec3{};

        Vec2 wishXZ{cc->wishVelocity.x, cc->wishVelocity.z};
        const float wishLen = length(wishXZ);
        if (cc->walkSpeed > 0.0f && wishLen > cc->walkSpeed)
            wishXZ = wishXZ * (cc->walkSpeed / wishLen);

        Vec3 curVel = cc->velocity;
        curVel.x = groundVel.x + wishXZ.x;
        curVel.z = groundVel.z + wishXZ.y;
        if (onGround) {
            if (curVel.y < groundVel.y)
                curVel.y = groundVel.y;
            if (cc->jumpRequested) {
                curVel.y = cc->jumpSpeed + std::max(0.0f, groundVel.y);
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

        const Vec3 worldPos = fromJphR(ce.character->GetPosition());
        ce.lastJoltPos = worldPos;
        if (e.parentId() != 0) {
            if (Entity p = scene.find(e.parentId())) {
                const WorldTransform pwt = scene.worldTransform(p, false);
                if (std::abs(pwt.determinant()) > 1e-9f)
                    e.transform().position = transformPoint(inverseAffine(pwt.toMat4()), worldPos);
                else
                    e.transform().position = worldPos;
            } else {
                e.transform().position = worldPos;
            }
        } else {
            e.transform().position = worldPos;
        }
        e.transform().dirty = true;
        cc->velocity = fromJph(ce.character->GetLinearVelocity());
        cc->grounded =
            ce.character->GetGroundState() == JPH::CharacterVirtual::EGroundState::OnGround;
    }

    impl_->physics->Update(dt, 1, impl_->tempAlloc.get(), impl_->jobSystem.get());
    impl_->contactListener.flushRemovedBodyInfo();

    // Write back dynamic body transforms & track kinematic settled pose
    for (auto &[uuid, be] : impl_->bodies) {
        if (be.isStatic)
            continue;
        Entity e = scene.find(uuid);
        auto *rb = e ? e.tryGet<RigidBodyComponent>() : nullptr;
        if (!rb)
            continue;

        if (rb->motion == MotionType::Kinematic) {
            JPH::RVec3 pos;
            JPH::Quat rot;
            bi.GetPositionAndRotation(be.id, pos, rot);
            be.lastJoltPos = fromJphR(pos);
            be.lastJoltRot = fromJph(rot);
            if (be.writeBackKinematic) {
                be.writeBackKinematic = false;
                if (e.parentId() != 0) {
                    if (Entity p = scene.find(e.parentId())) {
                        const WorldTransform pwt = scene.worldTransform(p, false);
                        if (std::abs(pwt.determinant()) > 1e-9f)
                            e.transform().position =
                                transformPoint(inverseAffine(pwt.toMat4()), be.lastJoltPos);
                        else
                            e.transform().position = be.lastJoltPos;
                    } else {
                        e.transform().position = be.lastJoltPos;
                    }
                } else {
                    e.transform().position = be.lastJoltPos;
                }
                e.transform().dirty = true;
            }
            continue;
        }
        if (rb->motion != MotionType::Dynamic)
            continue;

        JPH::RVec3 pos;
        JPH::Quat rot;
        bi.GetPositionAndRotation(be.id, pos, rot);
        const Vec3 worldPos = fromJphR(pos);
        const Quat worldQuat = fromJph(rot);
        be.lastJoltPos = worldPos;
        be.lastJoltRot = worldQuat;

        if (e.parentId() != 0) {
            if (Entity p = scene.find(e.parentId())) {
                const WorldTransform pwt = scene.worldTransform(p, false);
                if (std::abs(pwt.determinant()) > 1e-9f)
                    e.transform().position = transformPoint(inverseAffine(pwt.toMat4()), worldPos);
                else
                    e.transform().position = worldPos;
                const Quat pQuat = extractWorldRotation(pwt);
                const Quat localQ = glm::normalize(glm::inverse(pQuat) * worldQuat);
                e.transform().orientation = localQ;
                e.transform().rotation = quatToEuler(localQ);
            } else {
                e.transform().position = worldPos;
                e.transform().orientation = worldQuat;
                e.transform().rotation = quatToEuler(worldQuat);
            }
        } else {
            e.transform().position = worldPos;
            e.transform().orientation = worldQuat;
            e.transform().rotation = quatToEuler(worldQuat);
        }
        e.transform().dirty = true;

        rb->velocity = fromJph(bi.GetLinearVelocity(be.id));
        be.lastJoltVel = rb->velocity;
        if (bi.IsActive(be.id))
            rb->grounded = false;
    }

    // Drain thread-safe contact/trigger events + diff CharacterVirtual solid contacts
    auto evs = impl_->contactListener.drainEvents();
    auto curCharPairs = impl_->charContactListener.takeSolidPairs();
    for (const auto &[pair, normalOnA] : curCharPairs) {
        const auto kind = impl_->prevCharSolidPairs.count(pair) ? RawContactEvent::Kind::Stay
                                                                : RawContactEvent::Kind::Enter;
        evs.push_back({kind, false, pair.a, pair.b, normalOnA});
    }
    for (const auto &[pair, normalOnA] : impl_->prevCharSolidPairs) {
        (void)normalOnA;
        if (!curCharPairs.count(pair))
            evs.push_back({RawContactEvent::Kind::Exit, false, pair.a, pair.b, {0, 1, 0}});
    }
    impl_->prevCharSolidPairs = std::move(curCharPairs);

    auto updateGrounded = [&](std::uint64_t id, const Vec3 &n) {
        if (n.y <= 0.5f)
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

    std::unordered_set<UuidPair, UuidPairHash> dispatchedStays;
    auto dispatchPair = [&](std::uint64_t selfId, std::uint64_t otherId,
                            RawContactEvent::Kind kind, bool isTrigger, const ContactInfo &info) {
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
                if (kind == RawContactEvent::Kind::Enter) beh->onCollisionEnter(otherPtr, info);
                else if (kind == RawContactEvent::Kind::Stay) beh->onCollisionStay(otherPtr, info);
                else beh->onCollisionExit(otherPtr);
            }
        }
    };
    for (const auto &ev : evs) {
        if (ev.kind == RawContactEvent::Kind::Stay) {
            const UuidPair pk{std::min(ev.uuidA, ev.uuidB), std::max(ev.uuidA, ev.uuidB),
                              ev.isTrigger};
            if (!dispatchedStays.insert(pk).second)
                continue;
        }
        const ContactInfo infoA{ev.point, ev.normalOnA, ev.impulse};
        const ContactInfo infoB{ev.point, -ev.normalOnA, ev.impulse};
        dispatchPair(ev.uuidA, ev.uuidB, ev.kind, ev.isTrigger, infoA);
        dispatchPair(ev.uuidB, ev.uuidA, ev.kind, ev.isTrigger, infoB);
    }
}

std::optional<RayHit> JoltWorld::raycast(const Scene &scene, const Ray &ray, double maxDistance,
                                         std::uint32_t layerMask,
                                         std::uint64_t ignoreEntity) const {
    if (!impl_ || !impl_->physics || maxDistance <= 0.0)
        return std::nullopt;
    if (!impl_->anyLiveSynced(scene))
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
    if (!impl_->anyLiveSynced(scene))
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
    if (!impl_->anyLiveSynced(scene))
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
    if (!impl_->anyLiveSynced(scene))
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
    if (!impl_->anyLiveSynced(scene))
        const_cast<JoltWorld *>(this)->syncBodies(const_cast<Scene &>(scene));

    const Vec3 hx{
        std::isfinite(halfExtents.x) ? std::max(0.02f, std::abs(halfExtents.x)) : 0.02f,
        std::isfinite(halfExtents.y) ? std::max(0.02f, std::abs(halfExtents.y)) : 0.02f,
        std::isfinite(halfExtents.z) ? std::max(0.02f, std::abs(halfExtents.z)) : 0.02f};
    const float convexRadius = std::min({0.05f, hx.x * 0.5f, hx.y * 0.5f, hx.z * 0.5f});
    JPH::BoxShape box(toJph(hx), convexRadius);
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
