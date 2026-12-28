#pragma once

#include "Types/Types.h"

#include "Mathematics/Geometry.h"
#include "Mathematics/Types.h"
#include "Mathematics/WorldPosition.h"

#include "GenerationalVector/GenerationalHandle.h"

#include "Physics/PhysicsBackend.h"
#include "Physics/PhysicsMaterial.h"

namespace GameEngine::Physics
{
// Reuse canonical math types (no duplication)
using Mathematics::Quaternion;
using Mathematics::Vector3;
using Mathematics::WorldPosition;

// Reuse canonical scalar/primitive aliases
using GameEngine::float32;
using GameEngine::float64;
using GameEngine::int32;
using GameEngine::uint8;
using GameEngine::uint16;
using GameEngine::uint32;
using GameEngine::uint64;

// Handles: use existing generational handle implementation (stable across hot-reload/ABI).
// NOTE: GenerationalVector::Handle uses 0 as invalid.
using BodyHandle = GenerationalVector::Handle;
using ShapeHandle = GenerationalVector::Handle;
using ConstraintHandle = GenerationalVector::Handle;
using MaterialHandle = GenerationalVector::Handle;
using CharacterHandle = GenerationalVector::Handle;
using VehicleHandle = GenerationalVector::Handle;
using SoftBodyHandle = GenerationalVector::Handle;
using RagdollHandle = GenerationalVector::Handle;
using CableChainHandle = GenerationalVector::Handle;

// Physics transform (no scale; scale is baked into shapes)
struct Transform
{
    WorldPosition position{};
    Quaternion rotation = Quaternion::Identity();
};

enum class MotionType : uint8
{
    Static,
    Kinematic,
    Dynamic,
};

// Motor for CharacterController. Names are engine-level, not backend-specific:
// Kinematic = depenetrating mover; Dynamic = rigid-body character.
enum class CharacterMotor : uint8
{
    Kinematic = 0,
    Dynamic = 1,
};

enum class ActivationMode : uint8
{
    Activate,
    DontActivate,
};

// Collision layers are kept small (0..31 recommended) so masks can stay 32-bit.
using CollisionLayer = uint16;

static constexpr uint32 kMaxCollisionLayers = 32u;

namespace Layers
{
constexpr CollisionLayer Static = 0;
constexpr CollisionLayer Dynamic = 1;
constexpr CollisionLayer Kinematic = 2;
constexpr CollisionLayer Trigger = 3;
constexpr CollisionLayer UserStart = 8;
} // namespace Layers

struct CharacterSettings
{
    CharacterMotor motor = CharacterMotor::Kinematic;

    WorldPosition position{};
    Quaternion rotation = Quaternion::Identity();

    // Capsule: total height including caps. Must be greater than 2 * radius.
    float32 radius = 0.4f;
    float32 height = 1.8f;

    float32 maxSlopeAngleDegrees = 45.0f;
    float32 maxStepHeight = 0.4f;
    float32 skinWidth = 0.02f;

    float32 mass = 80.0f;
    float32 gravityScale = 1.0f;

    CollisionLayer layer = Layers::Kinematic;
    uint64 userData = 0;
};

// Global collision filtering: per-layer bitmask matrix.
// mask[layerA] bit(layerB) == 1 => A collides with B.
// Defaults to "collide with everything" for all 0..31 layers.
struct LayerCollisionMatrix
{
    uint32 mask[kMaxCollisionLayers]{};

    LayerCollisionMatrix()
    {
        for (uint32 i = 0; i < kMaxCollisionLayers; ++i)
            mask[i] = 0xFFFFFFFFu;
    }

    bool operator==(const LayerCollisionMatrix&) const = default;

    void SetAll(bool enabled)
    {
        const uint32 v = enabled ? 0xFFFFFFFFu : 0u;
        for (uint32 i = 0; i < kMaxCollisionLayers; ++i)
            mask[i] = v;
    }

    void SetPair(CollisionLayer a, CollisionLayer b, bool enabled)
    {
        const uint32 ia = static_cast<uint32>(a);
        const uint32 ib = static_cast<uint32>(b);
        if (ia >= kMaxCollisionLayers || ib >= kMaxCollisionLayers)
            return;

        const uint32 bitB = (1u << ib);
        const uint32 bitA = (1u << ia);
        if (enabled)
        {
            mask[ia] |= bitB;
            mask[ib] |= bitA;
        }
        else
        {
            mask[ia] &= ~bitB;
            mask[ib] &= ~bitA;
        }
    }

    bool CanCollide(CollisionLayer a, CollisionLayer b) const
    {
        const uint32 ia = static_cast<uint32>(a);
        const uint32 ib = static_cast<uint32>(b);
        if (ia >= kMaxCollisionLayers || ib >= kMaxCollisionLayers)
            return false;
        return (mask[ia] & (1u << ib)) != 0u;
    }
};

struct CollisionGroup
{
    uint16 groupId = 0;
    uint16 subGroupId = 0;
};

struct BodySettings
{
    // Pose
    WorldPosition position{};
    Quaternion rotation = Quaternion::Identity();

    // Shape
    ShapeHandle shape{};

    // Motion
    MotionType motionType = MotionType::Dynamic;
    CollisionLayer layer = Layers::Dynamic;
    CollisionGroup collisionGroup{};

