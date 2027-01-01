#include "Physics/PhysicsWorld.h"

#include "Physics/Backend/IPhysicsBackend.h"
#include "Physics/Backend/JoltPhysicsBackend.h"

#include "Backend/BoxPhysicsFactory.h"
#include "Logger/Logger.h"

#include <algorithm>
#include <cassert>

namespace GameEngine::Physics
{
namespace
{
// The heightfield builder of a world that builds no shapes: every build fails.
std::shared_ptr<const PreparedHeightFieldShape> BuildNoHeightFieldShape(const HeightFieldShapeDef&)
{
    return nullptr;
}

class NullPhysicsBackend final : public IPhysicsBackend
{
public:
    bool Initialize(const PhysicsWorldSettings&, JobSystem::WorkStealingThreadPool*) override { return true; }
    void Shutdown() override {}

    void Step(float32, int32) override {}
    void OptimizeBroadphase() override {}

    ShapeHandle CreateShape(const ShapeDefinition&, const Vector3&) override { return {}; }
    HeightFieldShapeBuilder GetHeightFieldShapeBuilder() const override { return &BuildNoHeightFieldShape; }
    void DestroyShape(ShapeHandle) override {}
    bool IsShapeValid(ShapeHandle shape) const override { return shape.IsValid(); }

    // No-op success: a physics-free build must not force callers onto the
    // (equally no-op but more expensive to orchestrate) rebuild path.
    bool UpdateHeightFieldRegion(BodyHandle, ShapeHandle, const float32*, uint32, uint32, uint32, uint32, uint32,
                                 std::span<const float32>) override
    {
        return true;
    }
    void ActivateBodiesInAABB(const WorldBox&) override {}
    void GetDynamicBodiesInAABB(const WorldBox&, std::vector<BodyBounds>& outBodies) const override { outBodies.clear(); }
    float32 GetContactDistance() const override { return 0.0f; }

    BodyHandle CreateBody(const BodySettings&) override { return {}; }
    void DestroyBody(BodyHandle) override {}
    bool IsBodyValid(BodyHandle body) const override { return body.IsValid(); }

    Transform GetBodyTransform(BodyHandle) const override { return {}; }
    WorldPosition GetCenterOfMassPosition(BodyHandle) const override { return {}; }
    void SetBodyTransform(BodyHandle, const Transform&, ActivationMode) override {}
    void MoveKinematic(BodyHandle, const Transform&, float32) override {}

    Vector3 GetLinearVelocity(BodyHandle) const override { return {}; }
    void SetLinearVelocity(BodyHandle, const Vector3&) override {}
    void GetLinearVelocities(std::span<const BodyHandle>, std::span<Vector3> outVelocities) const override
    {
        std::fill(outVelocities.begin(), outVelocities.end(), Vector3{});
    }

    Vector3 GetAngularVelocity(BodyHandle) const override { return {}; }
    void SetAngularVelocity(BodyHandle, const Vector3&) override {}
    void AddForce(BodyHandle, const Vector3&) override {}
    void AddForceAtPosition(BodyHandle, const Vector3&, const WorldPosition&) override {}
    void AddTorque(BodyHandle, const Vector3&) override {}
    void AddImpulse(BodyHandle, const Vector3&) override {}
    void AddImpulseAtPosition(BodyHandle, const Vector3&, const WorldPosition&) override {}

    CharacterHandle CreateCharacter(const CharacterSettings&) override { return {}; }
    void DestroyCharacter(CharacterHandle) override {}
    bool IsCharacterValid(CharacterHandle character) const override { return character.IsValid(); }

    Transform GetCharacterTransform(CharacterHandle) const override { return {}; }
    void SetCharacterPosition(CharacterHandle, const WorldPosition&) override {}

    Vector3 GetCharacterLinearVelocity(CharacterHandle) const override { return {}; }
    void SetCharacterLinearVelocity(CharacterHandle, const Vector3&) override {}

    bool IsCharacterGrounded(CharacterHandle) const override { return false; }
    Vector3 GetCharacterGroundNormal(CharacterHandle) const override { return Vector3(0.0f, 1.0f, 0.0f); }

