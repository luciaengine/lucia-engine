#pragma once

#include "Physics/PhysicsConstraints.h"
#include "Physics/PhysicsEvents.h"
#include "Physics/PhysicsQuery.h"
#include "Physics/PhysicsRagdoll.h"
#include "Physics/PhysicsShapes.h"
#include "Physics/PhysicsSoftBody.h"
#include "Physics/PhysicsTypes.h"
#include "Physics/PhysicsVehicles.h"

#include <memory>
#include <span>
#include <vector>

namespace JobSystem
{
class WorkStealingThreadPool;
}

namespace GameEngine::Physics
{
class ContactHistory;
class IPhysicsBackend;

// Backend-agnostic physics world façade. Implementation is delegated to a backend
// (e.g. Jolt) selected at build time.
class PhysicsWorld
{
public:
    using ListenerId = uint64;

    // A step runs its jobs on `pool` (see PhysicsWorldSettings::numThreads). With a null pool, a step
    // runs on the stepping thread only. The pool must outlive the world.
    PhysicsWorld(const PhysicsWorldSettings& settings, JobSystem::WorkStealingThreadPool* pool);
    ~PhysicsWorld();

    PhysicsWorld(const PhysicsWorld&) = delete;
    PhysicsWorld& operator=(const PhysicsWorld&) = delete;
    PhysicsWorld(PhysicsWorld&&) noexcept;
    PhysicsWorld& operator=(PhysicsWorld&&) noexcept;

    // ---------------------------------------------------------------------
    // Simulation
    // ---------------------------------------------------------------------
    void Step(float32 deltaTime) { Step(deltaTime, m_DefaultCollisionSteps); }
    void Step(float32 deltaTime, int32 collisionSteps);
    void OptimizeBroadphase();

    // ---------------------------------------------------------------------
    // Shapes
    // ---------------------------------------------------------------------
    ShapeHandle CreateShape(const ShapeDefinition& definition, const Vector3& bakedScale = Vector3(1, 1, 1));
    /// Returns the thread-safe shape builder for procedural terrain jobs.
    HeightFieldShapeBuilder GetHeightFieldShapeBuilder() const;
    void DestroyShape(ShapeHandle shape);
    bool IsShapeValid(ShapeHandle shape) const;

    // Updates a region of the sample grid of the heightfield that `body` has as its shape. See IPhysicsBackend.
    // Returns false when the backend cannot update in place — caller falls
    // back to the destroy+recreate path.
    bool UpdateHeightFieldRegion(BodyHandle body, ShapeHandle shape,
                                 const float32* allSamples, uint32 gridN,
                                 uint32 x, uint32 z,
                                 uint32 sizeX, uint32 sizeZ,
                                 std::span<const float32> apron);

    /// Wakes every dynamic and kinematic body whose bounding box meets `worldBox`, faces included. The test
    /// is exact at any distance from the world origin. Call it after a heightfield's geometry changes: a
    /// sleeping body does not notice that the ground moved.
    void ActivateBodiesInAABB(const WorldBox& worldBox);

    /// The dynamic bodies, asleep or awake, whose bounding box meets `worldBox` (the bodies
    /// ActivateBodiesInAABB wakes, without the kinematic ones), each with its exact world-space bounds.
    /// Clears `outBodies` first.
    void GetDynamicBodiesInAABB(const WorldBox& worldBox, std::vector<BodyBounds>& outBodies) const;

    /// The distance in meters at which two bodies start a contact. A body placed this far above a
    /// surface comes to rest on it.
    float32 GetContactDistance() const;

    // ---------------------------------------------------------------------
    // Bodies
    // ---------------------------------------------------------------------
    BodyHandle CreateBody(const BodySettings& settings);
    void DestroyBody(BodyHandle body);
    bool IsBodyValid(BodyHandle body) const;

    Transform GetBodyTransform(BodyHandle body) const;
    void SetBodyTransform(BodyHandle body, const Transform& transform, ActivationMode activation = ActivationMode::Activate);

    // Drive a KINEMATIC body toward `target`, by setting the linear and angular
    // velocity that arrives there in `deltaTime`. Wakes the body.
    //
    // This is the only correct way to move a kinematic platform. SetBodyTransform
    // teleports: the body is relocated outside the solver, so the contact
    // manifolds under whatever rests on it are discarded, the accumulated
    // friction impulses that carry a rider are lost, and the rider is left
    // behind (or tunnels). A velocity-driven body sweeps between poses, keeps
    // its manifolds, and transfers motion through ordinary contact friction —
    // which is what carries dynamic riders for free.
    //
    // `deltaTime` should be the interval over which the simulation will actually
    // advance before the next call. Any residual gap is corrected on the next
    // call, since the velocity is recomputed from the body's real pose each
    // time; error does not accumulate.
    void MoveKinematic(BodyHandle body, const Transform& target, float32 deltaTime);

