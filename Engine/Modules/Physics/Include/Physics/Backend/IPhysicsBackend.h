#pragma once

#include "Physics/PhysicsConstraints.h"
#include "Physics/PhysicsEvents.h"
#include "Physics/PhysicsQuery.h"
#include "Physics/PhysicsRagdoll.h"
#include "Physics/PhysicsShapes.h"
#include "Physics/PhysicsSoftBody.h"
#include "Physics/PhysicsTypes.h"
#include "Physics/PhysicsVehicles.h"

#include <span>
#include <utility>
#include <vector>

namespace JobSystem
{
class WorkStealingThreadPool;
}

namespace GameEngine::Physics
{
class IPhysicsBackend
{
public:
    virtual ~IPhysicsBackend() = default;

    // `pool` may be null; see PhysicsWorld's constructor.
    virtual bool Initialize(const PhysicsWorldSettings& settings, JobSystem::WorkStealingThreadPool* pool) = 0;
    virtual void Shutdown() = 0;

    virtual void Step(float32 deltaTime, int32 collisionSteps) = 0;
    virtual void OptimizeBroadphase() = 0;

    // Shapes
    virtual ShapeHandle CreateShape(const ShapeDefinition& definition, const Vector3& bakedScale) = 0;
    virtual HeightFieldShapeBuilder GetHeightFieldShapeBuilder() const = 0;
    virtual void DestroyShape(ShapeHandle shape) = 0;
    virtual bool IsShapeValid(ShapeHandle shape) const = 0;

    // In-place heightfield region update. allSamples is the FULL sample grid
    // (gridN x gridN, row-major) — the backend widens the region to block
    // boundaries and needs neighboring samples. Region is [x, x+sizeX) x
    // [z, z+sizeZ) in sample space. Takes the body because after mutating the
    // shape in place the backend must refresh the body's broadphase entry —
    // without it, raised terrain is invisible to collision until a full
    // rebuild. Returns false when the backend cannot update in place
    // (encode-range exceeded, unsupported) — caller falls back to
    // destroy+recreate. `apron` is the apron the heightfield has now (HeightFieldShapeDef::Apron):
    // a shape built with an apron takes a new one in place, a shape built without one refuses it.
    virtual bool UpdateHeightFieldRegion(BodyHandle body, ShapeHandle shape,
                                         const float32* allSamples, uint32 gridN,
                                         uint32 x, uint32 z,
                                         uint32 sizeX, uint32 sizeZ,
                                         std::span<const float32> apron) = 0;

    // Wakes every dynamic and kinematic body whose bounding box meets the box, faces included; the test
    // is exact at any distance from the world origin. Required after ANY heightfield geometry change:
    // statics are not island members, so sleeping bodies never notice the ground moving.
    virtual void ActivateBodiesInAABB(const WorldBox& worldBox) = 0;

    // The dynamic bodies, asleep or awake, whose bounding box meets the box (the bodies
    // ActivateBodiesInAABB wakes, without the kinematic ones), each with its exact world-space bounds.
    // Clears outBodies first.
    virtual void GetDynamicBodiesInAABB(const WorldBox& worldBox, std::vector<BodyBounds>& outBodies) const = 0;

    // The distance in meters at which two bodies start a contact. A body placed this far
    // above a surface comes to rest on it.
    virtual float32 GetContactDistance() const = 0;

    // Bodies
    virtual BodyHandle CreateBody(const BodySettings& settings) = 0;
    virtual void DestroyBody(BodyHandle body) = 0;
    virtual bool IsBodyValid(BodyHandle body) const = 0;

    virtual Transform GetBodyTransform(BodyHandle body) const = 0;
    virtual WorldPosition GetCenterOfMassPosition(BodyHandle body) const = 0;
    virtual void SetBodyTransform(BodyHandle body, const Transform& transform, ActivationMode activation) = 0;