    bool RayCast(const RayCastQuery&, RayCastResult&) const override { return false; }
    bool RayCastAll(const RayCastQuery&, std::vector<RayCastResult>& outResults, uint32) const override
    {
        outResults.clear();
        return false;
    }
    bool BoxOverlap(const BoxOverlapQuery&, std::vector<OverlapResult>& outResults, uint32) const override
    {
        outResults.clear();
        return false;
    }
    bool SphereOverlap(const SphereOverlapQuery&, std::vector<OverlapResult>& outResults, uint32) const override
    {
        outResults.clear();
        return false;
    }
    bool SphereCast(const SphereCastQuery&, RayCastResult&) const override { return false; }
    bool CapsuleCast(const CapsuleCastQuery&, RayCastResult&) const override { return false; }

    void SetContactModifyCallback(ContactModifyCallback, void*) override {}
    void SetBodyContactFlags(BodyHandle, uint32) override {}
    void SetContactCallback(IPhysicsBackend::ContactCallback) override {}
    void SetTriggerCallback(IPhysicsBackend::TriggerCallback) override {}
    void ProcessEvents() override {}
};

static std::unique_ptr<IPhysicsBackend> CreateBackend(PhysicsBackend backend)
{
    if (backend == PhysicsBackend::Box3D)
    {
#ifdef GE_PHYSICS_HAS_BOX3D
        return CreateBox3DBackend();
#else
        return nullptr;
#endif
    }
    if (backend == PhysicsBackend::Box2D)
    {
#ifdef GE_PHYSICS_HAS_BOX2D
        return CreateBox2DBackend();
#else
        return nullptr;
#endif
    }
#if GE_PHYSICS_BACKEND_JOLT
    return std::make_unique<JoltPhysicsBackend>();
#else
    return std::make_unique<NullPhysicsBackend>();
#endif
}
} // namespace

PhysicsWorld::PhysicsWorld(const PhysicsWorldSettings& settings, JobSystem::WorkStealingThreadPool* pool)
    : m_DefaultCollisionSteps(std::max(1, settings.collisionSteps))
    , m_ThreadPool(pool)
{
    const auto backend = ResolvePhysicsBackend(settings.backend);
    m_ActiveBackend = backend;
    m_Backend = CreateBackend(backend);
    if (!m_Backend || !m_Backend->Initialize(settings, pool))
    {
        const char* name = PhysicsBackendName(backend);
        Logger::Log::Error("[Physics] {} could not initialize. Check its build option and physics dependencies.", name);
        m_Backend = std::make_unique<NullPhysicsBackend>();
        (void)m_Backend->Initialize(settings, pool);
    }

    UpdateBackendEventCallbacks();
}

PhysicsWorld::~PhysicsWorld()
{
    if (m_Backend)
    {
        m_Backend->Shutdown();
    }
}

PhysicsWorld::PhysicsWorld(PhysicsWorld&&) noexcept = default;
PhysicsWorld& PhysicsWorld::operator=(PhysicsWorld&&) noexcept = default;

void PhysicsWorld::Step(float32 deltaTime, int32 collisionSteps)
{
    if (m_Backend)
    {
        m_AccumContactPairs = 0;
        m_Backend->Step(deltaTime, collisionSteps);
        m_Backend->ProcessEvents();
        m_LastContactPairCount = m_AccumContactPairs;
    }
}

void PhysicsWorld::OptimizeBroadphase()
{
    if (m_Backend)
        m_Backend->OptimizeBroadphase();
}

ShapeHandle PhysicsWorld::CreateShape(const ShapeDefinition& definition, const Vector3& bakedScale)
{
    return m_Backend ? m_Backend->CreateShape(definition, bakedScale) : ShapeHandle{};
}

HeightFieldShapeBuilder PhysicsWorld::GetHeightFieldShapeBuilder() const
{
    return m_Backend ? m_Backend->GetHeightFieldShapeBuilder() : &BuildNoHeightFieldShape;
}

void PhysicsWorld::DestroyShape(ShapeHandle shape)
{
    if (m_Backend)
        m_Backend->DestroyShape(shape);
}

bool PhysicsWorld::IsShapeValid(ShapeHandle shape) const
{
    return m_Backend ? m_Backend->IsShapeValid(shape) : false;
}

bool PhysicsWorld::UpdateHeightFieldRegion(BodyHandle body, ShapeHandle shape,
                                           const float32* allSamples, uint32 gridN,
                                           uint32 x, uint32 z,
                                           uint32 sizeX, uint32 sizeZ,
                                           std::span<const float32> apron)
{
    return m_Backend ? m_Backend->UpdateHeightFieldRegion(body, shape, allSamples, gridN, x, z, sizeX, sizeZ, apron) : false;
}

void PhysicsWorld::ActivateBodiesInAABB(const WorldBox& worldBox)
{
    if (m_Backend)
        m_Backend->ActivateBodiesInAABB(worldBox);
}

void PhysicsWorld::GetDynamicBodiesInAABB(const WorldBox& worldBox, std::vector<BodyBounds>& outBodies) const
{
    if (m_Backend)
        m_Backend->GetDynamicBodiesInAABB(worldBox, outBodies);
    else
        outBodies.clear();
}

float32 PhysicsWorld::GetContactDistance() const
{
    return m_Backend ? m_Backend->GetContactDistance() : 0.0f;
}

BodyHandle PhysicsWorld::CreateBody(const BodySettings& settings)
{
    if (!m_Backend)
        return BodyHandle{};
    BodyHandle h = m_Backend->CreateBody(settings);
    if (h.IsValid())
        ++m_BodyCount;
    return h;
}

void PhysicsWorld::DestroyBody(BodyHandle body)
{
    if (!m_Backend)
        return;
    if (body.IsValid() && m_Backend->IsBodyValid(body) && m_BodyCount > 0)
        --m_BodyCount;
    m_Backend->DestroyBody(body);
}

bool PhysicsWorld::IsBodyValid(BodyHandle body) const
{
    return m_Backend ? m_Backend->IsBodyValid(body) : false;
}

Transform PhysicsWorld::GetBodyTransform(BodyHandle body) const
{
    return m_Backend ? m_Backend->GetBodyTransform(body) : Transform{};
}

void PhysicsWorld::SetBodyTransform(BodyHandle body, const Transform& transform, ActivationMode activation)
{
    if (m_Backend)
        m_Backend->SetBodyTransform(body, transform, activation);
}

void PhysicsWorld::MoveKinematic(BodyHandle body, const Transform& target, float32 deltaTime)
{
    // A non-positive interval yields no finite velocity that reaches the target.
    if (m_Backend && deltaTime > 0.0f)
        m_Backend->MoveKinematic(body, target, deltaTime);
}

Vector3 PhysicsWorld::GetLinearVelocity(BodyHandle body) const
{
    return m_Backend ? m_Backend->GetLinearVelocity(body) : Vector3{};
}

void PhysicsWorld::SetLinearVelocity(BodyHandle body, const Vector3& velocity)
{
    if (m_Backend)
        m_Backend->SetLinearVelocity(body, velocity);
}

void PhysicsWorld::GetLinearVelocities(std::span<const BodyHandle> bodies, std::span<Vector3> outVelocities) const
{
    assert(outVelocities.size() == bodies.size() && "GetLinearVelocities takes one output per body");
    if (m_Backend)
        m_Backend->GetLinearVelocities(bodies, outVelocities);
    else
        std::fill(outVelocities.begin(), outVelocities.end(), Vector3{});
}

Vector3 PhysicsWorld::GetAngularVelocity(BodyHandle body) const
{
    return m_Backend ? m_Backend->GetAngularVelocity(body) : Vector3{};
}

void PhysicsWorld::SetAngularVelocity(BodyHandle body, const Vector3& velocity)
{
    if (m_Backend)
        m_Backend->SetAngularVelocity(body, velocity);
}

bool PhysicsWorld::IsBodyActive(BodyHandle body) const
{
    return m_Backend ? m_Backend->IsBodyActive(body) : false;
}

void PhysicsWorld::SetBodyActive(BodyHandle body, bool active)
{
    if (m_Backend)
        m_Backend->SetBodyActive(body, active);
}

bool PhysicsWorld::SaveSolverState(std::vector<uint8>& outBytes, SolverStateMask mask) const
{
    if (!m_Backend)
    {
        outBytes.clear();
        return false;
    }
    return m_Backend->SaveSolverState(outBytes, mask);
}

bool PhysicsWorld::RestoreSolverState(std::span<const uint8> bytes)
{
    return m_Backend ? m_Backend->RestoreSolverState(bytes) : false;
}

bool PhysicsWorld::ValidateSolverState(std::span<const uint8> expectedBytes,
                                       PhysicsDeterminismCheckResult& outResult) const
{
    if (!m_Backend)
    {
        outResult = {};
        return false;
    }
    return m_Backend->ValidateSolverState(expectedBytes, outResult);
}

bool PhysicsWorld::IsCrossPlatformDeterministicEnabled() const
{
    return m_Backend ? m_Backend->IsCrossPlatformDeterministicEnabled() : false;
}

PhysicsDeterminismInfo PhysicsWorld::GetDeterminismInfo() const
{
    return m_Backend ? m_Backend->GetDeterminismInfo() : PhysicsDeterminismInfo{};
}

uint64 PhysicsWorld::ComputeDeterministicBodyChecksum(std::vector<DeterministicBodyRecord>* outSortedBodies) const
{
    if (!m_Backend)
    {
        if (outSortedBodies)
            outSortedBodies->clear();
        return 0u;
    }
    return m_Backend->ComputeDeterministicBodyChecksum(outSortedBodies);
}

bool PhysicsWorld::VerifyDeterminismReplay(float32 deltaTime, int32 collisionSteps, uint32 steps,
                                           PhysicsDeterminismCheckResult& outResult)
{
    outResult = {};
    if (!m_Backend || deltaTime <= 0.0f || steps == 0u)
        return false;

    const int32 clampedSteps = std::max(1, collisionSteps);
    std::vector<uint8> baselineState;
    if (!m_Backend->SaveSolverState(baselineState, SolverStateMask::All))
        return false;

    for (uint32 i = 0u; i < steps; ++i)
        Step(deltaTime, clampedSteps);

    std::vector<uint8> firstRunState;
    if (!m_Backend->SaveSolverState(firstRunState, SolverStateMask::All))
        return false;

    if (!m_Backend->RestoreSolverState(baselineState))
        return false;

    for (uint32 i = 0u; i < steps; ++i)
        Step(deltaTime, clampedSteps);

    return m_Backend->ValidateSolverState(firstRunState, outResult);
}

WorldPosition PhysicsWorld::GetCenterOfMassPosition(BodyHandle body) const
{
    return m_Backend ? m_Backend->GetCenterOfMassPosition(body) : WorldPosition{};
}

Vector3 PhysicsWorld::GetPointVelocity(BodyHandle body, const WorldPosition& worldPoint) const
{
    if (!m_Backend || !m_Backend->IsBodyValid(body))
        return {};
    const Vector3 linear = m_Backend->GetLinearVelocity(body);
    const Vector3 angular = m_Backend->GetAngularVelocity(body);
    const Vector3 lever = worldPoint - m_Backend->GetCenterOfMassPosition(body);
    return linear + Vector3::Cross(angular, lever);
}

bool PhysicsWorld::ReadPendingForces(BodyHandle body, Vector3& force, Vector3& torque) const
{
    return m_Backend && m_Backend->ReadPendingForces(body, force, torque);
}

bool PhysicsWorld::ReplacePendingForces(BodyHandle body, const Vector3& force, const Vector3& torque)
{
    return m_Backend && m_Backend->ReplacePendingForces(body, force, torque);
}

void PhysicsWorld::AddForce(BodyHandle body, const Vector3& force)
{
    if (m_Backend)
        m_Backend->AddForce(body, force);
}

void PhysicsWorld::AddForceAtPosition(BodyHandle body, const Vector3& force, const WorldPosition& worldPosition)
{
    if (m_Backend)
        m_Backend->AddForceAtPosition(body, force, worldPosition);
}

void PhysicsWorld::AddTorque(BodyHandle body, const Vector3& torque)
{
    if (m_Backend)
        m_Backend->AddTorque(body, torque);
}

void PhysicsWorld::AddImpulse(BodyHandle body, const Vector3& impulse)
{
    if (m_Backend)
        m_Backend->AddImpulse(body, impulse);
}

void PhysicsWorld::AddImpulseAtPosition(BodyHandle body, const Vector3& impulse, const WorldPosition& worldPosition)
{
    if (m_Backend)
        m_Backend->AddImpulseAtPosition(body, impulse, worldPosition);
}

CharacterHandle PhysicsWorld::CreateCharacter(const CharacterSettings& settings)
{
    return m_Backend ? m_Backend->CreateCharacter(settings) : CharacterHandle{};
}

void PhysicsWorld::DestroyCharacter(CharacterHandle character)
{
    if (m_Backend)
        m_Backend->DestroyCharacter(character);
}

bool PhysicsWorld::IsCharacterValid(CharacterHandle character) const
{
    return m_Backend ? m_Backend->IsCharacterValid(character) : false;
}

Transform PhysicsWorld::GetCharacterTransform(CharacterHandle character) const
{
    return m_Backend ? m_Backend->GetCharacterTransform(character) : Transform{};
}

void PhysicsWorld::SetCharacterPosition(CharacterHandle character, const WorldPosition& position)
{
    if (m_Backend)
        m_Backend->SetCharacterPosition(character, position);
}

Vector3 PhysicsWorld::GetCharacterLinearVelocity(CharacterHandle character) const
{
    return m_Backend ? m_Backend->GetCharacterLinearVelocity(character) : Vector3{};
}

void PhysicsWorld::SetCharacterLinearVelocity(CharacterHandle character, const Vector3& velocity)
{
    if (m_Backend)
        m_Backend->SetCharacterLinearVelocity(character, velocity);
}

bool PhysicsWorld::IsCharacterGrounded(CharacterHandle character) const
{
    return m_Backend ? m_Backend->IsCharacterGrounded(character) : false;
}

Vector3 PhysicsWorld::GetCharacterGroundNormal(CharacterHandle character) const
{
    return m_Backend ? m_Backend->GetCharacterGroundNormal(character) : Vector3(0.0f, 1.0f, 0.0f);
}

bool PhysicsWorld::RayCast(const RayCastQuery& query, RayCastResult& outResult) const
{
    return m_Backend ? m_Backend->RayCast(query, outResult) : false;
}

bool PhysicsWorld::RayCastAll(const RayCastQuery& query, std::vector<RayCastResult>& outResults, uint32 maxResults) const
{
    if (!m_Backend)
    {
        outResults.clear();
        return false;
    }
    return m_Backend->RayCastAll(query, outResults, maxResults);
}

bool PhysicsWorld::BoxOverlap(const BoxOverlapQuery& query, std::vector<OverlapResult>& outResults, uint32 maxResults) const
{
    if (!m_Backend)
    {
        outResults.clear();
        return false;
    }
    return m_Backend->BoxOverlap(query, outResults, maxResults);
}

bool PhysicsWorld::SphereOverlap(const SphereOverlapQuery& query, std::vector<OverlapResult>& outResults, uint32 maxResults) const
{
    if (!m_Backend)
    {
        outResults.clear();
        return false;
    }
    return m_Backend->SphereOverlap(query, outResults, maxResults);
}

bool PhysicsWorld::SphereCast(const SphereCastQuery& query, RayCastResult& outResult) const
{
    return m_Backend ? m_Backend->SphereCast(query, outResult) : false;
}

bool PhysicsWorld::CapsuleCast(const CapsuleCastQuery& query, RayCastResult& outResult) const
{
    return m_Backend ? m_Backend->CapsuleCast(query, outResult) : false;
}

ConstraintHandle PhysicsWorld::CreateConstraint(const ConstraintDefinition& definition)
{
    return m_Backend ? m_Backend->CreateConstraint(definition) : ConstraintHandle{};
}

void PhysicsWorld::DestroyConstraint(ConstraintHandle constraint)
{
    if (m_Backend)
        m_Backend->DestroyConstraint(constraint);
}

bool PhysicsWorld::IsConstraintValid(ConstraintHandle constraint) const
{
    return m_Backend ? m_Backend->IsConstraintValid(constraint) : false;
}

uint32 PhysicsWorld::GetConstraintCount() const
{
    return m_Backend ? m_Backend->GetConstraintCount() : 0u;
}

void PhysicsWorld::SetConstraintEnabled(ConstraintHandle constraint, bool enabled)
{
    if (m_Backend)
        m_Backend->SetConstraintEnabled(constraint, enabled);
}

bool PhysicsWorld::IsConstraintEnabled(ConstraintHandle constraint) const
{
    return m_Backend ? m_Backend->IsConstraintEnabled(constraint) : false;
}

void PhysicsWorld::SetHingeMotor(ConstraintHandle constraint, ConstraintMotorState state, float32 targetVelocityOrAngle)
{
    if (m_Backend)
        m_Backend->SetHingeMotor(constraint, state, targetVelocityOrAngle);
}

void PhysicsWorld::SetSliderMotor(ConstraintHandle constraint, ConstraintMotorState state, float32 targetVelocityOrPosition)
{
    if (m_Backend)
        m_Backend->SetSliderMotor(constraint, state, targetVelocityOrPosition);
}

void PhysicsWorld::SetSwingTwistMotor(ConstraintHandle constraint,
                                      ConstraintMotorState swingState,
                                      ConstraintMotorState twistState,
                                      const Vector3& targetAngularVelocityCS,
                                      const Quaternion& targetOrientationCS)
{
    if (m_Backend)
        m_Backend->SetSwingTwistMotor(constraint, swingState, twistState, targetAngularVelocityCS, targetOrientationCS);
}

void PhysicsWorld::SetSixDOFMotor(ConstraintHandle constraint, ConstraintAxis axis, ConstraintMotorState state)
{
    if (m_Backend)
        m_Backend->SetSixDOFMotor(constraint, axis, state);
}

void PhysicsWorld::SetSixDOFTargetVelocity(ConstraintHandle constraint,
                                           const Vector3& linearVelocityCS,
                                           const Vector3& angularVelocityCS)
{
    if (m_Backend)
        m_Backend->SetSixDOFTargetVelocity(constraint, linearVelocityCS, angularVelocityCS);
}

void PhysicsWorld::SetSixDOFTargetPose(ConstraintHandle constraint,
                                       const Vector3& positionCS,
                                       const Quaternion& orientationCS)
{
    if (m_Backend)
        m_Backend->SetSixDOFTargetPose(constraint, positionCS, orientationCS);
}

float32 PhysicsWorld::GetHingeCurrentAngle(ConstraintHandle constraint) const
{
    return m_Backend ? m_Backend->GetHingeCurrentAngle(constraint) : 0.0f;
}

float32 PhysicsWorld::GetSliderCurrentPosition(ConstraintHandle constraint) const
{
    return m_Backend ? m_Backend->GetSliderCurrentPosition(constraint) : 0.0f;
}

Vector3 PhysicsWorld::GetConstraintLinearImpulse(ConstraintHandle constraint) const
{
    return m_Backend ? m_Backend->GetConstraintLinearImpulse(constraint) : Vector3{};
}

VehicleHandle PhysicsWorld::CreateVehicle(const VehicleSettings& settings)
{
    return m_Backend ? m_Backend->CreateVehicle(settings) : VehicleHandle{};
}

void PhysicsWorld::DestroyVehicle(VehicleHandle vehicle)
{
    if (m_Backend)
        m_Backend->DestroyVehicle(vehicle);
}

bool PhysicsWorld::IsVehicleValid(VehicleHandle vehicle) const
{
    return m_Backend ? m_Backend->IsVehicleValid(vehicle) : false;
}

uint32 PhysicsWorld::GetVehicleCount() const
{
    return m_Backend ? m_Backend->GetVehicleCount() : 0u;
}

void PhysicsWorld::SetVehicleInput(VehicleHandle vehicle, const VehicleInput& input)
{
    if (m_Backend)
        m_Backend->SetVehicleInput(vehicle, input);
}

VehicleState PhysicsWorld::GetVehicleState(VehicleHandle vehicle) const
{
    return m_Backend ? m_Backend->GetVehicleState(vehicle) : VehicleState{};
}

WheelState PhysicsWorld::GetWheelState(VehicleHandle vehicle, uint32 wheelIndex) const
{
    return m_Backend ? m_Backend->GetWheelState(vehicle, wheelIndex) : WheelState{};
}

Transform PhysicsWorld::GetWheelWorldTransform(VehicleHandle vehicle, uint32 wheelIndex) const
{
    return m_Backend ? m_Backend->GetWheelWorldTransform(vehicle, wheelIndex) : Transform{};
}

SoftBodyHandle PhysicsWorld::CreateSoftBody(const SoftBodySettings& settings)
{
    return m_Backend ? m_Backend->CreateSoftBody(settings) : SoftBodyHandle{};
}

void PhysicsWorld::DestroySoftBody(SoftBodyHandle softBody)
{
    if (m_Backend)
        m_Backend->DestroySoftBody(softBody);
}

bool PhysicsWorld::IsSoftBodyValid(SoftBodyHandle softBody) const
{
    return m_Backend ? m_Backend->IsSoftBodyValid(softBody) : false;
}

uint32 PhysicsWorld::GetSoftBodyCount() const
{
    return m_Backend ? m_Backend->GetSoftBodyCount() : 0u;
}

bool PhysicsWorld::GetSoftBodyVertexPositions(SoftBodyHandle softBody, std::vector<WorldPosition>& outPositions) const
{
    if (!m_Backend)
    {
        outPositions.clear();
        return false;
    }
    return m_Backend->GetSoftBodyVertexPositions(softBody, outPositions);
}

void PhysicsWorld::SetSoftBodyVertexInverseMass(SoftBodyHandle softBody, uint32 vertexIndex, float32 inverseMass)
{
    if (m_Backend)
        m_Backend->SetSoftBodyVertexInverseMass(softBody, vertexIndex, inverseMass);
}

RagdollHandle PhysicsWorld::CreateRagdoll(const RagdollSettings& settings)
{
    return m_Backend ? m_Backend->CreateRagdoll(settings) : RagdollHandle{};
}

void PhysicsWorld::DestroyRagdoll(RagdollHandle ragdoll)
{
    if (m_Backend)
        m_Backend->DestroyRagdoll(ragdoll);
}

bool PhysicsWorld::IsRagdollValid(RagdollHandle ragdoll) const
{
    return m_Backend ? m_Backend->IsRagdollValid(ragdoll) : false;
}

uint32 PhysicsWorld::GetRagdollCount() const
{
    return m_Backend ? m_Backend->GetRagdollCount() : 0u;
}

bool PhysicsWorld::GetRagdollBodyTransforms(RagdollHandle ragdoll, std::vector<Transform>& outTransforms) const
{
    if (!m_Backend)
    {
        outTransforms.clear();
        return false;
    }
    return m_Backend->GetRagdollBodyTransforms(ragdoll, outTransforms);
}

void PhysicsWorld::DriveRagdollToPoseKinematics(RagdollHandle ragdoll, const RagdollPose& pose, float32 deltaTime)
{
    if (m_Backend && deltaTime > 0.0f)
        m_Backend->DriveRagdollToPoseKinematics(ragdoll, pose, deltaTime);
}

CableChainHandle PhysicsWorld::CreateCableChain(const CableChainSettings& settings)
{
    return m_Backend ? m_Backend->CreateCableChain(settings) : CableChainHandle{};
}

void PhysicsWorld::DestroyCableChain(CableChainHandle chain)
{
    if (m_Backend)
        m_Backend->DestroyCableChain(chain);
}

bool PhysicsWorld::IsCableChainValid(CableChainHandle chain) const
{
    return m_Backend ? m_Backend->IsCableChainValid(chain) : false;
}

uint32 PhysicsWorld::GetCableChainCount() const
{
    return m_Backend ? m_Backend->GetCableChainCount() : 0u;
}

bool PhysicsWorld::GetCableChainPositions(CableChainHandle chain, std::vector<WorldPosition>& outPositions) const
{
    if (!m_Backend)
    {
        outPositions.clear();
        return false;
    }
    return m_Backend->GetCableChainPositions(chain, outPositions);
}

void PhysicsWorld::SetSurfaceMixCallbacks(SurfaceMixCallback friction, SurfaceMixCallback restitution)
{
    if (m_Backend)
        m_Backend->SetSurfaceMixCallbacks(friction, restitution);
}

void PhysicsWorld::SetContactModifyCallback(ContactModifyCallback callback, void* context)
{
    if (m_Backend)
        m_Backend->SetContactModifyCallback(callback, context);
}

void PhysicsWorld::SetBodyContactFlags(BodyHandle body, uint32 contactFlags)
{
    if (m_Backend)
        m_Backend->SetBodyContactFlags(body, contactFlags);
}

void PhysicsWorld::SetContactCallback(ContactCallback callback)
{
    ClearContactListeners();
    if (callback)
        (void)AddContactListener(std::move(callback));
}

void PhysicsWorld::SetTriggerCallback(TriggerCallback callback)
{
    ClearTriggerListeners();
    if (callback)
        (void)AddTriggerListener(std::move(callback));
}

ContactHistory* PhysicsWorld::GetContactHistory()
{
#if GE_PHYSICS_BACKEND_JOLT
    if (auto* jolt = dynamic_cast<JoltPhysicsBackend*>(m_Backend.get()))
        return jolt->GetContactHistory();
#endif
    return nullptr;
}

void PhysicsWorld::ProcessEvents()
{
    if (m_Backend)
        m_Backend->ProcessEvents();
}

PhysicsWorld::ListenerId PhysicsWorld::AddContactListener(ContactCallback callback)
{
    if (!callback)
        return 0;

    const ListenerId id = m_NextListenerId++;
    m_ContactListeners.emplace_back(id, std::move(callback));
    UpdateBackendEventCallbacks();
    return id;
}

PhysicsWorld::ListenerId PhysicsWorld::AddTriggerListener(TriggerCallback callback)
{
    if (!callback)
        return 0;

    const ListenerId id = m_NextListenerId++;
    m_TriggerListeners.emplace_back(id, std::move(callback));
    UpdateBackendEventCallbacks();
    return id;
}

void PhysicsWorld::RemoveContactListener(ListenerId id)
{
    if (id == 0)
        return;
    const auto it = std::remove_if(m_ContactListeners.begin(),
                                   m_ContactListeners.end(),
                                   [&](const auto& p)
                                   {
                                       return p.first == id;
                                   });
    if (it != m_ContactListeners.end())
    {
        m_ContactListeners.erase(it, m_ContactListeners.end());
        UpdateBackendEventCallbacks();
    }
}

void PhysicsWorld::RemoveTriggerListener(ListenerId id)
{
    if (id == 0)
        return;
    const auto it = std::remove_if(m_TriggerListeners.begin(),
                                   m_TriggerListeners.end(),
                                   [&](const auto& p)
                                   {
                                       return p.first == id;
                                   });
    if (it != m_TriggerListeners.end())
    {
        m_TriggerListeners.erase(it, m_TriggerListeners.end());
        UpdateBackendEventCallbacks();
    }
}

void PhysicsWorld::ClearContactListeners()
{
    if (!m_ContactListeners.empty())
    {
        m_ContactListeners.clear();
        UpdateBackendEventCallbacks();
    }
}

void PhysicsWorld::ClearTriggerListeners()
{
    if (!m_TriggerListeners.empty())
    {
        m_TriggerListeners.clear();
        UpdateBackendEventCallbacks();
    }
}

void PhysicsWorld::UpdateBackendEventCallbacks()
{
    if (!m_Backend)
        return;

    // Always install a contact callback so we can count contact pairs per step,
    // even when no user listener is registered.
    m_Backend->SetContactCallback([this](const ContactEvent& e)
                                  {
                                      ++m_AccumContactPairs;
                                      for (auto& it : m_ContactListeners)
                                          it.second(e);
                                  });

    if (m_TriggerListeners.empty())
    {
        m_Backend->SetTriggerCallback({});
    }
    else
    {
        m_Backend->SetTriggerCallback([this](const TriggerEvent& e)
                                      {
                                          for (auto& it : m_TriggerListeners)
                                              it.second(e);
                                      });
    }
}

} // namespace GameEngine::Physics