    Vector3 GetLinearVelocity(BodyHandle body) const;
    void SetLinearVelocity(BodyHandle body, const Vector3& velocity);
    /// The linear velocities of `bodies` in meters a second, one entry per body: GetLinearVelocity for a
    /// reader of many bodies, in one read that locks each body mutex once, not each body. A handle that
    /// names no body reads zero. `outVelocities` has the size of `bodies`.
    void GetLinearVelocities(std::span<const BodyHandle> bodies, std::span<Vector3> outVelocities) const;

    Vector3 GetAngularVelocity(BodyHandle body) const;
    void SetAngularVelocity(BodyHandle body, const Vector3& velocity);

    /// Returns true when the body is awake and actively simulating in the solver.
    bool IsBodyActive(BodyHandle body) const;
    /// Wakes (`active == true`) or puts to sleep (`active == false`) a dynamic/kinematic body.
    void SetBodyActive(BodyHandle body, bool active);

    // ---------------------------------------------------------------------
    // Rollback State & Determinism Diagnostics
    // ---------------------------------------------------------------------
    /// Serializes the active backend solver state (contacts, warm-start impulses, constraints, sleep state).
    bool SaveSolverState(std::vector<uint8>& outBytes, SolverStateMask mask = SolverStateMask::All) const;
    /// Restores backend solver state captured earlier by SaveSolverState on a matching layout.
    bool RestoreSolverState(std::span<const uint8> bytes);
    /// Compares current solver state byte-for-byte against a snapshot captured by SaveSolverState.
    bool ValidateSolverState(std::span<const uint8> expectedBytes, PhysicsDeterminismCheckResult& outResult) const;
    /// Returns true when the active backend was built with cross-platform deterministic floating-point math.
    bool IsCrossPlatformDeterministicEnabled() const;
    /// Reports backend determinism capabilities (cross-platform FP, double precision, opaque state support).
    PhysicsDeterminismInfo GetDeterminismInfo() const;
    /// Computes an FNV-1a checksum over all valid bodies sorted deterministically by (UserData, BodyHandle).
    uint64 ComputeDeterministicBodyChecksum(std::vector<DeterministicBodyRecord>* outSortedBodies = nullptr) const;
    /// Saves state, steps `steps` times, rewinds, replays the same steps, and verifies byte-exact match.
    bool VerifyDeterminismReplay(float32 deltaTime, int32 collisionSteps, uint32 steps,
                                 PhysicsDeterminismCheckResult& outResult);

    /// Non-owning pointer to the job pool supplied at construction (may be null).
    JobSystem::WorkStealingThreadPool* GetThreadPool() const { return m_ThreadPool; }

    /// Exact world-space center of mass, the reference point for force torque.
    WorldPosition GetCenterOfMassPosition(BodyHandle body) const;
    /// Velocity at an exact world point, including angular motion. Invalid bodies return zero.
    Vector3 GetPointVelocity(BodyHandle body, const WorldPosition& worldPoint) const;

    // Forces/torques accumulate and apply during the next Step(); impulses
    // change velocity immediately. The "AtPosition" variants apply at a
    // world-space point (producing torque) — used for buoyancy at probe points.
    /// Snapshot a dynamic body's accumulators between steps. Unsupported backends return false.
    bool ReadPendingForces(BodyHandle body, Vector3& force, Vector3& torque) const;
    /// Replace the next step's forces without waking the body or applying an impulse.
    bool ReplacePendingForces(BodyHandle body, const Vector3& force, const Vector3& torque);
    void AddForce(BodyHandle body, const Vector3& force);
    void AddForceAtPosition(BodyHandle body, const Vector3& force, const WorldPosition& worldPosition);
    void AddTorque(BodyHandle body, const Vector3& torque);
    void AddImpulse(BodyHandle body, const Vector3& impulse);
    void AddImpulseAtPosition(BodyHandle body, const Vector3& impulse, const WorldPosition& worldPosition);

    // ---------------------------------------------------------------------
    // Characters
    // ---------------------------------------------------------------------
    CharacterHandle CreateCharacter(const CharacterSettings& settings);
    void DestroyCharacter(CharacterHandle character);
    bool IsCharacterValid(CharacterHandle character) const;

    Transform GetCharacterTransform(CharacterHandle character) const;
    // Moves the character to `position` at once (a teleport or a respawn). The writeback writes a
    // character's pose over its Transform, so this is how game code moves a character.
    void SetCharacterPosition(CharacterHandle character, const WorldPosition& position);

