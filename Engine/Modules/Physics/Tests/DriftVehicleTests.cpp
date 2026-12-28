// Adapted from diffusionstudio/fuji-drift (MIT License, Copyright (c) 2026 Diffusion Studio Inc.).

#include "Physics/DriftVehicleAbi.h"
#include "Physics/DriftVehicleModel.h"

#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "PhysicsECS/Components/DriftVehicleController.h"
#include "PhysicsECS/Components/WheeledVehicle.h"
#include "PhysicsECS/Systems/DriftVehicleSystem.h"

#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

using namespace GameEngine::Physics;

namespace
{

class ZoneSurfaceSampler final : public ISurfaceHeightAndMaterialSampler
{
public:
    SurfaceKind InitialKind = SurfaceKind::DryAsphalt;
    SurfaceKind TransitionKind = SurfaceKind::DryAsphalt;
    float64 TransitionNegZ = 1.0e9;

    SurfaceHeightMaterialSample SampleSurface(const WorldPosition& worldPos) const override
    {
        SurfaceHeightMaterialSample sample{};
        sample.Height = 0.0;
        sample.Normal = Vector3(0.0f, 1.0f, 0.0f);
        sample.Kind = (-worldPos.Z >= TransitionNegZ) ? TransitionKind : InitialKind;
        sample.PuddleDepth = (sample.Kind == SurfaceKind::WetPuddle) ? 0.04f : 0.0f;
        sample.Grounded = true;
        return sample;
    }
};

void FlatAsphaltCallback(double, double, double, GeDriftSurfaceSample* outSample, void* userData)
{
    const auto surfaceKind = *static_cast<const uint8_t*>(userData);
    outSample->height = 0.0;
    outSample->normalX = 0.0f;
    outSample->normalY = 1.0f;
    outSample->normalZ = 0.0f;
    outSample->surfaceKind = surfaceKind;
    outSample->grounded = 1u;
    outSample->reserved0 = 0u;
    outSample->reserved1 = 0u;
    outSample->puddleDepth = (surfaceKind == static_cast<uint8_t>(SurfaceKind::WetPuddle)) ? 0.04f : 0.0f;
    outSample->rutSlope = 0.0f;
    outSample->compaction = 0.0f;
}

DriftVehicleInput MakeScenarioInput(uint32 tick)
{
    DriftVehicleInput in{};
    in.Throttle = (tick < 420u) ? 1.0f : 0.0f;
    in.Brake = (tick >= 420u && tick < 520u) ? 0.7f : 0.0f;
    if (tick >= 120u && tick < 210u)
        in.Steer = 0.75f;
    else if (tick >= 210u && tick < 300u)
        in.Steer = -0.6f;
    in.Handbrake = (tick >= 140u && tick < 165u);
    in.Nitro = (tick >= 60u && tick < 120u);
    return in;
}

} // namespace

