#pragma once

#include "Physics/PhysicsTypes.h"

#include <numbers>
#include <vector>

namespace GameEngine::Physics
{

struct WheelSettings
{
    Vector3 position{0.0f, 0.0f, 0.0f};
    Vector3 suspensionDirection{0.0f, -1.0f, 0.0f};
    Vector3 steeringAxis{0.0f, 1.0f, 0.0f};
    Vector3 wheelUp{0.0f, 1.0f, 0.0f};
    Vector3 wheelForward{0.0f, 0.0f, 1.0f};
    float32 suspensionMinLength = 0.25f;
    float32 suspensionMaxLength = 0.5f;
    float32 suspensionFrequency = 1.5f;
    float32 suspensionDamping = 0.5f;
    float32 radius = 0.35f;
    float32 width = 0.2f;
    float32 maxSteerAngleRadians = 0.55f;
    float32 maxBrakeTorque = 1500.0f;
    float32 maxHandBrakeTorque = 4000.0f;
};

struct VehicleDifferentialSettings
{
    int32 leftWheel = -1;
    int32 rightWheel = -1;
    float32 differentialRatio = 3.42f;
    float32 leftRightSplit = 0.5f;
    float32 limitedSlipRatio = 1.4f;
    float32 engineTorqueRatio = 1.0f;
};

struct VehicleAntiRollBarSettings
{
    int32 leftWheel = -1;
    int32 rightWheel = -1;
    float32 stiffness = 1000.0f;
};

struct VehicleEngineSettings
{
    float32 maxTorque = 500.0f;
    float32 minRPM = 1000.0f;
    float32 maxRPM = 6000.0f;
};

struct VehicleSettings
{
    BodyHandle chassisBody{};
    Vector3 up{0.0f, 1.0f, 0.0f};
    Vector3 forward{0.0f, 0.0f, 1.0f};
    float32 maxPitchRollAngleRadians = std::numbers::pi_v<float32>;
    CollisionLayer wheelCastLayer = Layers::Dynamic;
    VehicleEngineSettings engine{};
    std::vector<WheelSettings> wheels;
    std::vector<VehicleDifferentialSettings> differentials;
    std::vector<VehicleAntiRollBarSettings> antiRollBars;
};

struct VehicleInput
{
    float32 throttle = 0.0f;
    float32 steer = 0.0f;
    float32 brake = 0.0f;
    float32 handBrake = 0.0f;
};

struct WheelState
{
    bool hasContact = false;
    WorldPosition contactPosition{};
    Vector3 contactNormal{0.0f, 1.0f, 0.0f};
    float32 suspensionLength = 0.0f;
    float32 steerAngle = 0.0f;
    float32 rotationAngle = 0.0f;
};

struct VehicleState
{
    float32 engineRPM = 0.0f;
    int32 currentGear = 0;
    uint32 wheelCount = 0;
};

} // namespace GameEngine::Physics
