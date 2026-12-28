// Adapted from diffusionstudio/fuji-drift (MIT License, Copyright (c) 2026 Diffusion Studio Inc.).

#pragma once

#include "Physics/PhysicsTypes.h"

#include <array>
#include <vector>

namespace GameEngine::Physics
{

inline constexpr float64 kDriftFixedTimeStep = 1.0 / 120.0;
inline constexpr float32 kDriftFixedDt = static_cast<float32>(kDriftFixedTimeStep);
inline constexpr uint32 kDriftWheelCount = 4u;
inline constexpr uint32 kDriftForwardGearCount = 6u;

/// Unified surface state shared between vehicle physics, audio, and surface deformation consumers.
enum class SurfaceKind : uint8
{
    DryAsphalt = 0,
    DryDirtGravel = 1,
    WetPuddle = 2,
    Mud = 3,
    Snow = 4,
    Slush = 5,
    Ice = 6,
    DrySand = 7,
    WetSand = 8,
    GrassFoliage = 9,
    ShallowWater = 10,
    Count = 11
};

/// Drivetrain torque routing preset.
enum class DrivetrainMode : uint8
{
    Awd = 0,
    Rwd = 1,
    Fwd = 2
};

/// Per-surface tire friction, resistance, aquaplaning, rut pull, and rumble parameters.
struct SurfaceMaterialParams
{
    float32 MuLong = 1.87f;
    float32 MuLat = 1.87f;
    float32 RollingDrag = 0.34f;
    float32 AeroDragScale = 1.0f;
    float32 AquaplaneFactor = 0.0f;
    float32 ViscousSinkDrag = 0.0f;
    float32 RutPullGain = 0.0f;
    float32 TireStiffness = 16.0f;
    float32 TireFalloffFront = 0.24f;
    float32 TireFalloffRear = 0.12f;
    float32 SkidGripFloor = 0.76f;
    float32 ScrubAudioWeight = 1.0f;
    float32 RumbleLow = 0.08f;
    float32 RumbleHigh = 0.05f;
    float32 SoftCarryOverRate = 0.0f;
};

/// Returns static physical parameters for one of the eleven unified surface states.
const SurfaceMaterialParams& GetSurfaceMaterialParams(SurfaceKind kind) noexcept;

/// Ground query result at a single wheel contact patch.
struct SurfaceHeightMaterialSample
{
    float64 Height = 0.0;
    Vector3 Normal{0.0f, 1.0f, 0.0f};
    SurfaceKind Kind = SurfaceKind::DryAsphalt;
    float32 PuddleDepth = 0.0f;   ///< Standing water depth in meters (>= 0).
    float32 RutSlope = 0.0f;      ///< Signed lateral rut slope; positive pulls toward chassis +X (right).
    float32 Compaction = 0.0f;    ///< Surface packing in [0, 1] (0 = loose/fresh, 1 = compacted).
    bool Grounded = true;
};

/// Caller-supplied surface query interface keeping DriftVehicleModel free of ECS and rendering dependencies.
class ISurfaceHeightAndMaterialSampler
{
public:
    virtual ~ISurfaceHeightAndMaterialSampler() = default;

    /// Returns height, normal, material, puddle depth, rut slope, and compaction at `worldPos`.
    virtual SurfaceHeightMaterialSample SampleSurface(const WorldPosition& worldPos) const = 0;
};

/// Flat uniform-material surface sampler for test tracks and standalone fallback.
class UniformSurfaceSampler final : public ISurfaceHeightAndMaterialSampler
{
public:
    UniformSurfaceSampler() = default;
    explicit UniformSurfaceSampler(SurfaceKind kind,
                                   float64 height = 0.0,
                                   float32 puddleDepth = 0.0f,
                                   float32 rutSlope = 0.0f,
                                   float32 compaction = 0.0f,
                                   const Vector3& normal = Vector3(0.0f, 1.0f, 0.0f));

    void SetSample(const SurfaceHeightMaterialSample& sample) noexcept { m_Sample = sample; }
    const SurfaceHeightMaterialSample& GetSample() const noexcept { return m_Sample; }