TEST(DriftVehicleTests, DeterministicFixedStepAndReplayVerification)
{
    const DriftVehicleConfig config = MakeSportCoupeConfig();
    const UniformSurfaceSampler asphalt(SurfaceKind::DryAsphalt);

    DriftVehicleModel runA(config);
    DriftVehicleModel runB(config);
    runA.Reset(WorldPosition{0.0, 0.0, 0.0}, 0.0f, &asphalt);
    runB.Reset(WorldPosition{0.0, 0.0, 0.0}, 0.0f, &asphalt);

    DriftReplayLog log;
    log.Begin(config, WorldPosition{0.0, 0.0, 0.0}, 0.0f, 8u);

    for (uint32 tick = 0u; tick < 600u; ++tick)
    {
        const DriftVehicleInput input = MakeScenarioInput(tick);
        runA.StepFixed(input, &asphalt);
        runB.StepFixed(input, &asphalt);
        log.RecordTick(input, runA.GetState());
    }
    log.Finalize(runA.GetState());

    EXPECT_NE(runA.ComputeStateDigest(), 0u);
    EXPECT_EQ(runA.ComputeStateDigest(), runB.ComputeStateDigest());
    EXPECT_DOUBLE_EQ(runA.GetState().Position.X, runB.GetState().Position.X);
    EXPECT_DOUBLE_EQ(runA.GetState().Position.Z, runB.GetState().Position.Z);
    EXPECT_FLOAT_EQ(runA.GetState().Yaw, runB.GetState().Yaw);
    EXPECT_FLOAT_EQ(runA.GetState().Rpm, runB.GetState().Rpm);
    EXPECT_EQ(runA.GetState().Gear, runB.GetState().Gear);
    EXPECT_EQ(runA.GetState().TickCount, 600u);
    EXPECT_GT(std::hypot(runA.GetState().Position.X, runA.GetState().Position.Z), 20.0);

    const DriftReplayVerificationResult ok = VerifyDriftReplay(log, &asphalt);
    EXPECT_TRUE(ok.Matches);
    EXPECT_EQ(ok.VerifiedTicks, 600u);
    EXPECT_EQ(ok.ExpectedDigest, ok.ActualDigest);

    DriftVehicleState sampledState{};
    DriftVehicleInput sampledInput{};
    ASSERT_TRUE(log.SampleAtTime(2.0 + 0.5 * kDriftFixedTimeStep, &asphalt, sampledState, sampledInput));
    EXPECT_TRUE(std::isfinite(sampledState.ForwardSpeed));
    EXPECT_GT(sampledState.ForwardSpeed, 1.0f);

    // Tamper with one input tick and confirm mismatch detection.
    DriftReplayLog tampered = log;
    tampered.Inputs[250].Steer = 1.0f;
    const DriftReplayVerificationResult bad = VerifyDriftReplay(tampered, &asphalt);
    EXPECT_FALSE(bad.Matches);
    EXPECT_NE(bad.ExpectedDigest, bad.ActualDigest);
    EXPECT_GT(bad.FirstMismatchTick, 0u);
}

TEST(DriftVehicleTests, SixSpeedTransmissionUpshiftsDownshiftsAndReverses)
{
    const UniformSurfaceSampler asphalt(SurfaceKind::DryAsphalt);
    DriftVehicleModel car(MakeSportCoupeConfig());
    car.Reset({}, 0.0f, &asphalt);

    int32 maxGear = car.GetState().Gear;
    DriftVehicleInput throttle{};
    throttle.Throttle = 1.0f;
    // Flat WOT launch with 2 s nitro bursts reaches at least gear 4.
    for (uint32 tick = 0u; tick < 2400u; ++tick)
    {
        throttle.Nitro = (tick >= 120u && tick < 360u) ||
                         (tick >= 1000u && tick < 1240u);
        car.StepFixed(throttle, &asphalt);
        maxGear = std::max(maxGear, car.GetState().Gear);
    }

    EXPECT_GE(maxGear, 4);
    EXPECT_GT(car.GetState().ForwardSpeed, 30.0f);

    // Downhill acceleration hits gear 5 naturally, and high-speed cruise triggers the 5 -> 6 upshift.
    const UniformSurfaceSampler downhill(SurfaceKind::DryAsphalt, 0.0, 0.0f, 0.0f, 0.0f,
                                         Vector3(0.0f, 0.80f, -0.60f));
    DriftVehicleInput cruise{};
    cruise.Throttle = 1.0f;
    for (uint32 tick = 0u; tick < 2400u; ++tick)
    {
        car.StepFixed(cruise, &downhill);
        maxGear = std::max(maxGear, car.GetState().Gear);
    }
    EXPECT_GE(maxGear, 5);

    DriftVehicleState highSpeed = car.GetState();
    highSpeed.Gear = 5;
    highSpeed.ForwardSpeed = 72.0f;
    highSpeed.ShiftTime = 0.0f;
    highSpeed.Rpm = 7200.0f;
    car.SetState(highSpeed);
    cruise.Throttle = 0.35f;
    for (uint32 tick = 0u; tick < 120u; ++tick)
    {
        car.StepFixed(cruise, &asphalt);
        maxGear = std::max(maxGear, car.GetState().Gear);
    }
    EXPECT_EQ(maxGear, 6) << "speed=" << car.GetState().ForwardSpeed
                          << " rpm=" << car.GetState().Rpm
                          << " gear=" << car.GetState().Gear;

    // Brake hard back down to rest and expect downshift toward gear 1.
    DriftVehicleInput brake{};
    brake.Brake = 1.0f;
    int32 lowestForwardGearAfterBrake = maxGear;
    for (uint32 tick = 0u; tick < 900u; ++tick)
    {
        car.StepFixed(brake, &asphalt);
        if (car.GetState().ForwardSpeed > 0.5f && car.GetState().Gear >= 1)
            lowestForwardGearAfterBrake = std::min(lowestForwardGearAfterBrake, car.GetState().Gear);
    }
    EXPECT_LE(lowestForwardGearAfterBrake, 2);

    // Continued brake input from rest engages reverse.
    for (uint32 tick = 0u; tick < 300u; ++tick)
        car.StepFixed(brake, &asphalt);

    EXPECT_EQ(car.GetState().Gear, 0);
    EXPECT_LT(car.GetState().ForwardSpeed, -1.0f);
}

