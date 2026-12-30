#pragma once

// Unified multi-surface deformation, weather-driven state transitions, tire/boot carry-over,
// skid/decal mark collection, and surface-matched FX emission.
// Track/rut/dust/spray models adapted from diffusionstudio/fuji-drift
// (src/{tracks,ruts,dust,spray}.ts, MIT License, Copyright (c) 2026 Diffusion Studio Inc.).
// Snow track delegation reuses SnowTrackField (adapted from dxu/wobble-fx, MIT License,
// Copyright (c) 2026 dxu). See THIRD_PARTY_NOTICES.md.

#include "Components/Weather/WeatherManager.h"
#include "Engine/Weather/SnowTrackField.h"
#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"
#include "Types/Types.h"

#include <array>
#include <functional>
#include <memory>
#include <span>
#include <vector>

namespace GameEngine::TerrainECS
{
class GroundDeformationBuffer;
class TrampledVegetationTrails;
} // namespace GameEngine::TerrainECS

namespace GameEngine::Ocean
{
class WaterRippleSimulation;
} // namespace GameEngine::Ocean

namespace GameEngine::Engine::Renderer
{
struct WeatherContactStampGPU;
} // namespace GameEngine::Engine::Renderer

namespace GameEngine::Engine
{

/// @brief Shared numeric ordering for all 11 deformable/interactive surface states.
enum class SurfaceStateId : uint8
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
};

inline constexpr uint32 kSurfaceStateCount = 11u;

/// @brief Returns a stable ASCII label for @p state.
const char* SurfaceStateName(SurfaceStateId state);

/// @brief Physical, deformation, carry-over, and FX parameters for a surface state.
struct SurfaceStateProfile
{
    float32 BaseFriction = 1.0f;
    float32 RollingDrag = 0.015f;
    float32 MaxSinkDepth = 0.0f;
    float32 RimScale = 0.0f;
    float32 RimWidth = 0.0f;
    float32 CompactionGain = 0.0f;
    float32 CompactionResistance = 0.75f;
    float32 TreadAmplitude = 0.0f;
    float32 TreadFrequency = 0.0f;
    float32 RecoveryRate = 0.0f;
    /// Rate at which steep rim/wall slopes collapse toward repose (dry sand ~33 degrees).
    float32 ReposeRate = 0.0f;
    float32 WaterFilm = 0.0f;
    /// Amount [0, 1] of coating picked up by tires/boots for carry-over onto dry surfaces.
    float32 CarryOverCoating = 0.0f;
    float32 DustFactor = 0.0f;
    float32 SprayFactor = 0.0f;
    float32 SkidFactor = 0.0f;
    /// Allows repeated wheel passes to deepen ruts additively up to max buffer depth.
    bool AdditiveDeepening = false;
};

/// @brief Returns the profile parameters for @p state.
const SurfaceStateProfile& GetSurfaceStateProfile(SurfaceStateId state);

/// @brief Surface-matched skid/track mark visual tint and slip threshold.
struct SurfaceSkidTint
{
    Mathematics::Vector3 Color{0.055f, 0.055f, 0.060f};
    Mathematics::Vector3 RidgeTint{0.090f, 0.090f, 0.095f};
    float32 BaseOpacity = 0.0f;
    float32 Roughness = 0.85f;
    float32 MinSlipThreshold = 0.0f;
};

/// @brief Returns the skid/track decal tint for @p state.
const SurfaceSkidTint& GetSurfaceSkidTint(SurfaceStateId state);

/// @brief Surface-matched dust/spray plume RGB tint and emission scale.
struct SurfaceDustTint
{
    Mathematics::Vector3 Color{0.55f, 0.50f, 0.44f};
    float32 EmissionScale = 0.0f;
};

/// @brief Returns the dust/spray tint and emission scale for @p state.
const SurfaceDustTint& GetSurfaceDustTint(SurfaceStateId state);

/// @brief FX event kinds emitted from surface contacts.
enum class SurfaceFxKind : uint8
{
    None = 0,
    DustPlume = 1,
    GravelSpray = 2,
    WaterSplash = 3,
    MudSplatter = 4,
    SnowRoosterTail = 5,
    SandPuff = 6,
    RubberSkid = 7,
    IceScrape = 8,
    GrassBits = 9,
};

/// @brief Emitted particle/VFX event tinted and scaled to the sampled surface state.
struct SurfaceFxEvent
{
    SurfaceFxKind Kind = SurfaceFxKind::None;
    SurfaceStateId Surface = SurfaceStateId::DryAsphalt;
    Mathematics::Vector3 Position{};
    Mathematics::Vector3 Velocity{};
    Mathematics::Vector3 Tint{1.0f, 1.0f, 1.0f};
    float32 EmissionScale = 1.0f;
    float32 Radius = 0.2f;
    float32 Intensity = 0.0f;
    float32 Wetness = 0.0f;
    float32 Slip = 0.0f;
};