    SurfaceHeightMaterialSample SampleSurface(const WorldPosition& worldPos) const override;

private:
    SurfaceHeightMaterialSample m_Sample{};
};

/// Vehicle chassis, powertrain, suspension, and nitro tuning parameters.
struct DriftVehicleConfig
{
    float32 Wheelbase = 2.665f;
    float32 WheelRadius = 0.3266f;
    float32 FrontTrack = 1.48f;
    float32 RearTrack = 1.49f;
    float32 MassKg = 1420.0f;

    DrivetrainMode Drivetrain = DrivetrainMode::Awd;
    float32 RearTorqueBiasGrip = 0.625f;  ///< AWD rear share while gripping (~63%).
    float32 RearTorqueBiasSlide = 0.705f; ///< AWD rear share while sliding (~71%).
    float32 PowerScale = 1.0f;
    float32 GripScale = 1.0f;

    float32 FinalDriveRatio = 3.545f;
    float32 IdleRpm = 935.0f;
    float32 RedlineRpm = 8440.0f;
    float32 UpshiftRpmLow = 5450.0f;
    float32 UpshiftRpmHigh = 7840.0f;
    float32 DownshiftRpmBase = 3340.0f;
    float32 DownshiftRpmMaxAllowed = 7020.0f;
    float32 UpshiftTimeSeconds = 0.146f;
    float32 DownshiftTimeSeconds = 0.187f;
    float32 ReverseGearRatio = 3.28f;
    std::array<float32, kDriftForwardGearCount> ForwardGearRatios = {
        3.83f, 2.36f, 1.685f, 1.31f, 1.0f, 0.793f};

    float32 SuspensionStiffness = 184.0f;
    float32 SuspensionDamping = 18.0f;
    float32 RollStiffness = 242.0f;
    float32 RollDamping = 21.0f;
    float32 PitchStiffness = 216.0f;
    float32 PitchDamping = 20.0f;
    float32 MaxSteerRadians = 0.68f;

    float32 NitroDurationSeconds = 2.0f;
    float32 NitroCooldownSeconds = 5.0f;
    float32 NitroAccelMps2 = 14.0f;
    float32 Gravity = 9.81f;
};

/// Returns the default sport coupe configuration (balanced AWD drift tune).
DriftVehicleConfig MakeSportCoupeConfig() noexcept;
/// Returns a gravel-ready rally sedan configuration (softer suspension, responsive AWD).
DriftVehicleConfig MakeRallySedanConfig() noexcept;
/// Returns a heavy offroad truck configuration (tall track, high torque low end, soft travel).
DriftVehicleConfig MakeOffroadTruckConfig() noexcept;

/// Normalized driver inputs sampled once per 120 Hz tick.
struct DriftVehicleInput
{
    float32 Steer = 0.0f;    ///< -1 left, +1 right.
    float32 Throttle = 0.0f; ///< Pedal travel in [0, 1].
    float32 Brake = 0.0f;    ///< Pedal travel in [0, 1].
    bool Handbrake = false;
    bool Nitro = false;
};

/// Per-wheel telemetry emitted every tick for surface deformation, VFX, and audio bridges.
struct WheelSurfaceContact
{
    WorldPosition WorldPos{};
    WorldPosition PrevWorldPos{};
    bool Grounded = true;
    float32 SlipRatio = 0.0f;
    float32 SlipAngle = 0.0f;
    float32 NormalLoad = 1.0f;
    SurfaceKind Kind = SurfaceKind::DryAsphalt;
    float32 SpeedMps = 0.0f;
    float32 PuddleDepth = 0.0f;
    float32 Compaction = 0.0f;
    float32 RutSlope = 0.0f;
    SurfaceKind CarryOverSurface = SurfaceKind::DryAsphalt;
    float32 CarryOverAmount = 0.0f;
    float32 SuspensionHeight = 0.0f;
    float32 SpinAngle = 0.0f;
    float32 SteerAngle = 0.0f;
};

/// Spring-damped drift chase camera state tracking velocity direction and chassis surge.
struct DriftChaseCameraState
{
    float32 CameraYaw = 0.0f;
    float32 CameraYawRate = 0.0f;
    float32 CameraSpeed = 0.0f;
    float32 CameraGrade = 0.0f;
    float32 CameraSurge = 0.0f;
    float32 CameraLean = 0.0f;

