#include "ProceduralGait.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace GameEngine::ActiveRagdoll
{
namespace
{

constexpr float kTwoPi = 2.0f * std::numbers::pi_v<float>;
constexpr float kDegToRad = std::numbers::pi_v<float> / 180.0f;
constexpr float kMinStepDuration = 0.05f;
constexpr float kMinSpeedEpsilon = 0.01f;

float SmoothStep01(float t)
{
    const float clamped = std::clamp(t, 0.0f, 1.0f);
    return clamped * clamped * (3.0f - 2.0f * clamped);
}

Mathematics::Vector3 Lerp(const Mathematics::Vector3& a, const Mathematics::Vector3& b, float t)
{
    return a + (b - a) * t;
}

} // namespace

ProceduralGaitPlanner::ProceduralGaitPlanner(GaitConfig config) : m_Config(config)
{
    InitializeBiped();
}

void ProceduralGaitPlanner::Configure(const GaitConfig& config)
{
    m_Config = config;
    m_Config.StepTriggerDistance = std::max(0.02f, m_Config.StepTriggerDistance);
    m_Config.StepDuration = std::max(kMinStepDuration, m_Config.StepDuration);
    m_Config.StepHeight = std::max(0.0f, m_Config.StepHeight);
    m_Config.StrideLength = std::max(0.0f, m_Config.StrideLength);
    m_Config.StanceWidth = std::max(0.02f, m_Config.StanceWidth);
    m_Config.HipHeight = std::max(0.05f, m_Config.HipHeight);
    m_Config.MinDutyFactor = std::clamp(m_Config.MinDutyFactor, 0.0f, 0.95f);
    m_Config.MaxSlopeDegrees = std::clamp(m_Config.MaxSlopeDegrees, 0.0f, 80.0f);
    m_Config.StrideSpeedReference = std::max(0.1f, m_Config.StrideSpeedReference);
    m_Config.MaxCadenceScale = std::max(1.0f, m_Config.MaxCadenceScale);
}

void ProceduralGaitPlanner::SetLimbs(std::vector<LimbDefinition> limbs)
{
    m_Limbs = std::move(limbs);
    m_Output.Limbs.assign(m_Limbs.size(), LimbState{});
    m_Initialized = false;
}

void ProceduralGaitPlanner::InitializeBiped()
{
    const float halfWidth = 0.5f * m_Config.StanceWidth;
    SetLimbs({
        LimbDefinition{Mathematics::Vector3(-halfWidth, 0.0f, 0.0f), 0.0f, 1},
        LimbDefinition{Mathematics::Vector3(halfWidth, 0.0f, 0.0f), 0.5f, 0},
    });
}

void ProceduralGaitPlanner::InitializeQuadruped(float halfLength)
{
    const float halfWidth = 0.5f * m_Config.StanceWidth;
    const float length = std::max(0.1f, halfLength);
    // Diagonal trot pairing: front-left with rear-right, front-right with rear-left.
    SetLimbs({
        LimbDefinition{Mathematics::Vector3(-halfWidth, 0.0f, length), 0.0f, 1},
        LimbDefinition{Mathematics::Vector3(halfWidth, 0.0f, length), 0.5f, 0},
        LimbDefinition{Mathematics::Vector3(-halfWidth, 0.0f, -length), 0.5f, 3},
        LimbDefinition{Mathematics::Vector3(halfWidth, 0.0f, -length), 0.0f, 2},
    });
}

GroundSample ProceduralGaitPlanner::QueryGround(const GroundQueryFn& groundQuery,
                                                const Mathematics::Vector3& worldPosition)
{
    if (!groundQuery)
        return GroundSample{0.0f, Mathematics::Vector3(0.0f, 1.0f, 0.0f), true};

    GroundSample sample = groundQuery(worldPosition);
    if (!sample.HasHit)
        return GroundSample{worldPosition.y, Mathematics::Vector3(0.0f, 1.0f, 0.0f), false};

    sample.Normal = sample.Normal.NormalizeOr(Mathematics::Vector3(0.0f, 1.0f, 0.0f));
    if (sample.Normal.y < 0.0f)
        sample.Normal = sample.Normal * -1.0f;
    return sample;
}

float ProceduralGaitPlanner::WrapPhase(float phase)
{
    float wrapped = std::fmod(phase, 1.0f);
    if (wrapped < 0.0f)
        wrapped += 1.0f;
    return wrapped;
}

float ProceduralGaitPlanner::DistanceXZ(const Mathematics::Vector3& a, const Mathematics::Vector3& b)
{
    const float dx = a.x - b.x;
    const float dz = a.z - b.z;
    return std::sqrt(dx * dx + dz * dz);
}

bool ProceduralGaitPlanner::IsOppositeLimbStepping(std::size_t limbIndex) const
{
    const int opposite = m_Limbs[limbIndex].OppositeLimbIndex;
    if (opposite < 0 || static_cast<std::size_t>(opposite) >= m_Output.Limbs.size())
        return false;
    return m_Config.MinDutyFactor >= 0.5f && m_Output.Limbs[static_cast<std::size_t>(opposite)].IsStepping;
}

float ProceduralGaitPlanner::ComputePhaseReadiness(std::size_t limbIndex) const
{
    const float limbPhase = WrapPhase(m_Output.GaitPhase + m_Limbs[limbIndex].PhaseOffset);
    // Peaks at phase 0.0 (start of swing window) and smoothly drops across the cycle.
    return 0.5f * (1.0f + std::cos(limbPhase * kTwoPi));
}

void ProceduralGaitPlanner::Reset(const Mathematics::Vector3& rootPosition,
                                  const Mathematics::Quaternion& rootRotation,
                                  const GroundQueryFn& groundQuery)
{
    m_Output.GaitPhase = 0.0f;
    m_Output.ActiveSteppingLimbs = 0;
    m_Output.SlopeAngleRadians = 0.0f;
    m_Output.SlopePitchRadians = 0.0f;
    m_Output.SlopeRollRadians = 0.0f;
    m_Output.Limbs.assign(m_Limbs.size(), LimbState{});

    float averageHeight = 0.0f;
    for (std::size_t i = 0; i < m_Limbs.size(); ++i)
    {
        const Mathematics::Vector3 restWorld = rootPosition + rootRotation.Rotate(m_Limbs[i].LocalHipOffset);
        const GroundSample ground = QueryGround(groundQuery, restWorld);
        LimbState& limb = m_Output.Limbs[i];
        limb.PlantedPosition = Mathematics::Vector3(restWorld.x, ground.Height, restWorld.z);
        limb.CurrentTarget = limb.PlantedPosition;
        limb.StepStartPosition = limb.PlantedPosition;
        limb.StepEndPosition = limb.PlantedPosition;
        limb.GroundNormal = ground.Normal;
        limb.SwingProgress = 0.0f;
        limb.FootClearance = 0.0f;
        limb.IsStepping = false;
        limb.CompletedSteps = 0;
        averageHeight += ground.Height;
    }

    if (!m_Limbs.empty())
        averageHeight /= static_cast<float>(m_Limbs.size());
    else
        averageHeight = rootPosition.y;

    m_Output.PelvisOffset = Mathematics::Vector3(0.0f, m_Config.HipHeight, 0.0f);
    m_Output.PelvisPosition = Mathematics::Vector3(rootPosition.x, averageHeight + m_Config.HipHeight, rootPosition.z);
    m_Initialized = true;
}

const GaitOutput& ProceduralGaitPlanner::Update(float deltaSeconds,
                                                const Mathematics::Vector3& rootPosition,
                                                const Mathematics::Quaternion& rootRotation,
                                                const Mathematics::Vector3& horizontalVelocity,
                                                const GroundQueryFn& groundQuery)
{
    if (!m_Initialized || m_Output.Limbs.size() != m_Limbs.size())
        Reset(rootPosition, rootRotation, groundQuery);

    if (deltaSeconds <= 0.0f || m_Limbs.empty())
        return m_Output;

    const Mathematics::Vector3 flatVelocity(horizontalVelocity.x, 0.0f, horizontalVelocity.z);
    const float speed = flatVelocity.Length();
    const float speedNormalized = std::clamp(speed / m_Config.StrideSpeedReference, 0.0f, 1.0f);
    const float cadenceScale = 1.0f + speedNormalized * (m_Config.MaxCadenceScale - 1.0f);
    const float effectiveStepDuration = std::max(kMinStepDuration, m_Config.StepDuration / cadenceScale);

    // Advance global gait phase proportionally to locomotion speed.
    if (speed > kMinSpeedEpsilon)
    {
        const float cycleDuration = effectiveStepDuration * 2.0f;
        m_Output.GaitPhase = WrapPhase(m_Output.GaitPhase + deltaSeconds / cycleDuration);
    }

    // 1. Advance currently stepping limbs along their parabolic swing arcs.
    for (std::size_t i = 0; i < m_Limbs.size(); ++i)
    {
        LimbState& limb = m_Output.Limbs[i];
        if (!limb.IsStepping)
            continue;

        limb.SwingProgress += deltaSeconds / effectiveStepDuration;
        if (limb.SwingProgress >= 1.0f)
        {
            const GroundSample landing = QueryGround(groundQuery, limb.StepEndPosition);
            limb.PlantedPosition = Mathematics::Vector3(limb.StepEndPosition.x, landing.Height, limb.StepEndPosition.z);
            limb.CurrentTarget = limb.PlantedPosition;
            limb.GroundNormal = landing.Normal;
            limb.SwingProgress = 0.0f;
            limb.FootClearance = 0.0f;
            limb.IsStepping = false;
            ++limb.CompletedSteps;
            continue;
        }

        const float t = SmoothStep01(limb.SwingProgress);
        Mathematics::Vector3 horizontal = Lerp(limb.StepStartPosition, limb.StepEndPosition, t);
        const GroundSample underFoot = QueryGround(groundQuery, horizontal);
        const float linearHeight =
            limb.StepStartPosition.y + (limb.StepEndPosition.y - limb.StepStartPosition.y) * t;
        const float groundBaseline = std::max(linearHeight, underFoot.Height);
        const float arcLift = 4.0f * limb.SwingProgress * (1.0f - limb.SwingProgress) * m_Config.StepHeight;
        horizontal.y = groundBaseline + arcLift;

        limb.CurrentTarget = horizontal;
        limb.GroundNormal = underFoot.Normal;
        limb.FootClearance = horizontal.y - underFoot.Height;
    }

    // 2. Evaluate step triggers ordered by phase readiness and foothold error.
    struct Candidate
    {
        std::size_t Index;
        float Score;
        Mathematics::Vector3 PredictedTarget;
        GroundSample PredictedGround;
    };
    std::vector<Candidate> candidates;
    candidates.reserve(m_Limbs.size());

    const Mathematics::Vector3 moveDirection =
        speed > kMinSpeedEpsilon ? flatVelocity / speed : Mathematics::Vector3(0.0f, 0.0f, 0.0f);
    const float leadDistance = std::min(m_Config.StrideLength * 0.5f, speed * effectiveStepDuration * 0.55f);

    for (std::size_t i = 0; i < m_Limbs.size(); ++i)
    {
        LimbState& limb = m_Output.Limbs[i];
        if (limb.IsStepping)
            continue;

        const Mathematics::Vector3 restWorld = rootPosition + rootRotation.Rotate(m_Limbs[i].LocalHipOffset);
        const float distanceError = DistanceXZ(limb.PlantedPosition, restWorld);
        const bool distanceTriggered = distanceError >= m_Config.StepTriggerDistance;
        const float limbPhase = WrapPhase(m_Output.GaitPhase + m_Limbs[i].PhaseOffset);
        const bool phaseTriggered =
            speed > kMinSpeedEpsilon && limbPhase < 0.25f && distanceError >= 0.4f * m_Config.StepTriggerDistance;

        if (!distanceTriggered && !phaseTriggered)
            continue;

        const Mathematics::Vector3 predictedXZ = restWorld + moveDirection * leadDistance;
        const GroundSample predictedGround = QueryGround(groundQuery, predictedXZ);
        const float readiness = ComputePhaseReadiness(i);
        const float score = (distanceError / m_Config.StepTriggerDistance) + 0.35f * readiness;
        candidates.push_back(Candidate{i, score,
                                       Mathematics::Vector3(predictedXZ.x, predictedGround.Height, predictedXZ.z),
                                       predictedGround});
    }

    std::sort(candidates.begin(), candidates.end(),
              [](const Candidate& a, const Candidate& b) { return a.Score > b.Score; });

    for (const Candidate& candidate : candidates)
    {
        if (IsOppositeLimbStepping(candidate.Index))
            continue;

        LimbState& limb = m_Output.Limbs[candidate.Index];
        limb.StepStartPosition = limb.PlantedPosition;
        limb.StepEndPosition = candidate.PredictedTarget;
        limb.GroundNormal = candidate.PredictedGround.Normal;
        limb.SwingProgress = 0.0f;
        limb.FootClearance = 0.0f;
        limb.IsStepping = true;
    }

    // 3. Aggregate slope, hip bob, and lateral hip sway.
    float averageFootHeight = 0.0f;
    Mathematics::Vector3 averageNormal(0.0f, 0.0f, 0.0f);
    float swayAccumulator = 0.0f;
    int activeStepping = 0;

    for (std::size_t i = 0; i < m_Limbs.size(); ++i)
    {
        const LimbState& limb = m_Output.Limbs[i];
        averageFootHeight += limb.CurrentTarget.y;
        averageNormal = averageNormal + limb.GroundNormal;
        if (limb.IsStepping)
        {
            ++activeStepping;
            // Shift weight laterally away from the lifted limb toward the stance side.
            const float sideSign = m_Limbs[i].LocalHipOffset.x >= 0.0f ? -1.0f : 1.0f;
            const float weight = std::sin(limb.SwingProgress * std::numbers::pi_v<float>);
            swayAccumulator += sideSign * weight;
        }
    }

    const float invCount = 1.0f / static_cast<float>(m_Limbs.size());
    averageFootHeight *= invCount;
    averageNormal = averageNormal.NormalizeOr(Mathematics::Vector3(0.0f, 1.0f, 0.0f));

    const float maxSlopeRad = m_Config.MaxSlopeDegrees * kDegToRad;
    const float rawSlopeAngle = std::acos(std::clamp(averageNormal.y, -1.0f, 1.0f));
    const float clampedSlopeAngle = std::min(rawSlopeAngle, maxSlopeRad);

    // Express surface normal in character local space to extract pitch and roll.
    const Mathematics::Vector3 localNormal = rootRotation.Conjugated().Rotate(averageNormal);
    const float pitch = std::clamp(std::atan2(-localNormal.z, std::max(0.01f, localNormal.y)), -maxSlopeRad, maxSlopeRad);
    const float roll = std::clamp(std::atan2(localNormal.x, std::max(0.01f, localNormal.y)), -maxSlopeRad, maxSlopeRad);

    const float bobWave = std::sin(m_Output.GaitPhase * kTwoPi * 2.0f);
    const float hipBob = bobWave * m_Config.HipBobAmplitude * speedNormalized;
    const float hipSway = swayAccumulator * m_Config.HipSwayAmplitude;

    const float slopeHipHeight = averageFootHeight + m_Config.HipHeight * std::cos(clampedSlopeAngle);
    const Mathematics::Vector3 localOffset(hipSway, (slopeHipHeight - rootPosition.y) + hipBob, 0.0f);
    const Mathematics::Vector3 worldSway = rootRotation.Rotate(Mathematics::Vector3(hipSway, 0.0f, 0.0f));

    m_Output.PelvisOffset = localOffset;
    m_Output.PelvisPosition =
        Mathematics::Vector3(rootPosition.x + worldSway.x, slopeHipHeight + hipBob, rootPosition.z + worldSway.z);
    m_Output.SlopeAngleRadians = clampedSlopeAngle;
    m_Output.SlopePitchRadians = pitch;
    m_Output.SlopeRollRadians = roll;
    m_Output.ActiveSteppingLimbs = activeStepping;

    return m_Output;
}

} // namespace GameEngine::ActiveRagdoll