TEST(DriftVehicleTests, AwdTorqueSplitShiftsRearDuringSlideAndRespectsDrivetrainModes)
{
    const UniformSurfaceSampler asphalt(SurfaceKind::DryAsphalt);

    DriftVehicleConfig awdCfg = MakeSportCoupeConfig();
    awdCfg.Drivetrain = DrivetrainMode::Awd;
    DriftVehicleModel awdCar(awdCfg);
    awdCar.Reset({}, 0.0f, &asphalt);

    DriftVehicleInput launch{};
    launch.Throttle = 1.0f;
    for (uint32 tick = 0u; tick < 360u; ++tick)
        awdCar.StepFixed(launch, &asphalt);

    const float32 gripRearSplit = awdCar.GetState().RearTorqueSplit;
    EXPECT_NEAR(gripRearSplit, awdCfg.RearTorqueBiasGrip, 0.02f);

    float32 peakRearSplit = gripRearSplit;
    float32 peakSkid = 0.0f;
    float32 peakSlip = 0.0f;
    for (uint32 tick = 0u; tick < 240u; ++tick)
    {
        DriftVehicleInput drift{};
        drift.Throttle = 1.0f;
        drift.Steer = (tick < 90u) ? 1.0f : -0.35f;
        drift.Handbrake = (tick < 40u);
        awdCar.StepFixed(drift, &asphalt);
        peakRearSplit = std::max(peakRearSplit, awdCar.GetState().RearTorqueSplit);
        peakSkid = std::max(peakSkid, awdCar.GetState().Skid);
        peakSlip = std::max(peakSlip, std::abs(awdCar.GetState().BodySlipAngle));
    }

    EXPECT_GT(peakSkid, 0.3f);
    EXPECT_GT(peakSlip, 0.12f);
    EXPECT_GT(peakRearSplit, gripRearSplit + 0.04f);
    EXPECT_NEAR(peakRearSplit, awdCfg.RearTorqueBiasSlide, 0.02f);

    DriftVehicleConfig rwdCfg = MakeSportCoupeConfig();
    rwdCfg.Drivetrain = DrivetrainMode::Rwd;
    DriftVehicleModel rwdCar(rwdCfg);
    rwdCar.Reset({}, 0.0f, &asphalt);
    rwdCar.StepFixed(launch, &asphalt);
    EXPECT_FLOAT_EQ(rwdCar.GetState().RearTorqueSplit, 1.0f);
    EXPECT_FLOAT_EQ(rwdCar.GetState().FrontTorqueSplit, 0.0f);

    DriftVehicleConfig fwdCfg = MakeSportCoupeConfig();
    fwdCfg.Drivetrain = DrivetrainMode::Fwd;
    DriftVehicleModel fwdCar(fwdCfg);
    fwdCar.Reset({}, 0.0f, &asphalt);
    fwdCar.StepFixed(launch, &asphalt);
    EXPECT_FLOAT_EQ(fwdCar.GetState().RearTorqueSplit, 0.0f);
    EXPECT_FLOAT_EQ(fwdCar.GetState().FrontTorqueSplit, 1.0f);
}

