#include "FallBracing.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::ActiveRagdoll
{
namespace
{

float MoveToward(float current, float target, float maxDelta)
{
    if (std::abs(target - current) <= maxDelta)
        return target;
    return current + (target > current ? maxDelta : -maxDelta);
}

Mathematics::Vector3 ProjectOntoPlane(const Mathematics::Vector3& point,
                                      const Mathematics::Vector3& planePoint,
                                      const Mathematics::Vector3& unitNormal)
{
    const float signedDistance = Mathematics::Vector3::Dot(point - planePoint, unitNormal);
    return point - unitNormal * signedDistance;
}

Mathematics::Vector3 ClampToReach(const Mathematics::Vector3& origin,
                                  const Mathematics::Vector3& target,
                                  float maxReach)
{
    const Mathematics::Vector3 offset = target - origin;
    const float distance = offset.Length();
    if (distance <= maxReach || distance <= 1.0e-6f)
        return target;
    return origin + offset * (maxReach / distance);
}

Mathematics::Vector3 ClampMagnitude(const Mathematics::Vector3& vector, float maxMagnitude)
{
    const float length = vector.Length();
    if (length <= maxMagnitude || length <= 1.0e-6f)
        return vector;
    return vector * (maxMagnitude / length);
}

} // namespace

const char* ToString(BracingMode mode)
{
    switch (mode)
    {
    case BracingMode::Inactive:
        return "Inactive";
    case BracingMode::FloorBrace:
        return "FloorBrace";
    case BracingMode::WallBrace:
        return "WallBrace";
    }
    return "Unknown";
}

FallBracingSolver::FallBracingSolver(FallBracingConfig config) : m_Config(config)
{
    Reset();
}

void FallBracingSolver::Configure(const FallBracingConfig& config)
{
    m_Config = config;
    m_Config.ArmReachLength = std::max(0.15f, m_Config.ArmReachLength);
    m_Config.WristActivationDistance = std::max(0.05f, m_Config.WristActivationDistance);
    m_Config.MaxMotorSpeed = std::max(0.5f, m_Config.MaxMotorSpeed);
    m_Config.MaxBrakingForce = std::max(0.0f, m_Config.MaxBrakingForce);
    m_Config.BrakingDamping = std::max(0.0f, m_Config.BrakingDamping);
    m_Config.HandFlattenSpeed = std::max(0.5f, m_Config.HandFlattenSpeed);
    m_Config.HandRelaxSpeed = std::max(0.5f, m_Config.HandRelaxSpeed);
}

void FallBracingSolver::Reset()
{
    m_Output = FallBracingOutput{};
}

BracingMode FallBracingSolver::SelectBracingMode(const FallBracingInput& input) const
{
    // Prioritize wall bracing when a wall is close ahead during a stumble or approach.
    if (input.WallPlane.Valid)
    {
        const Mathematics::Vector3 wallNormal =
            input.WallPlane.Normal.NormalizeOr(Mathematics::Vector3(0.0f, 0.0f, -1.0f));
        const float pelvisDistance =
            Mathematics::Vector3::Dot(input.PelvisPosition - input.WallPlane.Point, wallNormal);
        const float approachSpeed = -Mathematics::Vector3::Dot(input.BodyVelocity, wallNormal);
        const float maxTriggerDistance = m_Config.ArmReachLength + m_Config.WristActivationDistance + 0.35f;

        if (pelvisDistance >= -0.2f && pelvisDistance <= maxTriggerDistance)
        {
            if (input.IsStumbling || approachSpeed >= m_Config.WallBraceSpeedThreshold)
                return BracingMode::WallBrace;
        }
    }

    // Engage floor bracing on lost support, high instability, or significant downward speed.
    if (input.FloorPlane.Valid)
    {
        const Mathematics::Vector3 floorNormal =
            input.FloorPlane.Normal.NormalizeOr(Mathematics::Vector3(0.0f, 1.0f, 0.0f));
        const float downwardSpeed = -Mathematics::Vector3::Dot(input.BodyVelocity, floorNormal);
        if (input.HasLostSupport || input.InstabilityFactor >= 0.65f ||
            downwardSpeed >= m_Config.FloorBraceSpeedThreshold)
        {
            return BracingMode::FloorBrace;
        }
    }

    return BracingMode::Inactive;
}

ArmBracingSolution FallBracingSolver::SolveArm(float deltaSeconds,
                                               ArmSide side,
                                               BracingMode mode,
                                               const SurfacePlane& plane,
                                               const FallBracingInput& input,
                                               const ArmBracingInput& armInput,
                                               float previousHandOpen,
                                               float previousBraceWeight) const
{
    ArmBracingSolution solution;
    solution.Mode = mode;

    if (mode == BracingMode::Inactive || !plane.Valid)
    {
        solution.TargetWristPosition = armInput.CurrentWristPosition;
        solution.TargetPalmNormal = Mathematics::Vector3(0.0f, 1.0f, 0.0f);
        solution.DesiredWristVelocity = Mathematics::Vector3(0.0f, 0.0f, 0.0f);
        solution.BrakingForce = Mathematics::Vector3(0.0f, 0.0f, 0.0f);
        solution.DistanceToSurface = 0.0f;
        solution.HandOpenBlend =
            MoveToward(previousHandOpen, 0.0f, m_Config.HandRelaxSpeed * std::max(0.0f, deltaSeconds));
        solution.BraceWeight =
            MoveToward(previousBraceWeight, 0.0f, m_Config.HandRelaxSpeed * std::max(0.0f, deltaSeconds));
        return solution;
    }

    const Mathematics::Vector3 fallbackNormal =
        mode == BracingMode::WallBrace ? Mathematics::Vector3(0.0f, 0.0f, -1.0f)
                                       : Mathematics::Vector3(0.0f, 1.0f, 0.0f);
    const Mathematics::Vector3 unitNormal = plane.Normal.NormalizeOr(fallbackNormal);
    const Mathematics::Vector3 unitRight =
        input.CharacterRight.NormalizeOr(Mathematics::Vector3(1.0f, 0.0f, 0.0f));
    const float sideSign = side == ArmSide::Left ? -1.0f : 1.0f;

    const float leadTime =
        mode == BracingMode::WallBrace ? m_Config.WallBraceLeadTime : m_Config.FloorBraceLeadTime;
    const Mathematics::Vector3 predictedShoulder =
        armInput.ShoulderPosition + input.BodyVelocity * leadTime +
        unitRight * (sideSign * m_Config.ShoulderSpreadOffset);

    const Mathematics::Vector3 projectedOnSurface =
        ProjectOntoPlane(predictedShoulder, plane.Point, unitNormal);
    solution.TargetWristPosition =
        ClampToReach(armInput.ShoulderPosition, projectedOnSurface, m_Config.ArmReachLength);
    solution.TargetPalmNormal = unitNormal;

    const Mathematics::Vector3 positionError = solution.TargetWristPosition - armInput.CurrentWristPosition;
    solution.DesiredWristVelocity =
        ClampMagnitude(positionError * m_Config.VelocityMotorGain, m_Config.MaxMotorSpeed);

    // Distance from the physical wrist to the target bracing surface along its outward normal.
    const float wristDistance =
        Mathematics::Vector3::Dot(armInput.CurrentWristPosition - plane.Point, unitNormal);
    solution.DistanceToSurface = wristDistance;

    float proximity = 0.0f;
    if (wristDistance <= m_Config.WristActivationDistance)
    {
        proximity = std::clamp(1.0f - (wristDistance / m_Config.WristActivationDistance), 0.0f, 1.0f);
        // Combine wrist velocity and body velocity to resist closing speed along the contact normal.
        const float bodyApproach = std::max(0.0f, -Mathematics::Vector3::Dot(input.BodyVelocity, unitNormal));
        const float wristApproach =
            std::max(0.0f, -Mathematics::Vector3::Dot(armInput.CurrentWristVelocity, unitNormal));
        const float approachSpeed = std::max(bodyApproach, wristApproach);

        const float springForce = proximity * m_Config.MaxBrakingForce * 0.55f;
        const float dampingForce = proximity * approachSpeed * m_Config.BrakingDamping;
        const float totalMagnitude = std::min(m_Config.MaxBrakingForce, springForce + dampingForce);
        solution.BrakingForce = unitNormal * totalMagnitude;
    }

    const float dt = std::max(0.0f, deltaSeconds);
    const float handSpeedScale = 1.0f + proximity * 1.5f;
    solution.HandOpenBlend =
        MoveToward(previousHandOpen, 1.0f, m_Config.HandFlattenSpeed * handSpeedScale * dt);
    solution.BraceWeight = MoveToward(previousBraceWeight, 1.0f, m_Config.HandFlattenSpeed * dt);
    return solution;
}

const FallBracingOutput& FallBracingSolver::Solve(float deltaSeconds, const FallBracingInput& input)
{
    const BracingMode mode = SelectBracingMode(input);
    const SurfacePlane& activePlane = mode == BracingMode::WallBrace ? input.WallPlane : input.FloorPlane;

    m_Output.ActiveMode = mode;
    m_Output.LeftArm = SolveArm(deltaSeconds, ArmSide::Left, mode, activePlane, input, input.LeftArm,
                                m_Output.LeftArm.HandOpenBlend, m_Output.LeftArm.BraceWeight);
    m_Output.RightArm = SolveArm(deltaSeconds, ArmSide::Right, mode, activePlane, input, input.RightArm,
                                 m_Output.RightArm.HandOpenBlend, m_Output.RightArm.BraceWeight);
    m_Output.TotalBrakingForce = m_Output.LeftArm.BrakingForce + m_Output.RightArm.BrakingForce;
    return m_Output;
}

} // namespace GameEngine::ActiveRagdoll