    float32 BehindDistance = 6.35f;
    float32 HeightOffset = 2.02f;
    float32 FovBoostDegrees = 0.0f;
    float32 LookOffset = 0.0f;
    float32 BankAngle = 0.0f;
    WorldPosition CameraPosition{};
    WorldPosition LookTarget{};
};

/// Exhaust afterfire flame envelope and nitro burst/cooldown timers on the simulation clock.
struct DriftAfterfireState
{
    float32 AgeSeconds = 0.0f;
    float32 Strength = 0.0f;
    float32 Intensity = 0.0f;
    bool Active = false;
    bool NitroActive = false;
    float32 NitroRemainingSeconds = 0.0f;
    float32 NitroCooldownRemainingSeconds = 0.0f;
};

/// Complete deterministic snapshot of a drift vehicle at a 120 Hz simulation tick.
/// Coordinate convention: right-handed +Y up; Yaw = 0 faces -Z; forward is (sin(Yaw), 0, -cos(Yaw)).
struct DriftVehicleState
{
    WorldPosition Position{};
    float32 Yaw = 0.0f;
    float32 Grade = 0.0f;
    float32 ForwardSpeed = 0.0f;
    float32 SidewaysSpeed = 0.0f;
    float32 YawRate = 0.0f;
    float32 Steering = 0.0f;
    float32 WheelAngle = 0.0f;
    float32 FrontSlip = 0.0f;
    float32 RearSlip = 0.0f;
    float32 BodySlipAngle = 0.0f;

    int32 Gear = 1; ///< 0 = reverse, 1..6 = forward gears.
    float32 Rpm = 935.0f;
    float32 ShiftTime = 0.0f;
    float32 Boost = 0.0f;
    float32 Gas = 0.0f;
    float32 Lift = 0.0f;
    float32 Lock = 0.0f;
    float32 Skid = 0.0f;
    float32 Transfer = 0.0f;
    float32 BrakeTime = 0.0f;
    bool Braking = false;
    float32 RearTorqueSplit = 0.625f;
    float32 FrontTorqueSplit = 0.375f;

    uint32 NitroTicks = 0u;
    uint32 CooldownTicks = 0u;
    bool NitroHeld = false;
    float32 Impact = 0.0f;
    float32 MudLeft = 0.0f;
    float32 MudRight = 0.0f;

    float32 WheelHeightFL = 0.0f;
    float32 WheelHeightFR = 0.0f;
    float32 WheelHeightRL = 0.0f;
    float32 WheelHeightRR = 0.0f;
    float32 Heave = 0.0f;
    float32 HeaveRate = 0.0f;
    float32 Roll = 0.0f;
    float32 RollRate = 0.0f;
    float32 Pitch = 0.0f;
    float32 SurgePitch = 0.0f;
    float32 SurgePitchRate = 0.0f;
    float32 Rake = 0.0f;
    float32 RakeRate = 0.0f;
    float32 Camber = 0.0f;
    float32 CamberRate = 0.0f;
    float32 VerticalLoad = 1.0f;
    float32 Articulation = 0.0f;
    float32 FrontSpin = 0.0f;
    float32 RearSpin = 0.0f;
    float32 FrontDiff = 0.0f;
    float32 RearDiff = 0.0f;

    float32 RumbleLow = 0.0f;
    float32 RumbleHigh = 0.0f;
    uint64 TickCount = 0u;

    DriftChaseCameraState ChaseCamera{};
    DriftAfterfireState Afterfire{};
    std::array<WheelSurfaceContact, kDriftWheelCount> Wheels{};
};

/// Standalone deterministic 120 Hz vehicle dynamics model with zero ECS or Editor dependencies.
class DriftVehicleModel
{
public:
    explicit DriftVehicleModel(const DriftVehicleConfig& config = MakeSportCoupeConfig());