TEST(DriftVehicleTests, AllElevenSurfacesHaveOrderedGripDragAndCarryOverTelemetry)
{
    constexpr std::array<SurfaceKind, 11> kAllSurfaces = {
        SurfaceKind::DryAsphalt,
        SurfaceKind::DryDirtGravel,
        SurfaceKind::WetPuddle,
        SurfaceKind::Mud,
        SurfaceKind::Snow,
        SurfaceKind::Slush,
        SurfaceKind::Ice,
        SurfaceKind::DrySand,
        SurfaceKind::WetSand,
        SurfaceKind::GrassFoliage,
        SurfaceKind::ShallowWater,
    };

    for (SurfaceKind kind : kAllSurfaces)
    {
        const SurfaceMaterialParams& p = GetSurfaceMaterialParams(kind);
        EXPECT_TRUE(std::isfinite(p.MuLong) && p.MuLong > 0.0f);
        EXPECT_TRUE(std::isfinite(p.MuLat) && p.MuLat > 0.0f);
        EXPECT_TRUE(std::isfinite(p.RollingDrag) && p.RollingDrag > 0.0f);
    }

    EXPECT_GT(GetSurfaceMaterialParams(SurfaceKind::DryAsphalt).MuLong,
              GetSurfaceMaterialParams(SurfaceKind::DryDirtGravel).MuLong);
    EXPECT_GT(GetSurfaceMaterialParams(SurfaceKind::DryDirtGravel).MuLong,
              GetSurfaceMaterialParams(SurfaceKind::Snow).MuLong);
    EXPECT_GT(GetSurfaceMaterialParams(SurfaceKind::Snow).MuLong,
              GetSurfaceMaterialParams(SurfaceKind::Mud).MuLong);
    EXPECT_GT(GetSurfaceMaterialParams(SurfaceKind::Mud).MuLong,
              GetSurfaceMaterialParams(SurfaceKind::Ice).MuLong);
    EXPECT_GT(GetSurfaceMaterialParams(SurfaceKind::ShallowWater).ViscousSinkDrag,
              GetSurfaceMaterialParams(SurfaceKind::DrySand).ViscousSinkDrag);
    EXPECT_GT(GetSurfaceMaterialParams(SurfaceKind::Mud).ViscousSinkDrag,
              GetSurfaceMaterialParams(SurfaceKind::DryDirtGravel).ViscousSinkDrag);

    auto measureSpeedAfterLaunch = [](SurfaceKind kind) -> float32
    {
        const UniformSurfaceSampler sampler(kind, 0.0, kind == SurfaceKind::WetPuddle ? 0.04f : 0.0f);
        DriftVehicleModel car(MakeSportCoupeConfig());
        car.Reset({}, 0.0f, &sampler);
        DriftVehicleInput in{};
        in.Throttle = 1.0f;
        for (uint32 tick = 0u; tick < 360u; ++tick)
            car.StepFixed(in, &sampler);
        return car.GetState().ForwardSpeed;
    };

    const float32 asphaltSpeed = measureSpeedAfterLaunch(SurfaceKind::DryAsphalt);
    const float32 gravelSpeed = measureSpeedAfterLaunch(SurfaceKind::DryDirtGravel);
    const float32 snowSpeed = measureSpeedAfterLaunch(SurfaceKind::Snow);
    const float32 mudSpeed = measureSpeedAfterLaunch(SurfaceKind::Mud);
    const float32 waterSpeed = measureSpeedAfterLaunch(SurfaceKind::ShallowWater);
    const float32 iceSpeed = measureSpeedAfterLaunch(SurfaceKind::Ice);

    EXPECT_GT(asphaltSpeed, gravelSpeed);
    EXPECT_GT(gravelSpeed, snowSpeed);
    EXPECT_GT(snowSpeed, mudSpeed);
    EXPECT_GT(asphaltSpeed, waterSpeed);
    EXPECT_GT(asphaltSpeed, iceSpeed);

    // Wheel telemetry & carry-over when leaving Mud onto DryAsphalt.
    ZoneSurfaceSampler zone;
    zone.InitialKind = SurfaceKind::Mud;
    zone.TransitionKind = SurfaceKind::DryAsphalt;
    zone.TransitionNegZ = 10.0;

    DriftVehicleModel car(MakeRallySedanConfig());
    car.Reset({}, 0.0f, &zone);
    DriftVehicleInput in{};
    in.Throttle = 1.0f;
    float32 mudRumble = 0.0f;
    bool observedCarryOverOnAsphalt = false;
    for (uint32 tick = 0u; tick < 480u; ++tick)
    {
        car.StepFixed(in, &zone);
        const auto& wheelFL = car.GetState().Wheels[0];
        EXPECT_TRUE(wheelFL.Grounded);
        if (wheelFL.Kind == SurfaceKind::Mud && wheelFL.SpeedMps > 5.0f)
            mudRumble = std::max(mudRumble, car.GetState().RumbleLow);
        if (wheelFL.Kind == SurfaceKind::DryAsphalt &&
            wheelFL.CarryOverSurface == SurfaceKind::Mud &&
            wheelFL.CarryOverAmount > 0.1f)
        {
            observedCarryOverOnAsphalt = true;
        }
    }
    EXPECT_GT(mudRumble, 0.15f);
    EXPECT_TRUE(observedCarryOverOnAsphalt);
}

