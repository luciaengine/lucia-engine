#include "Physics/Backend/JoltPhysicsBackend.h"

#include "HeightFieldRing.h"
#include "JoltPoolJobSystem/JoltPoolJobSystem.h"
#include "JobSystem/WorkStealingThreadPool.h"
#include "Logger/Logger.h"
#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <atomic>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <unordered_map>
#include <vector>

#include <Jolt/Jolt.h>
#include <Jolt/RegisterTypes.h>

#include <Jolt/Core/Factory.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Core/JobSystemSingleThreaded.h>

#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyInterface.h>
#include <Jolt/Physics/Body/MotionType.h>
#include <Jolt/Physics/EActivation.h>
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayer.h>
#include <Jolt/Physics/Collision/NarrowPhaseQuery.h>
#include <Jolt/Physics/Collision/ObjectLayer.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/ContactListener.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollideShape.h>

#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/CompoundShape.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Collision/Shape/DecoratedShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/Shape/OffsetCenterOfMassShape.h>
#include <Jolt/Physics/Collision/Shape/PlaneShape.h>
#include <Jolt/Physics/Collision/Shape/ScaledShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/Shape/HeightFieldShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Character/Character.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/Body/BodyFilter.h>
#include <Jolt/Physics/Collision/ShapeFilter.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseQuery.h>
#include <Jolt/Physics/Body/BodyLock.h>

#include <concurrentqueue/moodycamel/concurrentqueue.h>

#include "GenerationalVector/GenerationalVector.h"

namespace GameEngine::Physics
{
namespace
{
// The encode range pad of a heightfield, as a fraction of its sample span on each end: an edit inside it
// goes in place, and a larger pad makes the 16-bit height step coarser. A flat grid has no span and takes
// HeightFieldShapeDef's height band instead.
constexpr float32 kHeightFieldRangeHeadroom = 0.25f;

// A grounded character that moves up from the ground faster than this, in m/s, keeps its
// vertical velocity (a jump). A slower one takes the ground's vertical velocity.
constexpr float32 kJumpSpeedThreshold = 0.1f;

// Broadphase layers (keep minimal for initial integration).
namespace BroadPhaseLayers
{
static constexpr JPH::BroadPhaseLayer Static{0};
static constexpr JPH::BroadPhaseLayer Dynamic{1};
static constexpr uint32 kNum = 2;
} // namespace BroadPhaseLayers

class GE_BroadPhaseLayerInterface final : public JPH::BroadPhaseLayerInterface
{
public:
    uint32 GetNumBroadPhaseLayers() const override { return BroadPhaseLayers::kNum; }

    JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer inLayer) const override
    {
        // Simple mapping: treat layer 0 as static, everything else dynamic for now.
        return (inLayer == 0) ? BroadPhaseLayers::Static : BroadPhaseLayers::Dynamic;
    }

#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
    const char* GetBroadPhaseLayerName(JPH::BroadPhaseLayer inLayer) const override
    {
        switch (inLayer.GetValue())
        {
        case 0:
            return "Static";
        case 1:
            return "Dynamic";
        default:
            return "Unknown";
        }
    }
#endif
};

class GE_ObjectVsBroadPhaseLayerFilter final : public JPH::ObjectVsBroadPhaseLayerFilter
{
public:
    void SetMasks(const uint32* masks) { m_Masks = masks; }

    bool ShouldCollide(JPH::ObjectLayer inLayer1, JPH::BroadPhaseLayer inLayer2) const override
    {
        if (!m_Masks)
            return true;

        const uint32 l = static_cast<uint32>(inLayer1);
        if (l >= kMaxCollisionLayers)
            return false;

        const uint32 row = m_Masks[l];

        // With our current broadphase mapping:
        // - object layer 0 => BroadPhaseLayers::Static
        // - everything else => BroadPhaseLayers::Dynamic
        if (inLayer2 == BroadPhaseLayers::Static)
        {
            return (row & (1u << static_cast<uint32>(Layers::Static))) != 0u;
        }

        // Dynamic broadphase: collide with any non-static layer.
        const uint32 nonStaticMask = row & ~1u;
        return nonStaticMask != 0u;
    }

private:
    const uint32* m_Masks = nullptr;
};

class GE_ObjectLayerPairFilter final : public JPH::ObjectLayerPairFilter
{
public:
    void SetMasks(const uint32* masks) { m_Masks = masks; }

    bool ShouldCollide(JPH::ObjectLayer inObject1, JPH::ObjectLayer inObject2) const override
    {
        if (!m_Masks)
            return true;

        const uint32 a = static_cast<uint32>(inObject1);
        const uint32 b = static_cast<uint32>(inObject2);
        if (a >= kMaxCollisionLayers || b >= kMaxCollisionLayers)
            return false;

        const uint32 bitB = (1u << b);
        const uint32 bitA = (1u << a);
        return ((m_Masks[a] & bitB) != 0u) && ((m_Masks[b] & bitA) != 0u);
    }

private:
    const uint32* m_Masks = nullptr;
};

// Builds a Jolt heightfield from samples, with the encode range padded so in-place edits
// (UpdateHeightFieldRegion) can raise or lower past the initial min/max without a full rebuild.
// Touches no world state, so any thread may call it.
static_assert(kHeightFieldNoCollision == JPH::HeightFieldShapeConstants::cNoCollisionValue,
              "a hole sample of a HeightFieldShapeDef is Jolt's no-collision value");

// True when the definition has an apron of the right size: its shape is built with the ring.
bool HasHeightFieldRing(const HeightFieldShapeDef& definition)
{
    if (definition.Apron.empty())
        return false;
    if (definition.Apron.size() == HeightFieldApronSize(definition.SampleCount))
        return true;
    Logger::Log::Error("[Physics] A heightfield apron has {} values; {} samples on a side need {}. "
                       "Fill it with HeightFieldApronIndex. The shape is built without it.",
                       definition.Apron.size(), definition.SampleCount, HeightFieldApronSize(definition.SampleCount));
    return false;
}

JPH::ShapeRefC BuildHeightFieldShape(const HeightFieldShapeDef& d)
{
    if (d.Samples.empty() || d.SampleCount == 0)
        return {};

    // A definition with an apron makes a ringed shape: one more cell on each side, from the apron.
    std::span<const float32> samples = d.Samples;
    uint32 sampleCount = d.SampleCount;
    JPH::Vec3 offset(d.Offset.x, d.Offset.y, d.Offset.z);
    std::vector<float32> ringedSamples;
    if (HasHeightFieldRing(d))
    {
        sampleCount = HeightFieldRing::RingedSampleCount(d.SampleCount);
        ringedSamples.resize(static_cast<size_t>(sampleCount) * sampleCount);
        for (uint32 z = 0; z < sampleCount; ++z)
            for (uint32 x = 0; x < sampleCount; ++x)
                ringedSamples[static_cast<size_t>(z) * sampleCount + x] =
                    HeightFieldRing::RingedSample(d.Samples, d.Apron, d.SampleCount, x, z);
        samples = ringedSamples;
        offset -= JPH::Vec3(d.Scale.x, 0.0f, d.Scale.z);
    }

    // Jolt HeightFieldShapeSettings expects a flat float array of NxN samples.
    // The offset and scale map from sample-space to world-space.
    JPH::HeightFieldShapeSettings settings(samples.data(), offset, JPH::Vec3(d.Scale.x, d.Scale.y, d.Scale.z),
                                           sampleCount);

    float32 rawMin = std::numeric_limits<float32>::max();
    float32 rawMax = std::numeric_limits<float32>::lowest();
    for (const float32 s : samples)
    {
        if (s == JPH::HeightFieldShapeConstants::cNoCollisionValue)
            continue;
        rawMin = std::min(rawMin, s);
        rawMax = std::max(rawMax, s);
    }
    if (rawMin == rawMax && d.HeightBandMin < d.HeightBandMax)
    {
        // A flat grid has no span to pad: it takes the band its source declares.
        settings.mMinHeightValue = std::min(rawMin, d.HeightBandMin);
        settings.mMaxHeightValue = std::max(rawMax, d.HeightBandMax);
    }
    else if (rawMin <= rawMax)
    {
        const float32 pad = (rawMax - rawMin) * kHeightFieldRangeHeadroom;
        settings.mMinHeightValue = rawMin - pad;
        settings.mMaxHeightValue = rawMax + pad;
    }

    JPH::ShapeSettings::ShapeResult res = settings.Create();
    if (res.HasError())
    {
        Logger::Log::Error("[Physics] Failed to create heightfield shape: {}", res.GetError().c_str());
        return {};
    }
    JPH::ShapeRefC shape = res.Get();
    const JPH::AABox bounds = shape->GetLocalBounds();
    Logger::Log::Info("[Physics] Heightfield shape created: bounds min=[{:.1f},{:.1f},{:.1f}] max=[{:.1f},{:.1f},{:.1f}]",
        bounds.mMin.GetX(), bounds.mMin.GetY(), bounds.mMin.GetZ(),
        bounds.mMax.GetX(), bounds.mMax.GetY(), bounds.mMax.GetZ());
    return shape;
}

// True for a shape with a surface of triangles that share edges: a mesh or a heightfield, also
// inside a compound or a decorated shape. A body that moves over such edges gets contacts whose normal
// points along the surface.
bool HasTriangleSurface(const JPH::Shape& shape)
{
    switch (shape.GetType())
    {
    case JPH::EShapeType::Mesh:
    case JPH::EShapeType::HeightField:
        return true;
    case JPH::EShapeType::Decorated:
        return HasTriangleSurface(*static_cast<const JPH::DecoratedShape&>(shape).GetInnerShape());
    case JPH::EShapeType::Compound:
    {
        const JPH::CompoundShape& compound = static_cast<const JPH::CompoundShape&>(shape);
        for (JPH::uint child = 0; child < compound.GetNumSubShapes(); ++child)
            if (HasTriangleSurface(*compound.GetSubShape(child).mShape))
                return true;
        return false;
    }
    default:
        return false;
    }
}

JPH::Vec3 ToJoltVec3(const Vector3& v)
{
    return JPH::Vec3(v.x, v.y, v.z);
}

// The ring of a heightfield whose definition has an apron; null without one.
std::shared_ptr<const HeightFieldRing> MakeHeightFieldRing(const HeightFieldShapeDef& definition)
{
    if (!HasHeightFieldRing(definition))
        return nullptr;
    return std::make_shared<const HeightFieldRing>(definition.SampleCount, ToJoltVec3(definition.Offset),
                                                   ToJoltVec3(definition.Scale));
}


// A heightfield built by PrepareJoltHeightFieldShape, with the mapping UpdateHeightFieldRegion needs.
class JoltPreparedHeightFieldShape final : public PreparedHeightFieldShape
{
public:
    JPH::ShapeRefC Shape;
    uint32 SampleCount = 0;
    Vector3 Offset{0.0f, 0.0f, 0.0f};
    Vector3 Scale{1.0f, 1.0f, 1.0f};
    std::shared_ptr<const HeightFieldRing> Ring;
    std::vector<float32> Apron;
};

// The backend's HeightFieldShapeBuilder: Jolt's factory and allocators are process-wide and
// outlive every backend, so a job may run this after its world shut down.
std::shared_ptr<const PreparedHeightFieldShape> PrepareJoltHeightFieldShape(const HeightFieldShapeDef& definition)
{
    JPH::ShapeRefC shape = BuildHeightFieldShape(definition);
    if (!shape)
        return nullptr;
    auto prepared = std::make_shared<JoltPreparedHeightFieldShape>();
    prepared->Shape = std::move(shape);
    prepared->SampleCount = definition.SampleCount;
    prepared->Offset = definition.Offset;
    prepared->Scale = definition.Scale;
    prepared->Ring = MakeHeightFieldRing(definition);
    if (prepared->Ring)
        prepared->Apron = definition.Apron;
    return prepared;
}

JPH::RVec3 ToJoltPos(const WorldPosition& p)
{
    return JPH::RVec3(p.X, p.Y, p.Z);
}

WorldPosition FromJoltPos(JPH::RVec3Arg p)
{
    return WorldPosition{p.GetX(), p.GetY(), p.GetZ()};
}

Vector3 FromJoltVec3(JPH::Vec3Arg v)
{
    return Vector3(static_cast<float32>(v.GetX()),
                   static_cast<float32>(v.GetY()),
                   static_cast<float32>(v.GetZ()));
}

// A body that FindBodiesInBox gives: its id, its exact world bounds and whether it is dynamic.
struct BodyInBox
{
    JPH::BodyID Id{};
    WorldBox Bounds{};
    bool IsDynamic = false;
};

// The exact world bounds of `body`: the shape's box about the center of mass, from the rotation alone,
// at the center of mass in double. The bounds that the body stores are 32-bit world values, rounded outward.
WorldBox ExactBodyBounds(const JPH::Body& body)
{
    const JPH::AABox aboutCenterOfMass =
        body.GetShape()->GetWorldSpaceBounds(JPH::Mat44::sRotation(body.GetRotation()), JPH::Vec3::sOne());
    return WorldBox{FromJoltPos(body.GetCenterOfMassPosition() + aboutCenterOfMass.GetCenter()),
                    FromJoltVec3(aboutCenterOfMass.GetExtent())};
}

// True when the two boxes share a point, faces included. Each axis compares in double.
bool BoxesMeet(const WorldBox& a, const WorldBox& b)
{
    return std::abs(a.Center.X - b.Center.X) <= static_cast<double>(a.HalfExtents.x) + b.HalfExtents.x &&
           std::abs(a.Center.Y - b.Center.Y) <= static_cast<double>(a.HalfExtents.y) + b.HalfExtents.y &&
           std::abs(a.Center.Z - b.Center.Z) <= static_cast<double>(a.HalfExtents.z) + b.HalfExtents.z;
}

// The dynamic and kinematic bodies whose exact bounds meet `box`. The broad phase holds 32-bit boxes:
// it takes `box` with each face rounded outward, and each body that it gives is tested again in double.
std::vector<BodyInBox> FindBodiesInBox(const JPH::PhysicsSystem& physicsSystem, const WorldBox& box)
{
    const JPH::RVec3 center = ToJoltPos(box.Center);
    const JPH::Vec3 halfExtents(box.HalfExtents.x, box.HalfExtents.y, box.HalfExtents.z);
    const JPH::AABox roundedOutward(center - halfExtents, center + halfExtents);
    JPH::AllHitCollisionCollector<JPH::CollideShapeBodyCollector> collector;
    // Static bodies cannot wake: only the dynamic broad-phase layer is read.
    physicsSystem.GetBroadPhaseQuery().CollideAABox(roundedOutward, collector,
                                                    JPH::SpecifiedBroadPhaseLayerFilter(BroadPhaseLayers::Dynamic),
                                                    JPH::ObjectLayerFilter{});
    std::vector<BodyInBox> found;
    found.reserve(collector.mHits.size());
    for (const JPH::BodyID id : collector.mHits)
    {
        const JPH::BodyLockRead lock(physicsSystem.GetBodyLockInterface(), id);
        if (!lock.Succeeded())
            continue;
        const JPH::Body& body = lock.GetBody();
        const WorldBox bounds = ExactBodyBounds(body);
        if (BoxesMeet(box, bounds))
            found.push_back({id, bounds, body.IsDynamic()});
    }
    return found;
}

} // namespace

