// Adapted from diffusionstudio/fuji-drift (MIT License, Copyright (c) 2026 Diffusion Studio Inc.).

#include "Physics/DriftVehicleAbi.h"
#include "Physics/DriftVehicleModel.h"

#include <algorithm>
#include <memory>

using namespace GameEngine::Physics;

struct GeDriftVehicleHandle
{
    DriftVehicleModel Model;

    explicit GeDriftVehicleHandle(const DriftVehicleConfig& cfg)
        : Model(cfg)
    {
    }
};

namespace
{

class CallbackSurfaceSampler final : public ISurfaceHeightAndMaterialSampler
{
public:
    CallbackSurfaceSampler(GeDriftSurfaceSamplerFn fn, void* userData)
        : m_Fn(fn)
        , m_UserData(userData)
    {
    }

    SurfaceHeightMaterialSample SampleSurface(const WorldPosition& worldPos) const override
    {
        if (!m_Fn)
            return {};

        GeDriftSurfaceSample cSample{};
        cSample.normalY = 1.0f;
        cSample.grounded = 1u;
        m_Fn(worldPos.X, worldPos.Y, worldPos.Z, &cSample, m_UserData);

        SurfaceHeightMaterialSample out{};
        out.Height = cSample.height;
        out.Normal = Vector3(cSample.normalX, cSample.normalY, cSample.normalZ);
        const uint8 clampedKind = std::min<uint8>(cSample.surfaceKind, static_cast<uint8>(SurfaceKind::Count) - 1u);
        out.Kind = static_cast<SurfaceKind>(clampedKind);
        out.PuddleDepth = cSample.puddleDepth;
        out.RutSlope = cSample.rutSlope;
        out.Compaction = cSample.compaction;
        out.Grounded = (cSample.grounded != 0u);
        return out;
    }

private:
    GeDriftSurfaceSamplerFn m_Fn = nullptr;
    void* m_UserData = nullptr;
};

void ToCConfig(const DriftVehicleConfig& src, GeDriftVehicleConfig& dst) noexcept
{
    dst.wheelbase = src.Wheelbase;
    dst.wheelRadius = src.WheelRadius;
    dst.frontTrack = src.FrontTrack;
    dst.rearTrack = src.RearTrack;
    dst.massKg = src.MassKg;
    dst.drivetrainMode = static_cast<uint32_t>(src.Drivetrain);
    dst.rearTorqueBiasGrip = src.RearTorqueBiasGrip;
    dst.rearTorqueBiasSlide = src.RearTorqueBiasSlide;
    dst.powerScale = src.PowerScale;
    dst.gripScale = src.GripScale;
    dst.finalDriveRatio = src.FinalDriveRatio;
    dst.idleRpm = src.IdleRpm;
    dst.redlineRpm = src.RedlineRpm;
    dst.upshiftRpmLow = src.UpshiftRpmLow;
    dst.upshiftRpmHigh = src.UpshiftRpmHigh;
    dst.downshiftRpmBase = src.DownshiftRpmBase;
    dst.downshiftRpmMaxAllowed = src.DownshiftRpmMaxAllowed;
    dst.upshiftTimeSeconds = src.UpshiftTimeSeconds;
    dst.downshiftTimeSeconds = src.DownshiftTimeSeconds;
    dst.reverseGearRatio = src.ReverseGearRatio;
    for (uint32_t i = 0u; i < GE_DRIFT_VEHICLE_GEAR_COUNT; ++i)
        dst.forwardGearRatios[i] = src.ForwardGearRatios[i];
    dst.suspensionStiffness = src.SuspensionStiffness;
    dst.suspensionDamping = src.SuspensionDamping;
    dst.rollStiffness = src.RollStiffness;
    dst.rollDamping = src.RollDamping;
    dst.pitchStiffness = src.PitchStiffness;
    dst.pitchDamping = src.PitchDamping;
    dst.maxSteerRadians = src.MaxSteerRadians;
    dst.nitroDurationSeconds = src.NitroDurationSeconds;
    dst.nitroCooldownSeconds = src.NitroCooldownSeconds;
    dst.nitroAccelMps2 = src.NitroAccelMps2;
    dst.gravity = src.Gravity;
}

DriftVehicleConfig FromCConfig(const GeDriftVehicleConfig* src) noexcept
{
    if (!src)
        return MakeSportCoupeConfig();

    DriftVehicleConfig dst{};
    dst.Wheelbase = src->wheelbase;
    dst.WheelRadius = src->wheelRadius;
    dst.FrontTrack = src->frontTrack;
    dst.RearTrack = src->rearTrack;
    dst.MassKg = src->massKg;
    dst.Drivetrain = static_cast<DrivetrainMode>(std::min<uint32_t>(src->drivetrainMode, 2u));
    dst.RearTorqueBiasGrip = src->rearTorqueBiasGrip;
    dst.RearTorqueBiasSlide = src->rearTorqueBiasSlide;
    dst.PowerScale = src->powerScale;
    dst.GripScale = src->gripScale;
    dst.FinalDriveRatio = src->finalDriveRatio;
    dst.IdleRpm = src->idleRpm;
    dst.RedlineRpm = src->redlineRpm;
    dst.UpshiftRpmLow = src->upshiftRpmLow;
    dst.UpshiftRpmHigh = src->upshiftRpmHigh;
    dst.DownshiftRpmBase = src->downshiftRpmBase;
    dst.DownshiftRpmMaxAllowed = src->downshiftRpmMaxAllowed;
    dst.UpshiftTimeSeconds = src->upshiftTimeSeconds;
    dst.DownshiftTimeSeconds = src->downshiftTimeSeconds;
    dst.ReverseGearRatio = src->reverseGearRatio;
    for (uint32_t i = 0u; i < GE_DRIFT_VEHICLE_GEAR_COUNT; ++i)
        dst.ForwardGearRatios[i] = src->forwardGearRatios[i];
    dst.SuspensionStiffness = src->suspensionStiffness;
    dst.SuspensionDamping = src->suspensionDamping;
    dst.RollStiffness = src->rollStiffness;
    dst.RollDamping = src->rollDamping;
    dst.PitchStiffness = src->pitchStiffness;
    dst.PitchDamping = src->pitchDamping;
    dst.MaxSteerRadians = src->maxSteerRadians;
    dst.NitroDurationSeconds = src->nitroDurationSeconds;
    dst.NitroCooldownSeconds = src->nitroCooldownSeconds;
    dst.NitroAccelMps2 = src->nitroAccelMps2;
    dst.Gravity = src->gravity;
    return dst;
}

DriftVehicleInput FromCInput(const GeDriftVehicleInput* src) noexcept
{
    if (!src)
        return {};
    DriftVehicleInput dst{};
    dst.Steer = src->steer;
    dst.Throttle = src->throttle;
    dst.Brake = src->brake;
    dst.Handbrake = (src->handbrake != 0u);
    dst.Nitro = (src->nitro != 0u);
    return dst;
}

} // namespace

