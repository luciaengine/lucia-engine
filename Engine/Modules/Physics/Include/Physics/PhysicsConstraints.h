#pragma once

#include "Physics/PhysicsTypes.h"

#include <cfloat>
#include <numbers>
#include <variant>

namespace GameEngine::Physics
{

enum class ConstraintSpace : uint8
{
    WorldSpace = 0,
    LocalSpace = 1,
};

enum class ConstraintMotorState : uint8
{
    Off = 0,
    Velocity = 1,
    Position = 2,
};

enum class ConstraintSpringMode : uint8
{
    FrequencyAndDamping = 0,
    StiffnessAndDamping = 1,
};

enum class ConstraintAxis : uint8
{
    TranslationX = 0,
    TranslationY = 1,
    TranslationZ = 2,
    RotationX = 3,
    RotationY = 4,
    RotationZ = 5,
    Count = 6,
};

struct ConstraintSpringSettings
{
    ConstraintSpringMode mode = ConstraintSpringMode::FrequencyAndDamping;
    float32 frequencyOrStiffness = 0.0f; // <= 0 means hard limit
    float32 damping = 0.0f;
};

struct ConstraintMotorSettings
{
    ConstraintSpringSettings spring{ConstraintSpringMode::FrequencyAndDamping, 2.0f, 1.0f};
    float32 minForceLimit = -FLT_MAX;
    float32 maxForceLimit = FLT_MAX;
    float32 minTorqueLimit = -FLT_MAX;
    float32 maxTorqueLimit = FLT_MAX;
};

struct ConstraintSettingsBase
{
    BodyHandle bodyA{};
    BodyHandle bodyB{}; // invalid => anchor to fixed world
    bool enableCollision = false;
    ConstraintSpace space = ConstraintSpace::WorldSpace;
};

struct DistanceConstraintSettings : ConstraintSettingsBase
{
    WorldPosition anchorA{};
    WorldPosition anchorB{};
    float32 minDistance = -1.0f; // < 0 auto-computes initial distance in WorldSpace
    float32 maxDistance = -1.0f;
    ConstraintSpringSettings limitsSpring{};
};

struct FixedConstraintSettings : ConstraintSettingsBase
{
    bool autoDetectPoint = true; // only used in WorldSpace
    WorldPosition anchorA{};
    Vector3 axisXA{1.0f, 0.0f, 0.0f};
    Vector3 axisYA{0.0f, 1.0f, 0.0f};
    WorldPosition anchorB{};
    Vector3 axisXB{1.0f, 0.0f, 0.0f};
    Vector3 axisYB{0.0f, 1.0f, 0.0f};
};

struct PointConstraintSettings : ConstraintSettingsBase
{
    WorldPosition anchorA{};
    WorldPosition anchorB{};
};

struct HingeConstraintSettings : ConstraintSettingsBase
{
    WorldPosition anchorA{};
    Vector3 hingeAxisA{0.0f, 1.0f, 0.0f};
    Vector3 normalAxisA{1.0f, 0.0f, 0.0f};
    WorldPosition anchorB{};
    Vector3 hingeAxisB{0.0f, 1.0f, 0.0f};
    Vector3 normalAxisB{1.0f, 0.0f, 0.0f};
    float32 limitsMin = -std::numbers::pi_v<float32>;
    float32 limitsMax = std::numbers::pi_v<float32>;
    ConstraintSpringSettings limitsSpring{};
    float32 maxFrictionTorque = 0.0f;
    ConstraintMotorSettings motor{};
};

struct SliderConstraintSettings : ConstraintSettingsBase
{
    bool autoDetectPoint = false;
    WorldPosition anchorA{};
    Vector3 sliderAxisA{1.0f, 0.0f, 0.0f};
    Vector3 normalAxisA{0.0f, 1.0f, 0.0f};
    WorldPosition anchorB{};
    Vector3 sliderAxisB{1.0f, 0.0f, 0.0f};
    Vector3 normalAxisB{0.0f, 1.0f, 0.0f};
    float32 limitsMin = -FLT_MAX;
    float32 limitsMax = FLT_MAX;
    ConstraintSpringSettings limitsSpring{};
    float32 maxFrictionForce = 0.0f;
    ConstraintMotorSettings motor{};
};

struct ConeConstraintSettings : ConstraintSettingsBase
{
    WorldPosition anchorA{};
    Vector3 twistAxisA{1.0f, 0.0f, 0.0f};
    WorldPosition anchorB{};
    Vector3 twistAxisB{1.0f, 0.0f, 0.0f};
    float32 halfConeAngle = 0.0f; // radians
};

struct SwingTwistConstraintSettings : ConstraintSettingsBase
{
    WorldPosition anchorA{};
    Vector3 twistAxisA{1.0f, 0.0f, 0.0f};
    Vector3 planeAxisA{0.0f, 1.0f, 0.0f};
    WorldPosition anchorB{};
    Vector3 twistAxisB{1.0f, 0.0f, 0.0f};
    Vector3 planeAxisB{0.0f, 1.0f, 0.0f};
    float32 normalHalfConeAngle = 0.0f;
    float32 planeHalfConeAngle = 0.0f;
    float32 twistMinAngle = 0.0f;
    float32 twistMaxAngle = 0.0f;
    float32 maxFrictionTorque = 0.0f;
    ConstraintMotorSettings swingMotor{};
    ConstraintMotorSettings twistMotor{};
};

struct SixDOFConstraintSettings : ConstraintSettingsBase
{
    WorldPosition anchorA{};
    Vector3 axisXA{1.0f, 0.0f, 0.0f};
    Vector3 axisYA{0.0f, 1.0f, 0.0f};
    WorldPosition anchorB{};
    Vector3 axisXB{1.0f, 0.0f, 0.0f};
    Vector3 axisYB{0.0f, 1.0f, 0.0f};
    float32 limitMin[6] = {-FLT_MAX, -FLT_MAX, -FLT_MAX, -FLT_MAX, -FLT_MAX, -FLT_MAX};
    float32 limitMax[6] = {FLT_MAX, FLT_MAX, FLT_MAX, FLT_MAX, FLT_MAX, FLT_MAX};
    float32 maxFriction[6] = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    ConstraintSpringSettings translationLimitsSpring[3]{};
    ConstraintMotorSettings motor[6]{};

    void MakeFreeAxis(ConstraintAxis axis)
    {
        const uint8 idx = static_cast<uint8>(axis);
        if (idx >= static_cast<uint8>(ConstraintAxis::Count))
            return;
        limitMin[idx] = -FLT_MAX;
        limitMax[idx] = FLT_MAX;
    }

    void MakeFixedAxis(ConstraintAxis axis)
    {
        const uint8 idx = static_cast<uint8>(axis);
        if (idx >= static_cast<uint8>(ConstraintAxis::Count))
            return;
        limitMin[idx] = FLT_MAX;
        limitMax[idx] = -FLT_MAX;
    }

    void SetLimitedAxis(ConstraintAxis axis, float32 minVal, float32 maxVal)
    {
        const uint8 idx = static_cast<uint8>(axis);
        if (idx >= static_cast<uint8>(ConstraintAxis::Count))
            return;
        limitMin[idx] = minVal;
        limitMax[idx] = maxVal;
    }
};

using ConstraintDefinition = std::variant<
    DistanceConstraintSettings,
    FixedConstraintSettings,
    PointConstraintSettings,
    HingeConstraintSettings,
    SliderConstraintSettings,
    ConeConstraintSettings,
    SwingTwistConstraintSettings,
    SixDOFConstraintSettings>;

} // namespace GameEngine::Physics