namespace
{
const std::shared_ptr<const HeightFieldRing>& RingForBody(
    std::span<const std::shared_ptr<const HeightFieldRing>> rings, const JPH::Body& body)
{
    static const std::shared_ptr<const HeightFieldRing> empty;
    const uint32 index = body.GetID().GetIndex();
    return index < rings.size() ? rings[index] : empty;
}

bool IsPastHeightFieldBorder(const HeightFieldRing& ring, JPH::RMat44Arg worldToField, JPH::RVec3Arg worldPoint)
{
    const JPH::RVec3 point = worldToField * worldPoint;
    return ring.IsPastTheBorder(JPH::Vec3(static_cast<float32>(point.GetX()), static_cast<float32>(point.GetY()),
                                       static_cast<float32>(point.GetZ())));
}
} // namespace

struct JoltPhysicsBackend::Impl
{
    enum class RawEventType : uint8
    {
        ContactAdded,
        ContactPersisted,
        ContactRemoved,
    };

    struct RawEvent
    {
        RawEventType type = RawEventType::ContactPersisted;
        JPH::SubShapeIDPair pair{};
        JPH::BodyID body1{};
        JPH::BodyID body2{};
        uint64 userData1 = 0;
        uint64 userData2 = 0;
        bool isSensor = false;
        bool body1IsSensor = false;
        bool body2IsSensor = false;
        WorldPosition point{};
        Vector3 normal{0.0f, 1.0f, 0.0f};
    };

    struct CachedPair
    {
        JPH::BodyID body1{};
        JPH::BodyID body2{};
        BodyHandle handle1{};
        BodyHandle handle2{};
        uint64 userData1 = 0;
        uint64 userData2 = 0;
        bool isSensor = false;
        bool body1IsSensor = false;
        bool body2IsSensor = false;
        WorldPosition lastPoint{};
        Vector3 lastNormal{0.0f, 1.0f, 0.0f};
    };

    class GE_ContactListener final : public JPH::ContactListener
    {
    public:
        explicit GE_ContactListener(Impl& impl)
            : m_Impl(impl)
        {
        }

        JPH::ValidateResult OnContactValidate(const JPH::Body& inBody1,
                                              const JPH::Body& inBody2,
                                              JPH::RVec3Arg inBaseOffset,
                                              const JPH::CollideShapeResult& inCollisionResult) override
        {
            // Jolt's continuous shape cast bypasses the discrete contact collector.
            const auto* motion = inBody1.GetMotionPropertiesUnchecked();
            const auto* ring = motion && motion->GetMotionQuality() == JPH::EMotionQuality::LinearCast
                ? RingForBody(m_Impl.heightFieldRingByBody, inBody2).get()
                : nullptr;
            if (ring && IsPastHeightFieldBorder(*ring, inBody2.GetInverseCenterOfMassTransform(),
                                               inBaseOffset + JPH::RVec3(inCollisionResult.mContactPointOn2)))
                return JPH::ValidateResult::RejectContact;
            if (!m_Impl.contactModifyCallback)
                return ring ? JPH::ValidateResult::AcceptContact : JPH::ValidateResult::AcceptAllContactsForThisBodyPair;

            // Validate carries no manifold, so the normal comes from the
            // penetration axis. Jolt documents both it and ContactManifold::
            // mWorldSpaceNormal as "the direction to move body 2 out of
            // collision", so the two sites agree without a sign correction —
            // asserted by PhysicsOneWay.ValidateAndManifoldReportTheSameNormalDirection.
            const JPH::Vec3 normal = inCollisionResult.mPenetrationAxis.NormalizedOr(JPH::Vec3::sAxisY());
            const JPH::RVec3 point = inBaseOffset + JPH::RVec3(inCollisionResult.mContactPointOn1);
            const ContactModification mod =
                m_Impl.InvokeContactModify(inBody1, inBody2, normal, point);

            // Per-contact, never the ForThisBodyPair variant: Jolt caches the
            // pair-wide answer, which would keep rejecting after the body has
            // started falling back onto the platform.
            return mod.accept ? JPH::ValidateResult::AcceptContact
                              : JPH::ValidateResult::RejectContact;
        }

        void OnContactAdded(const JPH::Body& inBody1,
                            const JPH::Body& inBody2,
                            const JPH::ContactManifold& inManifold,
                            JPH::ContactSettings& ioSettings) override
        {
            const bool accepted = m_Impl.ApplyContactModify(inBody1, inBody2, inManifold, ioSettings);
            m_Impl.OnContact(inBody1, inBody2, inManifold, ioSettings,
                             accepted ? RawEventType::ContactAdded : RawEventType::ContactRemoved);
        }

        void OnContactPersisted(const JPH::Body& inBody1,
                                const JPH::Body& inBody2,
                                const JPH::ContactManifold& inManifold,
                                JPH::ContactSettings& ioSettings) override
        {
            const bool accepted = m_Impl.ApplyContactModify(inBody1, inBody2, inManifold, ioSettings);
            m_Impl.OnContact(inBody1, inBody2, inManifold, ioSettings,
                             accepted ? RawEventType::ContactPersisted : RawEventType::ContactRemoved);
        }

        void OnContactRemoved(const JPH::SubShapeIDPair& inSubShapePair) override
        {
            if (!m_Impl.HasAnyEventCallbacks())
                return;
            RawEvent e{};
            e.type = RawEventType::ContactRemoved;
            e.pair = inSubShapePair;
            e.body1 = inSubShapePair.GetBody1ID();
            e.body2 = inSubShapePair.GetBody2ID();
            m_Impl.rawEvents.enqueue(e);
        }

    private:
        Impl& m_Impl;
    };

    bool initialized = false;

    // Debug contract: in-place shape mutation (UpdateHeightFieldRegion) is
    // only safe while no query runs concurrently (Jolt documents the race).
    // Today's scheduler guarantees it (queries run in earlier waves; waves
    // are sequential); these counters make a future violation trip an assert
    // instead of producing torn reads. Relaxed atomics — negligible cost.
    mutable std::atomic<int32_t> activeQueryCount{0};

    // Jolt global init (Factory/Types)
    bool typesRegistered = false;

    // Runtime allocators/jobs
    std::unique_ptr<JPH::TempAllocatorImpl> tempAllocator;
    // jobSystem points at the one owner that is set: jobs on the engine pool, or on the stepping thread.
    JPH::Ref<JoltPoolJobSystem> poolJobSystem;
    std::unique_ptr<JPH::JobSystemSingleThreaded> steppingThreadJobSystem;
    JPH::JobSystem* jobSystem = nullptr;

    struct CharacterSlot
    {
        CharacterMotor motor = CharacterMotor::Kinematic;
        JPH::Ref<JPH::CharacterVirtual> kinematic;
        JPH::Ref<JPH::Character> dynamicChar;
        float32 maxStepHeight = 0.4f;
        float32 gravityScale = 1.0f;
        float32 radius = 0.4f;
        JPH::ObjectLayer layer = 2;
    };

    static void ReleaseCharacterSlot(CharacterSlot& slot)
    {
        if (slot.dynamicChar)
        {
            slot.dynamicChar->RemoveFromPhysicsSystem();
            slot.dynamicChar = nullptr;
        }
        slot.kinematic = nullptr;
    }

    // Resource tables
    GenerationalVector::GenerationalVector<JPH::ShapeRefC> shapes;
    GenerationalVector::GenerationalVector<JPH::BodyID> bodies;
    GenerationalVector::GenerationalVector<CharacterSlot> characters;

    // Creation-time mapping for heightfield shapes. SetHeights expects heights
    // in the shape's local space (creationOffsetY + creationScaleY * rawSample),
    // so in-place region updates must re-apply the exact mapping the shape was
    // created with. Keyed by ShapeHandle::Value(); erased in DestroyShape.
    struct HeightFieldCreationInfo
    {
        uint32 sampleCount = 0;
        Vector3 offset{0.0f, 0.0f, 0.0f};
        Vector3 scale{1.0f, 1.0f, 1.0f};
        // Set for a shape built with its apron as a ring of cells, with the apron the ring holds now.
        std::shared_ptr<const HeightFieldRing> ring;
        std::vector<float32> apron;
    };
    std::unordered_map<uint64_t, HeightFieldCreationInfo> heightFieldInfoByShapeHandle;

    // Reverse lookup for query results (BodyID -> BodyHandle::Value()).
    // Note: BodyID.GetIndexAndSequenceNumber() is stable for the life of the body.
    std::unordered_map<uint32_t, uint64_t> bodyHandleByBodyIdKey;

    // Collision filtering
    GE_BroadPhaseLayerInterface broadphaseInterface;
    GE_ObjectVsBroadPhaseLayerFilter objectVsBroadphase;
    GE_ObjectLayerPairFilter objectLayerPairs;
    uint32 layerCollisionMask[kMaxCollisionLayers]{};

    // Simulation
    JPH::PhysicsSystem physicsSystem;

    // Events
    ContactCallback contactCallback{};
    TriggerCallback triggerCallback{};

    // Per-body data the contact-modify callback sees, snapshotted at creation.
    //
    // INVARIANT — writes happen in CreateBody/DestroyBody, reads on physics
    // worker threads during Step. Neither half is synchronized here, so both
    // rely on the caller: body creation and destruction must be single-writer
    // and must not overlap a step. The engine's schedule is what delivers that
    // — the systems that create bodies (PhysicsInit, TileMapCollision) declare
    // edges that put them in separate waves, ahead of the PhysicsStep wave, and
    // waves run one after the other. Sized once at Initialize and never
    // resized, so a worker's read cannot race a reallocation. A second body
    // creator sharing a wave, a creation mid-step, or growing this table on
    // demand each break one half of that and must add locking.
    std::vector<ContactBody> contactBodyData;
    ContactModifyCallback contactModifyCallback = nullptr;
    void* contactModifyContext = nullptr;

    // The ring of the ringed heightfield each body has as its shape, by body index; null for the
    // others. The writes and reads follow the invariant on contactBodyData.
    std::vector<std::shared_ptr<const HeightFieldRing>> heightFieldRingByBody;

    // True for the handle of a heightfield shape built with its apron as a ring of cells.
    bool IsRingedHeightField(uint64_t shapeHandleValue) const
    {
        const auto info = heightFieldInfoByShapeHandle.find(shapeHandleValue);
        return info != heightFieldInfoByShapeHandle.end() && info->second.ring != nullptr;
    }

    // The simulation's body-against-body collision. Jolt puts the body with the higher motion type
    // first, so a static heightfield is the second body.
    void CollideBodies(const JPH::Body& body1, const JPH::Body& body2, JPH::Mat44Arg transform1, JPH::Mat44Arg transform2,
                       JPH::CollideShapeSettings& ioSettings, JPH::CollideShapeCollector& ioCollector,
                       const JPH::ShapeFilter& shapeFilter) const
    {
        if (const HeightFieldRing* ring = RingForBody(heightFieldRingByBody, body2).get())
            ring->Collide(body1, body2, transform1, transform2, ioSettings, ioCollector, shapeFilter);
        else
            JPH::PhysicsSystem::sDefaultSimCollideBodyVsBody(body1, body2, transform1, transform2, ioSettings, ioCollector,
                                                            shapeFilter);
    }

    const ContactBody& ContactDataFor(const JPH::Body& body) const
    {
        static const ContactBody kEmpty{};
        const uint32_t index = body.GetID().GetIndex();
        return index < contactBodyData.size() ? contactBodyData[index] : kEmpty;
    }