    // Physical params
    float32 mass = 1.0f;
    float32 linearDamping = 0.05f;
    float32 angularDamping = 0.05f;
    float32 gravityScale = 1.0f;
    Vector3 centerOfMassOffset{0.0f, 0.0f, 0.0f};

    // Contact material (applied to the body in the backend)
    // Friction: 0 = no friction, higher = more friction (typical ~0.2..1.0)
    // Restitution: 0 = no bounce, 1 = perfectly elastic
    float32 friction = 0.5f;
    float32 restitution = 0.1f;

    // Initial velocities
    Vector3 linearVelocity{0.0f, 0.0f, 0.0f};
    Vector3 angularVelocity{0.0f, 0.0f, 0.0f};

    // Flags
    bool isSensor = false;
    bool allowSleep = true;
    bool startAwake = true;
    bool continuousCollision = false;

    // The caller's 64-bit value. PhysicsECS stores the body's entity handle as its Bits().
    uint64 userData = 0;

    // Snapshotted at body creation and handed back to the contact-modify
    // callback (see PhysicsWorld::SetContactModifyCallback). Both are opaque
    // here: Physics never interprets them, it only carries them to the
    // callback, which owns their meaning. userData is NOT reused for this —
    // PhysicsECS already defines it as the ECS entity id.
    uint32 contactFlags = 0;
    uint32 materialIndex = 0;
};


struct PhysicsWorldSettings
{
    Vector3 gravity{0.0f, -9.81f, 0.0f};

    // Global layer filtering (used by the backend's object-vs-object collision filter).
    LayerCollisionMatrix layerCollisionMatrix{};

    // The step length in seconds and the most steps per frame of the world's SimulationClock,
    // which steps physics. A value of 0 or less keeps the clock's value.
    float32 fixedTimeStep = 1.0f / 60.0f;
    int32 maxSubSteps = 4;

    // Four collision substeps keep a falling sphere close to the contact plane at 60 Hz.
    int32 collisionSteps = 4;

    uint32 maxBodies = 65536;
    uint32 maxBodyPairs = 65536;
    uint32 maxContactConstraints = 65536;

    // Jolt-specific: per-step temporary allocator budget.
    // If too small, Jolt will trigger a debugbreak/assert when stepping.
    uint32 tempAllocatorBytes = 64u * 1024u * 1024u; // 64 MiB

    // The largest number of threads that run one step, the stepping thread included. The pool's
    // workers plus one is the cap. -1: the cap. 0 or 1: the stepping thread only.
    int32 numThreads = -1;
    // Enables deterministic simulation checks and diagnostics (emits a warning when the active
    // backend was compiled without cross-platform floating-point determinism).
    bool deterministicMode = false;
    PhysicsBackend backend = PhysicsBackend::ProjectDefault;

    bool operator==(const PhysicsWorldSettings& other) const
    {
        return gravity.x == other.gravity.x && gravity.y == other.gravity.y && gravity.z == other.gravity.z &&
               layerCollisionMatrix == other.layerCollisionMatrix && fixedTimeStep == other.fixedTimeStep &&
               maxSubSteps == other.maxSubSteps && collisionSteps == other.collisionSteps && maxBodies == other.maxBodies &&
               maxBodyPairs == other.maxBodyPairs && maxContactConstraints == other.maxContactConstraints &&
               tempAllocatorBytes == other.tempAllocatorBytes && numThreads == other.numThreads &&
               deterministicMode == other.deterministicMode && backend == other.backend;
    }
};

/// Aspects of backend solver state recorded for rollback snapshots and replay verification.
enum class SolverStateMask : uint8
{
    None = 0u,
    Global = 1u << 0u,
    Bodies = 1u << 1u,
    Contacts = 1u << 2u,
    Constraints = 1u << 3u,
    All = Global | Bodies | Contacts | Constraints,
};

inline constexpr SolverStateMask operator|(SolverStateMask a, SolverStateMask b) noexcept
{
    return static_cast<SolverStateMask>(static_cast<uint8>(a) | static_cast<uint8>(b));
}

inline constexpr SolverStateMask operator&(SolverStateMask a, SolverStateMask b) noexcept
{
    return static_cast<SolverStateMask>(static_cast<uint8>(a) & static_cast<uint8>(b));
}

inline constexpr bool SolverStateMaskHas(SolverStateMask mask, SolverStateMask bit) noexcept
{
    return (static_cast<uint8>(mask) & static_cast<uint8>(bit)) != 0u;
}

/// Diagnostic summary of determinism capabilities reported by a physics backend.
struct PhysicsDeterminismInfo
{
    bool CrossPlatformDeterministic = false;
    bool DoublePrecisionPositions = false;
    bool SupportsOpaqueSolverState = false;
    bool SortedStepVerification = false;
};

/// Outcome of validating current solver state against a previously recorded snapshot.
struct PhysicsDeterminismCheckResult
{
    bool Valid = false;
    bool Matches = false;
    uint64 StateHash = 0u;
    uint32 RecordedBytes = 0u;
    uint32 MismatchOffset = 0u;
};

/// Sorted per-body snapshot record produced by deterministic checksum verification.
struct DeterministicBodyRecord
{
    uint64 BodyHandleValue = 0u;
    uint64 UserData = 0u;
    WorldPosition Position{};
    Quaternion Rotation = Quaternion::Identity();
    Vector3 LinearVelocity{};
    Vector3 AngularVelocity{};
    bool IsActive = false;
};

} // namespace GameEngine::Physics