extern "C" {

uint32_t ge_drift_vehicle_abi_version(void)
{
    return GE_DRIFT_VEHICLE_ABI_VERSION;
}

void ge_drift_vehicle_default_config(uint32_t presetId, GeDriftVehicleConfig* outConfig)
{
    if (!outConfig)
        return;

    DriftVehicleConfig cfg = MakeSportCoupeConfig();
    if (presetId == 1u)
        cfg = MakeRallySedanConfig();
    else if (presetId == 2u)
        cfg = MakeOffroadTruckConfig();
    ToCConfig(cfg, *outConfig);
}

GeDriftVehicleHandle* ge_drift_vehicle_create(const GeDriftVehicleConfig* config)
{
    return std::make_unique<GeDriftVehicleHandle>(FromCConfig(config)).release();
}

void ge_drift_vehicle_destroy(GeDriftVehicleHandle* handle)
{
    std::unique_ptr<GeDriftVehicleHandle> owner(handle);
}

void ge_drift_vehicle_reset(GeDriftVehicleHandle* handle,
                            double posX,
                            double posY,
                            double posZ,
                            float yawRadians,
                            GeDriftSurfaceSamplerFn sampler,
                            void* userData)
{
    if (!handle)
        return;
    const CallbackSurfaceSampler cb(sampler, userData);
    handle->Model.Reset(WorldPosition{posX, posY, posZ}, yawRadians, sampler ? &cb : nullptr);
}

void ge_drift_vehicle_step_fixed(GeDriftVehicleHandle* handle,
                                 const GeDriftVehicleInput* input,
                                 GeDriftSurfaceSamplerFn sampler,
                                 void* userData)
{
    if (!handle)
        return;
    const CallbackSurfaceSampler cb(sampler, userData);
    handle->Model.StepFixed(FromCInput(input), sampler ? &cb : nullptr);
}

uint32_t ge_drift_vehicle_advance(GeDriftVehicleHandle* handle,
                                  double deltaSeconds,
                                  const GeDriftVehicleInput* input,
                                  GeDriftSurfaceSamplerFn sampler,
                                  void* userData)
{
    if (!handle)
        return 0u;
    const CallbackSurfaceSampler cb(sampler, userData);
    return handle->Model.Advance(deltaSeconds, FromCInput(input), sampler ? &cb : nullptr);
}

int ge_drift_vehicle_get_state(const GeDriftVehicleHandle* handle, GeDriftVehicleState* outState)
{
    if (!handle || !outState)
        return 0;

    const DriftVehicleState& s = handle->Model.GetState();
    GeDriftVehicleState dst{};
    dst.abiVersion = GE_DRIFT_VEHICLE_ABI_VERSION;
    dst.tickCount = s.TickCount;
    dst.posX = s.Position.X;
    dst.posY = s.Position.Y;
    dst.posZ = s.Position.Z;
    dst.yaw = s.Yaw;
    dst.grade = s.Grade;
    dst.forwardSpeed = s.ForwardSpeed;
    dst.sidewaysSpeed = s.SidewaysSpeed;
    dst.yawRate = s.YawRate;
    dst.steering = s.Steering;
    dst.wheelAngle = s.WheelAngle;
    dst.frontSlip = s.FrontSlip;
    dst.rearSlip = s.RearSlip;
    dst.bodySlipAngle = s.BodySlipAngle;
    dst.gear = s.Gear;
    dst.rpm = s.Rpm;
    dst.shiftTime = s.ShiftTime;
    dst.boost = s.Boost;
    dst.gas = s.Gas;
    dst.lift = s.Lift;
    dst.lock = s.Lock;
    dst.skid = s.Skid;
    dst.transfer = s.Transfer;
    dst.braking = s.Braking ? 1u : 0u;
    dst.rearTorqueSplit = s.RearTorqueSplit;
    dst.frontTorqueSplit = s.FrontTorqueSplit;
    dst.impact = s.Impact;
    dst.rumbleLow = s.RumbleLow;
    dst.rumbleHigh = s.RumbleHigh;
    dst.heave = s.Heave;
    dst.roll = s.Roll;
    dst.pitch = s.Pitch;
    dst.verticalLoad = s.VerticalLoad;
    dst.articulation = s.Articulation;

    dst.chaseCamera.cameraYaw = s.ChaseCamera.CameraYaw;
    dst.chaseCamera.cameraYawRate = s.ChaseCamera.CameraYawRate;
    dst.chaseCamera.cameraSpeed = s.ChaseCamera.CameraSpeed;
    dst.chaseCamera.cameraGrade = s.ChaseCamera.CameraGrade;
    dst.chaseCamera.cameraSurge = s.ChaseCamera.CameraSurge;
    dst.chaseCamera.cameraLean = s.ChaseCamera.CameraLean;
    dst.chaseCamera.behindDistance = s.ChaseCamera.BehindDistance;
    dst.chaseCamera.heightOffset = s.ChaseCamera.HeightOffset;
    dst.chaseCamera.fovBoostDegrees = s.ChaseCamera.FovBoostDegrees;
    dst.chaseCamera.lookOffset = s.ChaseCamera.LookOffset;
    dst.chaseCamera.bankAngle = s.ChaseCamera.BankAngle;
    dst.chaseCamera.cameraPosX = s.ChaseCamera.CameraPosition.X;
    dst.chaseCamera.cameraPosY = s.ChaseCamera.CameraPosition.Y;
    dst.chaseCamera.cameraPosZ = s.ChaseCamera.CameraPosition.Z;
    dst.chaseCamera.lookTargetX = s.ChaseCamera.LookTarget.X;
    dst.chaseCamera.lookTargetY = s.ChaseCamera.LookTarget.Y;
    dst.chaseCamera.lookTargetZ = s.ChaseCamera.LookTarget.Z;

    dst.afterfire.ageSeconds = s.Afterfire.AgeSeconds;
    dst.afterfire.strength = s.Afterfire.Strength;
    dst.afterfire.intensity = s.Afterfire.Intensity;
    dst.afterfire.active = s.Afterfire.Active ? 1u : 0u;
    dst.afterfire.nitroActive = s.Afterfire.NitroActive ? 1u : 0u;
    dst.afterfire.nitroRemainingSeconds = s.Afterfire.NitroRemainingSeconds;
    dst.afterfire.nitroCooldownRemainingSeconds = s.Afterfire.NitroCooldownRemainingSeconds;

    *outState = dst;
    return 1;
}

int ge_drift_vehicle_get_wheel_contact(const GeDriftVehicleHandle* handle,
                                       uint32_t wheelIndex,
                                       GeDriftWheelContact* outContact)
{
    if (!handle || !outContact || wheelIndex >= GE_DRIFT_VEHICLE_WHEEL_COUNT)
        return 0;

    const WheelSurfaceContact& w = handle->Model.GetState().Wheels[wheelIndex];
    GeDriftWheelContact dst{};
    dst.worldPosX = w.WorldPos.X;
    dst.worldPosY = w.WorldPos.Y;
    dst.worldPosZ = w.WorldPos.Z;
    dst.prevWorldPosX = w.PrevWorldPos.X;
    dst.prevWorldPosY = w.PrevWorldPos.Y;
    dst.prevWorldPosZ = w.PrevWorldPos.Z;
    dst.grounded = w.Grounded ? 1u : 0u;
    dst.surfaceKind = static_cast<uint8_t>(w.Kind);
    dst.carryOverSurface = static_cast<uint8_t>(w.CarryOverSurface);
    dst.slipRatio = w.SlipRatio;
    dst.slipAngle = w.SlipAngle;
    dst.normalLoad = w.NormalLoad;
    dst.speedMps = w.SpeedMps;
    dst.puddleDepth = w.PuddleDepth;
    dst.compaction = w.Compaction;
    dst.rutSlope = w.RutSlope;
    dst.carryOverAmount = w.CarryOverAmount;
    dst.suspensionHeight = w.SuspensionHeight;
    dst.spinAngle = w.SpinAngle;
    dst.steerAngle = w.SteerAngle;

    *outContact = dst;
    return 1;
}

uint64_t ge_drift_vehicle_state_digest(const GeDriftVehicleHandle* handle)
{
    return handle ? handle->Model.ComputeStateDigest() : 0u;
}

int ge_drift_vehicle_verify_replay(const GeDriftVehicleConfig* config,
                                   double initialPosX,
                                   double initialPosY,
                                   double initialPosZ,
                                   float initialYaw,
                                   const GeDriftVehicleInput* inputs,
                                   uint32_t inputCount,
                                   uint64_t expectedFinalDigest,
                                   GeDriftSurfaceSamplerFn sampler,
                                   void* userData,
                                   GeDriftReplayVerification* outResult)
{
    if (!outResult || (inputCount > 0u && !inputs))
        return 0;

    const CallbackSurfaceSampler cb(sampler, userData);
    DriftReplayLog log;
    log.Begin(FromCConfig(config), WorldPosition{initialPosX, initialPosY, initialPosZ}, initialYaw);
    log.Inputs.reserve(inputCount);
    for (uint32_t i = 0u; i < inputCount; ++i)
        log.Inputs.push_back(FromCInput(&inputs[i]));
    log.FinalStateDigest = expectedFinalDigest;

    const DriftReplayVerificationResult ver = VerifyDriftReplay(log, sampler ? &cb : nullptr);
    outResult->matches = ver.Matches ? 1u : 0u;
    outResult->reserved0 = 0u;
    outResult->reserved1 = 0u;
    outResult->reserved2 = 0u;
    outResult->reserved3 = 0u;
    outResult->verifiedTicks = ver.VerifiedTicks;
    outResult->firstMismatchTick = ver.FirstMismatchTick;
    outResult->expectedDigest = ver.ExpectedDigest;
    outResult->actualDigest = ver.ActualDigest;
    return 1;
}

} // extern "C"