    // Move a kinematic body by setting the velocity that reaches `target` in
    // `deltaTime`; see PhysicsWorld::MoveKinematic for the contract and for why
    // SetBodyTransform is the wrong tool. Wakes the body.
    virtual void MoveKinematic(BodyHandle body, const Transform& target, float32 deltaTime) = 0;

    virtual Vector3 GetLinearVelocity(BodyHandle body) const = 0;
    virtual void SetLinearVelocity(BodyHandle body, const Vector3& velocity) = 0;
    // The linear velocities of many bodies in one read, one entry per body: zero for a handle that names
    // no body. outVelocities.size() equals bodies.size().
    virtual void GetLinearVelocities(std::span<const BodyHandle> bodies, std::span<Vector3> outVelocities) const = 0;

    virtual Vector3 GetAngularVelocity(BodyHandle body) const = 0;
    virtual void SetAngularVelocity(BodyHandle body, const Vector3& velocity) = 0;

    virtual bool IsBodyActive(BodyHandle body) const
    {
        (void)body;
        return true;
    }
    virtual void SetBodyActive(BodyHandle body, bool active)
    {
        (void)body;
        (void)active;
    }

    // Opaque solver state serialization and determinism diagnostics.
    virtual bool SaveSolverState(std::vector<uint8>& outBytes, SolverStateMask mask = SolverStateMask::All) const
    {
        outBytes.clear();
        (void)mask;
        return false;
    }
    virtual bool RestoreSolverState(std::span<const uint8> bytes)
    {
        (void)bytes;
        return false;
    }
    virtual bool ValidateSolverState(std::span<const uint8> expectedBytes,
                                     PhysicsDeterminismCheckResult& outResult) const
    {
        outResult = {};
        (void)expectedBytes;
        return false;
    }
    virtual bool IsCrossPlatformDeterministicEnabled() const { return false; }
    virtual PhysicsDeterminismInfo GetDeterminismInfo() const { return {}; }
    virtual uint64 ComputeDeterministicBodyChecksum(std::vector<DeterministicBodyRecord>* outSortedBodies = nullptr) const
    {
        if (outSortedBodies)
            outSortedBodies->clear();
        return 0u;
    }

    // Continuous forces/torques accumulate and apply during the next Step;
    // impulses change velocity immediately. The "AtPosition" variants apply at
    // a world-space point, producing torque (used for buoyancy at probe points).
    virtual void AddForce(BodyHandle body, const Vector3& force) = 0;
    virtual void AddForceAtPosition(BodyHandle body, const Vector3& force, const WorldPosition& worldPosition) = 0;
    virtual void AddTorque(BodyHandle body, const Vector3& torque) = 0;
    virtual void AddImpulse(BodyHandle body, const Vector3& impulse) = 0;
    virtual void AddImpulseAtPosition(BodyHandle body, const Vector3& impulse, const WorldPosition& worldPosition) = 0;

    // Characters. Capsule is created by the backend from CharacterSettings;
    // there is no separate shape handle. Motor selects kinematic vs dynamic.
    virtual CharacterHandle CreateCharacter(const CharacterSettings& settings) = 0;
    virtual void DestroyCharacter(CharacterHandle character) = 0;
    virtual bool IsCharacterValid(CharacterHandle character) const = 0;

    virtual Transform GetCharacterTransform(CharacterHandle character) const = 0;
    virtual void SetCharacterPosition(CharacterHandle character, const WorldPosition& position) = 0;

    virtual Vector3 GetCharacterLinearVelocity(CharacterHandle character) const = 0;
    virtual void SetCharacterLinearVelocity(CharacterHandle character, const Vector3& velocity) = 0;

    virtual bool IsCharacterGrounded(CharacterHandle character) const = 0;
    virtual Vector3 GetCharacterGroundNormal(CharacterHandle character) const = 0;

