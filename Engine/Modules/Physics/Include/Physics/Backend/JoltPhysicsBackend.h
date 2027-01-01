#pragma once

#include "Physics/Backend/IPhysicsBackend.h"

namespace GameEngine::Physics
{
class ContactHistory;
// Jolt-backed implementation of IPhysicsBackend.
class JoltPhysicsBackend final : public IPhysicsBackend
{
public:
    JoltPhysicsBackend();
    ~JoltPhysicsBackend() override;

    bool Initialize(const PhysicsWorldSettings& settings, JobSystem::WorkStealingThreadPool* pool) override;
    void Shutdown() override;

    void Step(float32 deltaTime, int32 collisionSteps) override;
    void OptimizeBroadphase() override;

    ShapeHandle CreateShape(const ShapeDefinition& definition, const Vector3& bakedScale) override;
    HeightFieldShapeBuilder GetHeightFieldShapeBuilder() const override;
    void DestroyShape(ShapeHandle shape) override;
    bool IsShapeValid(ShapeHandle shape) const override;

    bool UpdateHeightFieldRegion(BodyHandle body, ShapeHandle shape,
                                 const float32* allSamples, uint32 gridN,
                                 uint32 x, uint32 z,
                                 uint32 sizeX, uint32 sizeZ,
                                 std::span<const float32> apron) override;
    void ActivateBodiesInAABB(const WorldBox& worldBox) override;
    void GetDynamicBodiesInAABB(const WorldBox& worldBox, std::vector<BodyBounds>& outBodies) const override;
    float32 GetContactDistance() const override;

    BodyHandle CreateBody(const BodySettings& settings) override;
    void DestroyBody(BodyHandle body) override;
    bool IsBodyValid(BodyHandle body) const override;

    Transform GetBodyTransform(BodyHandle body) const override;
    WorldPosition GetCenterOfMassPosition(BodyHandle body) const override;
    void SetBodyTransform(BodyHandle body, const Transform& transform, ActivationMode activation) override;
    void MoveKinematic(BodyHandle body, const Transform& target, float32 deltaTime) override;

    Vector3 GetLinearVelocity(BodyHandle body) const override;
    void SetLinearVelocity(BodyHandle body, const Vector3& velocity) override;
    void GetLinearVelocities(std::span<const BodyHandle> bodies, std::span<Vector3> outVelocities) const override;

    Vector3 GetAngularVelocity(BodyHandle body) const override;
    void SetAngularVelocity(BodyHandle body, const Vector3& velocity) override;
    bool IsBodyActive(BodyHandle body) const override;
    void SetBodyActive(BodyHandle body, bool active) override;
    bool SaveSolverState(std::vector<uint8>& outBytes, SolverStateMask mask = SolverStateMask::All) const override;
    bool RestoreSolverState(std::span<const uint8> bytes) override;
    bool ValidateSolverState(std::span<const uint8> expectedBytes,
                             PhysicsDeterminismCheckResult& outResult) const override;
    bool IsCrossPlatformDeterministicEnabled() const override;
    PhysicsDeterminismInfo GetDeterminismInfo() const override;
    uint64 ComputeDeterministicBodyChecksum(std::vector<DeterministicBodyRecord>* outSortedBodies = nullptr) const override;
    /// Snapshot a dynamic body's accumulators between steps. Unsupported backends return false.
    bool ReadPendingForces(BodyHandle body, Vector3& force, Vector3& torque) const override;
    /// Replace the next step's forces without waking the body or applying an impulse.
    bool ReplacePendingForces(BodyHandle body, const Vector3& force, const Vector3& torque) override;
    void AddForce(BodyHandle body, const Vector3& force) override;
    void AddForceAtPosition(BodyHandle body, const Vector3& force, const WorldPosition& worldPosition) override;
    void AddTorque(BodyHandle body, const Vector3& torque) override;
    void AddImpulse(BodyHandle body, const Vector3& impulse) override;
    void AddImpulseAtPosition(BodyHandle body, const Vector3& impulse, const WorldPosition& worldPosition) override;

    CharacterHandle CreateCharacter(const CharacterSettings& settings) override;
    void DestroyCharacter(CharacterHandle character) override;
    bool IsCharacterValid(CharacterHandle character) const override;

    Transform GetCharacterTransform(CharacterHandle character) const override;
    void SetCharacterPosition(CharacterHandle character, const WorldPosition& position) override;

    Vector3 GetCharacterLinearVelocity(CharacterHandle character) const override;
    void SetCharacterLinearVelocity(CharacterHandle character, const Vector3& velocity) override;

    bool IsCharacterGrounded(CharacterHandle character) const override;
    Vector3 GetCharacterGroundNormal(CharacterHandle character) const override;

