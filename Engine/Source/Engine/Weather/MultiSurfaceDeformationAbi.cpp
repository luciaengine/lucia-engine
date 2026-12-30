#include "Engine/Weather/MultiSurfaceDeformationAbi.h"

// Flat C-ABI wrapper around SurfaceDeformationField.
// Track/rut/dust/spray models adapted from diffusionstudio/fuji-drift
// (MIT License, Copyright (c) 2026 Diffusion Studio Inc.).
// See THIRD_PARTY_NOTICES.md.

#include "Engine/Weather/MultiSurfaceDeformationField.h"
#include "Ocean/WaterRippleSimulation.h"
#include "TerrainECS/GroundDeformationBuffer.h"

#include <algorithm>
#include <cstring>
#include <memory>
#include <vector>

struct GeSurfaceFieldHandle
{
    GameEngine::Engine::SurfaceDeformationField Field;

    explicit GeSurfaceFieldHandle(const GameEngine::Engine::SurfaceDeformationConfig& cfg)
        : Field(cfg)
    {
    }
};

namespace
{

using GameEngine::Engine::SurfaceDeformationConfig;
using GameEngine::Engine::SurfaceFxEvent;
using GameEngine::Engine::SurfaceSkidMarkSegment;
using GameEngine::Engine::SurfaceStateId;
using GameEngine::Engine::SurfaceWeatherInput;

SurfaceStateId ToState(int32_t raw)
{
    if (raw < 0 || raw >= static_cast<int32_t>(GE_SURFACE_STATE_COUNT))
        return SurfaceStateId::DryAsphalt;
    return static_cast<SurfaceStateId>(raw);
}

SurfaceDeformationConfig FromAbiConfig(const GeSurfaceConfig* cfg)
{
    SurfaceDeformationConfig out{};
    if (!cfg)
        return out;
    out.Resolution = cfg->resolution;
    out.WorldExtentMeters = cfg->worldExtentMeters;
    out.SnowResolution = cfg->snowResolution;
    out.SnowWorldSizeMeters = cfg->snowWorldSizeMeters;
    out.MaxSkidMarks = cfg->maxSkidMarks;
    out.MaxFxEvents = cfg->maxFxEvents;
    out.MaxCarryOverDeposits = cfg->maxCarryOverDeposits;
    out.DefaultCarryDecayMeters = cfg->defaultCarryDecayMeters;
    out.SkidMarkLifetimeSeconds = cfg->skidMarkLifetimeSeconds;
    out.CarryDepositLifetimeSeconds = cfg->carryDepositLifetimeSeconds;
    out.AutoExpandWetMask = cfg->autoExpandWetMask != 0u;
    return out;
}

SurfaceWeatherInput FromAbiWeather(const GeSurfaceWeatherInput& raw)
{
    SurfaceWeatherInput out{};
    out.BaseSurface = ToState(raw.baseSurface);
    out.HollowDepth01 = raw.hollowDepth01;
    out.Wetness01 = raw.wetness01;
    out.Rain01 = raw.rain01;
    out.Snow01 = raw.snow01;
    out.SnowDepthMeters = raw.snowDepthMeters;
    out.TemperatureCelsius = raw.temperatureCelsius;
    out.ShorelineMoisture01 = raw.shorelineMoisture01;
    out.TrampleWear01 = raw.trampleWear01;
    out.WaterDepthMeters = raw.waterDepthMeters;
    out.WindDirection = {raw.windDirX, raw.windDirZ};
    out.WindSpeedMps = raw.windSpeedMps;
    return out;
}

void WriteContactResult(const GameEngine::Engine::SurfaceContactResult& src, GeSurfaceContactResult* dst)
{
    if (!dst)
        return;
    dst->resolvedState = static_cast<int32_t>(src.ResolvedState);
    dst->groundStamped = src.GroundStamped ? 1u : 0u;
    dst->snowStamped = src.SnowStamped ? 1u : 0u;
    dst->rippleDisturbed = src.RippleDisturbed ? 1u : 0u;
    dst->grassStamped = src.GrassStamped ? 1u : 0u;
    dst->skidEmitted = src.SkidEmitted ? 1u : 0u;
    dst->carryOverDeposited = src.CarryOverDeposited ? 1u : 0u;
    dst->fxEmittedCount = src.FxEmittedCount;
    dst->appliedDepth = src.AppliedDepth;
    dst->rollingDrag = src.RollingDrag;
    dst->friction = src.Friction;
    dst->carrySourceState = static_cast<int32_t>(src.CarryOver.SourceState);
    dst->carryCoating01 = src.CarryOver.Coating01;
    dst->carryWetness01 = src.CarryOver.Wetness01;
}

void WriteSkidSegment(const SurfaceSkidMarkSegment& src, GeSurfaceSkidMarkSegment& dst)
{
    dst.startX = src.StartWorld.x;
    dst.startY = src.StartWorld.y;
    dst.startZ = src.StartWorld.z;
    dst.endX = src.EndWorld.x;
    dst.endY = src.EndWorld.y;
    dst.endZ = src.EndWorld.z;
    dst.normalX = src.Normal.x;
    dst.normalY = src.Normal.y;
    dst.normalZ = src.Normal.z;
    dst.lateralX = src.Lateral.x;
    dst.lateralY = src.Lateral.y;
    dst.lateralZ = src.Lateral.z;
    dst.colorR = src.Color.x;
    dst.colorG = src.Color.y;
    dst.colorB = src.Color.z;
    dst.ridgeR = src.RidgeTint.x;
    dst.ridgeG = src.RidgeTint.y;
    dst.ridgeB = src.RidgeTint.z;
    dst.halfWidth = src.HalfWidth;
    dst.opacity = src.Opacity;
    dst.initialOpacity = src.InitialOpacity;
    dst.heat01 = src.Heat01;
    dst.slip01 = src.Slip01;
    dst.wetness01 = src.Wetness01;
    dst.carryOver01 = src.CarryOver01;
    dst.ageSeconds = src.AgeSeconds;
    dst.lifetimeSeconds = src.LifetimeSeconds;
    dst.surface = static_cast<int32_t>(src.Surface);
    dst.carrySource = static_cast<int32_t>(src.CarrySource);
    dst.actorId = src.ActorId;
}

} // namespace