    void Reset(const WorldPosition& position = {},
               float32 yawRadians = 0.0f,
               const ISurfaceHeightAndMaterialSampler* sampler = nullptr);

    /// Advances the simulation by exactly one fixed tick (1/120 s).
    void StepFixed(const DriftVehicleInput& input,
                   const ISurfaceHeightAndMaterialSampler* sampler = nullptr);

    /// Accumulates variable frame time and executes fixed 120 Hz ticks. Returns ticks executed.
    uint32 Advance(float64 deltaSeconds,
                   const DriftVehicleInput& input,
                   const ISurfaceHeightAndMaterialSampler* sampler = nullptr);

    /// Resolves a barrier scrape along `worldNormal`, preserving tangential momentum on glancing hits.
    void ApplyBarrierImpact(const Vector3& worldNormal, float32 penetrationMeters);

    const DriftVehicleConfig& GetConfig() const noexcept { return m_Config; }
    void SetConfig(const DriftVehicleConfig& config) noexcept { m_Config = config; }

    const DriftVehicleState& GetState() const noexcept { return m_State; }
    DriftVehicleState& GetMutableState() noexcept { return m_State; }
    void SetState(const DriftVehicleState& state) noexcept { m_State = state; }

    /// Computes chassis world orientation combining yaw, grade/pitch, rake, roll, and camber.
    Quaternion GetChassisRotation() const noexcept;

    /// Returns a deterministic 64-bit FNV-1a digest over the canonical simulation state.
    uint64 ComputeStateDigest() const noexcept;

    /// Blends two physical snapshots for display rates independent of the 120 Hz tick.
    static DriftVehicleState InterpolateState(const DriftVehicleState& previous,
                                              const DriftVehicleState& current,
                                              float32 alpha) noexcept;

private:
    DriftVehicleConfig m_Config{};
    DriftVehicleState m_State{};
    float64 m_AccumulatorSeconds = 0.0;
};

/// Full state checkpoint stored every `CheckpointInterval` ticks for bounded-cost replay seeks.
struct DriftReplayCheckpoint
{
    uint64 TickIndex = 0u;
    DriftVehicleState State{};
};

/// Deterministic input log with periodic checkpoints for exact seeking and replay verification.
struct DriftReplayLog
{
    static constexpr uint32 kDefaultCheckpointInterval = 8u;

    DriftVehicleConfig Config{};
    WorldPosition InitialPosition{};
    float32 InitialYaw = 0.0f;
    uint32 CheckpointInterval = kDefaultCheckpointInterval;
    uint64 FinalStateDigest = 0u;
    std::vector<DriftVehicleInput> Inputs;
    std::vector<DriftReplayCheckpoint> Checkpoints;

    void Begin(const DriftVehicleConfig& config,
               const WorldPosition& initialPosition,
               float32 initialYaw,
               uint32 checkpointInterval = kDefaultCheckpointInterval);
    void RecordTick(const DriftVehicleInput& input, const DriftVehicleState& stateAfterTick);
    void Finalize(const DriftVehicleState& finalState);

    /// Reconstructs interpolated state at `seconds` by stepping at most `CheckpointInterval - 1` ticks.
    bool SampleAtTime(float64 seconds,
                      const ISurfaceHeightAndMaterialSampler* sampler,
                      DriftVehicleState& outState,
                      DriftVehicleInput& outInput) const;
};

/// Result returned by VerifyDriftReplay.
struct DriftReplayVerificationResult
{
    bool Matches = false;
    uint64 VerifiedTicks = 0u;
    uint64 FirstMismatchTick = 0u;
    uint64 ExpectedDigest = 0u;
    uint64 ActualDigest = 0u;
};

/// Re-simulates `log` from its initial state and confirms bit-exact checkpoint and final digests.
DriftReplayVerificationResult VerifyDriftReplay(
    const DriftReplayLog& log,
    const ISurfaceHeightAndMaterialSampler* sampler = nullptr);

} // namespace GameEngine::Physics