TEST(DriftVehicleTests, AquaplaningAndRutSlopeAffectVehicleTrajectory)
{
    const UniformSurfaceSampler drySampler(SurfaceKind::DryAsphalt);
    const UniformSurfaceSampler shallowPuddle(SurfaceKind::WetPuddle, 0.0, 0.01f);
    const UniformSurfaceSampler deepPuddle(SurfaceKind::WetPuddle, 0.0, 0.08f);

    auto coastFromHighSpeed = [&](const ISurfaceHeightAndMaterialSampler& surface) -> float32
    {
        DriftVehicleModel car(MakeSportCoupeConfig());
        car.Reset({}, 0.0f, &drySampler);
        DriftVehicleState init = car.GetState();
        init.ForwardSpeed = 30.0f;
        car.SetState(init);
        DriftVehicleInput coast{};
        for (uint32 tick = 0u; tick < 180u; ++tick)
            car.StepFixed(coast, &surface);
        return car.GetState().ForwardSpeed;
    };

    const float32 dryEnd = coastFromHighSpeed(drySampler);
    const float32 shallowEnd = coastFromHighSpeed(shallowPuddle);
    const float32 deepEnd = coastFromHighSpeed(deepPuddle);
    EXPECT_GT(dryEnd, shallowEnd);
    EXPECT_GT(shallowEnd, deepEnd);

    // Rut pull pushes vehicle laterally toward +X when RutSlope > 0 with zero steering.
    const UniformSurfaceSampler flatMud(SurfaceKind::Mud, 0.0, 0.0f, 0.0f, 0.0f);
    const UniformSurfaceSampler ruttedMud(SurfaceKind::Mud, 0.0, 0.0f, 0.35f, 0.0f);
    DriftVehicleModel carFlat(MakeOffroadTruckConfig());
    DriftVehicleModel carRut(MakeOffroadTruckConfig());
    carFlat.Reset({}, 0.0f, &flatMud);
    carRut.Reset({}, 0.0f, &ruttedMud);

    DriftVehicleInput straight{};
    straight.Throttle = 0.8f;
    for (uint32 tick = 0u; tick < 480u; ++tick)
    {
        carFlat.StepFixed(straight, &flatMud);
        carRut.StepFixed(straight, &ruttedMud);
    }
    EXPECT_GT(carRut.GetState().Position.X, carFlat.GetState().Position.X + 0.5);
}

TEST(DriftVehicleTests, ChaseCameraAfterfireAndNitroRespondToDrivingEvents)
{
    const UniformSurfaceSampler asphalt(SurfaceKind::DryAsphalt);
    DriftVehicleModel car(MakeSportCoupeConfig());
    car.Reset({}, 0.0f, &asphalt);

    // Hold throttle past high RPM, tap nitro, and then lift throttle abruptly.
    bool sawNitroActive = false;
    bool sawCooldown = false;
    bool sawAfterfire = false;
    float32 peakAfterfireIntensity = 0.0f;

    for (uint32 tick = 0u; tick < 960u; ++tick)
    {
        DriftVehicleInput in{};
        in.Throttle = (tick >= 500u && tick < 540u) ? 0.0f : 1.0f;
        in.Nitro = (tick >= 20u && tick < 300u);
        if (tick >= 560u && tick < 660u)
            in.Steer = 0.85f;
        car.StepFixed(in, &asphalt);

        const auto& af = car.GetState().Afterfire;
        if (af.NitroActive)
            sawNitroActive = true;
        if (af.NitroCooldownRemainingSeconds > 0.1f)
            sawCooldown = true;
        if (af.Active)
            sawAfterfire = true;
        peakAfterfireIntensity = std::max(peakAfterfireIntensity, af.Intensity);
    }

    EXPECT_TRUE(sawNitroActive);
    EXPECT_TRUE(sawCooldown);
    EXPECT_TRUE(sawAfterfire);
    EXPECT_GT(peakAfterfireIntensity, 0.1f);

    const auto& cam = car.GetState().ChaseCamera;
    EXPECT_GT(cam.FovBoostDegrees, 2.0f);
    EXPECT_GT(cam.BehindDistance, 6.0f);
    const float64 camToLook = std::hypot(
        cam.CameraPosition.X - cam.LookTarget.X,
        cam.CameraPosition.Z - cam.LookTarget.Z);
    EXPECT_GT(camToLook, 3.0);
}