    Vector3 GetCharacterLinearVelocity(CharacterHandle character) const;
    void SetCharacterLinearVelocity(CharacterHandle character, const Vector3& velocity);

    bool IsCharacterGrounded(CharacterHandle character) const;
    Vector3 GetCharacterGroundNormal(CharacterHandle character) const;

    // ---------------------------------------------------------------------
    // Queries
    // ---------------------------------------------------------------------
    /// The nearest body along `query.ray` within `query.maxDistance` that `query.filter` sees.
    /// False, with an empty result, when there is none.
    bool RayCast(const RayCastQuery& query, RayCastResult& outResult) const;
    /// Every body along the ray that `query.filter` sees, nearest first (bodies at the same
    /// distance in a fixed order, by body), each once at its nearest hit (a mesh the ray crosses
    /// several times is one result), at most `maxResults` of them.
    /// `maxResults` 0 asks for none: false with an empty list, as BoxOverlap. True when any is hit.
    bool RayCastAll(const RayCastQuery& query, std::vector<RayCastResult>& outResults, uint32 maxResults = 64) const;
    bool BoxOverlap(const BoxOverlapQuery& query, std::vector<OverlapResult>& outResults, uint32 maxResults = 64) const;
    bool SphereOverlap(const SphereOverlapQuery& query, std::vector<OverlapResult>& outResults, uint32 maxResults = 64) const;
    bool SphereCast(const SphereCastQuery& query, RayCastResult& outResult) const;
    bool CapsuleCast(const CapsuleCastQuery& query, RayCastResult& outResult) const;

    // ---------------------------------------------------------------------
    // Constraints
    // ---------------------------------------------------------------------
    ConstraintHandle CreateConstraint(const ConstraintDefinition& definition);
    void DestroyConstraint(ConstraintHandle constraint);
    bool IsConstraintValid(ConstraintHandle constraint) const;
    uint32 GetConstraintCount() const;
    void SetConstraintEnabled(ConstraintHandle constraint, bool enabled);
    bool IsConstraintEnabled(ConstraintHandle constraint) const;
    void SetHingeMotor(ConstraintHandle constraint, ConstraintMotorState state, float32 targetVelocityOrAngle);
    void SetSliderMotor(ConstraintHandle constraint, ConstraintMotorState state, float32 targetVelocityOrPosition);
    void SetSwingTwistMotor(ConstraintHandle constraint,
                            ConstraintMotorState swingState,
                            ConstraintMotorState twistState,
                            const Vector3& targetAngularVelocityCS,
                            const Quaternion& targetOrientationCS);
    void SetSixDOFMotor(ConstraintHandle constraint, ConstraintAxis axis, ConstraintMotorState state);
    void SetSixDOFTargetVelocity(ConstraintHandle constraint,
                                 const Vector3& linearVelocityCS,
                                 const Vector3& angularVelocityCS);
    /// Target pose of `bodyB` relative to `bodyA` in constraint space.
    void SetSixDOFTargetPose(ConstraintHandle constraint,
                             const Vector3& positionCS,
                             const Quaternion& orientationCS);
    float32 GetHingeCurrentAngle(ConstraintHandle constraint) const;
    float32 GetSliderCurrentPosition(ConstraintHandle constraint) const;
    Vector3 GetConstraintLinearImpulse(ConstraintHandle constraint) const;

    // ---------------------------------------------------------------------
    // Vehicles
    // ---------------------------------------------------------------------
    VehicleHandle CreateVehicle(const VehicleSettings& settings);
    void DestroyVehicle(VehicleHandle vehicle);
    bool IsVehicleValid(VehicleHandle vehicle) const;
    uint32 GetVehicleCount() const;
    void SetVehicleInput(VehicleHandle vehicle, const VehicleInput& input);
    VehicleState GetVehicleState(VehicleHandle vehicle) const;
    WheelState GetWheelState(VehicleHandle vehicle, uint32 wheelIndex) const;
    Transform GetWheelWorldTransform(VehicleHandle vehicle, uint32 wheelIndex) const;

    // ---------------------------------------------------------------------
    // Soft Bodies
    // ---------------------------------------------------------------------
    SoftBodyHandle CreateSoftBody(const SoftBodySettings& settings);
    void DestroySoftBody(SoftBodyHandle softBody);
    bool IsSoftBodyValid(SoftBodyHandle softBody) const;
    uint32 GetSoftBodyCount() const;
    bool GetSoftBodyVertexPositions(SoftBodyHandle softBody, std::vector<WorldPosition>& outPositions) const;
    void SetSoftBodyVertexInverseMass(SoftBodyHandle softBody, uint32 vertexIndex, float32 inverseMass);