/// @brief Weather and local terrain inputs used to resolve the active surface state.
struct SurfaceWeatherInput
{
    SurfaceStateId BaseSurface = SurfaceStateId::DryDirtGravel;
    float32 HollowDepth01 = 0.0f;
    float32 Wetness01 = 0.0f;
    float32 Rain01 = 0.0f;
    float32 Snow01 = 0.0f;
    float32 SnowDepthMeters = 0.0f;
    float32 TemperatureCelsius = 15.0f;
    float32 ShorelineMoisture01 = 0.0f;
    float32 TrampleWear01 = 0.0f;
    float32 WaterDepthMeters = 0.0f;
    Mathematics::Vector2 WindDirection{0.93f, 0.37f};
    float32 WindSpeedMps = 1.0f;
};

/// @brief Infers an ambient air temperature in Celsius from WeatherManager season and condition.
float32 InferTemperatureCelsius(const Components::WeatherManager& weather);

/// @brief Builds a SurfaceWeatherInput from a WeatherManager snapshot.
SurfaceWeatherInput MakeSurfaceWeatherInput(const Components::WeatherManager& weather,
                                            SurfaceStateId baseSurface = SurfaceStateId::DryDirtGravel,
                                            float32 snowDepthMeters = 0.0f);

/// @brief Builds a SurfaceWeatherInput from a WeatherManager snapshot with explicit temperature.
SurfaceWeatherInput MakeSurfaceWeatherInput(const Components::WeatherManager& weather,
                                            float32 temperatureCelsius,
                                            SurfaceStateId baseSurface = SurfaceStateId::DryDirtGravel,
                                            float32 snowDepthMeters = 0.0f);

/// @brief Resolves the active surface state from base material, terrain hollow/wear/water, and weather.
SurfaceStateId ResolveSurfaceState(const SurfaceWeatherInput& input);

/// @brief Tire or boot coating carried from a wet/loose surface onto dry ground.
struct SurfaceCarryOver
{
    SurfaceStateId SourceState = SurfaceStateId::DryAsphalt;
    float32 Coating01 = 0.0f;
    float32 Wetness01 = 0.0f;
    float32 DecayDistanceMeters = 18.0f;
};

/// @brief Surface-hugging skid/track mark segment recorded in a fixed-capacity ring pool.
struct SurfaceSkidMarkSegment
{
    Mathematics::Vector3 StartWorld{};
    Mathematics::Vector3 EndWorld{};
    Mathematics::Vector3 Normal{0.0f, 1.0f, 0.0f};
    Mathematics::Vector3 Lateral{1.0f, 0.0f, 0.0f};
    Mathematics::Vector3 Color{0.055f, 0.055f, 0.060f};
    Mathematics::Vector3 RidgeTint{0.090f, 0.090f, 0.095f};
    float32 HalfWidth = 0.14f;
    float32 Opacity = 0.0f;
    float32 InitialOpacity = 0.0f;
    float32 Heat01 = 0.0f;
    float32 Slip01 = 0.0f;
    float32 Wetness01 = 0.0f;
    float32 CarryOver01 = 0.0f;
    float32 AgeSeconds = 0.0f;
    float32 LifetimeSeconds = 30.0f;
    SurfaceStateId Surface = SurfaceStateId::DryAsphalt;
    SurfaceStateId CarrySource = SurfaceStateId::DryAsphalt;
    uint64 ActorId = 0u;
};

/// @brief Ring-buffer collector for surface skid marks and carry-over streaks with time/rain/snow decay.
///        Not thread-safe; synchronize external access across threads.
class SurfaceSkidMarkPool
{
public:
    explicit SurfaceSkidMarkPool(uint32 capacity = 1024u);

    void Clear();
    void Emit(const SurfaceSkidMarkSegment& segment);
    /// @brief Advances age fade, rain washing, and snowfall burial across active marks.
    void Step(float32 deltaSeconds, float32 rain01, float32 snow01, float32 snowDepthMeters);

    uint32 GetCapacity() const { return m_Capacity; }
    uint32 GetActiveCount() const;
    uint64 GetTotalEmittedCount() const { return m_TotalEmitted; }

    /// @brief Copies active (Opacity > 0.001) marks ordered oldest-to-newest.
    uint32 CopyActiveSegments(std::vector<SurfaceSkidMarkSegment>& outSegments) const;
    uint32 CopyActiveSegments(std::span<SurfaceSkidMarkSegment> outSegments) const;

    /// @brief Drains newly emitted marks since the last DrainNewSegments call.
    uint32 DrainNewSegments(std::vector<SurfaceSkidMarkSegment>& outSegments);
    uint32 DrainNewSegments(std::span<SurfaceSkidMarkSegment> outSegments);