TEST(DriftVehicleTests, FlatCAbiMatchesCppModelAndVerifiesReplay)
{
    ASSERT_EQ(ge_drift_vehicle_abi_version(), GE_DRIFT_VEHICLE_ABI_VERSION);

    GeDriftVehicleConfig cConfig{};
    ge_drift_vehicle_default_config(0u, &cConfig);
    GeDriftVehicleHandle* handle = ge_drift_vehicle_create(&cConfig);
    ASSERT_NE(handle, nullptr);

    uint8_t surfaceId = static_cast<uint8_t>(SurfaceKind::DryDirtGravel);
    ge_drift_vehicle_reset(handle, 0.0, 0.0, 0.0, 0.0f, &FlatAsphaltCallback, &surfaceId);

    const UniformSurfaceSampler gravel(SurfaceKind::DryDirtGravel);
    DriftVehicleModel cppCar(MakeSportCoupeConfig());
    cppCar.Reset({}, 0.0f, &gravel);

    std::vector<GeDriftVehicleInput> cInputs;
    cInputs.reserve(240u);
    for (uint32 tick = 0u; tick < 240u; ++tick)
    {
        const DriftVehicleInput cppIn = MakeScenarioInput(tick);
        GeDriftVehicleInput cIn{};
        cIn.steer = cppIn.Steer;
        cIn.throttle = cppIn.Throttle;
        cIn.brake = cppIn.Brake;
        cIn.handbrake = cppIn.Handbrake ? 1u : 0u;
        cIn.nitro = cppIn.Nitro ? 1u : 0u;
        cInputs.push_back(cIn);

        cppCar.StepFixed(cppIn, &gravel);
        ge_drift_vehicle_step_fixed(handle, &cIn, &FlatAsphaltCallback, &surfaceId);
    }

    GeDriftVehicleState cState{};
    ASSERT_EQ(ge_drift_vehicle_get_state(handle, &cState), 1);
    EXPECT_EQ(cState.abiVersion, GE_DRIFT_VEHICLE_ABI_VERSION);
    EXPECT_EQ(cState.tickCount, 240u);
    EXPECT_EQ(ge_drift_vehicle_state_digest(handle), cppCar.ComputeStateDigest());
    EXPECT_DOUBLE_EQ(cState.posX, cppCar.GetState().Position.X);
    EXPECT_DOUBLE_EQ(cState.posZ, cppCar.GetState().Position.Z);

    for (uint32_t w = 0u; w < GE_DRIFT_VEHICLE_WHEEL_COUNT; ++w)
    {
        GeDriftWheelContact wc{};
        ASSERT_EQ(ge_drift_vehicle_get_wheel_contact(handle, w, &wc), 1);
        EXPECT_EQ(wc.grounded, 1u);
        EXPECT_EQ(wc.surfaceKind, surfaceId);
    }

    GeDriftReplayVerification ver{};
    ASSERT_EQ(ge_drift_vehicle_verify_replay(&cConfig, 0.0, 0.0, 0.0, 0.0f,
                                             cInputs.data(), static_cast<uint32_t>(cInputs.size()),
                                             cppCar.ComputeStateDigest(),
                                             &FlatAsphaltCallback, &surfaceId, &ver),
              1);
    EXPECT_EQ(ver.matches, 1u);
    EXPECT_EQ(ver.verifiedTicks, 240u);

    ASSERT_EQ(ge_drift_vehicle_verify_replay(&cConfig, 0.0, 0.0, 0.0, 0.0f,
                                             cInputs.data(), static_cast<uint32_t>(cInputs.size()),
                                             cppCar.ComputeStateDigest() ^ 0x1ull,
                                             &FlatAsphaltCallback, &surfaceId, &ver),
              1);
    EXPECT_EQ(ver.matches, 0u);

    ge_drift_vehicle_destroy(handle);
}

