#pragma once

#include "Mathematics/Vector3.h"

namespace GameEngine::ActiveRagdoll
{

enum class ArmSide
{
    Left,
    Right
};

enum class BracingMode
{
    Inactive,
    FloorBrace,
    WallBrace
};

const char* ToString(BracingMode mode);

struct SurfacePlane
{
    Mathematics::Vector3 Point{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 Normal{0.0f, 1.0f, 0.0f};
    bool Valid = false;
};

struct FallBracingConfig
{
    float ArmReachLength = 0.62f;
    float WristActivationDistance = 0.35f;
    float FloorBraceSpeedThreshold = 1.1f;
    float WallBraceSpeedThreshold = 0.7f;
    float FloorBraceLeadTime = 0.22f;
    float WallBraceLeadTime = 0.18f;
    float ShoulderSpreadOffset = 0.10f;
    float VelocityMotorGain = 14.0f;
    float MaxMotorSpeed = 8.0f;
    float MaxBrakingForce = 450.0f;
    float BrakingDamping = 90.0f;
    float HandFlattenSpeed = 10.0f;
    float HandRelaxSpeed = 4.0f;
};

struct ArmBracingInput
{
    Mathematics::Vector3 ShoulderPosition{0.0f, 1.35f, 0.0f};
    Mathematics::Vector3 CurrentWristPosition{0.0f, 0.85f, 0.0f};
    Mathematics::Vector3 CurrentWristVelocity{0.0f, 0.0f, 0.0f};
};

struct FallBracingInput
{
    Mathematics::Vector3 PelvisPosition{0.0f, 0.92f, 0.0f};
    Mathematics::Vector3 BodyVelocity{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 CharacterForward{0.0f, 0.0f, 1.0f};
    Mathematics::Vector3 CharacterRight{1.0f, 0.0f, 0.0f};
    bool HasLostSupport = false;
    bool IsStumbling = false;
    float InstabilityFactor = 0.0f;
    SurfacePlane FloorPlane{Mathematics::Vector3(0.0f, 0.0f, 0.0f), Mathematics::Vector3(0.0f, 1.0f, 0.0f), true};
    SurfacePlane WallPlane;
    ArmBracingInput LeftArm;
    ArmBracingInput RightArm;
};

struct ArmBracingSolution
{
    BracingMode Mode = BracingMode::Inactive;
    Mathematics::Vector3 TargetWristPosition{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 TargetPalmNormal{0.0f, 1.0f, 0.0f};
    Mathematics::Vector3 DesiredWristVelocity{0.0f, 0.0f, 0.0f};
    Mathematics::Vector3 BrakingForce{0.0f, 0.0f, 0.0f};
    float DistanceToSurface = 0.0f;
    float HandOpenBlend = 0.0f;
    float BraceWeight = 0.0f;
};

struct FallBracingOutput
{
    BracingMode ActiveMode = BracingMode::Inactive;
    ArmBracingSolution LeftArm;
    ArmBracingSolution RightArm;
    Mathematics::Vector3 TotalBrakingForce{0.0f, 0.0f, 0.0f};
};

// Per-arm world-space target solver driving velocity-motor arms toward the floor
// during falls or a wall during stumbles, applying proximity braking force along
// the surface normal and blending hands open flat for impact.
class FallBracingSolver
{
  public:
    explicit FallBracingSolver(FallBracingConfig config = {});

    void Configure(const FallBracingConfig& config);
    const FallBracingConfig& GetConfig() const { return m_Config; }

    void Reset();

    const FallBracingOutput& Solve(float deltaSeconds, const FallBracingInput& input);
    const FallBracingOutput& GetOutput() const { return m_Output; }

  private:
    ArmBracingSolution SolveArm(float deltaSeconds,
                                ArmSide side,
                                BracingMode mode,
                                const SurfacePlane& plane,
                                const FallBracingInput& input,
                                const ArmBracingInput& armInput,
                                float previousHandOpen,
                                float previousBraceWeight) const;

    BracingMode SelectBracingMode(const FallBracingInput& input) const;

    FallBracingConfig m_Config;
    FallBracingOutput m_Output;
};

} // namespace GameEngine::ActiveRagdoll