    // Relative velocity of body 2 w.r.t. body 1 at the contact point, so a
    // body landing on a surface yields dot(normal, relativeVelocity) < 0.
    ContactModification InvokeContactModify(const JPH::Body& inBody1, const JPH::Body& inBody2,
                                            JPH::Vec3Arg normal, JPH::RVec3Arg worldPoint) const
    {
        const JPH::Vec3 v1 = inBody1.GetPointVelocity(worldPoint);
        const JPH::Vec3 v2 = inBody2.GetPointVelocity(worldPoint);
        const JPH::Vec3 rel = v2 - v1;
        return contactModifyCallback(contactModifyContext, ContactDataFor(inBody1),
                                     ContactDataFor(inBody2),
                                     Vector3(normal.GetX(), normal.GetY(), normal.GetZ()),
                                     Vector3(rel.GetX(), rel.GetY(), rel.GetZ()));
    }

    // OnContactValidate is documented as possibly not running again while a
    // contact persists, so a rejection decided there would never be revisited
    // — drop-through would be dead on a platform the body already rests on.
    // Added/Persisted DO run every step, so the same predicate is re-evaluated
    // here and a rejected persisting contact is neutralized by making it a
    // sensor for the solver only. The logical contact ends without a trigger event.
    bool ApplyContactModify(const JPH::Body& inBody1, const JPH::Body& inBody2,
                            const JPH::ContactManifold& inManifold, JPH::ContactSettings& ioSettings)
    {
        if (!contactModifyCallback)
            return true;

        const JPH::RVec3 point = inManifold.mRelativeContactPointsOn1.empty()
                                     ? inManifold.mBaseOffset
                                     : inManifold.GetWorldSpaceContactPointOn1(0);
        const ContactModification mod =
            InvokeContactModify(inBody1, inBody2, inManifold.mWorldSpaceNormal, point);
        if (!mod.accept)
        {
            ioSettings.mIsSensor = true;
            return false;
        }
        if (!mod.overrideSurface)
            return true;
        ioSettings.mCombinedFriction = mod.friction;
        ioSettings.mCombinedRestitution = mod.restitution;
        return true;
    }
    moodycamel::ConcurrentQueue<RawEvent> rawEvents;
    std::unordered_map<JPH::SubShapeIDPair, CachedPair> pairCache;

    class GE_CharacterContactListener final : public JPH::CharacterContactListener
    {
    public:
        explicit GE_CharacterContactListener(Impl& impl) : m_Impl(impl) {}

        bool OnContactValidate(const JPH::CharacterVirtual*, const JPH::CharacterContact& contact) override
        {
            if (contact.mBodyB.IsInvalid())
                return true;

            // Character updates and body registration run in separate waves.
            const uint32 index = contact.mBodyB.GetIndex();
            if (index >= m_Impl.heightFieldRingByBody.size() || !m_Impl.heightFieldRingByBody[index])
                return true;

            JPH::BodyLockRead lock(m_Impl.physicsSystem.GetBodyLockInterface(), contact.mBodyB);
            if (!lock.Succeeded())
                return true;

            const JPH::Body& field = lock.GetBody();
            const auto& ring = RingForBody(m_Impl.heightFieldRingByBody, field);
            return !ring || !IsPastHeightFieldBorder(*ring, field.GetInverseCenterOfMassTransform(), contact.mPosition);
        }

    private:
        Impl& m_Impl;
    };

    GE_ContactListener contactListener;
    GE_CharacterContactListener characterContactListener;

    Impl()
        : contactListener(*this), characterContactListener(*this)
    {
        pairCache.reserve(4096);
    }

    bool HasAnyEventCallbacks() const
    {
        return static_cast<bool>(contactCallback) || static_cast<bool>(triggerCallback);
    }

    bool TryMapBodyIdToHandle_MainThread(JPH::BodyID id, BodyHandle& outHandle) const
    {
        const uint32_t key = id.GetIndexAndSequenceNumber();
        auto it = bodyHandleByBodyIdKey.find(key);
        if (it == bodyHandleByBodyIdKey.end())
            return false;
        outHandle = BodyHandle(it->second);
        return true;
    }

    RayCastResult RayHit(const JPH::RRayCast& ray, float32 maxDistance, const JPH::RayCastResult& hit) const;

    void OnContact(const JPH::Body& inBody1,
                   const JPH::Body& inBody2,
                   const JPH::ContactManifold& inManifold,
                   const JPH::ContactSettings& ioSettings,
                   RawEventType type)
    {
        if (!HasAnyEventCallbacks())
            return;

        RawEvent e{};
        e.type = type;

        // Construct a stable key for this body/sub-shape pair.
        // Jolt callbacks guarantee this identifies the contact (see ContactListener docs).
        const JPH::BodyID id1 = inBody1.GetID();
        const JPH::BodyID id2 = inBody2.GetID();
        e.pair = JPH::SubShapeIDPair(id1, inManifold.mSubShapeID1, id2, inManifold.mSubShapeID2);
        e.body1 = id1;
        e.body2 = id2;
        e.userData1 = static_cast<uint64>(inBody1.GetUserData());
        e.userData2 = static_cast<uint64>(inBody2.GetUserData());
        e.body1IsSensor = inBody1.IsSensor();
        e.body2IsSensor = inBody2.IsSensor();
        e.isSensor = ioSettings.mIsSensor || e.body1IsSensor || e.body2IsSensor;

        if (inManifold.mRelativeContactPointsOn1.size() > 0)
        {
            const JPH::RVec3 p = inManifold.GetWorldSpaceContactPointOn1(0);
            e.point = FromJoltPos(p);
        }
        const JPH::Vec3 n = inManifold.mWorldSpaceNormal;
        e.normal = Vector3(static_cast<float32>(n.GetX()), static_cast<float32>(n.GetY()), static_cast<float32>(n.GetZ()));

        rawEvents.enqueue(e);
    }
};

JoltPhysicsBackend::JoltPhysicsBackend() = default;
JoltPhysicsBackend::~JoltPhysicsBackend() { Shutdown(); }

bool JoltPhysicsBackend::Initialize(const PhysicsWorldSettings& settings, JobSystem::WorkStealingThreadPool* pool)
{
    if (m_Impl && m_Impl->initialized)
        return true;

    if (!m_Impl)
        m_Impl = new Impl();

    // Global Jolt init (idempotent for our process)
    JPH::RegisterDefaultAllocator();
    if (JPH::Factory::sInstance == nullptr)
        JPH::Factory::sInstance = new JPH::Factory();

    if (!m_Impl->typesRegistered)
    {
        JPH::RegisterTypes();
        m_Impl->typesRegistered = true;
    }

    const uint32 maxBodies = settings.maxBodies;
    const uint32 maxBodyPairs = settings.maxBodyPairs;
    const uint32 maxContactConstraints = settings.maxContactConstraints;

    // Jolt uses a number of per-body mutexes for multithreaded contention control.
    // 0 lets Jolt choose a reasonable default.
    const uint32 numBodyMutexes = 0;

    m_Impl->physicsSystem.Init(maxBodies,
                               numBodyMutexes,
                               maxBodyPairs,
                               maxContactConstraints,
                               m_Impl->broadphaseInterface,
                               m_Impl->objectVsBroadphase,
                               m_Impl->objectLayerPairs);

    // Sized once for the body budget and never resized: workers index it
    // without synchronization (see the invariant on contactBodyData).
    m_Impl->contactBodyData.assign(maxBodies, ContactBody{});
    m_Impl->heightFieldRingByBody.assign(maxBodies, nullptr);

    // Event hooks
    m_Impl->physicsSystem.SetContactListener(&m_Impl->contactListener);
    m_Impl->physicsSystem.SetSimCollideBodyVsBody(
        [impl = m_Impl](const JPH::Body& body1, const JPH::Body& body2, JPH::Mat44Arg transform1, JPH::Mat44Arg transform2,
                        JPH::CollideShapeSettings& ioSettings, JPH::CollideShapeCollector& ioCollector,
                        const JPH::ShapeFilter& shapeFilter) {
            impl->CollideBodies(body1, body2, transform1, transform2, ioSettings, ioCollector, shapeFilter);
        });

    // Collision filtering (layer matrix).
    // Copy into Impl-owned storage so filters can hold a stable pointer.
    for (uint32 i = 0; i < kMaxCollisionLayers; ++i)
        m_Impl->layerCollisionMask[i] = settings.layerCollisionMatrix.mask[i];
    m_Impl->objectLayerPairs.SetMasks(m_Impl->layerCollisionMask);
    m_Impl->objectVsBroadphase.SetMasks(m_Impl->layerCollisionMask);

    m_Impl->physicsSystem.SetGravity(JPH::Vec3(settings.gravity.x, settings.gravity.y, settings.gravity.z));

    // Temp allocator + job system for stepping.
    // IMPORTANT: If this is too small, Jolt will assert/debugbreak on allocation failure.
    const uint32 minTempBytes = 16u * 1024u * 1024u;
    const uint32 tempBytes = std::max(minTempBytes, settings.tempAllocatorBytes);
    m_Impl->tempAllocator = std::make_unique<JPH::TempAllocatorImpl>(tempBytes);

    // Jolt counts the stepping thread in its concurrency: it runs the step's jobs while it waits.
    const int32 poolConcurrency = pool ? static_cast<int32>(pool->GetWorkerCount()) + 1 : 1;
    const int32 maxConcurrency =
        settings.numThreads < 0 ? poolConcurrency : std::min(settings.numThreads, poolConcurrency);
    if (maxConcurrency > 1)
    {
        m_Impl->poolJobSystem = JoltPoolJobSystem::Create(*pool, maxConcurrency);
        m_Impl->jobSystem = m_Impl->poolJobSystem.GetPtr();
        Logger::Log::Info("[Physics] Jolt backend initialized: jobs on the engine pool, concurrency {}", maxConcurrency);
    }
    else
    {
        constexpr uint32 kMaxSteppingThreadJobs = 1024;
        m_Impl->steppingThreadJobSystem = std::make_unique<JPH::JobSystemSingleThreaded>(kMaxSteppingThreadJobs);
        m_Impl->jobSystem = m_Impl->steppingThreadJobSystem.get();
        Logger::Log::Info("[Physics] Jolt backend initialized: jobs on the stepping thread (numThreads {}, pool workers {})",
                          settings.numThreads, pool ? pool->GetWorkerCount() : size_t{0});
    }

    m_Impl->initialized = true;
    return true;
}

void JoltPhysicsBackend::Shutdown()
{
    if (!m_Impl)
        return;

    // Characters first: a Dynamic motor is a body the body table does not own.
    if (m_Impl->initialized)
    {
        m_Impl->characters.ForEach([&](GenerationalVector::Handle /*h*/, Impl::CharacterSlot& slot)
                                   {
                                       Impl::ReleaseCharacterSlot(slot);
                                   });
    }
    m_Impl->characters.Clear();

    // Destroy bodies via Jolt first (shapes may be referenced by bodies).
    if (m_Impl->initialized)
    {
        auto& bi = m_Impl->physicsSystem.GetBodyInterface();
        m_Impl->bodies.ForEach([&](GenerationalVector::Handle /*h*/, JPH::BodyID& id)
                               {
                                   bi.RemoveBody(id);
                                   bi.DestroyBody(id);
                               });
    }
    m_Impl->bodyHandleByBodyIdKey.clear();
    m_Impl->bodies.Clear();
    m_Impl->shapes.Clear();
    m_Impl->heightFieldInfoByShapeHandle.clear();

    m_Impl->jobSystem = nullptr;
    m_Impl->poolJobSystem = nullptr;
    m_Impl->steppingThreadJobSystem.reset();
    m_Impl->tempAllocator.reset();

    // Note: we intentionally do not delete Factory::sInstance or unregister types
    // here because multiple backends/worlds could exist within the same process.
    // We treat Jolt global init as process-lifetime.
    delete m_Impl;
    m_Impl = nullptr;
}

namespace
{
JPH::RefConst<JPH::Shape> MakeCharacterCapsule(float32 radius, float32 height)
{
    const float r = static_cast<float>(radius);
    const float h = static_cast<float>(height);
    const float cylinderHalf = 0.5f * h - r;
    if (r <= 0.0f || cylinderHalf < 1.0e-4f)
        return {};

    JPH::RefConst<JPH::Shape> capsule = new JPH::CapsuleShape(cylinderHalf, r);
    JPH::RotatedTranslatedShapeSettings offset(
        JPH::Vec3(0.0f, 0.5f * h, 0.0f), JPH::Quat::sIdentity(), capsule);
    JPH::ShapeSettings::ShapeResult result = offset.Create();
    if (result.HasError())
        return {};
    return result.Get();
}

JPH::Quat ToJoltQuat(const Quaternion& rotation)
{
    const auto& qglm = rotation.GetGLM();
    return JPH::Quat(static_cast<float>(qglm.x),
                     static_cast<float>(qglm.y),
                     static_cast<float>(qglm.z),
                     static_cast<float>(qglm.w));
}

} // namespace