    // Queries
    virtual bool RayCast(const RayCastQuery& query, RayCastResult& outResult) const = 0;
    virtual bool RayCastAll(const RayCastQuery& query, std::vector<RayCastResult>& outResults, uint32 maxResults) const = 0;
    virtual bool BoxOverlap(const BoxOverlapQuery& query, std::vector<OverlapResult>& outResults, uint32 maxResults) const = 0;
    virtual bool SphereOverlap(const SphereOverlapQuery& query, std::vector<OverlapResult>& outResults, uint32 maxResults) const = 0;
    virtual bool SphereCast(const SphereCastQuery& query, RayCastResult& outResult) const = 0;
    virtual bool CapsuleCast(const CapsuleCastQuery& query, RayCastResult& outResult) const = 0;

    // Constraints
    virtual ConstraintHandle CreateConstraint(const ConstraintDefinition& definition) { (void)definition; return {}; }
    virtual void DestroyConstraint(ConstraintHandle constraint) { (void)constraint; }
    virtual bool IsConstraintValid(ConstraintHandle constraint) const { (void)constraint; return false; }
    virtual uint32 GetConstraintCount() const { return 0; }
    virtual void SetConstraintEnabled(ConstraintHandle constraint, bool enabled) { (void)constraint; (void)enabled; }
    virtual bool IsConstraintEnabled(ConstraintHandle constraint) const { (void)constraint; return false; }
    virtual void SetHingeMotor(ConstraintHandle constraint, ConstraintMotorState state, float32 targetVelocityOrAngle)
    {
        (void)constraint;
        (void)state;
        (void)targetVelocityOrAngle;
    }
    virtual void SetSliderMotor(ConstraintHandle constraint, ConstraintMotorState state, float32 targetVelocityOrPosition)
    {
        (void)constraint;
        (void)state;
        (void)targetVelocityOrPosition;
    }
    virtual void SetSwingTwistMotor(ConstraintHandle constraint,
                                    ConstraintMotorState swingState,
                                    ConstraintMotorState twistState,
                                    const Vector3& targetAngularVelocityCS,
                                    const Quaternion& targetOrientationCS)
    {
        (void)constraint;
        (void)swingState;
        (void)twistState;
        (void)targetAngularVelocityCS;
        (void)targetOrientationCS;
    }
    virtual void SetSixDOFMotor(ConstraintHandle constraint, ConstraintAxis axis, ConstraintMotorState state)
    {
        (void)constraint;
        (void)axis;
        (void)state;
    }
    virtual void SetSixDOFTargetVelocity(ConstraintHandle constraint,
                                         const Vector3& linearVelocityCS,
                                         const Vector3& angularVelocityCS)
    {
        (void)constraint;
        (void)linearVelocityCS;
        (void)angularVelocityCS;
    }
    virtual void SetSixDOFTargetPose(ConstraintHandle constraint,
                                     const Vector3& positionCS,
                                     const Quaternion& orientationCS)
    {
        (void)constraint;
        (void)positionCS;
        (void)orientationCS;
    }
    virtual float32 GetHingeCurrentAngle(ConstraintHandle constraint) const { (void)constraint; return 0.0f; }
    virtual float32 GetSliderCurrentPosition(ConstraintHandle constraint) const { (void)constraint; return 0.0f; }
    virtual Vector3 GetConstraintLinearImpulse(ConstraintHandle constraint) const { (void)constraint; return {}; }

    // Vehicles
    virtual VehicleHandle CreateVehicle(const VehicleSettings& settings) { (void)settings; return {}; }
    virtual void DestroyVehicle(VehicleHandle vehicle) { (void)vehicle; }
    virtual bool IsVehicleValid(VehicleHandle vehicle) const { (void)vehicle; return false; }
    virtual uint32 GetVehicleCount() const { return 0; }
    virtual void SetVehicleInput(VehicleHandle vehicle, const VehicleInput& input) { (void)vehicle; (void)input; }
    virtual VehicleState GetVehicleState(VehicleHandle vehicle) const { (void)vehicle; return {}; }
    virtual WheelState GetWheelState(VehicleHandle vehicle, uint32 wheelIndex) const
    {
        (void)vehicle;
        (void)wheelIndex;
        return {};
    }
    virtual Transform GetWheelWorldTransform(VehicleHandle vehicle, uint32 wheelIndex) const
    {
        (void)vehicle;
        (void)wheelIndex;
        return {};
    }