TEST(DriftVehicleTests, EcsSystemDrivesTransformAndMirrorsDisabledWheeledVehicleTelemetry)
{
    GameEngine::PhysicsECS::DriftVehicleSystem::ClearRuntimeState();
    GameEngine::ECS::World world;
    const UniformSurfaceSampler snow(SurfaceKind::Snow);
    GameEngine::PhysicsECS::DriftVehicleSystem system(&snow);

    GameEngine::Components::Transform transform{};
    GameEngine::Components::WorldTransform worldTransform{};
    GameEngine::Components::WheeledVehicle wheeled{};
    wheeled.enabled = false;
    GameEngine::Components::DriftVehicleController ctrl{};
    ctrl.preset = 1u;
    ctrl.throttle = 1.0f;
    ctrl.steer = 0.35f;

    const auto entity = world.Create<GameEngine::Components::Transform,
                                     GameEngine::Components::WorldTransform,
                                     GameEngine::Components::WheeledVehicle,
                                     GameEngine::Components::DriftVehicleController>(
        transform, worldTransform, wheeled, ctrl);
    const GameEngine::ECS::EntityHandle handle = entity.GetHandle();

    for (uint32 step = 0u; step < 60u; ++step)
        system.Update(world, 1.0f / 60.0f);

    const auto* outCtrl = world.GetComponent<GameEngine::Components::DriftVehicleController>(handle);
    const auto* outTransform = world.GetComponent<GameEngine::Components::Transform>(handle);
    const auto* outWheeled = world.GetComponent<GameEngine::Components::WheeledVehicle>(handle);
    ASSERT_NE(outCtrl, nullptr);
    ASSERT_NE(outTransform, nullptr);
    ASSERT_NE(outWheeled, nullptr);

    EXPECT_TRUE(outCtrl->initialized);
    EXPECT_GT(outCtrl->speedMps, 2.0f);
    EXPECT_LT(outTransform->Position.Z, -0.5);
    EXPECT_EQ(outWheeled->currentGear, outCtrl->currentGear);
    EXPECT_FLOAT_EQ(outWheeled->engineRpm, outCtrl->engineRpm);
    EXPECT_FLOAT_EQ(outWheeled->speedMps, outCtrl->speedMps);

    GameEngine::PhysicsECS::DriftVehicleSystem::ClearRuntimeState();
}