void JoltPhysicsBackend::Step(float32 deltaTime, int32 collisionSteps)
{
    if (!m_Impl || !m_Impl->initialized)
        return;
    if (!m_Impl->tempAllocator || !m_Impl->jobSystem)
        return;

    if (collisionSteps < 1)
        collisionSteps = 1;

    m_Impl->physicsSystem.Update(deltaTime,
                                 collisionSteps,
                                 m_Impl->tempAllocator.get(),
                                 m_Impl->jobSystem);

    const JPH::Vec3 gravity = m_Impl->physicsSystem.GetGravity();
    m_Impl->characters.ForEach([&](GenerationalVector::Handle /*h*/, Impl::CharacterSlot& slot)
                               {
                                   const JPH::Vec3 scaledGravity = gravity * static_cast<float>(slot.gravityScale);
                                   const auto bpFilter =
                                       m_Impl->physicsSystem.GetDefaultBroadPhaseLayerFilter(slot.layer);
                                   const auto olFilter = m_Impl->physicsSystem.GetDefaultLayerFilter(slot.layer);
                                   const JPH::BodyFilter bodyFilter{};
                                   const JPH::ShapeFilter shapeFilter{};

                                   if (slot.kinematic)
                                   {
                                       // On walkable ground the vertical velocity is the ground's and gravity acts
                                       // only along the ground normal, so the character does not slide down the slope.
                                       // An upward velocity (a jump) stays and takes the full gravity.
                                       JPH::Vec3 vel = slot.kinematic->GetLinearVelocity();
                                       JPH::Vec3 gravityStep = scaledGravity * static_cast<float>(deltaTime);
                                       if (slot.kinematic->GetGroundState() == JPH::CharacterBase::EGroundState::OnGround)
                                       {
                                           slot.kinematic->UpdateGroundVelocity();
                                           const JPH::Vec3 up = slot.kinematic->GetUp();
                                           const float groundVertical = slot.kinematic->GetGroundVelocity().Dot(up);
                                           const float vertical = vel.Dot(up);
                                           if (vertical - groundVertical < kJumpSpeedThreshold)
                                           {
                                               vel += (groundVertical - vertical) * up;
                                               const JPH::Vec3 normal = slot.kinematic->GetGroundNormal();
                                               gravityStep = gravityStep.Dot(normal) * normal;
                                           }
                                       }
                                       vel += gravityStep;
                                       slot.kinematic->SetLinearVelocity(vel);

                                       JPH::CharacterVirtual::ExtendedUpdateSettings updateSettings;
                                       if (slot.maxStepHeight > 0.0f)
                                       {
                                           const float step = static_cast<float>(slot.maxStepHeight);
                                           const float radius = static_cast<float>(slot.radius);
                                           updateSettings.mWalkStairsStepUp = JPH::Vec3(0.0f, step, 0.0f);
                                           updateSettings.mStickToFloorStepDown = JPH::Vec3(0.0f, -step, 0.0f);
                                           // Jolt's defaults (2 cm min forward, 15 cm test) are smaller
                                           // than a typical capsule radius, so a blocked character never
                                           // reaches the ledge top in one stairs attempt.
                                           updateSettings.mWalkStairsMinStepForward = std::max(0.02f, radius);
                                           updateSettings.mWalkStairsStepForwardTest = std::max(0.15f, radius + 0.05f);
                                       }
                                       else
                                       {
                                           // The step-down is the drop of one step at the current horizontal
                                           // speed on the steepest walkable slope, so a walk down a slope stays grounded.
                                           const JPH::Vec3 up = slot.kinematic->GetUp();
                                           const float horizontalSpeed = (vel - vel.Dot(up) * up).Length();
                                           const float cosMaxSlope = slot.kinematic->GetCosMaxSlopeAngle();
                                           const float tanMaxSlope =
                                               cosMaxSlope > 0.0f
                                                   ? std::sqrt(std::max(0.0f, 1.0f - cosMaxSlope * cosMaxSlope)) / cosMaxSlope
                                                   : 0.0f;
                                           const float stepDown = horizontalSpeed * static_cast<float>(deltaTime) * tanMaxSlope;
                                           updateSettings.mWalkStairsStepUp = JPH::Vec3::sZero();
                                           updateSettings.mStickToFloorStepDown = -stepDown * up;
                                       }

                                       slot.kinematic->ExtendedUpdate(static_cast<float>(deltaTime),
                                                                      scaledGravity,
                                                                      updateSettings,
                                                                      bpFilter,
                                                                      olFilter,
                                                                      bodyFilter,
                                                                      shapeFilter,
                                                                      *m_Impl->tempAllocator);
                                   }
                                   else if (slot.dynamicChar)
                                   {
                                       const float separation =
                                           slot.maxStepHeight > 0.0f ? static_cast<float>(slot.maxStepHeight) : 0.1f;
                                       slot.dynamicChar->PostSimulation(separation);
                                   }
                               });
}

void JoltPhysicsBackend::OptimizeBroadphase()
{
    if (!m_Impl || !m_Impl->initialized)
        return;
    m_Impl->physicsSystem.OptimizeBroadPhase();
}

ShapeHandle JoltPhysicsBackend::CreateShape(const ShapeDefinition& definition, const Vector3& bakedScale)
{
    if (!m_Impl || !m_Impl->initialized)
        return {};

    // NOTE: bakedScale is applied here so PhysicsECS can use Transform scale.
    // For shapes that don’t support arbitrary scaling (Plane), bakedScale is ignored.
    auto makeShape = [&](const ShapeDefinition& def, const Vector3& bakedScale) -> std::optional<JPH::ShapeRefC>
    {
        return std::visit(
            [&](auto&& d) -> std::optional<JPH::ShapeRefC>
            {
                using T = std::decay_t<decltype(d)>;
                if constexpr (std::is_same_v<T, SphereShapeDef>)
                {
                    const float32 s = std::max({bakedScale.x, bakedScale.y, bakedScale.z});
                    const float r = static_cast<float>(d.radius * s);
                    if (r <= 0.0f)
                        return std::nullopt;
                    return JPH::ShapeRefC(new JPH::SphereShape(r));
                }
                else if constexpr (std::is_same_v<T, BoxShapeDef>)
                {
                    const Vector3 he(d.halfExtents.x * bakedScale.x, d.halfExtents.y * bakedScale.y, d.halfExtents.z * bakedScale.z);
                    if (he.x < 0.0f || he.y < 0.0f || he.z < 0.0f)
                        return std::nullopt;
                    return JPH::ShapeRefC(new JPH::BoxShape(JPH::Vec3(he.x, he.y, he.z)));
                }
                else if constexpr (std::is_same_v<T, CapsuleShapeDef>)
                {
                    const CapsuleShapeDef scaled = d.Scaled(bakedScale);
                    if (scaled.radius <= 0.0f || scaled.halfHeight <= 0.0f)
                        return std::nullopt;
                    // Jolt capsule is aligned to Y axis by default (cylinder half-height along Y).
                    // If we need X/Z capsules, we can wrap with RotatedTranslatedShape later; for now, Y-only.
                    if (scaled.axis != CapsuleAxis::Y)
                    {
                        Logger::Log::Warning("[Physics] Jolt capsule axis {} not supported yet; using Y axis", (int)scaled.axis);
                    }
                    return JPH::ShapeRefC(new JPH::CapsuleShape(static_cast<float>(scaled.halfHeight), static_cast<float>(scaled.radius)));
                }
                else if constexpr (std::is_same_v<T, PlaneShapeDef>)
                {
                    const Vector3 n = d.normal;
                    const float lenSq = (n.x * n.x) + (n.y * n.y) + (n.z * n.z);
                    if (lenSq <= 0.0f)
                        return std::nullopt;

                    // Normalize for stable distance math.
                    const float len = std::sqrt(lenSq);
                    const float invLen = (len > 0.0f) ? (1.0f / len) : 0.0f;
                    const JPH::Vec3 nn(n.x * invLen, n.y * invLen, n.z * invLen);
                    const float dd = static_cast<float>(d.d) * invLen;

                    // Jolt expects plane constant in the same convention: n . x + c = 0
                    const JPH::Plane p(nn, dd);
                    const float he = (d.halfExtent > 0.0f) ? static_cast<float>(d.halfExtent) : 1000.0f;
                    return JPH::ShapeRefC(new JPH::PlaneShape(p, /*material*/ nullptr, he));
                }
                else if constexpr (std::is_same_v<T, ConvexHullShapeDef>)
                {
                    if (d.points.size() < 4)
                        return std::nullopt;

                    // Jolt has a hard cap; keep it conservative.
                    if (d.points.size() > static_cast<size_t>(JPH::ConvexHullShape::cMaxPointsInHull))
                    {
                        Logger::Log::Warning(
                            "[Physics] Convex hull has {} points (max {}); refusing to create",
                            d.points.size(),
                            (int)JPH::ConvexHullShape::cMaxPointsInHull);
                        return std::nullopt;
                    }

                    JPH::Array<JPH::Vec3> pts;
                    pts.reserve(static_cast<int>(d.points.size()));
                    for (const auto& p : d.points)
                    {
                        pts.push_back(JPH::Vec3(p.x * bakedScale.x, p.y * bakedScale.y, p.z * bakedScale.z));
                    }

                    JPH::ConvexHullShapeSettings settings(pts);
                    JPH::ShapeSettings::ShapeResult res = settings.Create();
                    if (res.HasError())
                    {
                        Logger::Log::Error("[Physics] Failed to create convex hull: {}", res.GetError().c_str());
                        return std::nullopt;
                    }
                    return res.Get();
                }
                else if constexpr (std::is_same_v<T, MeshShapeDef>)
                {
                    if (d.vertices.empty() || d.indices.empty())
                        return std::nullopt;
                    if ((d.indices.size() % 3u) != 0u)
                        return std::nullopt;

                    // Jolt expects CCW triangle winding.
                    JPH::TriangleList tris;
                    tris.reserve(static_cast<int>(d.indices.size() / 3u));

                    for (size_t i = 0; i < d.indices.size(); i += 3u)
                    {
                        const uint32 i0 = d.indices[i + 0];
                        const uint32 i1 = d.indices[i + 1];
                        const uint32 i2 = d.indices[i + 2];
                        if (i0 >= d.vertices.size() || i1 >= d.vertices.size() || i2 >= d.vertices.size())
                            return std::nullopt;

                        const auto& v0 = d.vertices[i0];
                        const auto& v1 = d.vertices[i1];
                        const auto& v2 = d.vertices[i2];

                        const JPH::Vec3 p0(v0.x * bakedScale.x, v0.y * bakedScale.y, v0.z * bakedScale.z);
                        const JPH::Vec3 p1(v1.x * bakedScale.x, v1.y * bakedScale.y, v1.z * bakedScale.z);
                        const JPH::Vec3 p2(v2.x * bakedScale.x, v2.y * bakedScale.y, v2.z * bakedScale.z);
                        tris.push_back(JPH::Triangle(p0, p1, p2));
                    }

                    JPH::MeshShapeSettings settings(tris);
                    JPH::ShapeSettings::ShapeResult res = settings.Create();
                    if (res.HasError())
                    {
                        Logger::Log::Error("[Physics] Failed to create mesh shape: {}", res.GetError().c_str());
                        return std::nullopt;
                    }
                    return res.Get();
                }
                else if constexpr (std::is_same_v<T, CompoundShapeDef>)
                {
                    if (d.children.empty())
                        return std::nullopt;

                    JPH::StaticCompoundShapeSettings settings;
                    settings.mSubShapes.reserve(static_cast<int>(d.children.size()));

                    for (const auto& c : d.children)
                    {
                        const auto baseH = GenerationalVector::Handle(static_cast<uint64_t>(c.shape.Value()));
                        const JPH::ShapeRefC* baseRef = m_Impl->shapes.Get(baseH);
                        if (!baseRef || !baseRef->GetPtr())
                            return std::nullopt;
                        // The ring cells of a child would collide as ground of the compound.
                        if (m_Impl->IsRingedHeightField(baseH.Value()))
                        {
                            Logger::Log::Error("[Physics] A heightfield with an apron cannot be a child of a compound shape. "
                                               "Give the heightfield a body of its own, or leave its apron empty.");
                            return std::nullopt;
                        }

                        JPH::ShapeRefC childShape = *baseRef;

                        // Optional per-child scaling (non-uniform supported).
                        if (!(c.bakedScale.x == 1.0f && c.bakedScale.y == 1.0f && c.bakedScale.z == 1.0f))
                        {
                            const JPH::Vec3 s(c.bakedScale.x, c.bakedScale.y, c.bakedScale.z);
                            JPH::ScaledShapeSettings ss(childShape.GetPtr(), s);
                            JPH::ShapeSettings::ShapeResult scaledRes = ss.Create();
                            if (scaledRes.HasError())
                            {
                                Logger::Log::Error("[Physics] Failed to scale compound child: {}", scaledRes.GetError().c_str());
                                return std::nullopt;
                            }
                            childShape = scaledRes.Get();
                        }

                        const auto& qglm = c.rotation.GetGLM();
                        const JPH::Quat rot(static_cast<float>(qglm.x), static_cast<float>(qglm.y), static_cast<float>(qglm.z), static_cast<float>(qglm.w));
                        const JPH::Vec3 pos(c.position.x, c.position.y, c.position.z);
                        settings.AddShape(pos, rot, childShape.GetPtr());
                    }

                    JPH::ShapeSettings::ShapeResult res = settings.Create();
                    if (res.HasError())
                    {
                        Logger::Log::Error("[Physics] Failed to create compound shape: {}", res.GetError().c_str());
                        return std::nullopt;
                    }
                    return res.Get();
                }
                else if constexpr (std::is_same_v<T, HeightFieldShapeDef>)
                {
                    JPH::ShapeRefC shape = BuildHeightFieldShape(d);
                    if (!shape)
                        return std::nullopt;
                    return shape;
                }
                else if constexpr (std::is_same_v<T, PreparedHeightFieldShapeDef>)
                {
                    const auto* prepared = dynamic_cast<const JoltPreparedHeightFieldShape*>(d.Shape.get());
                    if (!prepared || !prepared->Shape)
                        return std::nullopt;
                    return prepared->Shape;
                }
                else
                {
                    return std::nullopt;
                }
            },
            def);
    };

    auto shapeOpt = makeShape(definition, bakedScale);
    if (!shapeOpt.has_value())
        return {};

    const GenerationalVector::Handle h = m_Impl->shapes.Create(std::move(*shapeOpt));

    // Heightfields remember their creation mapping so UpdateHeightFieldRegion
    // can convert raw provider samples into the shape's local height space.
    if (const auto* hfDef = std::get_if<HeightFieldShapeDef>(&definition))
    {
        Impl::HeightFieldCreationInfo info{hfDef->SampleCount, hfDef->Offset, hfDef->Scale, MakeHeightFieldRing(*hfDef), {}};
        if (info.ring)
            info.apron = hfDef->Apron;
        m_Impl->heightFieldInfoByShapeHandle[h.Value()] = std::move(info);
    }
    else if (const auto* preparedDef = std::get_if<PreparedHeightFieldShapeDef>(&definition))
    {
        const auto* prepared = static_cast<const JoltPreparedHeightFieldShape*>(preparedDef->Shape.get());
        m_Impl->heightFieldInfoByShapeHandle[h.Value()] = Impl::HeightFieldCreationInfo{
            prepared->SampleCount, prepared->Offset, prepared->Scale, prepared->Ring, prepared->Apron};
    }

    return ShapeHandle(h.Value());
}

