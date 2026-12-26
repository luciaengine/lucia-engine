#pragma once

#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"

#include <cstddef>
#include <functional>
#include <vector>

namespace GameEngine::ActiveRagdoll
{

struct GaitConfig
{
    float StepTriggerDistance = 0.28f;
    float StrideLength = 0.52f;
    float StepDuration = 0.28f;
    float StepHeight = 0.14f;
    float StanceWidth = 0.22f;
    float HipHeight = 0.92f;
    float HipBobAmplitude = 0.035f;
    float HipSwayAmplitude = 0.028f;
    float MinDutyFactor = 0.52f;
    float MaxSlopeDegrees = 45.0f;
    float StrideSpeedReference = 1.6f;
    float MaxCadenceScale = 2.0f;
};

struct LimbDefinition
{
    Mathematics::Vector3 LocalHipOffset{0.0f, 0.0f, 0.0f};
    float PhaseOffset = 0.0f;
    int OppositeLimbIndex = -1;
};

struct GroundSample
{
    float Height = 0.0f;
    Mathematics::Vector3 Normal{0.0f, 1.0f, 0.0f};
    bool HasHit = true;
};

using GroundQueryFn = std::function<GroundSample(const Mathematics::Vector3& worldPosition)>;

struct LimbState
{
    Mathematics::Vector3 CurrentTarget{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 PlantedPosition{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 StepStartPosition{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 StepEndPosition{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 GroundNormal{0.0f, 1.0f, 0.0f};
    float SwingProgress = 0.0f;
    float FootClearance = 0.0f;
    bool IsStepping = false;
    int CompletedSteps = 0;
};

struct GaitOutput
{
    Mathematics::Vector3 PelvisPosition{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 PelvisOffset{0.0f, 0.0f, 0.0f};
    float GaitPhase = 0.0f;
    float SlopeAngleRadians = 0.0f;
    float SlopePitchRadians = 0.0f;
    float SlopeRollRadians = 0.0f;
    int ActiveSteppingLimbs = 0;
    std::vector<LimbState> Limbs;
};

// Phase-driven multi-limb foot-target planner with step trigger distance,
// parabolic swing arc lift, hip bob/sway, and terrain slope adaptation.
class ProceduralGaitPlanner
{
  public:
    explicit ProceduralGaitPlanner(GaitConfig config = {});

    void Configure(const GaitConfig& config);
    const GaitConfig& GetConfig() const { return m_Config; }

    void SetLimbs(std::vector<LimbDefinition> limbs);
    void InitializeBiped();
    void InitializeQuadruped(float halfLength = 0.55f);

    void Reset(const Mathematics::Vector3& rootPosition,
               const Mathematics::Quaternion& rootRotation,
               const GroundQueryFn& groundQuery = nullptr);

    const GaitOutput& Update(float deltaSeconds,
                             const Mathematics::Vector3& rootPosition,
                             const Mathematics::Quaternion& rootRotation,
                             const Mathematics::Vector3& horizontalVelocity,
                             const GroundQueryFn& groundQuery = nullptr);

    const GaitOutput& GetOutput() const { return m_Output; }
    std::size_t GetLimbCount() const { return m_Limbs.size(); }

  private:
    static GroundSample QueryGround(const GroundQueryFn& groundQuery,
                                    const Mathematics::Vector3& worldPosition);
    static float WrapPhase(float phase);
    static float DistanceXZ(const Mathematics::Vector3& a, const Mathematics::Vector3& b);
    bool IsOppositeLimbStepping(std::size_t limbIndex) const;
    float ComputePhaseReadiness(std::size_t limbIndex) const;

    GaitConfig m_Config;
    std::vector<LimbDefinition> m_Limbs;
    GaitOutput m_Output;
    bool m_Initialized = false;
};

} // namespace GameEngine::ActiveRagdoll