namespace
{

// Synthetic multi-corner closed circuit (rounded-corner chicane loop) and seeded analog driver
// adapted from the lap-driver harness concept in diffusionstudio/fuji-drift (src/laps.ts).
struct CircuitWaypoint
{
    float64 X = 0.0;
    float64 Z = 0.0;
};

CircuitWaypoint SampleClosedCircuit(float64 distanceMeters)
{
    constexpr float64 kLoopLength = 360.0;
    constexpr float64 kTwoPi = 6.28318530717958647692;
    const float64 u = std::fmod(distanceMeters, kLoopLength);
    const float64 wrapped = (u < 0.0) ? (u + kLoopLength) : u;
    const float64 theta = (wrapped / kLoopLength) * kTwoPi;
    // Four-lobe smooth corner variation producing alternating left/right arcs.
    const float64 radius = 56.0 + 10.0 * std::cos(3.0 * theta);
    return CircuitWaypoint{radius * std::sin(theta), -radius * std::cos(theta) + 56.0};
}

struct SeededLapSummary
{
    uint32 Ticks = 0u;
    float32 PeakSpeedMps = 0.0f;
    uint64 FinalDigest = 0u;
    DriftReplayLog Replay{};
};

SeededLapSummary RunSeededCircuitLap(uint32 seed, const ISurfaceHeightAndMaterialSampler& surface)
{
    constexpr float64 kLoopLength = 360.0;
    constexpr uint32 kMaxTicks = 120u * 45u;
    constexpr uint32 kDecisionInterval = 18u;

    uint32 rngState = seed;
    auto nextNoise = [&]() noexcept -> float32
    {
        rngState = rngState * 1664525u + 1013904223u;
        return static_cast<float32>(rngState) / 2147483648.0f - 1.0f;
    };

    const DriftVehicleConfig cfg = MakeSportCoupeConfig();
    DriftVehicleModel car(cfg);
    const CircuitWaypoint startPt = SampleClosedCircuit(0.0);
    const CircuitWaypoint tangentPt = SampleClosedCircuit(1.0);
    const float32 forwardYaw = static_cast<float32>(std::atan2(tangentPt.X - startPt.X, -(tangentPt.Z - startPt.Z)));
    car.Reset(WorldPosition{startPt.X, 0.0, startPt.Z}, forwardYaw, &surface);

    SeededLapSummary summary{};
    summary.Replay.Begin(cfg, WorldPosition{startPt.X, 0.0, startPt.Z}, forwardYaw, 8u);

    DriftVehicleInput activeInput{};
    float64 progressMeters = 0.0;
    float32 aimOffset = 0.0f;
    float32 targetSpeed = 24.0f;

    for (uint32 tick = 0u; tick < kMaxTicks; ++tick)
    {
        if (tick % kDecisionInterval == 0u)
        {
            const float32 speed = std::hypot(car.GetState().ForwardSpeed, car.GetState().SidewaysSpeed);
            const float64 lookAhead = std::max(10.0, static_cast<float64>(speed) * 0.72 + 5.0);
            aimOffset += 0.35f * (0.25f * nextNoise() - aimOffset);
            const CircuitWaypoint wp = SampleClosedCircuit(progressMeters + lookAhead);
            const float64 dx = (wp.X + static_cast<float64>(aimOffset)) - car.GetState().Position.X;
            const float64 dz = wp.Z - car.GetState().Position.Z;
            const float32 bearing = static_cast<float32>(std::atan2(dx, -dz));
            const float32 course = car.GetState().Yaw - car.GetState().BodySlipAngle;
            const float32 headingError = std::sin(bearing - course);
            targetSpeed = 22.0f + 2.5f * nextNoise();

            activeInput.Steer = (std::abs(headingError) < 0.025f) ? 0.0f : std::clamp(headingError * 2.8f, -1.0f, 1.0f);
            activeInput.Throttle = (speed < targetSpeed) ? 1.0f : 0.0f;
            activeInput.Brake = (speed > targetSpeed + 2.5f) ? 0.6f : 0.0f;
            activeInput.Handbrake = false;
            activeInput.Nitro = false;
        }

        const WorldPosition prevPos = car.GetState().Position;
        car.StepFixed(activeInput, &surface);
        summary.Replay.RecordTick(activeInput, car.GetState());

        const WorldPosition currPos = car.GetState().Position;
        progressMeters += std::hypot(currPos.X - prevPos.X, currPos.Z - prevPos.Z);
        summary.PeakSpeedMps = std::max(summary.PeakSpeedMps,
                                        std::hypot(car.GetState().ForwardSpeed, car.GetState().SidewaysSpeed));
        summary.Ticks = tick + 1u;
        if (progressMeters >= kLoopLength)
            break;
    }

    summary.Replay.Finalize(car.GetState());
    summary.FinalDigest = car.ComputeStateDigest();
    return summary;
}

} // namespace

TEST(DriftVehicleTests, SeededClosedCircuitLapIsRepeatableAndVerifiedByReplay)
{
    const UniformSurfaceSampler asphalt(SurfaceKind::DryAsphalt);
    const SeededLapSummary runA = RunSeededCircuitLap(42u, asphalt);
    const SeededLapSummary runB = RunSeededCircuitLap(42u, asphalt);
    const SeededLapSummary runDifferentSeed = RunSeededCircuitLap(1337u, asphalt);

    EXPECT_GT(runA.Ticks, 300u);
    EXPECT_LT(runA.Ticks, 120u * 45u);
    EXPECT_GT(runA.PeakSpeedMps, 18.0f);
    EXPECT_EQ(runA.Ticks, runB.Ticks);
    EXPECT_FLOAT_EQ(runA.PeakSpeedMps, runB.PeakSpeedMps);
    EXPECT_EQ(runA.FinalDigest, runB.FinalDigest);
    EXPECT_NE(runA.FinalDigest, runDifferentSeed.FinalDigest);

    const DriftReplayVerificationResult ver = VerifyDriftReplay(runA.Replay, &asphalt);
    EXPECT_TRUE(ver.Matches);
    EXPECT_EQ(ver.VerifiedTicks, runA.Ticks);
    EXPECT_EQ(ver.ExpectedDigest, runA.FinalDigest);
    EXPECT_EQ(ver.ActualDigest, runA.FinalDigest);
}