HeightFieldShapeBuilder JoltPhysicsBackend::GetHeightFieldShapeBuilder() const
{
    return &PrepareJoltHeightFieldShape;
}

void JoltPhysicsBackend::DestroyShape(ShapeHandle shape)
{
    if (!m_Impl)
        return;
    const auto h = GenerationalVector::Handle(static_cast<uint64_t>(shape.Value()));
    if (!m_Impl->shapes.IsValid(h))
        return;
    m_Impl->heightFieldInfoByShapeHandle.erase(h.Value());
    m_Impl->shapes.Destroy(h);
}
bool JoltPhysicsBackend::IsShapeValid(ShapeHandle shape) const
{
    if (!m_Impl)
        return false;
    return m_Impl->shapes.IsValid(GenerationalVector::Handle(static_cast<uint64_t>(shape.Value())));
}

bool JoltPhysicsBackend::UpdateHeightFieldRegion(BodyHandle body, ShapeHandle shape,
                                                 const float32* allSamples, uint32 gridN,
                                                 uint32 x, uint32 z,
                                                 uint32 sizeX, uint32 sizeZ,
                                                 std::span<const float32> apron)
{
    if (!m_Impl || !m_Impl->initialized || !m_Impl->tempAllocator)
        return false;
    if (!allSamples || gridN < 2 || x >= gridN || z >= gridN || sizeX == 0 || sizeZ == 0)
        return false;

    const auto shapeH = GenerationalVector::Handle(static_cast<uint64_t>(shape.Value()));
    const JPH::ShapeRefC* shapeRef = m_Impl->shapes.Get(shapeH);
    if (!shapeRef || !shapeRef->GetPtr() || (*shapeRef)->GetSubType() != JPH::EShapeSubType::HeightField)
        return false;

    const auto bodyH = GenerationalVector::Handle(static_cast<uint64_t>(body.Value()));
    const JPH::BodyID* bodyId = m_Impl->bodies.Get(bodyH);
    if (!bodyId)
        return false;

    const auto infoIt = m_Impl->heightFieldInfoByShapeHandle.find(shapeH.Value());
    if (infoIt == m_Impl->heightFieldInfoByShapeHandle.end())
        return false;
    Impl::HeightFieldCreationInfo& info = infoIt->second;
    if (gridN != info.sampleCount || info.scale.y <= 0.0f)
        return false;

    auto& bi = m_Impl->physicsSystem.GetBodyInterface();
    if (bi.GetShape(*bodyId).GetPtr() != shapeRef->GetPtr())
        return false;

    sizeX = std::min(sizeX, gridN - x);
    sizeZ = std::min(sizeZ, gridN - z);

    // A shape built without a ring has no cells for an apron, and a ringed shape takes an apron of
    // its own size only: the caller rebuilds. A new apron rewrites the whole ringed grid.
    const bool ringed = info.ring != nullptr;
    if (ringed ? (!apron.empty() && apron.size() != HeightFieldApronSize(gridN)) : !apron.empty())
        return false;
    const bool apronChanged = ringed && !std::ranges::equal(info.apron, apron);
    const std::span<const float32> gridSamples(allSamples, static_cast<size_t>(gridN) * gridN);
    const uint32 sourceN = gridN;
    if (ringed)
    {
        gridN = HeightFieldRing::RingedSampleCount(sourceN);
        x = apronChanged ? 0u : x + 1u;
        z = apronChanged ? 0u : z + 1u;
        sizeX = apronChanged ? gridN : sizeX;
        sizeZ = apronChanged ? gridN : sizeZ;
    }

    // The backend owns the shape table; ShapeRefC is const only because Jolt
    // bodies share shapes immutably. This is the one sanctioned mutation site
    // (applied at the step-quiescent physics-init window). Jolt documents a
    // race between SetHeights and concurrent queries; the scheduler's waves
    // keep every query caller out of this window — NavigationBuildSystem, the
    // only one, is ordered after the entire physics pipeline via its
    // PhysicsWriteback dependency. The assert enforces that contract against
    // future violators, including any caller that becomes wave-concurrent.
    assert(m_Impl->activeQueryCount.load(std::memory_order_relaxed) == 0 &&
           "UpdateHeightFieldRegion while a physics query is in flight — Jolt SetHeights races queries");
    auto* hf = const_cast<JPH::HeightFieldShape*>(static_cast<const JPH::HeightFieldShape*>(shapeRef->GetPtr()));

    // SetHeights requires block-aligned regions; the shape's sample count is
    // itself rounded up to a block multiple (cells past gridN are permanent
    // no-collision padding, which the widened write must preserve — Jolt's
    // own constructor pads rounded-up cells with cNoCollisionValue16, so
    // writing cNoCollisionValue there matches creation exactly).
    const uint32 shapeN = hf->GetSampleCount();
    const uint32 blockSize = hf->GetBlockSize();
    // Widen one extra block in the NEGATIVE direction beyond containment:
    // SetHeights re-encodes that border block from decompressed (already
    // quantized) data, which drifts cumulatively over repeated edits along
    // the same boundary — feeding CPU truth for it avoids the drift.
    uint32 x0 = (x / blockSize) * blockSize;
    uint32 z0 = (z / blockSize) * blockSize;
    x0 = x0 >= blockSize ? x0 - blockSize : 0;
    z0 = z0 >= blockSize ? z0 - blockSize : 0;
    const uint32 x1 = std::min(((x + sizeX + blockSize - 1) / blockSize) * blockSize, shapeN);
    const uint32 z1 = std::min(((z + sizeZ + blockSize - 1) / blockSize) * blockSize, shapeN);
    const uint32 spanX = x1 - x0;
    const uint32 spanZ = z1 - z0;

    // Convert raw provider samples into the shape's local height space (the
    // exact mapping used at creation) and pre-check the fixed encode range:
    // SetHeights clamps silently, so exceeding the range must instead reject
    // the in-place path and let the caller rebuild with a re-padded range.
    std::vector<float> localHeights(static_cast<size_t>(spanX) * spanZ);
    float32 localMin = std::numeric_limits<float32>::max();
    float32 localMax = std::numeric_limits<float32>::lowest();
    for (uint32 sz = 0; sz < spanZ; ++sz)
    {
        float* row = localHeights.data() + static_cast<size_t>(sz) * spanX;
        const uint32 gz = z0 + sz;
        for (uint32 sx = 0; sx < spanX; ++sx)
        {
            const uint32 gx = x0 + sx;
            if (gx >= gridN || gz >= gridN)
            {
                row[sx] = JPH::HeightFieldShapeConstants::cNoCollisionValue;
                continue;
            }
            const float32 raw = ringed ? HeightFieldRing::RingedSample(gridSamples, apron, sourceN, gx, gz)
                                       : allSamples[static_cast<size_t>(gz) * gridN + gx];
            if (raw == JPH::HeightFieldShapeConstants::cNoCollisionValue)
            {
                row[sx] = raw;
                continue;
            }
            const float32 local = info.offset.y + info.scale.y * raw;
            row[sx] = local;
            localMin = std::min(localMin, local);
            localMax = std::max(localMax, local);
        }
    }
    if (localMin <= localMax &&
        (localMin < hf->GetMinHeightValue() || localMax > hf->GetMaxHeightValue()))
        return false;

    // Capture the pre-mutation center of mass: NotifyShapeChanged needs it to
    // keep the body's position bookkeeping consistent.
    const JPH::Vec3 prevCOM = hf->GetCenterOfMass();

    hf->SetHeights(x0, z0, spanX, spanZ, localHeights.data(), spanX, *m_Impl->tempAllocator);
    if (apronChanged)
        info.apron.assign(apron.begin(), apron.end());

    // Mandatory: SetHeights rebuilds the shape's local bounds, but the body's
    // broadphase AABB only refreshes via NotifyShapeChanged. Without it,
    // raised terrain is invisible to queries/collision until a full rebuild.
    bi.NotifyShapeChanged(*bodyId, prevCOM, /*inUpdateMassProperties*/ false, JPH::EActivation::DontActivate);
    return true;
}

void JoltPhysicsBackend::ActivateBodiesInAABB(const WorldBox& worldBox)
{
    if (!m_Impl || !m_Impl->initialized)
        return;

    const std::vector<BodyInBox> bodies = FindBodiesInBox(m_Impl->physicsSystem, worldBox);
    std::vector<JPH::BodyID> ids;
    ids.reserve(bodies.size());
    for (const BodyInBox& found : bodies)
        ids.push_back(found.Id);
    if (!ids.empty())
        m_Impl->physicsSystem.GetBodyInterface().ActivateBodies(ids.data(), static_cast<int>(ids.size()));
}

void JoltPhysicsBackend::GetDynamicBodiesInAABB(const WorldBox& worldBox, std::vector<BodyBounds>& outBodies) const
{
    outBodies.clear();
    if (!m_Impl || !m_Impl->initialized)
        return;

    for (const BodyInBox& found : FindBodiesInBox(m_Impl->physicsSystem, worldBox))
    {
        BodyHandle handle;
        if (!found.IsDynamic || !m_Impl->TryMapBodyIdToHandle_MainThread(found.Id, handle))
            continue;
        outBodies.push_back({handle, found.Bounds});
    }
}

float32 JoltPhysicsBackend::GetContactDistance() const
{
    if (!m_Impl || !m_Impl->initialized)
        return 0.0f;
    return m_Impl->physicsSystem.GetPhysicsSettings().mSpeculativeContactDistance;
}

BodyHandle JoltPhysicsBackend::CreateBody(const BodySettings& settings)
{
    if (!m_Impl || !m_Impl->initialized)
        return {};

    // Resolve shape
    const auto shapeH = GenerationalVector::Handle(static_cast<uint64_t>(settings.shape.Value()));
    const JPH::ShapeRefC* shapeRef = m_Impl->shapes.Get(shapeH);
    if (!shapeRef || !shapeRef->GetPtr())
        return {};

    JPH::EMotionType mt = JPH::EMotionType::Dynamic;
    switch (settings.motionType)
    {
    case MotionType::Static:
        mt = JPH::EMotionType::Static;
        break;
    case MotionType::Kinematic:
        mt = JPH::EMotionType::Kinematic;
        break;
    case MotionType::Dynamic:
    default:
        mt = JPH::EMotionType::Dynamic;
        break;
    }

    // Quaternion is stored as (w,x,y,z) in GLM; Jolt is (x,y,z,w)
    const auto& qglm = settings.rotation.GetGLM();
    const JPH::Quat rot(static_cast<float>(qglm.x), static_cast<float>(qglm.y), static_cast<float>(qglm.z), static_cast<float>(qglm.w));
    const JPH::RVec3 pos = ToJoltPos(settings.position);

    const JPH::ObjectLayer layer = static_cast<JPH::ObjectLayer>(settings.layer);

    JPH::ShapeRefC bodyShape = *shapeRef;
    const JPH::Vec3 comOffset(settings.centerOfMassOffset.x, settings.centerOfMassOffset.y, settings.centerOfMassOffset.z);
    // The ring cells of a wrapped heightfield would collide as ground of the body.
    if (!comOffset.IsNearZero() && m_Impl->IsRingedHeightField(shapeH.Value()))
    {
        Logger::Log::Error("[Physics] A body with a center of mass offset cannot have a heightfield with an apron as its "
                           "shape. Set the offset to zero, or leave the apron empty.");
        return {};
    }
    if (!comOffset.IsNearZero())
    {
        JPH::OffsetCenterOfMassShapeSettings offsetSettings(comOffset, bodyShape.GetPtr());
        JPH::ShapeSettings::ShapeResult offsetResult = offsetSettings.Create();
        if (offsetResult.HasError())
        {
            Logger::Log::Error("[Physics] Failed to offset center of mass: {}", offsetResult.GetError().c_str());
            return {};
        }
        bodyShape = offsetResult.Get();
    }

    JPH::BodyCreationSettings bcs(bodyShape.GetPtr(), pos, rot, mt, layer);
    bcs.mIsSensor = settings.isSensor;
    bcs.mAllowSleeping = settings.allowSleep;
    bcs.mLinearDamping = static_cast<float>(settings.linearDamping);
    bcs.mAngularDamping = static_cast<float>(settings.angularDamping);
    bcs.mGravityFactor = static_cast<float>(settings.gravityScale);
    bcs.mFriction = static_cast<float>(std::max(0.0f, settings.friction));
    bcs.mRestitution = static_cast<float>(std::clamp(settings.restitution, 0.0f, 1.0f));
    bcs.mUserData = static_cast<uint64_t>(settings.userData);
    bcs.mLinearVelocity = JPH::Vec3(settings.linearVelocity.x, settings.linearVelocity.y, settings.linearVelocity.z);
    bcs.mAngularVelocity = JPH::Vec3(settings.angularVelocity.x, settings.angularVelocity.y, settings.angularVelocity.z);
    bcs.mMotionQuality = settings.continuousCollision ? JPH::EMotionQuality::LinearCast : JPH::EMotionQuality::Discrete;
    // Jolt removes the contacts with the edges inside this body's surface when either body of a pair asks.
    bcs.mEnhancedInternalEdgeRemoval = HasTriangleSurface(*bodyShape);

    // Mass override (dynamic only). If mass <= 0, let Jolt compute from shape.
    if (mt == JPH::EMotionType::Dynamic && settings.mass > 0.0f)
    {
        bcs.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
        bcs.mMassPropertiesOverride.mMass = static_cast<float>(settings.mass);
    }

    auto& bi = m_Impl->physicsSystem.GetBodyInterface();
    JPH::Body* body = bi.CreateBody(bcs);
    if (!body)
        return {};

    const JPH::BodyID id = body->GetID();
    const GenerationalVector::Handle h = m_Impl->bodies.Create(id);

    // Store reverse mapping for query results (BodyID -> handle)
    const uint32_t key = id.GetIndexAndSequenceNumber();
    m_Impl->bodyHandleByBodyIdKey[key] = h.Value();

    // Snapshot what the contact-modify callback is allowed to see. Written
    // before the body enters the simulation, so no worker can observe a
    // half-filled entry.
    if (const uint32_t bodyIndex = id.GetIndex(); bodyIndex < m_Impl->contactBodyData.size())
    {
        ContactBody& data = m_Impl->contactBodyData[bodyIndex];
        data.body = BodyHandle(h.Value());
        data.userData = settings.userData;
        data.contactFlags = settings.contactFlags;
        data.materialIndex = settings.materialIndex;
        data.friction = settings.friction;
        data.restitution = settings.restitution;

        // A ring is in the space of its shape, so only a body with the ringed shape itself as its shape has it.
        const auto info = m_Impl->heightFieldInfoByShapeHandle.find(shapeH.Value());
        if (info != m_Impl->heightFieldInfoByShapeHandle.end() && bodyShape->GetSubType() == JPH::EShapeSubType::HeightField)
            m_Impl->heightFieldRingByBody[bodyIndex] = info->second.ring;
    }

    const JPH::EActivation act =
        (settings.startAwake && mt != JPH::EMotionType::Static) ? JPH::EActivation::Activate : JPH::EActivation::DontActivate;
    bi.AddBody(id, act);

    return BodyHandle(h.Value());
}