    // ---------------------------------------------------------------------
    // Ragdolls & Cable/Tendon Chains
    // ---------------------------------------------------------------------
    RagdollHandle CreateRagdoll(const RagdollSettings& settings);
    void DestroyRagdoll(RagdollHandle ragdoll);
    bool IsRagdollValid(RagdollHandle ragdoll) const;
    uint32 GetRagdollCount() const;
    bool GetRagdollBodyTransforms(RagdollHandle ragdoll, std::vector<Transform>& outTransforms) const;
    void DriveRagdollToPoseKinematics(RagdollHandle ragdoll, const RagdollPose& pose, float32 deltaTime);

    CableChainHandle CreateCableChain(const CableChainSettings& settings);
    void DestroyCableChain(CableChainHandle chain);
    bool IsCableChainValid(CableChainHandle chain) const;
    uint32 GetCableChainCount() const;
    bool GetCableChainPositions(CableChainHandle chain, std::vector<WorldPosition>& outPositions) const;

    // ---------------------------------------------------------------------
    // Events
    // ---------------------------------------------------------------------
    using ContactCallback = GameEngine::Function<void(const ContactEvent&)>;
    using TriggerCallback = GameEngine::Function<void(const TriggerEvent&)>;

    // Add/remove listeners. Multiple listeners can be registered; they are invoked in registration order.
    // If no listeners exist, the backend will not generate/dispatch events.
    ListenerId AddContactListener(ContactCallback callback);
    ListenerId AddTriggerListener(TriggerCallback callback);
    void RemoveContactListener(ListenerId id);
    void RemoveTriggerListener(ListenerId id);
    void ClearContactListeners();
    void ClearTriggerListeners();

    // Per-contact accept/reject and surface response. Unlike the listeners
    // above — which are queued during the step and dispatched afterwards, on
    // the caller's thread — this runs synchronously on physics worker threads
    // while the step is in flight; see ContactModifyCallback
    // for the contract it must honour. Only one may be registered; passing
    // nullptr clears it and restores plain body-level friction/restitution.
    // `context` must outlive the callback's registration.
    //
    // The callback is only consulted for bodies that are awake. If a decision
    // changes because the context changed — a character starting to drop
    // through a platform it rests on — the caller must wake the affected body
    // (ActivateBodiesInAABB); nothing else can observe that change.
    void SetContactModifyCallback(ContactModifyCallback callback, void* context);
    /// Installs material-only mixing for solvers that resolve coefficients separately from pre-solve.
    void SetSurfaceMixCallbacks(SurfaceMixCallback friction, SurfaceMixCallback restitution);

    // Replaces the contact flags snapshotted at body creation. It writes,
    // unsynchronized, the table the callback reads from workers, so the caller
    // must serialize it against the step and against body creation — from an
    // ECS system, that means a schedule wave of its own ahead of PhysicsStep.
    // A body already asleep does not re-evaluate its contacts, so a
    // change that must take effect now (a character asking to drop through the
    // platform it rests on) has to wake the affected bodies as well.
    void SetBodyContactFlags(BodyHandle body, uint32 contactFlags);

    // Convenience (back-compat): replaces all listeners with a single callback.
    void SetContactCallback(ContactCallback callback);
    void SetTriggerCallback(TriggerCallback callback);
    void ProcessEvents();

    // Diagnostic counters for the Monitors panel.
    uint32 GetBodyCount() const { return m_BodyCount; }
    uint32 GetContactPairCount() const { return m_LastContactPairCount; }
    PhysicsBackend GetActiveBackend() const { return m_ActiveBackend; }

    /// A borrowed, paused-world view of contact events. Null when unsupported.
    ContactHistory* GetContactHistory();

private:
    int32 m_DefaultCollisionSteps;
    void UpdateBackendEventCallbacks();

    PhysicsBackend m_ActiveBackend = PhysicsBackend::Jolt;
    JobSystem::WorkStealingThreadPool* m_ThreadPool = nullptr;
    std::unique_ptr<IPhysicsBackend> m_Backend;
    std::vector<std::pair<ListenerId, ContactCallback>> m_ContactListeners;
    std::vector<std::pair<ListenerId, TriggerCallback>> m_TriggerListeners;
    ListenerId m_NextListenerId = 1;

    uint32 m_BodyCount = 0;
    uint32 m_LastContactPairCount = 0;
    uint32 m_AccumContactPairs = 0;
};

} // namespace GameEngine::Physics