    bool RayCast(const RayCastQuery& query, RayCastResult& outResult) const override;
    bool RayCastAll(const RayCastQuery& query, std::vector<RayCastResult>& outResults, uint32 maxResults) const override;
    bool BoxOverlap(const BoxOverlapQuery& query, std::vector<OverlapResult>& outResults, uint32 maxResults) const override;
    bool SphereOverlap(const SphereOverlapQuery& query, std::vector<OverlapResult>& outResults, uint32 maxResults) const override;
    bool SphereCast(const SphereCastQuery& query, RayCastResult& outResult) const override;
    bool CapsuleCast(const CapsuleCastQuery& query, RayCastResult& outResult) const override;

    ConstraintHandle CreateConstraint(const ConstraintDefinition& definition) override;
    void DestroyConstraint(ConstraintHandle constraint) override;
    bool IsConstraintValid(ConstraintHandle constraint) const override;
    uint32 GetConstraintCount() const override;
    void SetConstraintEnabled(ConstraintHandle constraint, bool enabled) override;
    bool IsConstraintEnabled(ConstraintHandle constraint) const override;
    void SetHingeMotor(ConstraintHandle constraint, ConstraintMotorState state, float32 targetVelocityOrAngle) override;
    void SetSliderMotor(ConstraintHandle constraint, ConstraintMotorState state, float32 targetVelocityOrPosition) override;
    void SetSwingTwistMotor(ConstraintHandle constraint,
                            ConstraintMotorState swingState,
                            ConstraintMotorState twistState,
                            const Vector3& targetAngularVelocityCS,
                            const Quaternion& targetOrientationCS) override;
    void SetSixDOFMotor(ConstraintHandle constraint, ConstraintAxis axis, ConstraintMotorState state) override;
    void SetSixDOFTargetVelocity(ConstraintHandle constraint,
                                 const Vector3& linearVelocityCS,
                                 const Vector3& angularVelocityCS) override;
    void SetSixDOFTargetPose(ConstraintHandle constraint,
                             const Vector3& positionCS,
                             const Quaternion& orientationCS) override;
    float32 GetHingeCurrentAngle(ConstraintHandle constraint) const override;
    float32 GetSliderCurrentPosition(ConstraintHandle constraint) const override;
    Vector3 GetConstraintLinearImpulse(ConstraintHandle constraint) const override;

    VehicleHandle CreateVehicle(const VehicleSettings& settings) override;
    void DestroyVehicle(VehicleHandle vehicle) override;
    bool IsVehicleValid(VehicleHandle vehicle) const override;
    uint32 GetVehicleCount() const override;
    void SetVehicleInput(VehicleHandle vehicle, const VehicleInput& input) override;
    VehicleState GetVehicleState(VehicleHandle vehicle) const override;
    WheelState GetWheelState(VehicleHandle vehicle, uint32 wheelIndex) const override;
    Transform GetWheelWorldTransform(VehicleHandle vehicle, uint32 wheelIndex) const override;

    SoftBodyHandle CreateSoftBody(const SoftBodySettings& settings) override;
    void DestroySoftBody(SoftBodyHandle softBody) override;
    bool IsSoftBodyValid(SoftBodyHandle softBody) const override;
    uint32 GetSoftBodyCount() const override;
    bool GetSoftBodyVertexPositions(SoftBodyHandle softBody, std::vector<WorldPosition>& outPositions) const override;
    void SetSoftBodyVertexInverseMass(SoftBodyHandle softBody, uint32 vertexIndex, float32 inverseMass) override;

    RagdollHandle CreateRagdoll(const RagdollSettings& settings) override;
    void DestroyRagdoll(RagdollHandle ragdoll) override;
    bool IsRagdollValid(RagdollHandle ragdoll) const override;
    uint32 GetRagdollCount() const override;
    bool GetRagdollBodyTransforms(RagdollHandle ragdoll, std::vector<Transform>& outTransforms) const override;
    void DriveRagdollToPoseKinematics(RagdollHandle ragdoll, const RagdollPose& pose, float32 deltaTime) override;

    CableChainHandle CreateCableChain(const CableChainSettings& settings) override;
    void DestroyCableChain(CableChainHandle chain) override;
    bool IsCableChainValid(CableChainHandle chain) const override;
    uint32 GetCableChainCount() const override;
    bool GetCableChainPositions(CableChainHandle chain, std::vector<WorldPosition>& outPositions) const override;

    void SetContactModifyCallback(ContactModifyCallback callback, void* context) override;
    void SetBodyContactFlags(BodyHandle body, uint32 contactFlags) override;
    void SetContactCallback(ContactCallback callback) override;
    void SetTriggerCallback(TriggerCallback callback) override;
    void ProcessEvents() override;

    /// A borrowed, paused-world view of contact events. Null when unsupported.
    ContactHistory* GetContactHistory();

private:
    struct Impl;
    Impl* m_Impl = nullptr;
};

} // namespace GameEngine::Physics