void JoltPhysicsBackend::DestroyBody(BodyHandle body)
{
    if (!m_Impl || !m_Impl->initialized)
        return;

    const auto h = GenerationalVector::Handle(static_cast<uint64_t>(body.Value()));
    JPH::BodyID* id = m_Impl->bodies.Get(h);
    if (!id)
        return;

    auto& bi = m_Impl->physicsSystem.GetBodyInterface();
    bi.RemoveBody(*id);
    bi.DestroyBody(*id);

    // Cleared after removal from the simulation: the slot is reused by the
    // next body Jolt hands out at this index.
    if (const uint32_t bodyIndex = id->GetIndex(); bodyIndex < m_Impl->contactBodyData.size())
    {
        m_Impl->contactBodyData[bodyIndex] = ContactBody{};
        m_Impl->heightFieldRingByBody[bodyIndex] = nullptr;
    }

    m_Impl->bodyHandleByBodyIdKey.erase(id->GetIndexAndSequenceNumber());
    m_Impl->bodies.Destroy(h);
}

bool JoltPhysicsBackend::IsBodyValid(BodyHandle body) const
{
    if (!m_Impl)
        return false;
    return m_Impl->bodies.IsValid(GenerationalVector::Handle(static_cast<uint64_t>(body.Value())));
}

Transform JoltPhysicsBackend::GetBodyTransform(BodyHandle body) const
{
    Transform out{};
    if (!m_Impl || !m_Impl->initialized)
        return out;

    const auto h = GenerationalVector::Handle(static_cast<uint64_t>(body.Value()));
    const JPH::BodyID* id = m_Impl->bodies.Get(h);
    if (!id)
        return out;

    const auto& bi = m_Impl->physicsSystem.GetBodyInterface();
    const JPH::RVec3 p = bi.GetPosition(*id);
    const JPH::Quat q = bi.GetRotation(*id);

    out.position = FromJoltPos(p);
    out.rotation = Quaternion(static_cast<float32>(q.GetW()), static_cast<float32>(q.GetX()), static_cast<float32>(q.GetY()), static_cast<float32>(q.GetZ()));
    return out;
}

WorldPosition JoltPhysicsBackend::GetCenterOfMassPosition(BodyHandle body) const
{
    if (!m_Impl || !m_Impl->initialized)
        return {};
    const JPH::BodyID* id = m_Impl->bodies.Get(GenerationalVector::Handle(static_cast<uint64_t>(body.Value())));
    if (!id)
        return {};
    return FromJoltPos(m_Impl->physicsSystem.GetBodyInterface().GetCenterOfMassPosition(*id));
}

void JoltPhysicsBackend::SetBodyTransform(BodyHandle body, const Transform& transform, ActivationMode activation)
{
    if (!m_Impl || !m_Impl->initialized)
        return;

    const auto h = GenerationalVector::Handle(static_cast<uint64_t>(body.Value()));
    const JPH::BodyID* id = m_Impl->bodies.Get(h);
    if (!id)
        return;

    const auto& qglm = transform.rotation.GetGLM();
    const JPH::Quat rot(static_cast<float>(qglm.x), static_cast<float>(qglm.y), static_cast<float>(qglm.z), static_cast<float>(qglm.w));
    const JPH::RVec3 pos = ToJoltPos(transform.position);

    auto& bi = m_Impl->physicsSystem.GetBodyInterface();
    const JPH::EActivation act = (activation == ActivationMode::Activate) ? JPH::EActivation::Activate : JPH::EActivation::DontActivate;
    bi.SetPositionAndRotation(*id, pos, rot, act);
}

void JoltPhysicsBackend::MoveKinematic(BodyHandle body, const Transform& target, float32 deltaTime)
{
    if (!m_Impl || !m_Impl->initialized)
        return;

    const auto h = GenerationalVector::Handle(static_cast<uint64_t>(body.Value()));
    const JPH::BodyID* id = m_Impl->bodies.Get(h);
    if (!id)
        return;

    const auto& qglm = target.rotation.GetGLM();
    const JPH::Quat rot(static_cast<float>(qglm.x), static_cast<float>(qglm.y), static_cast<float>(qglm.z), static_cast<float>(qglm.w));
    const JPH::RVec3 pos = ToJoltPos(target.position);

    // BodyInterface (not Body) so a sleeping platform is woken; Body::MoveKinematic
    // documents that setting a pose on a sleeping body without waking it is illegal.
    auto& bi = m_Impl->physicsSystem.GetBodyInterface();
    bi.MoveKinematic(*id, pos, rot, static_cast<float>(deltaTime));
}

Vector3 JoltPhysicsBackend::GetLinearVelocity(BodyHandle body) const
{
    if (!m_Impl || !m_Impl->initialized)
        return {};
    const auto h = GenerationalVector::Handle(static_cast<uint64_t>(body.Value()));
    const JPH::BodyID* id = m_Impl->bodies.Get(h);
    if (!id)
        return {};

    const auto& bi = m_Impl->physicsSystem.GetBodyInterface();
    const JPH::Vec3 v = bi.GetLinearVelocity(*id);
    return Vector3(static_cast<float32>(v.GetX()), static_cast<float32>(v.GetY()), static_cast<float32>(v.GetZ()));
}

void JoltPhysicsBackend::GetLinearVelocities(std::span<const BodyHandle> bodies, std::span<Vector3> outVelocities) const
{
    std::fill(outVelocities.begin(), outVelocities.end(), Vector3{});
    if (!m_Impl || !m_Impl->initialized || bodies.empty())
        return;
    // Every body mutex is read-locked once for the batch, so the count of locks does not grow with the bodies.
    const JPH::BodyLockInterface& locks = m_Impl->physicsSystem.GetBodyLockInterface();
    const JPH::BodyLockInterface::MutexMask allBodies = locks.GetAllBodiesMutexMask();
    locks.LockRead(allBodies);
    for (std::size_t index = 0; index < bodies.size(); ++index)
    {
        const JPH::BodyID* id =
            m_Impl->bodies.Get(GenerationalVector::Handle(static_cast<uint64_t>(bodies[index].Value())));
        const JPH::Body* body = id ? locks.TryGetBody(*id) : nullptr;
        if (!body)
            continue;
        const JPH::Vec3 velocity = body->GetLinearVelocity();
        outVelocities[index] = Vector3(static_cast<float32>(velocity.GetX()), static_cast<float32>(velocity.GetY()),
                                       static_cast<float32>(velocity.GetZ()));
    }
    locks.UnlockRead(allBodies);
}

void JoltPhysicsBackend::SetLinearVelocity(BodyHandle body, const Vector3& velocity)
{
    if (!m_Impl || !m_Impl->initialized)
        return;
    const auto h = GenerationalVector::Handle(static_cast<uint64_t>(body.Value()));
    const JPH::BodyID* id = m_Impl->bodies.Get(h);
    if (!id)
        return;

    auto& bi = m_Impl->physicsSystem.GetBodyInterface();
    bi.SetLinearVelocity(*id, JPH::Vec3(velocity.x, velocity.y, velocity.z));
}

Vector3 JoltPhysicsBackend::GetAngularVelocity(BodyHandle body) const
{
    if (!m_Impl || !m_Impl->initialized)
        return {};
    const auto h = GenerationalVector::Handle(static_cast<uint64_t>(body.Value()));
    const JPH::BodyID* id = m_Impl->bodies.Get(h);
    if (!id)
        return {};
    const auto& bi = m_Impl->physicsSystem.GetBodyInterface();
    const JPH::Vec3 v = bi.GetAngularVelocity(*id);
    return Vector3(static_cast<float32>(v.GetX()), static_cast<float32>(v.GetY()), static_cast<float32>(v.GetZ()));
}

void JoltPhysicsBackend::SetAngularVelocity(BodyHandle body, const Vector3& velocity)
{
    if (!m_Impl || !m_Impl->initialized)
        return;
    const auto h = GenerationalVector::Handle(static_cast<uint64_t>(body.Value()));
    const JPH::BodyID* id = m_Impl->bodies.Get(h);
    if (!id)
        return;
    auto& bi = m_Impl->physicsSystem.GetBodyInterface();
    bi.SetAngularVelocity(*id, JPH::Vec3(velocity.x, velocity.y, velocity.z));
}

void JoltPhysicsBackend::AddForce(BodyHandle body, const Vector3& force)
{
    if (!m_Impl || !m_Impl->initialized)
        return;
    const auto h = GenerationalVector::Handle(static_cast<uint64_t>(body.Value()));
    const JPH::BodyID* id = m_Impl->bodies.Get(h);
    if (!id)
        return;
    auto& bi = m_Impl->physicsSystem.GetBodyInterface();
    bi.AddForce(*id, JPH::Vec3(force.x, force.y, force.z), JPH::EActivation::Activate);
}

void JoltPhysicsBackend::AddForceAtPosition(BodyHandle body, const Vector3& force, const WorldPosition& worldPosition)
{
    if (!m_Impl || !m_Impl->initialized)
        return;
    const auto h = GenerationalVector::Handle(static_cast<uint64_t>(body.Value()));
    const JPH::BodyID* id = m_Impl->bodies.Get(h);
    if (!id)
        return;
    auto& bi = m_Impl->physicsSystem.GetBodyInterface();
    bi.AddForce(*id, JPH::Vec3(force.x, force.y, force.z), ToJoltPos(worldPosition), JPH::EActivation::Activate);
}

void JoltPhysicsBackend::AddTorque(BodyHandle body, const Vector3& torque)
{
    if (!m_Impl || !m_Impl->initialized)
        return;
    const auto h = GenerationalVector::Handle(static_cast<uint64_t>(body.Value()));
    const JPH::BodyID* id = m_Impl->bodies.Get(h);
    if (!id)
        return;
    auto& bi = m_Impl->physicsSystem.GetBodyInterface();
    bi.AddTorque(*id, JPH::Vec3(torque.x, torque.y, torque.z), JPH::EActivation::Activate);
}

void JoltPhysicsBackend::AddImpulse(BodyHandle body, const Vector3& impulse)
{
    if (!m_Impl || !m_Impl->initialized)
        return;
    const auto h = GenerationalVector::Handle(static_cast<uint64_t>(body.Value()));
    const JPH::BodyID* id = m_Impl->bodies.Get(h);
    if (!id)
        return;
    auto& bi = m_Impl->physicsSystem.GetBodyInterface();
    bi.AddImpulse(*id, JPH::Vec3(impulse.x, impulse.y, impulse.z));
}