    // Soft Bodies
    virtual SoftBodyHandle CreateSoftBody(const SoftBodySettings& settings) { (void)settings; return {}; }
    virtual void DestroySoftBody(SoftBodyHandle softBody) { (void)softBody; }
    virtual bool IsSoftBodyValid(SoftBodyHandle softBody) const { (void)softBody; return false; }
    virtual uint32 GetSoftBodyCount() const { return 0; }
    virtual bool GetSoftBodyVertexPositions(SoftBodyHandle softBody, std::vector<WorldPosition>& outPositions) const
    {
        (void)softBody;
        outPositions.clear();
        return false;
    }
    virtual void SetSoftBodyVertexInverseMass(SoftBodyHandle softBody, uint32 vertexIndex, float32 inverseMass)
    {
        (void)softBody;
        (void)vertexIndex;
        (void)inverseMass;
    }

    // Ragdolls & Cable/Tendon Chains
    virtual RagdollHandle CreateRagdoll(const RagdollSettings& settings) { (void)settings; return {}; }
    virtual void DestroyRagdoll(RagdollHandle ragdoll) { (void)ragdoll; }
    virtual bool IsRagdollValid(RagdollHandle ragdoll) const { (void)ragdoll; return false; }
    virtual uint32 GetRagdollCount() const { return 0; }
    virtual bool GetRagdollBodyTransforms(RagdollHandle ragdoll, std::vector<Transform>& outTransforms) const
    {
        (void)ragdoll;
        outTransforms.clear();
        return false;
    }
    virtual void DriveRagdollToPoseKinematics(RagdollHandle ragdoll, const RagdollPose& pose, float32 deltaTime)
    {
        (void)ragdoll;
        (void)pose;
        (void)deltaTime;
    }

    virtual CableChainHandle CreateCableChain(const CableChainSettings& settings) { (void)settings; return {}; }
    virtual void DestroyCableChain(CableChainHandle chain) { (void)chain; }
    virtual bool IsCableChainValid(CableChainHandle chain) const { (void)chain; return false; }
    virtual uint32 GetCableChainCount() const { return 0; }
    virtual bool GetCableChainPositions(CableChainHandle chain, std::vector<WorldPosition>& outPositions) const
    {
        (void)chain;
        outPositions.clear();
        return false;
    }

    // Events (backend should buffer events and dispatch when asked)
    using ContactCallback = GameEngine::Function<void(const ContactEvent&)>;
    using TriggerCallback = GameEngine::Function<void(const TriggerEvent&)>;

    virtual void SetSurfaceMixCallbacks(SurfaceMixCallback, SurfaceMixCallback) {}
    virtual void SetContactModifyCallback(ContactModifyCallback callback, void* context) = 0;
    virtual void SetBodyContactFlags(BodyHandle body, uint32 contactFlags) = 0;
    virtual void SetContactCallback(ContactCallback callback) = 0;
    virtual void SetTriggerCallback(TriggerCallback callback) = 0;
    virtual void ProcessEvents() = 0;

    /// Snapshot a dynamic body's accumulators between steps. Unsupported backends return false.
    virtual bool ReadPendingForces(BodyHandle, Vector3&, Vector3&) const { return false; }
    /// Replace the next step's forces without waking the body or applying an impulse.
    virtual bool ReplacePendingForces(BodyHandle, const Vector3&, const Vector3&) { return false; }
};

} // namespace GameEngine::Physics

