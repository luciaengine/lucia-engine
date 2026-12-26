#pragma once

#include <cstdint>
#include <type_traits>

namespace GameEngine::Components
{

enum class ActiveRagdollRigMode : std::uint8_t
{
    Biped = 0,
    Quadruped = 1,
};

enum class ActiveRagdollImpulsePreset : std::uint8_t
{
    LightPush = 0,
    MediumShove = 1,
    HardImpact = 2,
    WallStumble = 3,
};

struct ActiveRagdoll
{
    bool Enabled = true;
    ActiveRagdollRigMode RigMode = ActiveRagdollRigMode::Biped;
    ActiveRagdollImpulsePreset PreviewImpulse = ActiveRagdollImpulsePreset::LightPush;
    float PreviewWalkSpeed = 1.15f;

    // Procedural gait parameters
    float StepTriggerDistance = 0.28f;
    float StepHeight = 0.14f;
    float StepDuration = 0.28f;
    float StrideLength = 0.52f;
    float StanceWidth = 0.22f;
    float HipHeight = 0.92f;
    float HipBobAmplitude = 0.035f;
    float HipSwayAmplitude = 0.028f;
    float MaxSlopeDegrees = 45.0f;

    // Balance recovery parameters
    float MassKg = 75.0f;
    float CenterOfMassHeight = 1.0f;
    float StanceWidthHalf = 0.18f;
    float RecoverableCaptureMargin = 0.60f;
    float TripCaptureMargin = 1.35f;
    float TripDelaySeconds = 0.28f;
    float VelocityDecayRate = 2.8f;
    float FootChaseRate = 9.0f;

    // Protective fall bracing parameters
    float ArmReachLength = 0.62f;
    float WristActivationDistance = 0.35f;
    float MaxBrakingForce = 450.0f;
    float VelocityMotorGain = 14.0f;
    float HandFlattenSpeed = 10.0f;
};

static_assert(std::is_trivially_copyable_v<ActiveRagdoll>,
              "ActiveRagdoll must remain trivially copyable for ECS");
static_assert(sizeof(ActiveRagdoll) <= 512,
              "ActiveRagdoll must stay compact (<= 512 bytes) for ECS chunks");

} // namespace GameEngine::Components