void JoltPhysicsBackend::AddImpulseAtPosition(BodyHandle body, const Vector3& impulse, const WorldPosition& worldPosition)
{
    if (!m_Impl || !m_Impl->initialized)
        return;
    const auto h = GenerationalVector::Handle(static_cast<uint64_t>(body.Value()));
    const JPH::BodyID* id = m_Impl->bodies.Get(h);
    if (!id)
        return;
    auto& bi = m_Impl->physicsSystem.GetBodyInterface();
    bi.AddImpulse(*id, JPH::Vec3(impulse.x, impulse.y, impulse.z), ToJoltPos(worldPosition));
}

namespace
{
// Scope guard for the query/mutation debug contract (see Impl::activeQueryCount).
struct ActiveQueryScope
{
    std::atomic<int32_t>& Count;
    explicit ActiveQueryScope(std::atomic<int32_t>& count) : Count(count)
    {
        Count.fetch_add(1, std::memory_order_relaxed);
    }
    ~ActiveQueryScope() { Count.fetch_sub(1, std::memory_order_relaxed); }
};

// The broad-phase trees a query's layer mask reaches: object layer 0 lives in the Static tree and
// every other layer in the Dynamic tree (GE_BroadPhaseLayerInterface).
class QueryBroadPhaseLayerFilter final : public JPH::BroadPhaseLayerFilter
{
public:
    explicit QueryBroadPhaseLayerFilter(const CollisionFilter& filter) : m_LayerMask(filter.layerMask) {}
    bool ShouldCollide(JPH::BroadPhaseLayer layer) const override
    {
        constexpr uint32 kStaticBit = 1u << static_cast<uint32>(Layers::Static);
        return (m_LayerMask & (layer == BroadPhaseLayers::Static ? kStaticBit : ~kStaticBit)) != 0u;
    }
private:
    uint32 m_LayerMask;
};

class QueryLayerFilter final : public JPH::ObjectLayerFilter
{
public:
    explicit QueryLayerFilter(const CollisionFilter& filter) : m_Filter(filter) {}
    bool ShouldCollide(JPH::ObjectLayer layer) const override { return m_Filter.PassesLayer(layer); }
private:
    const CollisionFilter& m_Filter;
};

class QueryBodyFilter final : public JPH::BodyFilter
{
public:
    explicit QueryBodyFilter(bool ignoreSensors) : m_IgnoreSensors(ignoreSensors) {}
    bool ShouldCollideLocked(const JPH::Body& body) const override
    {
        return !m_IgnoreSensors || !body.IsSensor();
    }
private:
    bool m_IgnoreSensors;
};

// A query snapshots the ring and transform while Jolt has the body read lock.
class HeightFieldQueryBounds
{
public:
    explicit HeightFieldQueryBounds(std::span<const std::shared_ptr<const HeightFieldRing>> rings) : m_Rings(rings) {}

    void SetBody(const JPH::Body& body)
    {
        m_Ring = RingForBody(m_Rings, body);
        if (m_Ring)
            m_WorldToField = body.GetInverseCenterOfMassTransform();
    }

    bool Includes(JPH::RVec3Arg point) const
    {
        return !m_Ring || !IsPastHeightFieldBorder(*m_Ring, m_WorldToField, point);
    }

private:
    std::span<const std::shared_ptr<const HeightFieldRing>> m_Rings;
    std::shared_ptr<const HeightFieldRing> m_Ring;
    JPH::RMat44 m_WorldToField = JPH::RMat44::sIdentity();
};

class HeightFieldRayCollector final : public JPH::CastRayCollector
{
public:
    HeightFieldRayCollector(JPH::CastRayCollector& next, const JPH::RRayCast& ray,
                            std::span<const std::shared_ptr<const HeightFieldRing>> rings)
        : m_Next(next), m_Ray(ray), m_Bounds(rings)
    {
    }

    void OnBody(const JPH::Body& body) override { m_Bounds.SetBody(body); }

    void AddHit(const JPH::RayCastResult& hit) override
    {
        if (!m_Bounds.Includes(m_Ray.GetPointOnRay(hit.mFraction)))
            return;
        m_Next.AddHit(hit);
        UpdateEarlyOutFraction(m_Next.GetEarlyOutFraction());
    }

private:
    JPH::CastRayCollector& m_Next;
    const JPH::RRayCast& m_Ray;
    HeightFieldQueryBounds m_Bounds;
};

// Keeps each body's nearest hit along a ray: a mesh or a compound reports one hit per triangle or
// child it crosses, and RayCastAll returns bodies, not surface crossings.
class NearestHitPerBodyCollector final : public JPH::CastRayCollector
{
public:
    std::vector<JPH::RayCastResult> hits;

    void AddHit(const JPH::RayCastResult& hit) override
    {
        for (JPH::RayCastResult& kept : hits)
        {
            if (kept.mBodyID == hit.mBodyID)
            {
                if (hit.mFraction < kept.mFraction)
                    kept = hit;
                return;
            }
        }
        hits.push_back(hit);
    }
};

// Nearest first; equal distances by body id, so the order does not follow the broad phase's tree
// layout, which changes when the broad phase is rebuilt.
bool IsNearerHit(const JPH::RayCastResult& a, const JPH::RayCastResult& b)
{
    if (a.mFraction != b.mFraction)
        return a.mFraction < b.mFraction;
    return a.mBodyID < b.mBodyID;
}

// The ray a query casts: the direction normalised and scaled to maxDistance, so a hit's fraction
// times maxDistance is its distance. False for a zero direction.
bool MakeQueryRay(const RayCastQuery& query, JPH::RRayCast& outRay)
{
    const Vector3 dir = query.direction;
    const float32 lenSq = dir.x * dir.x + dir.y * dir.y + dir.z * dir.z;
    if (lenSq <= 0.0f)
        return false;

    const float32 scale = query.maxDistance / std::sqrt(lenSq);
    outRay.mOrigin = ToJoltPos(query.origin);
    outRay.mDirection = JPH::Vec3(dir.x * scale, dir.y * scale, dir.z * scale);
    return true;
}
} // namespace

RayCastResult JoltPhysicsBackend::Impl::RayHit(const JPH::RRayCast& ray, float32 maxDistance,
                                               const JPH::RayCastResult& hit) const
{
    RayCastResult result;
    const auto it = bodyHandleByBodyIdKey.find(hit.mBodyID.GetIndexAndSequenceNumber());
    if (it != bodyHandleByBodyIdKey.end())
        result.body = BodyHandle(it->second);

    const JPH::RVec3 p = ray.GetPointOnRay(hit.mFraction);
    result.hitPoint = FromJoltPos(p);
    result.distance = maxDistance * static_cast<float32>(hit.mFraction);

    JPH::BodyLockRead lock(physicsSystem.GetBodyLockInterface(), hit.mBodyID);
    if (lock.Succeeded())
    {
        const JPH::Body& b = lock.GetBody();
        const JPH::Vec3 n = b.GetWorldSpaceSurfaceNormal(hit.mSubShapeID2, p);
        result.hitNormal = Vector3(static_cast<float32>(n.GetX()), static_cast<float32>(n.GetY()), static_cast<float32>(n.GetZ()));
        result.userData = static_cast<uint64>(b.GetUserData());
    }
    return result;
}

bool JoltPhysicsBackend::RayCast(const RayCastQuery& query, RayCastResult& outResult) const
{
    outResult = {};
    if (!m_Impl || !m_Impl->initialized)
        return false;
    ActiveQueryScope queryScope(m_Impl->activeQueryCount);

    JPH::RRayCast ray;
    if (!MakeQueryRay(query, ray))
        return false;

    JPH::ClosestHitCollisionCollector<JPH::CastRayCollector> closest;
    HeightFieldRayCollector collector(closest, ray, m_Impl->heightFieldRingByBody);
    JPH::RayCastSettings settings;
    settings.mBackFaceModeTriangles = JPH::EBackFaceMode::CollideWithBackFaces;
    m_Impl->physicsSystem.GetNarrowPhaseQuery().CastRay(ray, settings, collector,
                                                        QueryBroadPhaseLayerFilter(query.filter),
                                                        QueryLayerFilter(query.filter),
                                                        QueryBodyFilter(query.filter.ignoreSensors));
    if (!closest.HadHit())
        return false;

    outResult = m_Impl->RayHit(ray, query.maxDistance, closest.mHit);
    return true;
}

bool JoltPhysicsBackend::RayCastAll(const RayCastQuery& query, std::vector<RayCastResult>& outResults, uint32 maxResults) const
{
    outResults.clear();
    if (!m_Impl || !m_Impl->initialized || maxResults == 0)
        return false;
    ActiveQueryScope queryScope(m_Impl->activeQueryCount);

    JPH::RRayCast ray;
    if (!MakeQueryRay(query, ray))
        return false;

    // Convex shapes are solid, and back faces are not hit.
    NearestHitPerBodyCollector nearest;
    HeightFieldRayCollector collector(nearest, ray, m_Impl->heightFieldRingByBody);
    m_Impl->physicsSystem.GetNarrowPhaseQuery().CastRay(ray, JPH::RayCastSettings{}, collector,
                                                        QueryBroadPhaseLayerFilter(query.filter),
                                                        QueryLayerFilter(query.filter),
                                                        QueryBodyFilter(query.filter.ignoreSensors));

    std::vector<JPH::RayCastResult>& hits = nearest.hits;
    std::sort(hits.begin(), hits.end(), IsNearerHit);
    hits.resize(std::min<size_t>(hits.size(), maxResults));

    outResults.reserve(hits.size());
    for (const JPH::RayCastResult& hit : hits)
        outResults.push_back(m_Impl->RayHit(ray, query.maxDistance, hit));
    return !outResults.empty();
}

bool JoltPhysicsBackend::BoxOverlap(const BoxOverlapQuery& query, std::vector<OverlapResult>& outResults, uint32 maxResults) const
{
    outResults.clear();
    if (!m_Impl || !m_Impl->initialized || maxResults == 0)
        return false;

    const auto finite = [](const Vector3& v)
    {
        return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
    };
    const auto& q = query.rotation.GetGLM();
    const double lengthSq = double(q.x) * q.x + double(q.y) * q.y + double(q.z) * q.z + double(q.w) * q.w;
    const WorldPosition& c = query.center;
    if (!std::isfinite(c.X) || !std::isfinite(c.Y) || !std::isfinite(c.Z) || !finite(query.halfExtents) ||
        query.halfExtents.x <= 0.0f || query.halfExtents.y <= 0.0f || query.halfExtents.z <= 0.0f ||
        !std::isfinite(lengthSq) || lengthSq <= 0.0f)
        return false;

    ActiveQueryScope queryScope(m_Impl->activeQueryCount);
    class QueryLayerFilter final : public JPH::ObjectLayerFilter
    {
    public:
        explicit QueryLayerFilter(const CollisionFilter& filter) : m_Filter(filter) {}
        bool ShouldCollide(JPH::ObjectLayer layer) const override { return m_Filter.PassesLayer(layer); }
    private:
        const CollisionFilter& m_Filter;
    } layerFilter(query.filter);

    class QueryBodyFilter final : public JPH::BodyFilter
    {
    public:
        explicit QueryBodyFilter(bool ignoreSensors) : m_IgnoreSensors(ignoreSensors) {}
        bool ShouldCollideLocked(const JPH::Body& body) const override
        {
            return !m_IgnoreSensors || !body.IsSensor();
        }
    private:
        bool m_IgnoreSensors;
    } bodyFilter(query.filter.ignoreSensors);

    class OverlapCollector final : public JPH::CollideShapeCollector
    {
    public:
        struct Hit { JPH::BodyID body; uint64 userData; };
        std::vector<Hit> hits;
        OverlapCollector(uint32 max, JPH::RVec3Arg center, std::span<const std::shared_ptr<const HeightFieldRing>> rings)
            : m_MaxCount(max), m_Center(center), m_Bounds(rings)
        {
        }

        void OnBody(const JPH::Body& body) override
        {
            // NarrowPhaseQuery holds the body read lock here; AddHit runs after
            // releasing it, with the transformed shape kept alive by Jolt.
            m_UserData = static_cast<uint64>(body.GetUserData());
            m_Bounds.SetBody(body);
        }

        void AddHit(const JPH::CollideShapeResult& hit) override
        {
            if (ShouldEarlyOut() || !m_Bounds.Includes(m_Center + JPH::RVec3(hit.mContactPointOn2)) || std::any_of(hits.begin(), hits.end(), [&](const Hit& old)
                { return old.body == hit.mBodyID2; }))
                return;
            // A mesh/compound may report several contacts for one body. Count
            // native bodies, including those without an engine BodyHandle.
            hits.push_back({hit.mBodyID2, m_UserData});
            if (hits.size() >= m_MaxCount)
                ForceEarlyOut();
        }
    private:
        uint32 m_MaxCount;
        JPH::RVec3 m_Center;
        HeightFieldQueryBounds m_Bounds;
        uint64 m_UserData = 0;
    };

    // Broadphase bounds are only candidates: a heightfield's remote peak must
    // not obstruct empty space above a low part of that same body.
    const JPH::BoxShape box(JPH::Vec3(query.halfExtents.x, query.halfExtents.y, query.halfExtents.z), 0.0f);
    const double inverseLength = 1.0 / std::sqrt(lengthSq);
    const JPH::Quat rotation(static_cast<float>(q.x * inverseLength), static_cast<float>(q.y * inverseLength),
                             static_cast<float>(q.z * inverseLength), static_cast<float>(q.w * inverseLength));
    const JPH::RVec3 center = ToJoltPos(c);
    JPH::CollideShapeSettings settings;
    // Overlap has no travel direction; both sides of a mesh can obstruct it.
    settings.mBackFaceMode = JPH::EBackFaceMode::CollideWithBackFaces;
    OverlapCollector collector(maxResults, center, m_Impl->heightFieldRingByBody);
    m_Impl->physicsSystem.GetNarrowPhaseQuery().CollideShape(
        &box, JPH::Vec3::sReplicate(1.0f), JPH::RMat44::sRotationTranslation(rotation, center),
        settings, center, collector, {}, layerFilter, bodyFilter);

    outResults.reserve(collector.hits.size());
    for (const auto& hit : collector.hits)
    {
        OverlapResult result;

        const uint32_t key = hit.body.GetIndexAndSequenceNumber();
        auto it = m_Impl->bodyHandleByBodyIdKey.find(key);
        if (it != m_Impl->bodyHandleByBodyIdKey.end())
            result.body = BodyHandle(it->second);

        result.userData = hit.userData;
        outResults.push_back(result);
    }

    return !outResults.empty();
}