extern "C" {

uint32_t ge_surface_abi_version(void)
{
    return GE_SURFACE_ABI_VERSION;
}

GeSurfaceConfig ge_surface_default_config(void)
{
    SurfaceDeformationConfig def{};
    GeSurfaceConfig out{};
    out.resolution = def.Resolution;
    out.worldExtentMeters = def.WorldExtentMeters;
    out.snowResolution = def.SnowResolution;
    out.snowWorldSizeMeters = def.SnowWorldSizeMeters;
    out.maxSkidMarks = def.MaxSkidMarks;
    out.maxFxEvents = def.MaxFxEvents;
    out.maxCarryOverDeposits = def.MaxCarryOverDeposits;
    out.defaultCarryDecayMeters = def.DefaultCarryDecayMeters;
    out.skidMarkLifetimeSeconds = def.SkidMarkLifetimeSeconds;
    out.carryDepositLifetimeSeconds = def.CarryDepositLifetimeSeconds;
    out.autoExpandWetMask = def.AutoExpandWetMask ? 1u : 0u;
    return out;
}

GeSurfaceFieldHandle* ge_surface_create(const GeSurfaceConfig* config)
{
    return std::make_unique<GeSurfaceFieldHandle>(FromAbiConfig(config)).release();
}

void ge_surface_destroy(GeSurfaceFieldHandle* handle)
{
    std::unique_ptr<GeSurfaceFieldHandle> owned(handle);
}

void ge_surface_reset(GeSurfaceFieldHandle* handle, float focusX, float focusZ)
{
    if (!handle)
        return;
    handle->Field.Reset({focusX, focusZ});
}

void ge_surface_set_focus(GeSurfaceFieldHandle* handle, float focusX, float focusZ)
{
    if (!handle)
        return;
    handle->Field.SetFocus({focusX, focusZ});
}

void ge_surface_set_weather(GeSurfaceFieldHandle* handle, const GeSurfaceWeatherInput* weather)
{
    if (!handle || !weather)
        return;
    handle->Field.SetWeather(FromAbiWeather(*weather));
}

int32_t ge_surface_resolve_state(const GeSurfaceWeatherInput* weather)
{
    if (!weather)
        return static_cast<int32_t>(SurfaceStateId::DryAsphalt);
    return static_cast<int32_t>(GameEngine::Engine::ResolveSurfaceState(FromAbiWeather(*weather)));
}

int32_t ge_surface_stamp_wheel(GeSurfaceFieldHandle* handle,
                               const GeSurfaceWheelContact* contact,
                               GeSurfaceContactResult* outResult)
{
    if (!handle || !contact)
        return 0;
    GameEngine::Engine::SurfaceWheelContact c{};
    c.StartWorld = {contact->startX, contact->startY, contact->startZ};
    c.EndWorld = {contact->endX, contact->endY, contact->endZ};
    c.HalfWidth = contact->halfWidth;
    c.WheelRadius = contact->wheelRadius;
    c.LoadScale = contact->loadScale;
    c.Slip01 = contact->slip01;
    c.SpeedMps = contact->speedMps;
    c.ActorId = contact->actorId;
    c.HasWeatherOverride = contact->hasWeatherOverride != 0u;
    if (c.HasWeatherOverride)
        c.WeatherOverride = FromAbiWeather(contact->weatherOverride);
    const auto res = handle->Field.StampWheel(c);
    WriteContactResult(res, outResult);
    return 1;
}

int32_t ge_surface_stamp_footprint(GeSurfaceFieldHandle* handle,
                                   const GeSurfaceFootprintContact* contact,
                                   GeSurfaceContactResult* outResult)
{
    if (!handle || !contact)
        return 0;
    GameEngine::Engine::SurfaceFootprintContact c{};
    c.CenterWorld = {contact->centerX, contact->centerY, contact->centerZ};
    c.YawRadians = contact->yawRadians;
    c.HalfWidth = contact->halfWidth;
    c.HalfLength = contact->halfLength;
    c.LoadScale = contact->loadScale;
    c.SpeedMps = contact->speedMps;
    c.LeftFoot = contact->leftFoot != 0u;
    c.ActorId = contact->actorId;
    c.HasWeatherOverride = contact->hasWeatherOverride != 0u;
    if (c.HasWeatherOverride)
        c.WeatherOverride = FromAbiWeather(contact->weatherOverride);
    const auto res = handle->Field.StampFootprint(c);
    WriteContactResult(res, outResult);
    return 1;
}

int32_t ge_surface_stamp_sphere(GeSurfaceFieldHandle* handle,
                                const GeSurfaceSphereContact* contact,
                                GeSurfaceContactResult* outResult)
{
    if (!handle || !contact)
        return 0;
    GameEngine::Engine::SurfaceSphereContact c{};
    c.StartWorld = {contact->startX, contact->startY, contact->startZ};
    c.EndWorld = {contact->endX, contact->endY, contact->endZ};
    c.Radius = contact->radius;
    c.PenetrationDepth = contact->penetrationDepth;
    c.LoadScale = contact->loadScale;
    c.Slip01 = contact->slip01;
    c.SpeedMps = contact->speedMps;
    c.ActorId = contact->actorId;
    c.HasWeatherOverride = contact->hasWeatherOverride != 0u;
    if (c.HasWeatherOverride)
        c.WeatherOverride = FromAbiWeather(contact->weatherOverride);
    const auto res = handle->Field.StampSphere(c);
    WriteContactResult(res, outResult);
    return 1;
}

void ge_surface_step(GeSurfaceFieldHandle* handle, float deltaSeconds)
{
    if (!handle)
        return;
    handle->Field.Step(deltaSeconds);
}

int32_t ge_surface_query(const GeSurfaceFieldHandle* handle,
                         float worldX,
                         float worldZ,
                         GeSurfaceSample* outSample)
{
    if (!handle || !outSample)
        return 0;
    const auto s = handle->Field.SampleWorld(worldX, worldZ);
    outSample->state = static_cast<int32_t>(s.State);
    outSample->groundDepth = s.GroundDepth;
    outSample->groundRim = s.GroundRim;
    outSample->groundHeight = s.GroundHeight;
    outSample->groundCompaction = s.GroundCompaction;
    outSample->snowHeightDelta = s.SnowHeightDelta;
    outSample->snowCompaction = s.SnowCompaction;
    outSample->rippleHeight = s.RippleHeight;
    outSample->grassTrampleStrength = s.GrassTrampleStrength;
    outSample->grassWear01 = s.GrassWear01;
    outSample->carryOverCoating01 = s.CarryOverCoating01;
    outSample->carryOverWetness01 = s.CarryOverWetness01;
    outSample->carryOverSourceState = static_cast<int32_t>(s.CarryOverSourceState);
    outSample->normalX = s.Normal.x;
    outSample->normalY = s.Normal.y;
    outSample->normalZ = s.Normal.z;
    outSample->friction = s.Friction;
    outSample->rollingDrag = s.RollingDrag;
    return 1;
}

uint32_t ge_surface_drain_fx(GeSurfaceFieldHandle* handle,
                             GeSurfaceFxEvent* outEvents,
                             uint32_t maxEvents)
{
    if (!handle || !outEvents || maxEvents == 0u)
        return 0u;
    std::vector<SurfaceFxEvent> temp(maxEvents);
    const uint32_t count = handle->Field.DrainFxEvents(temp);
    for (uint32_t i = 0u; i < count; ++i)
    {
        const auto& src = temp[i];
        auto& dst = outEvents[i];
        dst.kind = static_cast<int32_t>(src.Kind);
        dst.surface = static_cast<int32_t>(src.Surface);
        dst.posX = src.Position.x;
        dst.posY = src.Position.y;
        dst.posZ = src.Position.z;
        dst.velX = src.Velocity.x;
        dst.velY = src.Velocity.y;
        dst.velZ = src.Velocity.z;
        dst.tintR = src.Tint.x;
        dst.tintG = src.Tint.y;
        dst.tintB = src.Tint.z;
        dst.emissionScale = src.EmissionScale;
        dst.radius = src.Radius;
        dst.intensity = src.Intensity;
        dst.wetness = src.Wetness;
        dst.slip = src.Slip;
    }
    return count;
}

uint32_t ge_surface_copy_skid_marks(const GeSurfaceFieldHandle* handle,
                                    GeSurfaceSkidMarkSegment* outMarks,
                                    uint32_t maxMarks)
{
    if (!handle || !outMarks || maxMarks == 0u)
        return 0u;
    std::vector<SurfaceSkidMarkSegment> temp(maxMarks);
    const uint32_t count = handle->Field.GetSkidMarks().CopyActiveSegments(temp);
    for (uint32_t i = 0u; i < count; ++i)
        WriteSkidSegment(temp[i], outMarks[i]);
    return count;
}

uint32_t ge_surface_drain_skid_marks(GeSurfaceFieldHandle* handle,
                                     GeSurfaceSkidMarkSegment* outMarks,
                                     uint32_t maxMarks)
{
    if (!handle || !outMarks || maxMarks == 0u)
        return 0u;
    std::vector<SurfaceSkidMarkSegment> temp(maxMarks);
    const uint32_t count = handle->Field.GetSkidMarksMutable().DrainNewSegments(temp);
    for (uint32_t i = 0u; i < count; ++i)
        WriteSkidSegment(temp[i], outMarks[i]);
    return count;
}

int32_t ge_surface_get_dust_tint(int32_t stateId, GeSurfaceRgb* outRgb, float* outEmission)
{
    if (stateId < 0 || stateId >= static_cast<int32_t>(GE_SURFACE_STATE_COUNT))
        return 0;
    const auto& dust = GameEngine::Engine::GetSurfaceDustTint(static_cast<SurfaceStateId>(stateId));
    if (outRgb)
    {
        outRgb->r = dust.Color.x;
        outRgb->g = dust.Color.y;
        outRgb->b = dust.Color.z;
    }
    if (outEmission)
        *outEmission = dust.EmissionScale;
    return 1;
}

int32_t ge_surface_get_skid_tint(int32_t stateId, GeSurfaceRgb* outRgb, GeSurfaceRgb* outRidgeRgb)
{
    if (stateId < 0 || stateId >= static_cast<int32_t>(GE_SURFACE_STATE_COUNT))
        return 0;
    const auto& skid = GameEngine::Engine::GetSurfaceSkidTint(static_cast<SurfaceStateId>(stateId));
    if (outRgb)
    {
        outRgb->r = skid.Color.x;
        outRgb->g = skid.Color.y;
        outRgb->b = skid.Color.z;
    }
    if (outRidgeRgb)
    {
        outRidgeRgb->r = skid.RidgeTint.x;
        outRidgeRgb->g = skid.RidgeTint.y;
        outRidgeRgb->b = skid.RidgeTint.z;
    }
    return 1;
}

int32_t ge_surface_get_snapshot(const GeSurfaceFieldHandle* handle, GeSurfaceSnapshot* outSnapshot)
{
    if (!handle || !outSnapshot)
        return 0;
    const auto snap = handle->Field.GetSnapshot();
    outSnapshot->revision = snap.Revision;
    outSnapshot->focusX = snap.FocusXZ.x;
    outSnapshot->focusZ = snap.FocusXZ.y;
    outSnapshot->groundResolution = snap.GroundResolution;
    outSnapshot->worldExtentMeters = snap.WorldExtentMeters;
    outSnapshot->snowResolution = snap.SnowResolution;
    outSnapshot->snowWorldSizeMeters = snap.SnowWorldSizeMeters;
    outSnapshot->ripplePeakAmplitude = snap.RipplePeakAmplitude;
    outSnapshot->activeSkidMarkCount = snap.ActiveSkidMarkCount;
    outSnapshot->activeCarryDepositCount = snap.ActiveCarryDepositCount;
    outSnapshot->pendingFxEventCount = snap.PendingFxEventCount;
    outSnapshot->defaultResolvedState = static_cast<int32_t>(snap.DefaultResolvedState);
    for (uint32_t i = 0u; i < GE_SURFACE_STATE_COUNT; ++i)
        outSnapshot->stateContactCounts[i] = snap.StateContactCounts[i];
    return 1;
}

uint32_t ge_surface_copy_ground_texels(const GeSurfaceFieldHandle* handle,
                                       GeSurfaceRgba* outRgba32f,
                                       uint32_t maxTexels)
{
    if (!handle || !outRgba32f || maxTexels == 0u)
        return 0u;
    const auto texels = handle->Field.GetGroundBuffer().GetTexels();
    const uint32_t count = static_cast<uint32_t>(std::min<size_t>(maxTexels, texels.size()));
    std::memcpy(outRgba32f, texels.data(), static_cast<size_t>(count) * sizeof(GeSurfaceRgba));
    return count;
}

uint32_t ge_surface_copy_ripple_rgba8(const GeSurfaceFieldHandle* handle,
                                      uint8_t* outRgba8,
                                      uint32_t maxBytes)
{
    if (!handle || !outRgba8 || maxBytes == 0u)
        return 0u;
    std::vector<uint8_t> baked;
    handle->Field.GetWaterRipples().BakeNormalHeightRGBA8(baked);
    const uint32_t count = static_cast<uint32_t>(std::min<size_t>(maxBytes, baked.size()));
    if (count > 0u)
        std::memcpy(outRgba8, baked.data(), count);
    return count;
}

} // extern "C"
