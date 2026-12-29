#include "ActiveRagdollSystem.h"

#include "ActiveRagdollComponent.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "PhysicsECS/Components/PhysicsBody.h"
#include "PhysicsECS/PhysicsWorldService.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <cmath>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace GameEngine::ActiveRagdoll
{
namespace
{

constexpr float kMaxStepDt = 0.05f;
constexpr float kStabilizingDampingGain = 1.6f;

struct EntityKey
{
    std::uint64_t WorldId = 0u;
    std::uint64_t EntityBits = 0u;

    bool operator==(const EntityKey& other) const noexcept
    {
        return WorldId == other.WorldId && EntityBits == other.EntityBits;
    }
};

struct EntityKeyHash
{
    std::size_t operator()(const EntityKey& key) const noexcept
    {
        std::uint64_t h = Hashing::HashCombine(Hashing::kFnv1a64OffsetBasis, key.WorldId);
        h = Hashing::HashCombine(h, key.EntityBits);
        return static_cast<std::size_t>(h);
    }
};

struct RuntimeState
{
    ProceduralGaitPlanner Gait;
    BalanceRecoveryController Balance;
    FallBracingSolver Bracing;
    Components::ActiveRagdollRigMode RigMode = Components::ActiveRagdollRigMode::Biped;
    Mathematics::Vector3 LastRootPosition{0.0f, 0.0f, 0.0f};
    bool HasLastRootPosition = false;
    bool Initialized = false;
    bool SeenThisFrame = false;
    BalanceSnapshot LastBalance{};
    GaitOutput LastGait{};
    FallBracingOutput LastBracing{};
};

std::mutex g_StateMutex;
std::unordered_map<EntityKey, RuntimeState, EntityKeyHash> g_States;

bool IsFiniteVec3(const Mathematics::Vector3& v) noexcept
{
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

Mathematics::Vector3 ClampMagnitude(const Mathematics::Vector3& v, float maxMag) noexcept
{
    if (!IsFiniteVec3(v) || maxMag <= 0.0f)
        return Mathematics::Vector3{0.0f, 0.0f, 0.0f};
    const float lenSq = v.LengthSquared();
    const float maxSq = maxMag * maxMag;
    if (lenSq <= maxSq || lenSq <= 1.0e-12f)
        return v;
    const float scale = maxMag / std::sqrt(lenSq);
    return v * scale;
}

GaitConfig BuildGaitConfig(const Components::ActiveRagdoll& comp) noexcept
{
    GaitConfig cfg;
    cfg.StepTriggerDistance = std::max(0.05f, comp.StepTriggerDistance);
    cfg.StepHeight = std::max(0.01f, comp.StepHeight);
    cfg.StepDuration = std::max(0.05f, comp.StepDuration);
    cfg.StrideLength = std::max(0.05f, comp.StrideLength);
    cfg.StanceWidth = std::max(0.05f, comp.StanceWidth);
    cfg.HipHeight = std::max(0.10f, comp.HipHeight);
    cfg.HipBobAmplitude = std::max(0.0f, comp.HipBobAmplitude);
    cfg.HipSwayAmplitude = std::max(0.0f, comp.HipSwayAmplitude);
    cfg.MaxSlopeDegrees = std::clamp(comp.MaxSlopeDegrees, 0.0f, 80.0f);
    return cfg;
}

BalanceConfig BuildBalanceConfig(const Components::ActiveRagdoll& comp) noexcept
{
    BalanceConfig cfg;
    cfg.MassKg = std::max(1.0f, comp.MassKg);
    cfg.CenterOfMassHeight = std::max(0.10f, comp.CenterOfMassHeight);
    cfg.StanceWidthHalf = std::max(0.05f, comp.StanceWidthHalf);
    cfg.RecoverableCaptureMargin = std::max(0.01f, comp.RecoverableCaptureMargin);
    cfg.TripCaptureMargin = std::max(cfg.RecoverableCaptureMargin + 0.05f, comp.TripCaptureMargin);
    cfg.TripDelaySeconds = std::max(0.0f, comp.TripDelaySeconds);
    cfg.VelocityDecayRate = std::max(0.1f, comp.VelocityDecayRate);
    cfg.FootChaseRate = std::max(0.5f, comp.FootChaseRate);
    return cfg;
}

FallBracingConfig BuildBracingConfig(const Components::ActiveRagdoll& comp) noexcept
{
    FallBracingConfig cfg;
    cfg.ArmReachLength = std::max(0.10f, comp.ArmReachLength);
    cfg.WristActivationDistance = std::max(0.05f, comp.WristActivationDistance);
    cfg.MaxBrakingForce = std::max(0.0f, comp.MaxBrakingForce);
    cfg.VelocityMotorGain = std::max(0.1f, comp.VelocityMotorGain);
    cfg.HandFlattenSpeed = std::max(0.1f, comp.HandFlattenSpeed);
    return cfg;
}

void InitializeState(RuntimeState& state,
                     const Components::ActiveRagdoll& comp,
                     const Mathematics::Vector3& rootPos,
                     const Mathematics::Quaternion& rootRot)
{
    state.Gait.Configure(BuildGaitConfig(comp));
    if (comp.RigMode == Components::ActiveRagdollRigMode::Quadruped)
        state.Gait.InitializeQuadruped();
    else
        state.Gait.InitializeBiped();
    state.Gait.Reset(rootPos, rootRot);
    state.LastGait = state.Gait.GetOutput();

    const BalanceConfig balanceCfg = BuildBalanceConfig(comp);
    state.Balance.Configure(balanceCfg);
    const Mathematics::Vector3 com = rootPos + Mathematics::Vector3{0.0f, balanceCfg.CenterOfMassHeight, 0.0f};
    const Mathematics::Vector3 right = rootRot.Rotate(Mathematics::Vector3{1.0f, 0.0f, 0.0f});
    const Mathematics::Vector3 leftFoot = rootPos - right * balanceCfg.StanceWidthHalf;
    const Mathematics::Vector3 rightFoot = rootPos + right * balanceCfg.StanceWidthHalf;
    state.Balance.Reset(com, leftFoot, rightFoot);
    state.LastBalance = state.Balance.GetSnapshot();

    state.Bracing.Configure(BuildBracingConfig(comp));
    state.Bracing.Reset();
    state.LastBracing = state.Bracing.GetOutput();

    state.RigMode = comp.RigMode;
    state.LastRootPosition = rootPos;
    state.HasLastRootPosition = true;
    state.Initialized = true;
}

} // namespace

bool ActiveRagdollSystem::HasScheduledWork(ECS::World& world)
{
    {
        std::lock_guard<std::mutex> lock(g_StateMutex);
        if (!g_States.empty())
            return true;
    }
    return world.Query<ECS::Read<Components::ActiveRagdoll>>().Count() != 0u;
}

void ActiveRagdollSystem::Update(ECS::World& world, float32 deltaTime)
{
    const std::uint64_t worldId = world.GetWorldId();
    const float dt = std::isfinite(deltaTime) ? std::clamp(deltaTime, 0.0f, kMaxStepDt) : 0.0f;
    Physics::PhysicsWorld* physicsWorld = PhysicsECS::PhysicsWorldService::TryGet();

    std::lock_guard<std::mutex> lock(g_StateMutex);
    for (auto& [key, state] : g_States)
    {
        if (key.WorldId == worldId)
            state.SeenThisFrame = false;
    }

    world.Query<ECS::Read<Components::ActiveRagdoll>, ECS::Read<Components::WorldTransform>>().Each(
        [&](ECS::EntityHandle entity,
            const Components::ActiveRagdoll& comp,
            const Components::WorldTransform& worldTransform)
        {
            const EntityKey key{worldId, entity.Bits()};
            if (!comp.Enabled || !ECS::Entity(&world, entity).IsEnabled<Components::ActiveRagdoll>())
                return;

            RuntimeState& state = g_States[key];
            state.SeenThisFrame = true;

            const Mathematics::Vector3 rootPos{
                static_cast<float>(worldTransform.Position.X),
                static_cast<float>(worldTransform.Position.Y),
                static_cast<float>(worldTransform.Position.Z)};

            Components::Transform pose{};
            pose.Position = worldTransform.Position;
            pose.Basis = worldTransform.Basis;
            const Mathematics::Quaternion rootRot = pose.GetRotation();

            if (!state.Initialized || state.RigMode != comp.RigMode)
            {
                InitializeState(state, comp, rootPos, rootRot);
            }
            else
            {
                state.Gait.Configure(BuildGaitConfig(comp));
                state.Balance.Configure(BuildBalanceConfig(comp));
                state.Bracing.Configure(BuildBracingConfig(comp));
            }

            if (dt <= 0.0f)
                return;

            const auto* bodyComp = world.GetComponent<Components::PhysicsBody>(entity);
            const bool hasValidDynamicBody =
                physicsWorld != nullptr &&
                bodyComp != nullptr &&
                bodyComp->body.IsValid() &&
                bodyComp->motionType == Physics::MotionType::Dynamic &&
                physicsWorld->IsBodyValid(bodyComp->body);

            Mathematics::Vector3 bodyVelocity{0.0f, 0.0f, 0.0f};
            if (hasValidDynamicBody)
            {
                bodyVelocity = physicsWorld->GetLinearVelocity(bodyComp->body);
            }
            else if (state.HasLastRootPosition)
            {
                bodyVelocity = (rootPos - state.LastRootPosition) / dt;
            }
            state.LastRootPosition = rootPos;
            state.HasLastRootPosition = true;

            const Mathematics::Vector3 horizontalVelocity{bodyVelocity.x, 0.0f, bodyVelocity.z};
            const GaitOutput& gaitOut = state.Gait.Update(dt, rootPos, rootRot, horizontalVelocity);
            state.LastGait = gaitOut;

            std::vector<Mathematics::Vector3> supportFeet;
            supportFeet.reserve(gaitOut.Limbs.size());
            for (const LimbState& limb : gaitOut.Limbs)
            {
                if (!limb.IsStepping)
                    supportFeet.push_back(limb.PlantedPosition);
            }
            if (supportFeet.empty())
            {
                for (const LimbState& limb : gaitOut.Limbs)
                    supportFeet.push_back(limb.CurrentTarget);
            }
            if (!supportFeet.empty())
                state.Balance.SetSupportFeet(supportFeet);

            const BalanceSnapshot& balanceOut = state.Balance.Update(dt);
            state.LastBalance = balanceOut;

            const Mathematics::Vector3 forward = rootRot.Rotate(Mathematics::Vector3{0.0f, 0.0f, 1.0f});
            const Mathematics::Vector3 right = rootRot.Rotate(Mathematics::Vector3{1.0f, 0.0f, 0.0f});
            const Mathematics::Vector3 shoulderBase =
                gaitOut.PelvisPosition + Mathematics::Vector3{0.0f, 0.43f, 0.0f};
            const float shoulderHalf = std::max(0.12f, comp.StanceWidthHalf);

            FallBracingInput bracingInput;
            bracingInput.PelvisPosition = gaitOut.PelvisPosition;
            bracingInput.BodyVelocity = hasValidDynamicBody ? bodyVelocity : balanceOut.BodyVelocity;
            bracingInput.CharacterForward = forward;
            bracingInput.CharacterRight = right;
            bracingInput.HasLostSupport = (balanceOut.State == BalanceState::LostSupport);
            bracingInput.IsStumbling =
                (balanceOut.State == BalanceState::Recovering || balanceOut.State == BalanceState::DelayedTrip);
            bracingInput.InstabilityFactor = balanceOut.InstabilityFactor;
            bracingInput.FloorPlane = SurfacePlane{
                Mathematics::Vector3{rootPos.x, rootPos.y, rootPos.z},
                Mathematics::Vector3{0.0f, 1.0f, 0.0f},
                true};
            bracingInput.LeftArm = ArmBracingInput{
                shoulderBase - right * shoulderHalf,
                shoulderBase - right * shoulderHalf + Mathematics::Vector3{0.0f, -0.45f, 0.12f},
                bracingInput.BodyVelocity};
            bracingInput.RightArm = ArmBracingInput{
                shoulderBase + right * shoulderHalf,
                shoulderBase + right * shoulderHalf + Mathematics::Vector3{0.0f, -0.45f, 0.12f},
                bracingInput.BodyVelocity};

            const FallBracingOutput& bracingOut = state.Bracing.Solve(dt, bracingInput);
            state.LastBracing = bracingOut;

            if (hasValidDynamicBody && comp.MaxBrakingForce > 0.0f)
            {
                Mathematics::Vector3 hintForce{0.0f, 0.0f, 0.0f};
                if (IsFiniteVec3(bracingOut.TotalBrakingForce))
                    hintForce = hintForce + bracingOut.TotalBrakingForce;

                if (balanceOut.State == BalanceState::Recovering && IsFiniteVec3(bodyVelocity))
                {
                    const float mass = std::max(1.0f, comp.MassKg);
                    const Mathematics::Vector3 stabilizing{
                        -bodyVelocity.x * mass * kStabilizingDampingGain,
                        0.0f,
                        -bodyVelocity.z * mass * kStabilizingDampingGain};
                    hintForce = hintForce + stabilizing;
                }

                const Mathematics::Vector3 safeForce = ClampMagnitude(hintForce, comp.MaxBrakingForce);
                if (safeForce.LengthSquared() > 1.0e-6f)
                    physicsWorld->AddForce(bodyComp->body, safeForce);
            }
        });

    for (auto it = g_States.begin(); it != g_States.end();)
    {
        if (it->first.WorldId == worldId && !it->second.SeenThisFrame)
            it = g_States.erase(it);
        else
            ++it;
    }
}

bool ActiveRagdollSystem::GetLastBalanceOutput(std::uint64_t worldId,
                                               ECS::EntityHandle entity,
                                               BalanceSnapshot& outSnapshot)
{
    std::lock_guard<std::mutex> lock(g_StateMutex);
    const auto it = g_States.find(EntityKey{worldId, entity.Bits()});
    if (it == g_States.end() || !it->second.Initialized)
        return false;
    outSnapshot = it->second.LastBalance;
    return true;
}

bool ActiveRagdollSystem::TriggerPushImpulse(std::uint64_t worldId,
                                             ECS::EntityHandle entity,
                                             const ContactImpulse& contact)
{
    std::lock_guard<std::mutex> lock(g_StateMutex);
    const auto it = g_States.find(EntityKey{worldId, entity.Bits()});
    if (it == g_States.end() || !it->second.Initialized)
        return false;
    if (!IsFiniteVec3(contact.WorldPosition) || !IsFiniteVec3(contact.Impulse))
        return false;
    it->second.Balance.ApplyImpulse(contact);
    it->second.LastBalance = it->second.Balance.GetSnapshot();
    return true;
}

void ActiveRagdollSystem::ReleaseEntity(std::uint64_t worldId, ECS::EntityHandle entity)
{
    std::lock_guard<std::mutex> lock(g_StateMutex);
    g_States.erase(EntityKey{worldId, entity.Bits()});
}

void ActiveRagdollSystem::ClearWorld(std::uint64_t worldId)
{
    std::lock_guard<std::mutex> lock(g_StateMutex);
    for (auto it = g_States.begin(); it != g_States.end();)
    {
        if (it->first.WorldId == worldId)
            it = g_States.erase(it);
        else
            ++it;
    }
}

void ActiveRagdollSystem::ClearAll()
{
    std::lock_guard<std::mutex> lock(g_StateMutex);
    g_States.clear();
}

} // namespace GameEngine::ActiveRagdoll