void JoltPhysicsBackend::SetContactModifyCallback(ContactModifyCallback callback, void* context)
{
    if (!m_Impl)
        return;
    m_Impl->contactModifyCallback = callback;
    m_Impl->contactModifyContext = context;
}

void JoltPhysicsBackend::SetBodyContactFlags(BodyHandle body, uint32 contactFlags)
{
    if (!m_Impl || !m_Impl->initialized)
        return;

    const auto h = GenerationalVector::Handle(static_cast<uint64_t>(body.Value()));
    const JPH::BodyID* id = m_Impl->bodies.Get(h);
    if (!id)
        return;

    // Same main-thread-only contract as the creation-time snapshot: this writes
    // the side table workers read during Step, and the two never overlap.
    if (const uint32_t bodyIndex = id->GetIndex(); bodyIndex < m_Impl->contactBodyData.size())
        m_Impl->contactBodyData[bodyIndex].contactFlags = contactFlags;
}

void JoltPhysicsBackend::SetContactCallback(ContactCallback callback)
{
    if (!m_Impl)
        return;
    m_Impl->contactCallback = std::move(callback);
}

void JoltPhysicsBackend::SetTriggerCallback(TriggerCallback callback)
{
    if (!m_Impl)
        return;
    m_Impl->triggerCallback = std::move(callback);
}

void JoltPhysicsBackend::ProcessEvents()
{
    if (!m_Impl || !m_Impl->initialized)
        return;

    // Drain raw events captured from worker threads.
    // Caching and callback dispatch happen here, single-threaded, on whichever
    // thread drove the step that produced them.
    Impl::RawEvent re{};
    while (m_Impl->rawEvents.try_dequeue(re))
    {
        switch (re.type)
        {
        case Impl::RawEventType::ContactAdded:
        case Impl::RawEventType::ContactPersisted:
        {
            // Update cache for removals (and to provide stable payloads).
            Impl::CachedPair c{};
            c.body1 = re.body1;
            c.body2 = re.body2;
            (void)m_Impl->TryMapBodyIdToHandle_MainThread(re.body1, c.handle1);
            (void)m_Impl->TryMapBodyIdToHandle_MainThread(re.body2, c.handle2);
            c.userData1 = re.userData1;
            c.userData2 = re.userData2;
            c.isSensor = re.isSensor;
            c.body1IsSensor = re.body1IsSensor;
            c.body2IsSensor = re.body2IsSensor;
            c.lastPoint = re.point;
            c.lastNormal = re.normal;
            const bool isNewPair = !m_Impl->pairCache.contains(re.pair);
            m_Impl->pairCache[re.pair] = c;

            if (re.isSensor)
            {
                // Trigger enter/stay. For now we emit only enter on ContactAdded.
                if (!m_Impl->triggerCallback)
                    break;
                if (!isNewPair)
                    break;

                const bool body1Trigger = re.body1IsSensor; // if both are sensors, treat body1 as trigger
                TriggerEvent e{};
                e.trigger = body1Trigger ? c.handle1 : c.handle2;
                e.other = body1Trigger ? c.handle2 : c.handle1;
                e.triggerUserData = body1Trigger ? c.userData1 : c.userData2;
                e.otherUserData = body1Trigger ? c.userData2 : c.userData1;
                e.isEntering = true;
                m_Impl->triggerCallback(e);
            }
            else
            {
                if (!m_Impl->contactCallback)
                    break;

                ContactEvent e{};
                e.bodyA = c.handle1;
                e.bodyB = c.handle2;
                e.userDataA = c.userData1;
                e.userDataB = c.userData2;
                e.state = isNewPair ? ContactState::Begin : ContactState::Persist;
                e.point = re.point;
                e.normal = re.normal;
                e.impulse = 0.0f;
                m_Impl->contactCallback(e);
            }
            break;
        }

        case Impl::RawEventType::ContactRemoved:
        {
            auto it = m_Impl->pairCache.find(re.pair);
            if (it == m_Impl->pairCache.end())
                break;
            const Impl::CachedPair c = it->second;
            m_Impl->pairCache.erase(it);

            if (c.isSensor)
            {
                if (!m_Impl->triggerCallback)
                    break;
                const bool body1Trigger = c.body1IsSensor;
                TriggerEvent e{};
                e.trigger = body1Trigger ? c.handle1 : c.handle2;
                e.other = body1Trigger ? c.handle2 : c.handle1;
                e.triggerUserData = body1Trigger ? c.userData1 : c.userData2;
                e.otherUserData = body1Trigger ? c.userData2 : c.userData1;
                e.isEntering = false;
                m_Impl->triggerCallback(e);
            }
            else
            {
                if (!m_Impl->contactCallback)
                    break;
                ContactEvent e{};
                e.bodyA = c.handle1;
                e.bodyB = c.handle2;
                e.userDataA = c.userData1;
                e.userDataB = c.userData2;
                e.state = ContactState::End;
                e.point = c.lastPoint;
                e.normal = c.lastNormal;
                e.impulse = 0.0f;
                m_Impl->contactCallback(e);
            }
            break;
        }
        }
    }
}

CharacterHandle JoltPhysicsBackend::CreateCharacter(const CharacterSettings& settings)
{
    if (!m_Impl || !m_Impl->initialized)
        return {};

    JPH::RefConst<JPH::Shape> shape = MakeCharacterCapsule(settings.radius, settings.height);
    if (!shape)
    {
        Logger::Log::Error("[Physics] Character capsule invalid (radius={}, height={})",
                           settings.radius,
                           settings.height);
        return {};
    }

    Impl::CharacterSlot slot;
    slot.motor = settings.motor;
    slot.maxStepHeight = settings.maxStepHeight;
    slot.gravityScale = settings.gravityScale;
    slot.radius = settings.radius;
    slot.layer = static_cast<JPH::ObjectLayer>(settings.layer);

    const JPH::RVec3 pos = ToJoltPos(settings.position);
    const JPH::Quat rot = ToJoltQuat(settings.rotation);
    const float maxSlope = JPH::DegreesToRadians(static_cast<float>(settings.maxSlopeAngleDegrees));

    if (settings.motor == CharacterMotor::Dynamic)
    {
        JPH::CharacterSettings cs;
        cs.mShape = shape;
        cs.mUp = JPH::Vec3::sAxisY();
        cs.mMaxSlopeAngle = maxSlope;
        cs.mSupportingVolume = JPH::Plane(JPH::Vec3::sAxisY(), -static_cast<float>(settings.radius));
        cs.mLayer = slot.layer;
        cs.mMass = static_cast<float>(settings.mass);
        cs.mGravityFactor = static_cast<float>(settings.gravityScale);
        slot.dynamicChar = new JPH::Character(&cs, pos, rot, settings.userData, &m_Impl->physicsSystem);
        slot.dynamicChar->AddToPhysicsSystem(JPH::EActivation::Activate);
    }
    else
    {
        JPH::CharacterVirtualSettings vs;
        vs.mShape = shape;
        vs.mUp = JPH::Vec3::sAxisY();
        vs.mMaxSlopeAngle = maxSlope;
        vs.mSupportingVolume = JPH::Plane(JPH::Vec3::sAxisY(), -static_cast<float>(settings.radius));
        vs.mMass = static_cast<float>(settings.mass);
        vs.mCharacterPadding = static_cast<float>(settings.skinWidth);
        slot.kinematic =
            new JPH::CharacterVirtual(&vs, pos, rot, settings.userData, &m_Impl->physicsSystem);
        slot.kinematic->SetListener(&m_Impl->characterContactListener);
    }

    const GenerationalVector::Handle h = m_Impl->characters.Create(std::move(slot));
    return CharacterHandle(h.Value());
}

void JoltPhysicsBackend::DestroyCharacter(CharacterHandle character)
{
    if (!m_Impl || !m_Impl->initialized)
        return;

    const auto h = GenerationalVector::Handle(static_cast<uint64_t>(character.Value()));
    Impl::CharacterSlot* slot = m_Impl->characters.Get(h);
    if (!slot)
        return;
    Impl::ReleaseCharacterSlot(*slot);
    m_Impl->characters.Destroy(h);
}

bool JoltPhysicsBackend::IsCharacterValid(CharacterHandle character) const
{
    if (!m_Impl)
        return false;
    return m_Impl->characters.IsValid(GenerationalVector::Handle(static_cast<uint64_t>(character.Value())));
}

Transform JoltPhysicsBackend::GetCharacterTransform(CharacterHandle character) const
{
    Transform out{};
    if (!m_Impl || !m_Impl->initialized)
        return out;

    const auto h = GenerationalVector::Handle(static_cast<uint64_t>(character.Value()));
    const Impl::CharacterSlot* slot = m_Impl->characters.Get(h);
    if (!slot)
        return out;

    JPH::RVec3 p;
    JPH::Quat q;
    if (slot->kinematic)
    {
        p = slot->kinematic->GetPosition();
        q = slot->kinematic->GetRotation();
    }
    else if (slot->dynamicChar)
    {
        p = slot->dynamicChar->GetPosition();
        q = slot->dynamicChar->GetRotation();
    }
    else
        return out;

    out.position = FromJoltPos(p);
    out.rotation = Quaternion(static_cast<float32>(q.GetW()),
                              static_cast<float32>(q.GetX()),
                              static_cast<float32>(q.GetY()),
                              static_cast<float32>(q.GetZ()));
    return out;
}

void JoltPhysicsBackend::SetCharacterPosition(CharacterHandle character, const WorldPosition& position)
{
    if (!m_Impl || !m_Impl->initialized)
        return;

    const auto h = GenerationalVector::Handle(static_cast<uint64_t>(character.Value()));
    Impl::CharacterSlot* slot = m_Impl->characters.Get(h);
    if (!slot)
        return;

    const JPH::RVec3 pos = ToJoltPos(position);
    if (slot->kinematic)
        slot->kinematic->SetPosition(pos);
    else if (slot->dynamicChar)
        slot->dynamicChar->SetPosition(pos, JPH::EActivation::Activate);
}

Vector3 JoltPhysicsBackend::GetCharacterLinearVelocity(CharacterHandle character) const
{
    if (!m_Impl || !m_Impl->initialized)
        return {};

    const auto h = GenerationalVector::Handle(static_cast<uint64_t>(character.Value()));
    const Impl::CharacterSlot* slot = m_Impl->characters.Get(h);
    if (!slot)
        return {};

    if (slot->kinematic)
        return FromJoltVec3(slot->kinematic->GetLinearVelocity());
    if (slot->dynamicChar)
        return FromJoltVec3(slot->dynamicChar->GetLinearVelocity());
    return {};
}

void JoltPhysicsBackend::SetCharacterLinearVelocity(CharacterHandle character, const Vector3& velocity)
{
    if (!m_Impl || !m_Impl->initialized)
        return;

    const auto h = GenerationalVector::Handle(static_cast<uint64_t>(character.Value()));
    Impl::CharacterSlot* slot = m_Impl->characters.Get(h);
    if (!slot)
        return;

    const JPH::Vec3 v(velocity.x, velocity.y, velocity.z);
    if (slot->kinematic)
        slot->kinematic->SetLinearVelocity(v);
    else if (slot->dynamicChar)
        slot->dynamicChar->SetLinearVelocity(v);
}

bool JoltPhysicsBackend::IsCharacterGrounded(CharacterHandle character) const
{
    if (!m_Impl || !m_Impl->initialized)
        return false;

    const auto h = GenerationalVector::Handle(static_cast<uint64_t>(character.Value()));
    const Impl::CharacterSlot* slot = m_Impl->characters.Get(h);
    if (!slot)
        return false;

    const JPH::CharacterBase* base = nullptr;
    if (slot->kinematic)
        base = slot->kinematic.GetPtr();
    else if (slot->dynamicChar)
        base = slot->dynamicChar.GetPtr();
    if (!base)
        return false;
    return base->GetGroundState() == JPH::CharacterBase::EGroundState::OnGround;
}

Vector3 JoltPhysicsBackend::GetCharacterGroundNormal(CharacterHandle character) const
{
    if (!m_Impl || !m_Impl->initialized)
        return Vector3(0.0f, 1.0f, 0.0f);

    const auto h = GenerationalVector::Handle(static_cast<uint64_t>(character.Value()));
    const Impl::CharacterSlot* slot = m_Impl->characters.Get(h);
    if (!slot)
        return Vector3(0.0f, 1.0f, 0.0f);

    const JPH::CharacterBase* base = nullptr;
    if (slot->kinematic)
        base = slot->kinematic.GetPtr();
    else if (slot->dynamicChar)
        base = slot->dynamicChar.GetPtr();
    if (!base)
        return Vector3(0.0f, 1.0f, 0.0f);
    return FromJoltVec3(base->GetGroundNormal());
}

} // namespace GameEngine::Physics