    const std::vector<SurfaceSkidMarkSegment>& GetRawSlots() const { return m_Slots; }

private:
    uint32 m_Capacity = 1024u;
    uint32 m_WriteIndex = 0u;
    uint32 m_Count = 0u;
    uint64 m_TotalEmitted = 0u;
    uint64 m_ReadCursor = 0u;
    std::vector<SurfaceSkidMarkSegment> m_Slots;
};

/// @brief Configuration for SurfaceDeformationField.
struct SurfaceDeformationConfig
{
    uint32 Resolution = 128u;
    float32 WorldExtentMeters = 32.0f;
    uint32 SnowResolution = 128u;
    float32 SnowWorldSizeMeters = 12.0f;
    uint32 MaxSkidMarks = 1024u;
    uint32 MaxFxEvents = 1024u;
    uint32 MaxCarryOverDeposits = 512u;
    float32 DefaultCarryDecayMeters = 18.0f;
    float32 SkidMarkLifetimeSeconds = 45.0f;
    float32 CarryDepositLifetimeSeconds = 60.0f;
    /// Enables automatic surface wet-cell expansion when puddles/shallow water are stamped.
    bool AutoExpandWetMask = true;
};

/// @brief Swept tire/wheel contact descriptor.
struct SurfaceWheelContact
{
    Mathematics::Vector3 StartWorld{};
    Mathematics::Vector3 EndWorld{};
    float32 HalfWidth = 0.14f;
    float32 WheelRadius = 0.35f;
    float32 LoadScale = 1.0f;
    float32 Slip01 = 0.0f;
    float32 SpeedMps = 0.0f;
    uint64 ActorId = 0u;
    bool HasWeatherOverride = false;
    SurfaceWeatherInput WeatherOverride{};
};

/// @brief Oriented footprint contact descriptor (boot/foot).
struct SurfaceFootprintContact
{
    Mathematics::Vector3 CenterWorld{};
    float32 YawRadians = 0.0f;
    float32 HalfWidth = 0.11f;
    float32 HalfLength = 0.18f;
    float32 LoadScale = 1.0f;
    float32 SpeedMps = 0.0f;
    bool LeftFoot = false;
    uint64 ActorId = 0u;
    bool HasWeatherOverride = false;
    SurfaceWeatherInput WeatherOverride{};
};

/// @brief Swept sphere contact descriptor (dynamic props/boulders/wheels).
struct SurfaceSphereContact
{
    Mathematics::Vector3 StartWorld{};
    Mathematics::Vector3 EndWorld{};
    float32 Radius = 0.4f;
    float32 PenetrationDepth = 0.18f;
    float32 LoadScale = 1.0f;
    float32 Slip01 = 0.0f;
    float32 SpeedMps = 0.0f;
    uint64 ActorId = 0u;
    bool HasWeatherOverride = false;
    SurfaceWeatherInput WeatherOverride{};
};

/// @brief Summary returned by each contact stamp operation.
struct SurfaceContactResult
{
    SurfaceStateId ResolvedState = SurfaceStateId::DryAsphalt;
    bool GroundStamped = false;
    bool SnowStamped = false;
    bool RippleDisturbed = false;
    bool GrassStamped = false;
    bool SkidEmitted = false;
    bool CarryOverDeposited = false;
    uint32 FxEmittedCount = 0u;
    float32 AppliedDepth = 0.0f;
    float32 RollingDrag = 0.0f;
    float32 Friction = 1.0f;
    SurfaceCarryOver CarryOver{};
};

/// @brief Combined query result across ground deformation, snow, ripples, vegetation, and carry-over.
struct SurfaceSampleResult
{
    SurfaceStateId State = SurfaceStateId::DryAsphalt;
    float32 GroundDepth = 0.0f;
    float32 GroundRim = 0.0f;
    float32 GroundHeight = 0.0f;
    float32 GroundCompaction = 0.0f;
    float32 SnowHeightDelta = 0.0f;
    float32 SnowCompaction = 0.0f;
    float32 RippleHeight = 0.0f;
    float32 GrassTrampleStrength = 0.0f;
    float32 GrassWear01 = 0.0f;
    float32 CarryOverCoating01 = 0.0f;
    float32 CarryOverWetness01 = 0.0f;
    SurfaceStateId CarryOverSourceState = SurfaceStateId::DryAsphalt;
    Mathematics::Vector3 Normal{0.0f, 1.0f, 0.0f};
    float32 Friction = 1.0f;
    float32 RollingDrag = 0.0f;
};

