// Adapted from diffusionstudio/fuji-drift (MIT License, Copyright (c) 2026 Diffusion Studio Inc.).

#include "Physics/DriftVehicleModel.h"

#include "Mathematics/Interpolation.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace GameEngine::Physics
{
namespace
{

constexpr float32 kPi = std::numbers::pi_v<float32>;

// Indexed identically to SurfaceKind (0..10).
constexpr std::array<SurfaceMaterialParams, static_cast<size_t>(SurfaceKind::Count)> kSurfaceTable = {{
    // DryAsphalt
    {1.87f, 1.87f, 0.34f, 1.00f, 0.00f, 0.00f, 0.00f, 16.0f, 0.24f, 0.12f, 0.806f, 1.00f, 0.08f, 0.05f, 0.00f},
    // DryDirtGravel
    {1.55f, 1.48f, 0.48f, 1.02f, 0.00f, 0.08f, 0.45f, 14.0f, 0.24f, 0.12f, 0.78f, 0.32f, 0.38f, 0.46f, 0.35f},
    // WetPuddle
    {1.24f, 1.16f, 0.56f, 1.04f, 0.72f, 0.22f, 0.20f, 12.5f, 0.25f, 0.14f, 0.74f, 0.28f, 0.16f, 0.35f, 0.65f},
    // Mud
    {0.72f, 0.64f, 1.32f, 1.06f, 0.22f, 0.88f, 0.76f, 8.0f, 0.28f, 0.16f, 0.66f, 0.12f, 0.46f, 0.36f, 1.00f},
    // Snow
    {0.84f, 0.76f, 0.92f, 1.04f, 0.08f, 0.55f, 0.48f, 9.0f, 0.27f, 0.15f, 0.70f, 0.18f, 0.22f, 0.32f, 0.80f},
    // Slush
    {0.78f, 0.72f, 1.10f, 1.05f, 0.58f, 0.68f, 0.55f, 8.5f, 0.28f, 0.16f, 0.68f, 0.16f, 0.30f, 0.44f, 0.85f},
    // Ice
    {0.38f, 0.34f, 0.24f, 1.00f, 0.12f, 0.00f, 0.08f, 5.5f, 0.32f, 0.20f, 0.62f, 0.45f, 0.10f, 0.26f, 0.15f},
    // DrySand
    {0.96f, 0.88f, 1.05f, 1.05f, 0.00f, 0.62f, 0.58f, 9.5f, 0.27f, 0.15f, 0.70f, 0.15f, 0.34f, 0.30f, 0.55f},
    // WetSand
    {1.12f, 1.05f, 0.78f, 1.04f, 0.15f, 0.34f, 0.42f, 11.5f, 0.25f, 0.14f, 0.74f, 0.22f, 0.26f, 0.28f, 0.70f},
    // GrassFoliage
    {1.18f, 1.10f, 0.68f, 1.03f, 0.05f, 0.16f, 0.15f, 12.0f, 0.25f, 0.14f, 0.74f, 0.25f, 0.28f, 0.22f, 0.45f},
    // ShallowWater
    {0.68f, 0.60f, 1.48f, 1.08f, 0.92f, 0.96f, 0.12f, 7.5f, 0.30f, 0.18f, 0.65f, 0.10f, 0.32f, 0.54f, 0.90f},
}};

float32 SignOrZero(float32 value) noexcept
{
    if (value > 0.0f)
        return 1.0f;
    if (value < 0.0f)
        return -1.0f;
    return 0.0f;
}

float32 ComputeTireLateralForce(float32 angle,
                                float32 load,
                                float32 longitudinal,
                                float32 stiffness,
                                float32 falloff) noexcept
{
    const float32 capacity = std::sqrt(std::max(0.0f, load * load - longitudinal * longitudinal));
    return capacity * std::tanh(stiffness * angle) *
           (1.0f - falloff * Math::SmoothStep(0.14f, 0.55f, std::abs(angle)));
}

float32 ComputeAfterfireIntensity(const DriftAfterfireState& state) noexcept
{
    if (state.Strength <= 0.0f)
        return 0.0f;
    const float32 t = state.AgeSeconds;
    return state.Strength * Math::SmoothStep(0.0f, 0.018f, t) *
           (1.0f - Math::SmoothStep(0.036f, 0.137f, t));
}

float32 ComputeAckermannSteer(const DriftVehicleConfig& cfg, float32 axleAngle, float32 side) noexcept
{
    const float32 slope = std::tan(axleAngle);
    const float32 denom = 1.0f + (0.5f * side * cfg.FrontTrack * slope) / std::max(0.5f, cfg.Wheelbase);
    return std::atan(slope / std::max(0.1f, denom));
}

WorldPosition ComputeWheelWorldPos(const DriftVehicleConfig& cfg,
                                   const WorldPosition& center,
                                   float32 yaw,
                                   uint32 wheelIndex) noexcept
{
    const bool front = (wheelIndex < 2u);
    const float32 side = (wheelIndex % 2u == 0u) ? -1.0f : 1.0f;
    const float32 localX = 0.5f * side * (front ? cfg.FrontTrack : cfg.RearTrack);
    const float32 localZ = (front ? -0.5f : 0.5f) * cfg.Wheelbase;
    const float32 sinY = std::sin(yaw);
    const float32 cosY = std::cos(yaw);
    return WorldPosition{
        center.X + static_cast<float64>(cosY * localX - sinY * localZ),
        center.Y,
        center.Z + static_cast<float64>(sinY * localX + cosY * localZ)};
}

struct BlendedSurface
{
    SurfaceMaterialParams Params{};
    Vector3 Normal{0.0f, 1.0f, 0.0f};
    float64 AverageHeight = 0.0;
    float32 PuddleDepth = 0.0f;
    float32 RutSlope = 0.0f;
    float32 Compaction = 0.0f;
    float32 CarryOverPenalty = 0.0f;
    uint32 GroundedCount = 0u;
    bool AnyLooseOrWet = false;
};

BlendedSurface SampleChassisSurface(const DriftVehicleConfig& cfg,
                                    DriftVehicleState& state,
                                    const ISurfaceHeightAndMaterialSampler& sampler,
                                    float32 dt,
                                    bool initializePrevPos) noexcept
{
    BlendedSurface out{};
    out.Params = SurfaceMaterialParams{
        0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    out.Normal = Vector3(0.0f, 0.0f, 0.0f);

    const float32 speedMps = std::hypot(state.ForwardSpeed, state.SidewaysSpeed);
    const float32 speedFactor = Math::SmoothStep(0.5f, 15.0f, speedMps);

    float32 weightSum = 0.0f;
    for (uint32 i = 0u; i < kDriftWheelCount; ++i)
    {
        WheelSurfaceContact& wheel = state.Wheels[i];
        const WorldPosition wheelPosXZ = ComputeWheelWorldPos(cfg, state.Position, state.Yaw, i);
        const SurfaceHeightMaterialSample sample = sampler.SampleSurface(wheelPosXZ);
        const SurfaceMaterialParams& params = GetSurfaceMaterialParams(sample.Kind);

        wheel.PrevWorldPos = initializePrevPos ? WorldPosition{wheelPosXZ.X, sample.Height, wheelPosXZ.Z}
                                               : wheel.WorldPos;
        wheel.WorldPos = WorldPosition{wheelPosXZ.X, sample.Height, wheelPosXZ.Z};
        wheel.Grounded = sample.Grounded;
        wheel.Kind = sample.Kind;
        wheel.PuddleDepth = std::max(0.0f, sample.PuddleDepth);
        wheel.RutSlope = sample.RutSlope;
        wheel.Compaction = Math::Clamp01(sample.Compaction);
        wheel.SpeedMps = speedMps;

        if (params.SoftCarryOverRate > 0.0f)
        {
            wheel.CarryOverSurface = sample.Kind;
            wheel.CarryOverAmount = Math::Clamp01(
                wheel.CarryOverAmount + dt * params.SoftCarryOverRate * (0.4f + 0.6f * speedFactor));
        }
        else
        {
            wheel.CarryOverAmount = std::max(
                0.0f, wheel.CarryOverAmount - dt * (0.04f + 0.035f * speedMps));
            if (wheel.CarryOverAmount <= 0.0f)
                wheel.CarryOverSurface = sample.Kind;
        }

        if (!sample.Grounded)
            continue;

        ++out.GroundedCount;
        const float32 w = 1.0f;
        weightSum += w;
        out.AverageHeight += sample.Height * static_cast<float64>(w);
        out.Normal = out.Normal + sample.Normal.NormalizeOr(Vector3(0.0f, 1.0f, 0.0f)) * w;
        out.PuddleDepth += wheel.PuddleDepth * w;
        out.RutSlope += wheel.RutSlope * w;
        out.Compaction += wheel.Compaction * w;

        out.Params.MuLong += params.MuLong * w;
        out.Params.MuLat += params.MuLat * w;
        out.Params.RollingDrag += params.RollingDrag * w;
        out.Params.AeroDragScale += params.AeroDragScale * w;
        out.Params.AquaplaneFactor += params.AquaplaneFactor * w;
        out.Params.ViscousSinkDrag += params.ViscousSinkDrag * w;
        out.Params.RutPullGain += params.RutPullGain * w;
        out.Params.TireStiffness += params.TireStiffness * w;
        out.Params.TireFalloffFront += params.TireFalloffFront * w;
        out.Params.TireFalloffRear += params.TireFalloffRear * w;
        out.Params.SkidGripFloor += params.SkidGripFloor * w;
        out.Params.ScrubAudioWeight += params.ScrubAudioWeight * w;
        out.Params.RumbleLow += params.RumbleLow * w;
        out.Params.RumbleHigh += params.RumbleHigh * w;
        if (params.SoftCarryOverRate <= 0.0f)
            out.CarryOverPenalty += wheel.CarryOverAmount * w;
        if (params.MuLong < 1.65f)
            out.AnyLooseOrWet = true;
    }

    if (out.GroundedCount == 0u || weightSum <= 0.0f)
    {
        const SurfaceHeightMaterialSample fallback = sampler.SampleSurface(state.Position);
        out.Params = GetSurfaceMaterialParams(fallback.Kind);
        out.Normal = fallback.Normal.NormalizeOr(Vector3(0.0f, 1.0f, 0.0f));
        out.AverageHeight = fallback.Height;
        out.PuddleDepth = std::max(0.0f, fallback.PuddleDepth);
        out.RutSlope = fallback.RutSlope;
        out.Compaction = Math::Clamp01(fallback.Compaction);
        out.AnyLooseOrWet = (out.Params.MuLong < 1.65f);
        return out;
    }

    const float32 invW = 1.0f / weightSum;
    out.AverageHeight *= static_cast<float64>(invW);
    out.Normal = out.Normal.NormalizeOr(Vector3(0.0f, 1.0f, 0.0f));
    out.PuddleDepth *= invW;
    out.RutSlope *= invW;
    out.Compaction *= invW;
    out.CarryOverPenalty *= invW;
    out.Params.MuLong *= invW;
    out.Params.MuLat *= invW;
    out.Params.RollingDrag *= invW;
    out.Params.AeroDragScale *= invW;
    out.Params.AquaplaneFactor *= invW;
    out.Params.ViscousSinkDrag *= invW;
    out.Params.RutPullGain *= invW;
    out.Params.TireStiffness *= invW;
    out.Params.TireFalloffFront *= invW;
    out.Params.TireFalloffRear *= invW;
    out.Params.SkidGripFloor *= invW;
    out.Params.ScrubAudioWeight *= invW;
    out.Params.RumbleLow *= invW;
    out.Params.RumbleHigh *= invW;
    return out;
}

float32 StepNitro(const DriftVehicleConfig& cfg,
                  DriftVehicleState& state,
                  const DriftVehicleInput& input) noexcept
{
    const bool pressed = input.Nitro && !state.NitroHeld;
    state.NitroHeld = input.Nitro;
    const bool enabled = input.Nitro && !(input.Brake > 0.0f) && state.ForwardSpeed >= 0.0f;
    const uint32 maxNitroTicks = static_cast<uint32>(std::max(1.0f, std::round(cfg.NitroDurationSeconds / kDriftFixedDt)));
    const uint32 maxCooldownTicks = static_cast<uint32>(std::max(1.0f, std::round(cfg.NitroCooldownSeconds / kDriftFixedDt)));

    if (state.NitroTicks > 0u && (!enabled || state.NitroTicks >= maxNitroTicks))
    {
        state.NitroTicks = 0u;
        state.CooldownTicks = maxCooldownTicks;
    }

    if (state.CooldownTicks > 0u)
    {
        --state.CooldownTicks;
        state.Afterfire.NitroActive = false;
        state.Afterfire.NitroRemainingSeconds = 0.0f;
        state.Afterfire.NitroCooldownRemainingSeconds = static_cast<float32>(state.CooldownTicks) * kDriftFixedDt;
        return 0.0f;
    }

    if (!enabled || (!pressed && state.NitroTicks == 0u))
    {
        state.Afterfire.NitroActive = false;
        state.Afterfire.NitroRemainingSeconds = std::max(0.0f, cfg.NitroDurationSeconds);
        state.Afterfire.NitroCooldownRemainingSeconds = 0.0f;
        return 0.0f;
    }

    ++state.NitroTicks;
    state.Afterfire.NitroActive = true;
    state.Afterfire.NitroRemainingSeconds =
        std::max(0.0f, cfg.NitroDurationSeconds - static_cast<float32>(state.NitroTicks) * kDriftFixedDt);
    state.Afterfire.NitroCooldownRemainingSeconds = 0.0f;
    return cfg.NitroAccelMps2 * (1.0f - Math::SmoothStep(30.0f, 52.0f, state.ForwardSpeed));
}

float32 StepPowertrain(const DriftVehicleConfig& cfg,
                       DriftVehicleState& state,
                       float32 dt,
                       bool backing,
                       float32 slide) noexcept
{
    const float32 speed = std::abs(state.ForwardSpeed);
    const float32 wheelRadius = std::max(0.1f, cfg.WheelRadius);
    const float32 toRpm = (cfg.FinalDriveRatio * 30.0f) / (kPi * wheelRadius);
    const float32 turning = speed * toRpm;
    const float32 gas = backing ? 0.43f : state.Gas;
    const int32 gear = state.Gear;
    int32 nextGear = gear;

    auto gearRatio = [&](int32 g) noexcept -> float32
    {
        if (g <= 0)
            return cfg.ReverseGearRatio;
        const uint32 idx = std::min<uint32>(static_cast<uint32>(g - 1), kDriftForwardGearCount - 1u);
        return cfg.ForwardGearRatios[idx];
    };

    if (backing || state.ForwardSpeed < -0.1f)
    {
        nextGear = 0;
    }
    else if (gear == 0 || speed < 1.0f)
    {
        nextGear = 1;
    }
    else if (state.ShiftTime <= 0.0f && state.Lock < 0.12f)
    {
        const float32 rpm = turning * gearRatio(gear);
        const float32 upshiftRpm = Math::Lerp(cfg.UpshiftRpmLow, cfg.UpshiftRpmHigh, gas);
        if (rpm > upshiftRpm && gear < static_cast<int32>(kDriftForwardGearCount) && gas > 0.21f && slide < 0.35f)
            ++nextGear;
        else if (rpm < cfg.DownshiftRpmBase + 760.0f * gas && gear > 1 &&
                 turning * gearRatio(gear - 1) < cfg.DownshiftRpmMaxAllowed)
            --nextGear;
    }

    const bool shiftCut = (nextGear > gear) && (gas > 0.72f);
    const bool liftBurst = (state.Lift > 0.7f) && (gas > 0.8f);
    if (state.Afterfire.Strength > 0.0f)
    {
        state.Afterfire.AgeSeconds += dt;
        if (state.Afterfire.AgeSeconds >= 0.42f)
        {
            state.Afterfire.Strength = 0.0f;
            state.Afterfire.AgeSeconds = 0.0f;
        }
    }
    else if (gear > 0 && state.ForwardSpeed > 0.0f && state.ShiftTime <= 0.0f &&
             (shiftCut || liftBurst) && state.Boost > 0.72f && state.Rpm > 5550.0f)
    {
        state.Afterfire.AgeSeconds = -0.025f;
        state.Afterfire.Strength =
            state.Boost * Math::Lerp(0.38f, 1.0f, Math::SmoothStep(5400.0f, 7800.0f, state.Rpm));
    }

    if (nextGear != gear)
    {
        state.Gear = nextGear;
        if (nextGear != 0 && gear != 0)
            state.ShiftTime = (nextGear > gear) ? cfg.UpshiftTimeSeconds : cfg.DownshiftTimeSeconds;
        else
            state.ShiftTime = 0.0f;
    }

    state.ShiftTime = std::max(0.0f, state.ShiftTime - dt);
    const float32 coupling = 1.0f - Math::SmoothStep(0.0f, 0.115f, state.ShiftTime);
    const float32 spool = Math::SmoothStep(2100.0f, 4970.0f, state.Rpm) * gas * Math::Lerp(0.54f, 1.0f, coupling);
    state.Boost += (spool - state.Boost) * dt * (spool > state.Boost ? 6.1f : 9.5f);

    const float32 idleSpeed = cfg.IdleRpm + (backing ? 1200.0f : 2420.0f) * gas;
    const float32 engaged = turning * gearRatio(nextGear) * (1.0f + 0.21f * slide * gas);
    const float32 launch = cfg.IdleRpm + (idleSpeed - cfg.IdleRpm) * (0.66f + 0.34f * Math::Clamp01(engaged / idleSpeed));
    const float32 targetRpm = Math::Lerp(std::max(launch, engaged), idleSpeed, state.Lock);
    state.Rpm += (std::clamp(targetRpm, cfg.IdleRpm, cfg.RedlineRpm) - state.Rpm) * dt * (15.0f - 6.0f * (1.0f - coupling));

    state.Afterfire.Intensity = ComputeAfterfireIntensity(state.Afterfire);
    state.Afterfire.Active = (state.Afterfire.Intensity > 0.001f);

    const float32 torque = 0.974f + 0.029f * state.Boost - 0.01f * Math::SmoothStep(7600.0f, 8450.0f, state.Rpm);
    return torque * (1.0f - 0.27f * (1.0f - coupling));
}

void StepSuspension(const DriftVehicleConfig& cfg,
                    DriftVehicleState& state,
                    float32 dt,
                    float32 bump,
                    float32 surge,
                    float32 lateral) noexcept
{
    const float32 fl = static_cast<float32>(state.Wheels[0].WorldPos.Y);
    const float32 fr = static_cast<float32>(state.Wheels[1].WorldPos.Y);
    const float32 rl = static_cast<float32>(state.Wheels[2].WorldPos.Y);
    const float32 rr = static_cast<float32>(state.Wheels[3].WorldPos.Y);

    const float32 delta = std::abs(fl - state.WheelHeightFL) + std::abs(fr - state.WheelHeightFR) +
                          std::abs(rl - state.WheelHeightRL) + std::abs(rr - state.WheelHeightRR);
    state.Articulation += (std::clamp(delta / (4.0f * dt), 0.0f, 1.3f) - state.Articulation) * dt * 18.0f;

    state.WheelHeightFL = fl;
    state.WheelHeightFR = fr;
    state.WheelHeightRL = rl;
    state.WheelHeightRR = rr;

    const float32 targetHeave = (fl + fr + rl + rr) * 0.25f;
    const float32 targetRake = (fl + fr - rl - rr) / std::max(0.5f, 2.0f * cfg.Wheelbase);
    const float32 targetCamber = 0.5f * ((fr - fl) / std::max(0.2f, cfg.FrontTrack) +
                                         (rr - rl) / std::max(0.2f, cfg.RearTrack));

    const float32 targetRoll = std::clamp(lateral * 0.0036f, -0.062f, 0.062f);
    const float32 targetPitch = std::clamp(surge, -12.0f, 10.0f) * 0.0042f;

    state.RollRate += (cfg.RollStiffness * (targetRoll - state.Roll) - cfg.RollDamping * state.RollRate) * dt;
    state.SurgePitchRate += (cfg.PitchStiffness * (targetPitch - state.SurgePitch) - cfg.PitchDamping * state.SurgePitchRate) * dt;
    state.Roll += state.RollRate * dt;
    state.SurgePitch += state.SurgePitchRate * dt;
    state.Pitch = (state.SurgePitch > 0.0f) ? (0.5f * state.SurgePitch) : state.SurgePitch;

    state.RakeRate += (cfg.PitchStiffness * (targetRake - state.Rake) - cfg.PitchDamping * state.RakeRate) * dt;
    state.CamberRate += (cfg.RollStiffness * (targetCamber - state.Camber) - cfg.RollDamping * state.CamberRate) * dt;
    state.Rake += state.RakeRate * dt;
    state.Camber += state.CamberRate * dt;

    const float32 compression = targetHeave - state.Heave;
    const float32 restoring = cfg.SuspensionStiffness * compression - cfg.SuspensionDamping * state.HeaveRate;
    state.HeaveRate += (restoring - bump) * dt;
    state.Heave += state.HeaveRate * dt;
    state.VerticalLoad += (std::clamp(1.0f + restoring / std::max(1.0f, cfg.Gravity), 0.68f, 1.24f) - state.VerticalLoad) * dt * 9.0f;
}

void UpdateChaseCamera(DriftVehicleState& state, float32 dt, float32 velocity, const Vector3& groundNormal) noexcept
{
    DriftChaseCameraState& cam = state.ChaseCamera;
    const float32 follow = Math::SmoothStep(3.0f, 9.0f, velocity) *
                           Math::SmoothStep(-0.9f, 0.0f, state.ForwardSpeed / std::max(velocity, 1.0f));
    const float32 targetYaw = state.Yaw - 0.96f * state.BodySlipAngle * follow;
    cam.CameraYawRate += (56.0f * (targetYaw - cam.CameraYaw) - 15.0f * cam.CameraYawRate) * dt;
    cam.CameraYaw += cam.CameraYawRate * dt;
    cam.CameraSpeed += (velocity - cam.CameraSpeed) * dt * 4.0f;
    cam.CameraSurge += (state.SurgePitch * 25.0f - cam.CameraSurge) * dt * 4.0f;
    cam.CameraLean += (std::clamp(cam.CameraYawRate, -1.0f, 1.0f) - cam.CameraLean) * dt * 5.0f;

    const Vector3 camFwd(std::sin(cam.CameraYaw), 0.0f, -std::cos(cam.CameraYaw));
    const float32 incline = -Vector3::Dot(groundNormal, camFwd);
    cam.CameraGrade += (incline - cam.CameraGrade) * dt * 5.0f;

    const float32 pace = Math::SmoothStep(0.0f, 36.0f, cam.CameraSpeed);
    const float32 lean = cam.CameraLean;
    cam.BehindDistance = 6.35f + 0.25f * pace + 0.41f * cam.CameraSurge;
    cam.HeightOffset = 2.02f - 0.19f * pace + 0.23f * lean * lean + state.Heave * 0.38f;
    cam.FovBoostDegrees = 12.5f * pace + 0.65f * cam.CameraSurge;
    cam.LookOffset = 0.15f * lean;
    cam.BankAngle = -0.015f * lean + 0.21f * state.Camber + 0.038f * state.Roll;

    const Vector3 trailing = Vector3(std::sin(cam.CameraYaw), cam.CameraGrade, -std::cos(cam.CameraYaw))
                                 .NormalizeOr(Vector3(0.0f, 0.0f, -1.0f));
    const Vector3 right = Vector3::Cross(trailing, Vector3(0.0f, 1.0f, 0.0f))
                              .NormalizeOr(Vector3(1.0f, 0.0f, 0.0f));
    cam.CameraPosition = WorldPosition{
        state.Position.X - static_cast<float64>(trailing.x * cam.BehindDistance),
        state.Position.Y + static_cast<float64>(cam.HeightOffset - trailing.y * cam.BehindDistance),
        state.Position.Z - static_cast<float64>(trailing.z * cam.BehindDistance)};
    cam.LookTarget = WorldPosition{
        state.Position.X + static_cast<float64>(right.x * (cam.BehindDistance * cam.LookOffset)),
        state.Position.Y + 0.68,
        state.Position.Z + static_cast<float64>(right.z * (cam.BehindDistance * cam.LookOffset))};
}

void UpdateWheelTelemetry(const DriftVehicleConfig& cfg,
                          DriftVehicleState& state,
                          float32 frontSlip,
                          float32 rearSlip,
                          float32 frontLong,
                          float32 rearLong,
                          float32 speedMps) noexcept
{
    const float32 rollBias = std::clamp(5.0f * state.Roll, -0.35f, 0.35f);
    for (uint32 i = 0u; i < kDriftWheelCount; ++i)
    {
        const bool front = (i < 2u);
        const float32 side = (i % 2u == 0u) ? -1.0f : 1.0f;
        const float32 axleLoad = front ? (0.98f - 2.0f * state.Transfer) : (1.02f + 2.0f * state.Transfer);

        WheelSurfaceContact& wheel = state.Wheels[i];
        wheel.SlipAngle = front ? frontSlip : rearSlip;
        wheel.SlipRatio = std::clamp((front ? frontLong : rearLong) / std::max(1.0f, cfg.Gravity), -1.0f, 1.0f);
        if (!front && state.Lock > 0.25f)
            wheel.SlipRatio = -1.0f;
        wheel.NormalLoad = std::max(0.0f, state.VerticalLoad * axleLoad * (1.0f - side * rollBias));
        wheel.SpeedMps = speedMps;
        wheel.SuspensionHeight = static_cast<float32>(wheel.WorldPos.Y);
        wheel.SpinAngle = front ? (state.FrontSpin + side * state.FrontDiff)
                                : (state.RearSpin + side * state.RearDiff);
        wheel.SteerAngle = front ? ComputeAckermannSteer(cfg, state.WheelAngle, side) : 0.0f;
    }
}

uint64 HashStateFields(const DriftVehicleState& state) noexcept
{
    uint64 h = Hashing::kFnv1a64OffsetBasis;
    h = Hashing::Fnv1a64Value(h, state.TickCount);
    h = Hashing::Fnv1a64Value(h, state.Position.X);
    h = Hashing::Fnv1a64Value(h, state.Position.Y);
    h = Hashing::Fnv1a64Value(h, state.Position.Z);
    h = Hashing::Fnv1a64Value(h, state.Yaw);
    h = Hashing::Fnv1a64Value(h, state.ForwardSpeed);
    h = Hashing::Fnv1a64Value(h, state.SidewaysSpeed);
    h = Hashing::Fnv1a64Value(h, state.YawRate);
    h = Hashing::Fnv1a64Value(h, state.Steering);
    h = Hashing::Fnv1a64Value(h, state.WheelAngle);
    h = Hashing::Fnv1a64Value(h, state.Gear);
    h = Hashing::Fnv1a64Value(h, state.Rpm);
    h = Hashing::Fnv1a64Value(h, state.ShiftTime);
    h = Hashing::Fnv1a64Value(h, state.Boost);
    h = Hashing::Fnv1a64Value(h, state.Skid);
    h = Hashing::Fnv1a64Value(h, state.Transfer);
    h = Hashing::Fnv1a64Value(h, state.NitroTicks);
    h = Hashing::Fnv1a64Value(h, state.CooldownTicks);
    h = Hashing::Fnv1a64Value(h, state.Heave);
    h = Hashing::Fnv1a64Value(h, state.Roll);
    h = Hashing::Fnv1a64Value(h, state.Pitch);
    h = Hashing::Fnv1a64Value(h, state.Afterfire.AgeSeconds);
    h = Hashing::Fnv1a64Value(h, state.Afterfire.Strength);
    h = Hashing::Fnv1a64Value(h, state.ChaseCamera.CameraYaw);
    h = Hashing::Fnv1a64Value(h, state.ChaseCamera.CameraSpeed);
    return h;
}

} // namespace

const SurfaceMaterialParams& GetSurfaceMaterialParams(SurfaceKind kind) noexcept
{
    const size_t idx = static_cast<size_t>(kind);
    if (idx < kSurfaceTable.size())
        return kSurfaceTable[idx];
    return kSurfaceTable[0];
}

UniformSurfaceSampler::UniformSurfaceSampler(SurfaceKind kind,
                                             float64 height,
                                             float32 puddleDepth,
                                             float32 rutSlope,
                                             float32 compaction,
                                             const Vector3& normal)
{
    m_Sample.Height = height;
    m_Sample.Normal = normal.NormalizeOr(Vector3(0.0f, 1.0f, 0.0f));
    m_Sample.Kind = kind;
    m_Sample.PuddleDepth = std::max(0.0f, puddleDepth);
    m_Sample.RutSlope = rutSlope;
    m_Sample.Compaction = Math::Clamp01(compaction);
    m_Sample.Grounded = true;
}

SurfaceHeightMaterialSample UniformSurfaceSampler::SampleSurface(const WorldPosition&) const
{
    return m_Sample;
}

DriftVehicleConfig MakeSportCoupeConfig() noexcept
{
    return DriftVehicleConfig{};
}

DriftVehicleConfig MakeRallySedanConfig() noexcept
{
    DriftVehicleConfig cfg{};
    cfg.Wheelbase = 2.58f;
    cfg.WheelRadius = 0.335f;
    cfg.FrontTrack = 1.52f;
    cfg.RearTrack = 1.52f;
    cfg.MassKg = 1340.0f;
    cfg.Drivetrain = DrivetrainMode::Awd;
    cfg.RearTorqueBiasGrip = 0.58f;
    cfg.RearTorqueBiasSlide = 0.68f;
    cfg.PowerScale = 0.96f;
    cfg.GripScale = 0.98f;
    cfg.SuspensionStiffness = 148.0f;
    cfg.SuspensionDamping = 15.5f;
    cfg.RollStiffness = 198.0f;
    cfg.RollDamping = 18.0f;
    cfg.PitchStiffness = 184.0f;
    cfg.PitchDamping = 17.0f;
    cfg.MaxSteerRadians = 0.72f;
    return cfg;
}

DriftVehicleConfig MakeOffroadTruckConfig() noexcept
{
    DriftVehicleConfig cfg{};
    cfg.Wheelbase = 3.15f;
    cfg.WheelRadius = 0.415f;
    cfg.FrontTrack = 1.78f;
    cfg.RearTrack = 1.80f;
    cfg.MassKg = 2180.0f;
    cfg.Drivetrain = DrivetrainMode::Awd;
    cfg.RearTorqueBiasGrip = 0.55f;
    cfg.RearTorqueBiasSlide = 0.66f;
    cfg.PowerScale = 1.12f;
    cfg.GripScale = 0.92f;
    cfg.RedlineRpm = 6400.0f;
    cfg.UpshiftRpmLow = 4200.0f;
    cfg.UpshiftRpmHigh = 5850.0f;
    cfg.DownshiftRpmBase = 2400.0f;
    cfg.DownshiftRpmMaxAllowed = 5200.0f;
    cfg.IdleRpm = 800.0f;
    cfg.SuspensionStiffness = 126.0f;
    cfg.SuspensionDamping = 14.0f;
    cfg.RollStiffness = 156.0f;
    cfg.RollDamping = 15.5f;
    cfg.PitchStiffness = 146.0f;
    cfg.PitchDamping = 15.0f;
    cfg.MaxSteerRadians = 0.60f;
    return cfg;
}

DriftVehicleModel::DriftVehicleModel(const DriftVehicleConfig& config)
    : m_Config(config)
{
    Reset();
}

void DriftVehicleModel::Reset(const WorldPosition& position,
                              float32 yawRadians,
                              const ISurfaceHeightAndMaterialSampler* sampler)
{
    const UniformSurfaceSampler defaultSampler(SurfaceKind::DryAsphalt);
    const ISurfaceHeightAndMaterialSampler& activeSampler = sampler ? *sampler : defaultSampler;

    m_State = {};
    m_State.Position = position;
    m_State.Yaw = yawRadians;
    m_State.Rpm = m_Config.IdleRpm;
    m_State.Gear = 1;
    m_State.VerticalLoad = 1.0f;
    m_State.RearTorqueSplit = (m_Config.Drivetrain == DrivetrainMode::Rwd) ? 1.0f
                              : (m_Config.Drivetrain == DrivetrainMode::Fwd) ? 0.0f
                              : m_Config.RearTorqueBiasGrip;
    m_State.FrontTorqueSplit = 1.0f - m_State.RearTorqueSplit;
    m_State.ChaseCamera.CameraYaw = yawRadians;
    m_AccumulatorSeconds = 0.0;

    const BlendedSurface surface = SampleChassisSurface(m_Config, m_State, activeSampler, kDriftFixedDt, true);
    m_State.Position.Y = surface.AverageHeight;
    m_State.WheelHeightFL = static_cast<float32>(m_State.Wheels[0].WorldPos.Y);
    m_State.WheelHeightFR = static_cast<float32>(m_State.Wheels[1].WorldPos.Y);
    m_State.WheelHeightRL = static_cast<float32>(m_State.Wheels[2].WorldPos.Y);
    m_State.WheelHeightRR = static_cast<float32>(m_State.Wheels[3].WorldPos.Y);
    m_State.Heave = static_cast<float32>(surface.AverageHeight);
    const Vector3 fwd(std::sin(yawRadians), 0.0f, -std::cos(yawRadians));
    m_State.Grade = -Vector3::Dot(surface.Normal, fwd);
    m_State.ChaseCamera.CameraGrade = m_State.Grade;
    UpdateChaseCamera(m_State, kDriftFixedDt, 0.0f, surface.Normal);
    UpdateWheelTelemetry(m_Config, m_State, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f);
}

void DriftVehicleModel::StepFixed(const DriftVehicleInput& rawInput,
                                  const ISurfaceHeightAndMaterialSampler* sampler)
{
    const UniformSurfaceSampler defaultSampler(SurfaceKind::DryAsphalt);
    const ISurfaceHeightAndMaterialSampler& activeSampler = sampler ? *sampler : defaultSampler;
    const float32 dt = kDriftFixedDt;

    DriftVehicleInput input = rawInput;
    input.Steer = std::clamp(input.Steer, -1.0f, 1.0f);
    input.Throttle = Math::Clamp01(input.Throttle);
    input.Brake = Math::Clamp01(input.Brake);

    const BlendedSurface surface = SampleChassisSurface(m_Config, m_State, activeSampler, dt, false);
    const float32 u = m_State.ForwardSpeed;
    const float32 v = m_State.SidewaysSpeed;
    const float32 speed = std::abs(u);
    const float32 prevSpeed = std::hypot(u, v);
    const float32 fast = Math::SmoothStep(3.0f, 8.0f, prevSpeed);
    const float32 sinYaw = std::sin(m_State.Yaw);
    const float32 cosYaw = std::cos(m_State.Yaw);
    const Vector3 forwardDir(sinYaw, 0.0f, -cosYaw);
    const float32 slope = m_Config.Gravity * Vector3::Dot(surface.Normal, forwardDir);

    const bool lock = input.Handbrake;
    const float32 pedal = input.Throttle;
    const float32 pressure = input.Brake;
    const bool reverse = (pressure > 0.0f) && !(pedal > 0.0f) && !lock;
    m_State.BrakeTime = (reverse && u <= 0.1f) ? (m_State.BrakeTime + dt) : 0.0f;
    const bool backing = (m_State.BrakeTime > 0.32f) || (reverse && u < -0.1f);
    const bool stopping = (u < -0.1f) && (pedal > 0.0f);
    const float32 footBrake = (backing || lock) ? 0.0f : (stopping ? pedal : pressure);
    m_State.Braking = lock || (footBrake > 0.0f);
    const float32 gasTarget = (m_State.Braking || backing) ? 0.0f : pedal;
    m_State.Lift = m_State.Braking ? 0.0f : std::max({0.0f, m_State.Lift - dt * 2.3f, m_State.Gas - gasTarget});
    m_State.Gas = Math::MoveTowards(m_State.Gas, gasTarget, (gasTarget > m_State.Gas ? 7.0f : 6.0f) * dt);
    m_State.Lock = Math::MoveTowards(m_State.Lock, lock ? 1.0f : 0.0f, (lock ? 14.0f : 6.0f) * dt);

    const float32 turnIn = surface.AnyLooseOrWet
                               ? Math::Lerp(6.2f, 4.2f, Math::SmoothStep(6.0f, 16.0f, speed))
                               : 6.2f;
    const float32 steerRate = lock ? 6.2f : Math::Lerp(turnIn, 6.2f, m_State.Skid);
    const float32 rate = (input.Steer == 0.0f) ? 12.0f
                         : (input.Steer * m_State.Steering < 0.0f) ? 10.0f
                         : steerRate;
    m_State.Steering = Math::MoveTowards(m_State.Steering, input.Steer, rate * dt);

    const float32 steerLimit = 0.095f + 0.44f / (1.0f + (speed / 9.0f) * (speed / 9.0f));
    const float32 bodySlip = std::atan2(-v, u);
    const float32 opposite = std::max(0.0f, -SignOrZero(m_State.Steering) * bodySlip);
    m_State.WheelAngle = m_State.Steering *
                         std::min(m_Config.MaxSteerRadians,
                                  steerLimit + 0.88f * Math::SmoothStep(6.0f, 11.0f, u) * opposite);

    const float32 halfWb = 0.5f * m_Config.Wheelbase;
    const float32 steerTerm = m_State.WheelAngle * std::clamp(u / 3.0f, -1.0f, 1.0f);
    const float32 frontSlip = steerTerm - std::atan2(v + halfWb * m_State.YawRate, std::max(3.0f, speed));
    const float32 rearSlip = -std::atan2(v - halfWb * m_State.YawRate, std::max(3.0f, speed));
    m_State.FrontSlip = frontSlip;
    m_State.RearSlip = rearSlip;

    const float32 slide = fast * Math::SmoothStep(0.115f, 0.25f, std::abs(rearSlip));
    m_State.Skid = std::max({slide, fast * m_State.Lock, m_State.Skid - dt * 1.4f});

    const float32 bite = 1.0f - m_State.Skid;
    const float32 torque = StepPowertrain(m_Config, m_State, dt, backing, slide);
    const float32 power = Math::Lerp(torque, 1.0f, 0.7f * m_State.Skid) *
                          std::min(10.3f * m_Config.PowerScale,
                                   ((216.0f + 42.0f * Math::SmoothStep(26.0f, 40.0f, speed)) * m_Config.PowerScale) /
                                       std::max(1.0f, speed));
    const float32 scrub = fast * Math::SmoothStep(0.09f, 0.22f, std::abs(frontSlip));
    const float32 thrust = m_State.Braking ? 0.0f : (m_State.Gas * power * (1.0f - 0.8f * bite * scrub));

    // Surface modifiers: aquaplaning, compaction, carry-over mud/snow film, viscous sink drag, and rut pull.
    const float32 puddleScale = (surface.PuddleDepth > 0.0f)
                                    ? Math::Clamp01(0.45f + 8.0f * surface.PuddleDepth)
                                    : ((surface.Params.AquaplaneFactor > 0.3f) ? 0.65f : 0.0f);
    const float32 aquaplaneEff = surface.Params.AquaplaneFactor * puddleScale * Math::SmoothStep(8.0f, 30.0f, speed);
    const float32 gripCompaction = (surface.Params.ViscousSinkDrag > 0.05f)
                                       ? Math::Lerp(0.88f, 1.08f, surface.Compaction)
                                       : 1.0f;
    const float32 carryPenalty = 1.0f - 0.12f * surface.CarryOverPenalty;
    const float32 adhesion = 1.0f - 0.88f * std::max(m_State.Skid, m_State.Lock);
    const float32 loadFactor = Math::Lerp(1.0f, m_State.VerticalLoad, 0.17f * adhesion);
    const float32 gripLong = m_Config.Gravity * m_Config.GripScale * surface.Params.MuLong *
                             gripCompaction * carryPenalty * (1.0f - 0.45f * aquaplaneEff) * loadFactor;
    const float32 gripLat = m_Config.Gravity * m_Config.GripScale * surface.Params.MuLat *
                            gripCompaction * carryPenalty * (1.0f - 0.55f * aquaplaneEff) * loadFactor;

    const float32 brake = footBrake * 0.94f * gripLong;
    const float32 coast = (backing || lock) ? 0.0f : (1.0f - footBrake) * (1.0f - Math::SmoothStep(0.0f, 0.3f, m_State.Gas));
    const float32 engineBrake = coast * (1.25f + 2.0f * fast * bite);

    const float32 unload = m_State.Lift * fast * Math::SmoothStep(0.02f, 0.085f, std::abs(rearSlip));
    const float32 demand = thrust - brake - (engineBrake + 18.0f * unload) * bite - 18.0f * m_State.Lock;
    m_State.Transfer += (std::clamp(demand * 0.006f, -0.08f, 0.05f) - m_State.Transfer) * dt * 18.0f;

    const float32 tractionScale = Math::Lerp(1.24f, 1.24f * surface.Params.SkidGripFloor, m_State.Skid);
    const float32 frontLoadLong = gripLong * tractionScale * (0.49f - m_State.Transfer);
    const float32 rearLoadLong = gripLong * tractionScale * (0.51f + m_State.Transfer);
    const float32 frontLoadLat = gripLat * tractionScale * (0.49f - m_State.Transfer);
    const float32 rearLoadLat = gripLat * tractionScale * (0.51f + m_State.Transfer);

    float32 rearShare = m_Config.RearTorqueBiasGrip;
    if (m_Config.Drivetrain == DrivetrainMode::Rwd)
        rearShare = 1.0f;
    else if (m_Config.Drivetrain == DrivetrainMode::Fwd)
        rearShare = 0.0f;
    else
        rearShare = Math::Lerp(m_Config.RearTorqueBiasGrip, m_Config.RearTorqueBiasSlide, m_State.Skid);
    m_State.RearTorqueSplit = rearShare;
    m_State.FrontTorqueSplit = 1.0f - rearShare;

    const float32 rearDrive = (m_Config.Drivetrain == DrivetrainMode::Fwd)
                                  ? 0.0f
                                  : std::min(thrust * rearShare, rearLoadLong);
    const float32 frontDrive = (m_Config.Drivetrain == DrivetrainMode::Rwd)
                                   ? 0.0f
                                   : std::min(thrust - rearDrive, frontLoadLong);
    const float32 frontBrake = std::min(brake * 0.62f, frontLoadLong);
    const float32 rearBrake = std::min(brake * 0.38f + 5.0f * m_State.Lock, rearLoadLong);
    const float32 frontX = frontDrive - frontBrake;
    const float32 rearX = rearDrive - rearBrake;

    const float32 stiffness = surface.AnyLooseOrWet
                                  ? (surface.Params.TireStiffness - 3.0f * m_State.Skid)
                                  : surface.Params.TireStiffness;
    const float32 frontLat = ComputeTireLateralForce(frontSlip, frontLoadLat, frontX, stiffness, surface.Params.TireFalloffFront);
    const float32 rearLat = ComputeTireLateralForce(rearSlip, rearLoadLat, rearX, stiffness, surface.Params.TireFalloffRear) *
                            (1.0f - 0.85f * m_State.Lock);

    const float32 sinSteer = std::sin(m_State.WheelAngle);
    const float32 cosSteer = std::cos(m_State.WheelAngle);
    const float32 frontSide = frontLat * cosSteer + frontX * sinSteer;
    const float32 lateral = frontSide + rearLat;

    const float32 sinkFactor = Math::Lerp(1.0f, 0.38f, surface.Compaction);
    const float32 ploughDrag = surface.Params.ViscousSinkDrag * sinkFactor * (0.14f + 0.0014f * u * u + 0.045f * speed);
    const float32 aquaplaneDrag = aquaplaneEff * (0.18f + 0.0032f * u * u);
    const float32 drag = surface.Params.RollingDrag + 0.0024f * surface.Params.AeroDragScale * u * u + ploughDrag + aquaplaneDrag;
    const float32 rutPullAccel = surface.Params.RutPullGain * surface.RutSlope *
                                 Math::Clamp01(prevSpeed / 2.5f) * m_Config.Gravity * 0.55f;

    const float32 reverseDrive = backing ? (4.0f * pressure * Math::SmoothStep(-8.0f, -7.5f, u)) : 0.0f;
    const float32 engineAccel = rearDrive + frontDrive * cosSteer - reverseDrive;
    const float32 nitroAccel = StepNitro(m_Config, m_State, input);

    float32 forward = u + (engineAccel + slope - fast * frontLat * sinSteer + nitroAccel) * dt;
    const float32 resistance = drag + frontBrake * cosSteer + rearBrake + engineBrake;
    forward -= std::clamp(forward, -resistance * dt, resistance * dt);

    const float32 rolling = std::clamp((forward * std::tan(m_State.WheelAngle)) / std::max(0.5f, m_Config.Wheelbase),
                                       -1.05f, 1.05f);
    const float32 yawAccel = 0.93f * (frontSide - rearLat) - 1.65f * m_State.YawRate;
    m_State.YawRate = Math::Lerp(rolling, m_State.YawRate + yawAccel * dt, fast);
    const float32 turn = dt * m_State.YawRate;
    const float32 sideways = v + (lateral + rutPullAccel) * dt;
    const float32 sinTurn = std::sin(turn);
    const float32 cosTurn = std::cos(turn);

    m_State.ForwardSpeed = Math::Lerp(forward, forward * cosTurn + sideways * sinTurn, fast);
    m_State.SidewaysSpeed = Math::Lerp(rolling * halfWb, sideways * cosTurn - forward * sinTurn, fast);
    m_State.Yaw += turn;
    m_State.BodySlipAngle = std::atan2(-m_State.SidewaysSpeed, m_State.ForwardSpeed);

    const float32 newSinYaw = std::sin(m_State.Yaw);
    const float32 newCosYaw = std::cos(m_State.Yaw);
    m_State.Position.X += static_cast<float64>((newSinYaw * m_State.ForwardSpeed + newCosYaw * m_State.SidewaysSpeed) * dt);
    m_State.Position.Z += static_cast<float64>((newSinYaw * m_State.SidewaysSpeed - newCosYaw * m_State.ForwardSpeed) * dt);
    m_State.Position.Y = surface.AverageHeight;

    const float32 wheelRadius = std::max(0.1f, m_Config.WheelRadius);
    m_State.FrontSpin -= (m_State.ForwardSpeed * dt) / wheelRadius;
    m_State.FrontDiff += 0.74f * turn / wheelRadius;
    if (!lock)
    {
        m_State.RearSpin -= (m_State.ForwardSpeed * (1.0f + 0.3f * slide * m_State.Gas) * dt) / wheelRadius;
        m_State.RearDiff += 0.745f * turn / wheelRadius;
    }

    m_State.Impact *= std::exp(-14.0f * dt);
    const float32 velocity = std::hypot(m_State.ForwardSpeed, m_State.SidewaysSpeed);
    const float32 surge = (velocity - prevSpeed) / dt;

    if (surface.AnyLooseOrWet && velocity > 0.1f)
    {
        const float32 wetness = Math::Clamp01(surface.PuddleDepth * 10.0f + surface.Params.SoftCarryOverRate * 0.5f);
        const float32 spray = wetness * velocity * dt * (0.00095f + 0.00138f * Math::SmoothStep(5.0f, 23.0f, velocity));
        const float32 drift = std::clamp(m_State.SidewaysSpeed * 0.17f, -1.0f, 1.0f);
        const float32 throwRate = 1.0f + 1.65f * std::abs(drift) + 0.6f * m_State.Skid;
        m_State.MudLeft += (1.0f - m_State.MudLeft) * spray * (throwRate + drift);
        m_State.MudRight += (1.0f - m_State.MudRight) * spray * (throwRate - drift);
    }

    const float32 newGrade = -Vector3::Dot(surface.Normal, Vector3(newSinYaw, 0.0f, -newCosYaw));
    const float32 bump = std::clamp(((newGrade - m_State.Grade) * m_State.ForwardSpeed) / dt, -12.0f, 12.0f);
    m_State.Grade = newGrade;

    const float32 effLateral = Math::Lerp(rolling * forward, lateral, fast);
    StepSuspension(m_Config, m_State, dt, bump, surge * SignOrZero(u), effLateral);
    UpdateChaseCamera(m_State, dt, velocity, surface.Normal);

    const float32 speedRumble = Math::SmoothStep(0.5f, 18.0f, velocity);
    m_State.RumbleLow = Math::Clamp01(speedRumble * (surface.Params.RumbleLow + 0.25f * m_State.Articulation));
    m_State.RumbleHigh = Math::Clamp01(speedRumble * (surface.Params.RumbleHigh + 0.35f * m_State.Skid * surface.Params.ScrubAudioWeight));

    UpdateWheelTelemetry(m_Config, m_State, frontSlip, rearSlip, frontX, rearX, velocity);
    ++m_State.TickCount;
}

uint32 DriftVehicleModel::Advance(float64 deltaSeconds,
                                  const DriftVehicleInput& input,
                                  const ISurfaceHeightAndMaterialSampler* sampler)
{
    if (!(deltaSeconds > 0.0) || !std::isfinite(deltaSeconds))
        return 0u;

    m_AccumulatorSeconds = std::min(m_AccumulatorSeconds + deltaSeconds, 0.25);
    uint32 ticks = 0u;
    while (m_AccumulatorSeconds + 1.0e-12 >= kDriftFixedTimeStep)
    {
        StepFixed(input, sampler);
        m_AccumulatorSeconds -= kDriftFixedTimeStep;
        ++ticks;
    }
    return ticks;
}

void DriftVehicleModel::ApplyBarrierImpact(const Vector3& worldNormal, float32 penetrationMeters)
{
    const Vector3 n = worldNormal.NormalizeOr(Vector3(0.0f, 0.0f, 0.0f));
    if (n.LengthSquared() < 0.5f)
        return;

    if (penetrationMeters > 0.0f)
    {
        m_State.Position.X += static_cast<float64>(n.x * penetrationMeters);
        m_State.Position.Z += static_cast<float64>(n.z * penetrationMeters);
    }

    const float32 sinYaw = std::sin(m_State.Yaw);
    const float32 cosYaw = std::cos(m_State.Yaw);
    const float32 intoWallNormalX = -n.x;
    const float32 intoWallNormalZ = -n.z;
    const float32 along = intoWallNormalX * sinYaw - intoWallNormalZ * cosYaw;
    const float32 across = intoWallNormalX * cosYaw + intoWallNormalZ * sinYaw;
    const float32 impact = along * m_State.ForwardSpeed + across * m_State.SidewaysSpeed;
    if (impact <= 0.0f)
        return;

    m_State.Impact = std::max(m_State.Impact, impact);
    m_State.ForwardSpeed -= 1.12f * impact * along;
    m_State.SidewaysSpeed -= 1.12f * impact * across;
    const float32 scrub = std::max(0.48f, 1.0f - impact * 0.085f);
    m_State.ForwardSpeed *= scrub;
    m_State.SidewaysSpeed *= scrub;
    m_State.YawRate -= std::clamp(impact * across * SignOrZero(m_State.ForwardSpeed) * 0.14f, -1.6f, 1.6f);
}

Quaternion DriftVehicleModel::GetChassisRotation() const noexcept
{
    const Quaternion yawQ = Quaternion::FromAxisAngle(Vector3(0.0f, 1.0f, 0.0f), -m_State.Yaw);
    const Quaternion pitchQ = Quaternion::FromAxisAngle(Vector3(1.0f, 0.0f, 0.0f), m_State.Pitch + m_State.Rake);
    const Quaternion rollQ = Quaternion::FromAxisAngle(Vector3(0.0f, 0.0f, 1.0f), -(m_State.Roll + m_State.Camber));
    return (yawQ * pitchQ * rollQ).Normalized();
}

uint64 DriftVehicleModel::ComputeStateDigest() const noexcept
{
    return HashStateFields(m_State);
}

DriftVehicleState DriftVehicleModel::InterpolateState(const DriftVehicleState& previous,
                                                      const DriftVehicleState& current,
                                                      float32 alpha) noexcept
{
    const float32 t = Math::Clamp01(alpha);
    DriftVehicleState view = current;
    view.Position = WorldPosition::Lerp(previous.Position, current.Position, t);
    view.Yaw = Math::Lerp(previous.Yaw, current.Yaw, t);
    view.WheelAngle = Math::Lerp(previous.WheelAngle, current.WheelAngle, t);
    view.Roll = Math::Lerp(previous.Roll, current.Roll, t);
    view.Pitch = Math::Lerp(previous.Pitch, current.Pitch, t);
    view.Heave = Math::Lerp(previous.Heave, current.Heave, t);
    view.FrontSpin = Math::Lerp(previous.FrontSpin, current.FrontSpin, t);
    view.RearSpin = Math::Lerp(previous.RearSpin, current.RearSpin, t);
    view.FrontDiff = Math::Lerp(previous.FrontDiff, current.FrontDiff, t);
    view.RearDiff = Math::Lerp(previous.RearDiff, current.RearDiff, t);
    view.WheelHeightFL = Math::Lerp(previous.WheelHeightFL, current.WheelHeightFL, t);
    view.WheelHeightFR = Math::Lerp(previous.WheelHeightFR, current.WheelHeightFR, t);
    view.WheelHeightRL = Math::Lerp(previous.WheelHeightRL, current.WheelHeightRL, t);
    view.WheelHeightRR = Math::Lerp(previous.WheelHeightRR, current.WheelHeightRR, t);
    view.Rake = Math::Lerp(previous.Rake, current.Rake, t);
    view.Camber = Math::Lerp(previous.Camber, current.Camber, t);
    view.Rpm = Math::Lerp(previous.Rpm, current.Rpm, t);
    view.Boost = Math::Lerp(previous.Boost, current.Boost, t);
    view.MudLeft = Math::Lerp(previous.MudLeft, current.MudLeft, t);
    view.MudRight = Math::Lerp(previous.MudRight, current.MudRight, t);
    view.ForwardSpeed = Math::Lerp(previous.ForwardSpeed, current.ForwardSpeed, t);
    view.SidewaysSpeed = Math::Lerp(previous.SidewaysSpeed, current.SidewaysSpeed, t);
    view.ChaseCamera.CameraYaw = Math::Lerp(previous.ChaseCamera.CameraYaw, current.ChaseCamera.CameraYaw, t);
    view.ChaseCamera.CameraSpeed = Math::Lerp(previous.ChaseCamera.CameraSpeed, current.ChaseCamera.CameraSpeed, t);
    view.ChaseCamera.CameraLean = Math::Lerp(previous.ChaseCamera.CameraLean, current.ChaseCamera.CameraLean, t);
    view.ChaseCamera.CameraGrade = Math::Lerp(previous.ChaseCamera.CameraGrade, current.ChaseCamera.CameraGrade, t);
    view.ChaseCamera.CameraSurge = Math::Lerp(previous.ChaseCamera.CameraSurge, current.ChaseCamera.CameraSurge, t);
    view.ChaseCamera.CameraPosition = WorldPosition::Lerp(
        previous.ChaseCamera.CameraPosition, current.ChaseCamera.CameraPosition, t);
    view.ChaseCamera.LookTarget = WorldPosition::Lerp(
        previous.ChaseCamera.LookTarget, current.ChaseCamera.LookTarget, t);
    return view;
}

void DriftReplayLog::Begin(const DriftVehicleConfig& config,
                           const WorldPosition& initialPosition,
                           float32 initialYaw,
                           uint32 checkpointInterval)
{
    Config = config;
    InitialPosition = initialPosition;
    InitialYaw = initialYaw;
    CheckpointInterval = std::max(1u, checkpointInterval);
    FinalStateDigest = 0u;
    Inputs.clear();
    Checkpoints.clear();
}

void DriftReplayLog::RecordTick(const DriftVehicleInput& input, const DriftVehicleState& stateAfterTick)
{
    const uint64 tickIndex = static_cast<uint64>(Inputs.size());
    Inputs.push_back(input);
    if ((tickIndex + 1u) % static_cast<uint64>(CheckpointInterval) == 0u)
    {
        Checkpoints.push_back(DriftReplayCheckpoint{tickIndex + 1u, stateAfterTick});
    }
}

void DriftReplayLog::Finalize(const DriftVehicleState& finalState)
{
    FinalStateDigest = HashStateFields(finalState);
}

bool DriftReplayLog::SampleAtTime(float64 seconds,
                                  const ISurfaceHeightAndMaterialSampler* sampler,
                                  DriftVehicleState& outState,
                                  DriftVehicleInput& outInput) const
{
    if (Inputs.empty())
        return false;

    const float64 maxTick = static_cast<float64>(Inputs.size() - 1u);
    const float64 clampedTick = std::clamp(seconds / kDriftFixedTimeStep, 0.0, maxTick);
    const uint64 startTick = static_cast<uint64>(std::floor(clampedTick));
    const uint64 endTick = std::min<uint64>(static_cast<uint64>(Inputs.size() - 1u), startTick + 1u);
    const float32 alpha = static_cast<float32>(clampedTick - static_cast<float64>(startTick));

    DriftVehicleModel model(Config);
    model.Reset(InitialPosition, InitialYaw, sampler);
    uint64 currentTick = 0u;

    // Seek to the latest checkpoint at or before startTick + 1.
    for (const DriftReplayCheckpoint& cp : Checkpoints)
    {
        if (cp.TickIndex <= startTick + 1u)
        {
            model.SetState(cp.State);
            currentTick = cp.TickIndex;
        }
        else
        {
            break;
        }
    }

    while (currentTick < startTick + 1u)
    {
        model.StepFixed(Inputs[static_cast<size_t>(currentTick)], sampler);
        ++currentTick;
    }

    const DriftVehicleState startState = model.GetState();
    if (alpha <= 1.0e-6f || endTick == startTick)
    {
        outState = startState;
        outInput = Inputs[static_cast<size_t>(startTick)];
        return true;
    }

    model.StepFixed(Inputs[static_cast<size_t>(endTick)], sampler);
    outState = DriftVehicleModel::InterpolateState(startState, model.GetState(), alpha);
    outInput = Inputs[static_cast<size_t>(endTick)];
    return true;
}

DriftReplayVerificationResult VerifyDriftReplay(const DriftReplayLog& log,
                                                const ISurfaceHeightAndMaterialSampler* sampler)
{
    DriftReplayVerificationResult result{};
    result.ExpectedDigest = log.FinalStateDigest;

    DriftVehicleModel model(log.Config);
    model.Reset(log.InitialPosition, log.InitialYaw, sampler);

    size_t cpCursor = 0u;
    for (size_t i = 0u; i < log.Inputs.size(); ++i)
    {
        model.StepFixed(log.Inputs[i], sampler);
        const uint64 tickAfter = static_cast<uint64>(i + 1u);
        result.VerifiedTicks = tickAfter;

        if (cpCursor < log.Checkpoints.size() && log.Checkpoints[cpCursor].TickIndex == tickAfter)
        {
            const uint64 expectedCpDigest = HashStateFields(log.Checkpoints[cpCursor].State);
            const uint64 actualCpDigest = model.ComputeStateDigest();
            if (actualCpDigest != expectedCpDigest)
            {
                result.Matches = false;
                result.FirstMismatchTick = tickAfter;
                result.ExpectedDigest = expectedCpDigest;
                result.ActualDigest = actualCpDigest;
                return result;
            }
            ++cpCursor;
        }
    }

    result.ActualDigest = model.ComputeStateDigest();
    result.Matches = (result.ActualDigest == log.FinalStateDigest);
    if (!result.Matches)
        result.FirstMismatchTick = result.VerifiedTicks;
    return result;
}

} // namespace GameEngine::Physics
