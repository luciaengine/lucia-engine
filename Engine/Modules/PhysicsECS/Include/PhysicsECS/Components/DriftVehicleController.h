// Adapted from diffusionstudio/fuji-drift (MIT License, Copyright (c) 2026 Diffusion Studio Inc.).

#pragma once

#include "Physics/DriftVehicleModel.h"
#include "Types/Types.h"

#include <type_traits>

namespace GameEngine::Components
{

/// Opt-in ECS component driving the deterministic 120 Hz DriftVehicleModel.
/// Exposes Enhanced Input-compatible driving fields, vehicle tuning, chase camera state,
/// exhaust afterfire telemetry, and surface rumble hints. Trivially copyable for ECS storage.
struct DriftVehicleController
{
    bool enabled = true;
    bool driveTransform = true;
    bool syncToPhysicsBody = true;
    uint32 preset = 0u; ///< 0 = SportCoupe, 1 = RallySedan, 2 = OffroadTruck.

    // Authoring tuning overrides
    float32 wheelbase = 2.665f;
    float32 wheelRadius = 0.3266f;
    float32 frontTrack = 1.48f;
    float32 rearTrack = 1.49f;
    float32 massKg = 1420.0f;
    uint32 drivetrainMode = 0u; ///< 0 = AWD, 1 = RWD, 2 = FWD.
    float32 rearTorqueBiasGrip = 0.625f;
    float32 rearTorqueBiasSlide = 0.705f;
    float32 powerScale = 1.0f;
    float32 gripScale = 1.0f;
    float32 suspensionStiffness = 184.0f;
    float32 suspensionDamping = 18.0f;
    float32 maxSteerRadians = 0.68f;

    // Enhanced Input-compatible control inputs
    float32 throttle = 0.0f;
    float32 steer = 0.0f;
    float32 brake = 0.0f;
    bool handbrake = false;
    bool nitro = false;
    bool resetRequested = false;

    // Runtime readback telemetry
    float32 speedMps = 0.0f;
    float32 forwardSpeedMps = 0.0f;
    float32 sidewaysSpeedMps = 0.0f;
    float32 bodySlipAngleRadians = 0.0f;
    float32 engineRpm = 935.0f;
    int32 currentGear = 1;
    float32 skidIntensity = 0.0f;
    float32 boost = 0.0f;
    float32 rearTorqueSplit = 0.625f;
    float32 afterfireIntensity = 0.0f;
    bool afterfireActive = false;
    bool nitroActive = false;
    float32 nitroCooldownSeconds = 0.0f;
    float32 rumbleLow = 0.0f;
    float32 rumbleHigh = 0.0f;
    uint32 groundedWheelCount = 4u;
    float32 averageWheelRotation = 0.0f;

    Mathematics::WorldPosition chaseCameraPosition{};
    Mathematics::WorldPosition chaseCameraLookTarget{};
    float32 chaseCameraFovBoostDegrees = 0.0f;
    float32 chaseCameraBankAngle = 0.0f;

    bool initialized = false;            // @ge-hidden
    std::uint64_t runtimeId = 0u;        // @ge-hidden
    std::uint64_t worldGeneration = 0u;  // @ge-hidden
};

static_assert(std::is_trivially_copyable_v<DriftVehicleController>,
              "DriftVehicleController must remain trivially copyable for ECS storage.");

} // namespace GameEngine::Components