/// @brief POD telemetry snapshot for native inspection and C-ABI/WASM interop.
struct SurfaceDeformationSnapshot
{
    uint64 Revision = 0u;
    Mathematics::Vector2 FocusXZ{};
    uint32 GroundResolution = 0u;
    float32 WorldExtentMeters = 0.0f;
    uint32 SnowResolution = 0u;
    float32 SnowWorldSizeMeters = 0.0f;
    float32 RipplePeakAmplitude = 0.0f;
    uint32 ActiveSkidMarkCount = 0u;
    uint32 ActiveCarryDepositCount = 0u;
    uint32 PendingFxEventCount = 0u;
    SurfaceStateId DefaultResolvedState = SurfaceStateId::DryDirtGravel;
    std::array<uint32, kSurfaceStateCount> StateContactCounts{};
};

/// @brief Optional callback returning base terrain metadata at a world XZ coordinate.
using SurfaceBaseResolverFn = std::function<SurfaceWeatherInput(const Mathematics::Vector2& worldXZ,
                                                                const SurfaceWeatherInput& globalWeather)>;

/// @brief Unified coordinator routing vehicle, character, and prop contacts across Lucia's
///        ground deformation, snow track, water ripple, vegetation trail, carry-over, skid-mark,
///        and surface-matched FX systems. Not thread-safe; synchronize external access across threads.
class SurfaceDeformationField
{
public:
    explicit SurfaceDeformationField(const SurfaceDeformationConfig& config = {});
    ~SurfaceDeformationField();

    SurfaceDeformationField(const SurfaceDeformationField&) = delete;
    SurfaceDeformationField& operator=(const SurfaceDeformationField&) = delete;
    SurfaceDeformationField(SurfaceDeformationField&&) noexcept;
    SurfaceDeformationField& operator=(SurfaceDeformationField&&) noexcept;

    void Reset(const Mathematics::Vector2& focusXZ);
    void SetFocus(const Mathematics::Vector2& focusXZ);
    void SetWeather(const SurfaceWeatherInput& weather);
    void SetWeather(const Components::WeatherManager& weather,
                    SurfaceStateId baseSurface = SurfaceStateId::DryDirtGravel,
                    float32 snowDepthMeters = 0.0f);
    void SetBaseResolver(SurfaceBaseResolverFn resolver);
    /// @brief Overrides the snow field target (for example SnowFieldFeature's live world track field).
    void SetExternalSnowTrackField(SnowTrackField* externalField);

    SurfaceContactResult StampWheel(const SurfaceWheelContact& contact, SurfaceCarryOver* carryOver = nullptr);
    SurfaceContactResult StampFootprint(const SurfaceFootprintContact& contact,
                                        SurfaceCarryOver* carryOver = nullptr);
    SurfaceContactResult StampSphere(const SurfaceSphereContact& contact, SurfaceCarryOver* carryOver = nullptr);

    /// @brief Advances ground recovery, dry-sand repose collapse, snow slump/refill, water ripples,
    ///        vegetation recovery, carry-over decay, and skid-mark aging/wash/burial.
    void Step(float32 deltaSeconds);

    SurfaceSampleResult SampleWorld(float32 worldX, float32 worldZ) const;
    SurfaceCarryOver QueryCarryOverAt(float32 worldX, float32 worldZ) const;
    SurfaceCarryOver GetActorCarryOver(uint64 actorId) const;
    void ClearActorCarryOver(uint64 actorId);

    uint32 DrainFxEvents(std::vector<SurfaceFxEvent>& outEvents);
    uint32 DrainFxEvents(std::span<SurfaceFxEvent> outEvents);
    uint32 DrainWeatherContactStamps(std::vector<Renderer::WeatherContactStampGPU>& outStamps);

    SurfaceSkidMarkPool& GetSkidMarksMutable();
    const SurfaceSkidMarkPool& GetSkidMarks() const;

    TerrainECS::GroundDeformationBuffer& GetGroundBufferMutable();
    const TerrainECS::GroundDeformationBuffer& GetGroundBuffer() const;

    TerrainECS::TrampledVegetationTrails& GetVegetationTrailsMutable();
    const TerrainECS::TrampledVegetationTrails& GetVegetationTrails() const;

    Ocean::WaterRippleSimulation& GetWaterRipplesMutable();
    const Ocean::WaterRippleSimulation& GetWaterRipples() const;

    SnowTrackField& GetSnowTrackFieldMutable();
    const SnowTrackField& GetSnowTrackField() const;

    const SurfaceDeformationConfig& GetConfig() const { return m_Config; }
    const SurfaceWeatherInput& GetWeather() const { return m_Weather; }
    SurfaceDeformationSnapshot GetSnapshot() const;

private:
    struct Impl;
    SurfaceDeformationConfig m_Config{};
    SurfaceWeatherInput m_Weather{};
    std::unique_ptr<Impl> m_Impl;
};

} // namespace GameEngine::Engine
