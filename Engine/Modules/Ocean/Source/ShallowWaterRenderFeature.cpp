#include "Ocean/ShallowWaterRenderFeature.h"
#include "Ocean/RainImpact.h"
#include "Ocean/WaterRippleFeature.h"
#include "Engine/Rendering/RainWaterGrid.h"

#include "Engine/Rendering/HeightFogParamsUBO.h"
#include "Engine/Rendering/Pipeline/PipelineResourceNames.h"
#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"
#include "Engine/Rendering/Pipeline/ViewExposureHistory.h"
#include "Engine/Rendering/RenderOrigin.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/SkyBackdrop.h"
#include "Engine/Rendering/SkyRenderFeature.h"
#include "Engine/Rendering/TextureService.h"
#include "Logger/Logger.h"
#include "Mathematics/MatrixOps.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Pipeline/PipelineDescTranslator.h"
#include "Rendering/Materials/Shader/ShaderLayoutShape.h"
#include "Rendering/Passes/MsaaColorResolvePass.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <string>

namespace GameEngine::Ocean
{
namespace
{
constexpr uint32_t kShadowPrefixBytes = 288u; // mat4[4] + vec4 + vec4
constexpr float kMultiElevationToleranceMeters = 0.35f;
constexpr float kGoldenAngleRad = 2.39996323f;

uint64_t ComputeConfigDigest(const ShallowWaterSnapshot& snap)
{
    uint64_t h = Hashing::kFnv1a64OffsetBasis;
    const uint8_t shape = static_cast<uint8_t>(snap.Settings.Shape);
    h = Hashing::Fnv1a64Value(h, shape);
    h = Hashing::Fnv1a64Value(h, snap.ScaledHalfExtents);
    h = Hashing::Fnv1a64Value(h, snap.Settings.GridResolution);
    h = Hashing::Fnv1a64Value(h, snap.Settings.WaveSpeed);
    h = Hashing::Fnv1a64Value(h, snap.Settings.SwellAmplitude);
    h = Hashing::Fnv1a64Value(h, snap.Settings.FoamDecay);
    return h;
}

ShallowWaterSimDesc MakeSimDesc(const ShallowWaterSnapshot& snap)
{
    ShallowWaterSimDesc d{};
    d.Shape = snap.Settings.Shape;
    d.HalfExtents = {std::max(0.5f, snap.ScaledHalfExtents.x), std::max(0.5f, snap.ScaledHalfExtents.y)};
    d.Resolution = std::clamp(snap.Settings.GridResolution, kShallowWaterMinResolution, kShallowWaterMaxResolution);
    d.WaveSpeed = snap.Settings.WaveSpeed;
    d.SwellAmplitude = snap.Settings.SwellAmplitude;
    d.FoamDecay = snap.Settings.FoamDecay;
    return d;
}

void WorldToLocalXZ(const ShallowWaterSnapshot& snap, float wx, float wz, float& outLx, float& outLz)
{
    const float dx = wx - snap.Center.x;
    const float dz = wz - snap.Center.z;
    const float c = std::cos(snap.YawRadians);
    const float s = std::sin(snap.YawRadians);
    outLx = c * dx + s * dz;
    outLz = -s * dx + c * dz;
}

void WorldVecToLocalXZ(const ShallowWaterSnapshot& snap, float vx, float vz, float& outLx, float& outLz)
{
    const float c = std::cos(snap.YawRadians);
    const float s = std::sin(snap.YawRadians);
    outLx = c * vx + s * vz;
    outLz = -s * vx + c * vz;
}

void LocalSlopeToWorldSlope(const ShallowWaterSnapshot& snap, float lx, float lz, float& outWx, float& outWz)
{
    const float c = std::cos(snap.YawRadians);
    const float s = std::sin(snap.YawRadians);
    outWx = c * lx - s * lz;
    outWz = s * lx + c * lz;
}

bool InsideFootprint(const ShallowWaterSnapshot& snap, float wx, float wz, float& outLx, float& outLz)
{
    WorldToLocalXZ(snap, wx, wz, outLx, outLz);
    const float hx = std::max(0.5f, snap.ScaledHalfExtents.x);
    const float hz = std::max(0.5f, snap.ScaledHalfExtents.y);
    const float nx = outLx / hx;
    const float nz = outLz / hz;
    if (snap.Settings.Shape == Components::ShallowWaterShape::Rectangle)
        return std::abs(nx) <= 1.0f && std::abs(nz) <= 1.0f;
    return (nx * nx + nz * nz) <= 1.0f;
}

float DistanceSqToBounds(const ShallowWaterSnapshot& snap, float camX, float camY, float camZ)
{
    float lx = 0.0f, lz = 0.0f;
    WorldToLocalXZ(snap, camX, camZ, lx, lz);
    const float cx = std::max(0.0f, std::abs(lx) - std::max(0.5f, snap.ScaledHalfExtents.x));
    const float cz = std::max(0.0f, std::abs(lz) - std::max(0.5f, snap.ScaledHalfExtents.y));
    const float dy = camY - snap.Center.y;
    return cx * cx + cz * cz + dy * dy;
}

void FillParamsGPU(const ShallowWaterSnapshot& snap,
                   const ShallowWaterLightingState& lighting,
                   float simTime,
                   bool planarAvailable,
                   const Mathematics::Matrix4x4& mirrorViewProjRel,
                   bool hasSunShadows,
                   bool hasHeightFog,
                   float skyBackdropMode,
                   bool hasPrimaryBody,
                   const Mathematics::Vector3& primaryBodyWorldPos,
                   float primaryBodyRadius,
                   ShallowWaterParamsGPU& out)
{
    const auto& s = snap.Settings;
    const float cosYaw = std::cos(snap.YawRadians);
    const float sinYaw = std::sin(snap.YawRadians);
    const uint32_t res = std::clamp(s.GridResolution, kShallowWaterMinResolution, kShallowWaterMaxResolution);
    const float divs = static_cast<float>(res - 1u);

    out.Winter = {};
    out.MirrorViewProjRel = mirrorViewProjRel;
    out.CenterYaw = {snap.Center.x, snap.Center.y, snap.Center.z, cosYaw};
    out.ExtentsSin = {std::max(0.5f, snap.ScaledHalfExtents.x),
                      std::max(0.5f, snap.ScaledHalfExtents.y),
                      sinYaw,
                      std::clamp(s.EdgeFeather, 0.0f, 0.5f)};
    out.GridShapeTime = {divs,
                         s.Shape == Components::ShallowWaterShape::Rectangle ? 1.0f : 0.0f,
                         simTime,
                         std::clamp(s.SwellAmplitude, 0.0f, 3.0f)};
    out.Layers0 = {std::clamp(s.Transparency, 0.0f, 1.0f),
                   std::clamp(s.Absorption, 0.0f, 1.0f),
                   std::clamp(s.Reflections, 0.0f, 1.0f),
                   std::clamp(s.Fresnel, 0.0f, 1.0f)};
    out.Layers1 = {std::clamp(s.Waves, 0.0f, 1.0f),
                   std::clamp(s.Refraction, 0.0f, 1.0f),
                   std::clamp(s.Caustics, 0.0f, 1.0f),
                   std::clamp(s.FineRipples, 0.0f, 1.0f)};
    out.Layers2 = {std::clamp(s.Sunlight, 0.0f, 1.0f),
                   std::clamp(s.Foam, 0.0f, 1.0f),
                   std::clamp(s.Spray, 0.0f, 1.0f),
                   planarAvailable ? 1.0f : 0.0f};
    out.AbsorptionPad = {std::max(0.0f, s.AbsorptionCoefficients.r),
                         std::max(0.0f, s.AbsorptionCoefficients.g),
                         std::max(0.0f, s.AbsorptionCoefficients.b),
                         hasSunShadows ? 1.0f : 0.0f};
    out.HazeDarkPad = {std::max(0.0f, s.HazeDark.r),
                       std::max(0.0f, s.HazeDark.g),
                       std::max(0.0f, s.HazeDark.b),
                       hasHeightFog ? 1.0f : 0.0f};
    out.HazeLightPad = {std::max(0.0f, s.HazeLight.r),
                        std::max(0.0f, s.HazeLight.g),
                        std::max(0.0f, s.HazeLight.b),
                        hasPrimaryBody ? 1.0f : 0.0f};
    out.OpeningBluePad = {std::max(0.0f, s.OpeningBlue.r),
                          std::max(0.0f, s.OpeningBlue.g),
                          std::max(0.0f, s.OpeningBlue.b),
                          skyBackdropMode};
    out.BodyPosRadius = {primaryBodyWorldPos.x, primaryBodyWorldPos.y, primaryBodyWorldPos.z,
                         std::max(0.02f, primaryBodyRadius)};

    const float sunLen = std::max(1.0e-5f, lighting.SunDirToLight.Length());
    out.SunDir = {lighting.SunDirToLight.x / sunLen,
                  lighting.SunDirToLight.y / sunLen,
                  lighting.SunDirToLight.z / sunLen,
                  1.0f};
    out.SunColor = {std::max(0.0f, lighting.SunColor.x),
                    std::max(0.0f, lighting.SunColor.y),
                    std::max(0.0f, lighting.SunColor.z),
                    1.0f};
    out.SkyHorizon = {std::max(0.0f, lighting.SkyHorizon.x),
                      std::max(0.0f, lighting.SkyHorizon.y),
                      std::max(0.0f, lighting.SkyHorizon.z),
                      1.0f};
    out.SkyZenith = {std::max(0.0f, lighting.SkyZenith.x),
                     std::max(0.0f, lighting.SkyZenith.y),
                     std::max(0.0f, lighting.SkyZenith.z),
                     1.0f};
    for (uint32_t i = 0u; i < kShallowWaterSwellCount; ++i)
        out.Swells[i] = kShallowWaterSwells[i];
}

} // namespace

void ShallowWaterRenderFeature::SyncShallowWaters(Engine::Renderer::RenderServices& services,
                                                  uint64_t worldId,
                                                  std::span<const ShallowWaterSnapshot> bodies,
                                                  std::span<const ShallowWaterInteractor> interactors,
                                                  const ShallowWaterLightingState& lighting,
                                                  float deltaSeconds, JobSystem::WorkStealingThreadPool* pool,
                                                  const RainFrame* rain)
{
    std::lock_guard lock(m_Mutex);
    m_Services = &services;
    if (bodies.empty())
    {
        m_Bodies.EraseIf([worldId](const BodyKey& key, const BodyState&) { return key.WorldId == worldId; });
        m_Worlds.Erase(worldId);
        return;
    }

    m_Worlds.GetOrInsert(worldId).Lighting = lighting;
    std::vector<uint64_t> activeIds;
    activeIds.reserve(bodies.size());

    const float clampedDt = std::min(std::max(deltaSeconds, 0.0f), ShallowWaterSimulation::kMaxFrameDelta);

    for (const auto& snap : bodies)
    {
        activeIds.push_back(snap.EntityBits);
        BodyKey key{worldId, snap.EntityBits};
        auto& state = m_Bodies.GetOrInsert(key);
        const uint64_t digest = ComputeConfigDigest(snap);
        state.Snapshot = snap;
        if (!state.Sim.IsConfigured() || state.ConfigDigest != digest)
        {
            state.Sim.Configure(MakeSimDesc(snap));
            state.Spray.Clear();
            state.ConfigDigest = digest;
            state.PackedRevision = 0u;
            state.UploadedRevision = 0u;
            state.TextureName = "ShallowWater.WaveField." + std::to_string(worldId) + "." + std::to_string(snap.EntityBits);
            state.Accumulator = 0.0f;
            state.AmbientSplashTimer = 0.0f;
        }

        // The last rendered surface supplies the phase to the following simulation tick.
        // Clear stored impulses at freeze-up so they cannot erupt on thaw.
        if (state.IceFraction >= 1.0f && !state.PendingRgba16f.empty())
            continue;

        if (rain && state.IceFraction < 1.0f && snap.Settings.Waves > 0)
        {
            const auto* pools = services.GetFeature<WaterRippleFeature>();
            for (const auto& drop : rain->Drops)
            {
                float x, z;
                if (!InsideFootprint(snap, drop.Position.x, drop.Position.y, x, z) ||
                    !drop.Exposed(rain->World, snap.Center.y))
                    continue;
                float size = drop.Diameter, strength = 1.0f - state.IceFraction;
                if (pools)
                    pools->ResolveRainResponse(worldId, drop.Position.x, snap.Center.y, drop.Position.y,
                                               drop.Selection, size, strength);
                state.Sim.DisplaceDrop(x, z, size, strength);
            }
        }

        // Track closest interacting body for meniscus, contact shadow, and reflection echo.
        state.HasPrimaryBody = false;
        float bestDistSq = std::numeric_limits<float>::max();
        Mathematics::Vector3 primaryLocalPos{0.0f, 0.0f, 0.0f};
        float primaryRadius = snap.Settings.BodyRadius;

        const float band = std::max(0.1f, snap.Settings.InteractionHeightBand);
        struct LocalInteraction
        {
            float Lx = 0.0f;
            float Lz = 0.0f;
            float Ly = 0.0f;
            float Vx = 0.0f;
            float Vz = 0.0f;
            float Vy = 0.0f;
            float Radius = 0.245f;
            bool Entered = false;
        };
        std::vector<LocalInteraction> localHits;
        for (const auto& inter : interactors)
        {
            float lx = 0.0f, lz = 0.0f;
            if (!InsideFootprint(snap, inter.WorldPos.x, inter.WorldPos.z, lx, lz))
                continue;
            const float dy = inter.WorldPos.y - snap.Center.y;
            if (std::abs(dy) > band + inter.Radius)
                continue;

            float lvX = 0.0f, lvZ = 0.0f;
            WorldVecToLocalXZ(snap, inter.Velocity.x, inter.Velocity.z, lvX, lvZ);
            LocalInteraction li{lx, lz, dy, lvX, lvZ, inter.Velocity.y, inter.Radius, inter.EnteredThisFrame};
            localHits.push_back(li);

            const float distSq = lx * lx + lz * lz + dy * dy;
            if (distSq < bestDistSq)
            {
                bestDistSq = distSq;
                state.HasPrimaryBody = true;
                state.PrimaryBodyWorldPos = inter.WorldPos;
                state.PrimaryBodyRadius = inter.Radius;
                primaryLocalPos = {lx, dy, lz};
                primaryRadius = inter.Radius;
            }
        }

        // Apply one-shot entry impacts immediately so fast drops always splash.
        for (const auto& li : localHits)
        {
            if (li.Entered)
            {
                const float speed = std::min(1.25f, std::max(0.35f, std::abs(li.Vy) * 0.35f + std::hypot(li.Vx, li.Vz) * 0.2f));
                const float phase = static_cast<float>(++state.SplashNumber) * kGoldenAngleRad;
                const auto hit = state.Sim.Impact(li.Lx, li.Lz, speed, li.Radius, phase);
                state.Spray.OnImpact(hit);
            }
        }

        if (snap.Settings.AmbientSplashInterval > 0.05f && clampedDt > 0.0f)
        {
            state.AmbientSplashTimer += clampedDt;
            if (state.AmbientSplashTimer >= snap.Settings.AmbientSplashInterval)
            {
                state.AmbientSplashTimer = std::fmod(state.AmbientSplashTimer, snap.Settings.AmbientSplashInterval);
                const float phase = static_cast<float>(++state.SplashNumber) * kGoldenAngleRad;
                const float hx = snap.ScaledHalfExtents.x * 0.42f;
                const float hz = snap.ScaledHalfExtents.y * 0.42f;
                const float sx = std::cos(phase * 1.37f) * hx;
                const float sz = std::sin(phase * 2.11f) * hz;
                const auto hit = state.Sim.Impact(sx, sz, 0.96f, 0.0f, phase);
                state.Spray.OnImpact(hit);
            }
        }

        // Advance synchronized 60 Hz simulation ticks (cap at 2/frame to prevent slow-frame death spirals).
        state.Accumulator += clampedDt;
        constexpr float kTick = ShallowWaterSimulation::kTickSeconds;
        constexpr uint32_t kMaxTicksPerFrame = 2u;
        uint32_t ticks = 0u;
        while (state.Accumulator >= kTick && ticks < kMaxTicksPerFrame)
        {
            for (const auto& li : localHits)
            {
                const float hLocal = state.Sim.SampleWaveHeightOnlyLocal(li.Lx, li.Lz);
                const float underSq = li.Radius * li.Radius - (li.Ly - hLocal) * (li.Ly - hLocal);
                if (underSq <= 0.0f)
                    continue;
                const float contactR = std::sqrt(underSq);
                state.Sim.MoveBody(li.Lx, li.Lz, contactR, li.Vx, li.Vz, li.Vy, li.Entered);
                if (contactR > 0.06f)
                    state.Spray.Trail(li.Lx, li.Lz, contactR, li.Vx, li.Vz, li.Vy, state.Sim.Time());
            }
            state.Sim.StepTick(kTick, pool);
            state.Spray.Step(kTick, state.Sim, primaryLocalPos, primaryRadius, state.HasPrimaryBody);
            state.Accumulator -= kTick;
            ++ticks;
        }
        if (state.Accumulator > kTick)
            state.Accumulator = kTick;

        if (state.PackedRevision != state.Sim.Revision())
        {
            state.Sim.PackHalfFloatRGBA(state.PendingRgba16f, pool);
            state.PackedRevision = state.Sim.Revision();
        }
    }

    m_Bodies.EraseIf([worldId, &activeIds](const BodyKey& key, const BodyState&) {
        if (key.WorldId != worldId)
            return false;
        return std::find(activeIds.begin(), activeIds.end(), key.EntityBits) == activeIds.end();
    });
}

void ShallowWaterRenderFeature::ClearWorld(uint64_t worldId)
{
    std::lock_guard lock(m_Mutex);
    m_Bodies.EraseIf([worldId](const BodyKey& key, const BodyState&) { return key.WorldId == worldId; });
    m_Worlds.Erase(worldId);
}

bool ShallowWaterRenderFeature::HasShallowWatersInWorld(uint64_t worldId) const
{
    std::lock_guard lock(m_Mutex);
    for (const auto& [key, state] : m_Bodies)
    {
        if (key.WorldId == worldId && state.Sim.IsConfigured())
            return true;
    }
    return false;
}

bool ShallowWaterRenderFeature::IsPlanarReflectionView(::GameEngine::Rendering::ViewId viewId) const
{
    return m_PlanarReflection.IsReflectionView(viewId);
}

bool ShallowWaterRenderFeature::InjectSplash(uint64_t worldId, uint64_t entityBits,
                                             float worldX, float worldZ, float power, float entryRadius)
{
    std::lock_guard lock(m_Mutex);
    auto* state = m_Bodies.Find({worldId, entityBits});
    if (!state || !state->Sim.IsConfigured() || state->IceFraction >= 1.0f)
        return false;
    float lx = 0.0f, lz = 0.0f;
    WorldToLocalXZ(state->Snapshot, worldX, worldZ, lx, lz);
    const float phase = static_cast<float>(++state->SplashNumber) * kGoldenAngleRad;
    const auto hit = state->Sim.Impact(lx, lz, power, entryRadius, phase);
    state->Spray.OnImpact(hit);
    state->Sim.PackHalfFloatRGBA(state->PendingRgba16f);
    state->PackedRevision = state->Sim.Revision();
    return true;
}

bool ShallowWaterRenderFeature::ClearWaves(uint64_t worldId, uint64_t entityBits)
{
    std::lock_guard lock(m_Mutex);
    auto* state = m_Bodies.Find({worldId, entityBits});
    if (!state || !state->Sim.IsConfigured())
        return false;
    state->Sim.Clear();
    state->Spray.Clear();
    state->Sim.PackHalfFloatRGBA(state->PendingRgba16f);
    state->PackedRevision = state->Sim.Revision();
    return true;
}

bool ShallowWaterRenderFeature::SampleSurface(uint64_t worldId,
                                              const Mathematics::WorldPosition& point,
                                              LakeSurfaceSample& outSample) const
{
    outSample = {};
    std::lock_guard lock(m_Mutex);
    bool found = false;
    float bestHeight = std::numeric_limits<float>::lowest();
    const float wx = static_cast<float>(point.X);
    const float wz = static_cast<float>(point.Z);

    for (const auto& [key, state] : m_Bodies)
    {
        if (key.WorldId != worldId || !state.Sim.IsConfigured())
            continue;
        float lx = 0.0f, lz = 0.0f;
        if (!InsideFootprint(state.Snapshot, wx, wz, lx, lz))
            continue;
        float h = 0.0f, dx = 0.0f, dz = 0.0f;
        state.Sim.SampleHeightAndSlopeLocal(lx, lz, h, dx, dz);
        const float waveScale = std::clamp(state.Snapshot.Settings.Waves, 0.0f, 1.0f) * (1.0f - state.IceFraction);
        const float worldH = state.Snapshot.Center.y + h * waveScale;
        if (!found || worldH > bestHeight)
        {
            found = true;
            bestHeight = worldH;
            float sWx = 0.0f, sWz = 0.0f;
            LocalSlopeToWorldSlope(state.Snapshot, dx * waveScale, dz * waveScale, sWx, sWz);
            Mathematics::Vector3 normal{-sWx, 1.0f, -sWz};
            const float nLen = std::max(1.0e-5f, normal.Length());
            outSample.Valid = true;
            outSample.Height = worldH;
            outSample.Normal = normal * (1.0f / nLen);
            outSample.VelocityWS = {0.0f, 0.0f, 0.0f};
        }
    }
    return found;
}

void ShallowWaterRenderFeature::OnDeviceRebuilt(Rendering::IDevice* /*device*/)
{
    std::lock_guard lock(m_Mutex);
    m_PipelineDevice = nullptr;
    m_SurfacePipelineId = {};
    m_SheetPipelineId = {};
    m_DropletPipelineId = {};
    m_PipelinesAttempted = false;
    m_PipelinesReady = false;
    m_LastFallbackHandle = {};
    m_FallbackUploaded = false;
    for (auto& [key, state] : m_Bodies)
    {
        state.LastPhysicalHandle = {};
        state.UploadedRevision = 0u;
    }
}

bool ShallowWaterRenderFeature::EnsurePipelines(Rendering::IDevice& device)
{
    using namespace Rendering;
    if (m_PipelineDevice != &device)
    {
        m_PipelineDevice = &device;
        m_SurfacePipelineId = {};
        m_SheetPipelineId = {};
        m_DropletPipelineId = {};
        m_PipelinesAttempted = false;
        m_PipelinesReady = false;
    }
    if (m_PipelinesAttempted)
        return m_PipelinesReady;
    m_PipelinesAttempted = true;

    auto loadGraphics = [&](const char* pkgPath, ShaderPackage& outPkg) -> bool
    {
        std::string err;
        if (!LoadShaderPkg(pkgPath, device.PreferredShaderSource(), outPkg, &err))
        {
            Logger::Log::Warning("ShallowWaterRenderFeature: failed to load {}: {}", pkgPath, err);
            return false;
        }
        const auto itVs = outPkg.stageBytes.find("vs");
        const auto itFs = outPkg.stageBytes.find("fs");
        return itVs != outPkg.stageBytes.end() && !itVs->second.empty() &&
               itFs != outPkg.stageBytes.end() && !itFs->second.empty();
    };

    ShaderPackage surfPkg{}, sheetPkg{}, dropPkg{};
    if (!loadGraphics("Shaders/shallow_water_surface.shaderpkg", surfPkg) ||
        !loadGraphics("Shaders/shallow_water_sheet.shaderpkg", sheetPkg) ||
        !loadGraphics("Shaders/shallow_water_droplet.shaderpkg", dropPkg))
    {
        return false;
    }

    constexpr uint32_t kVertFrag = kShaderStageVertex | kShaderStageFragment;

    // 1. Surface pipeline (writes depth so sheets and droplets occlude against wave crests).
    {
        DescriptorSetLayoutDesc set0{};
        set0.bindings = {
            {0u, DescriptorType::CombinedImageSampler, 1u, kVertFrag},           // uWaveField
            {1u, DescriptorType::CombinedImageSampler, 1u, kShaderStageFragment},// uSceneColor
            {2u, DescriptorType::CombinedImageSampler, 1u, kShaderStageFragment},// uSceneDepth
            {3u, DescriptorType::CombinedImageSampler, 1u, kShaderStageFragment},// uPlanarReflection
            {4u, DescriptorType::CombinedImageSampler, 1u, kShaderStageFragment},// shadowMap
            {5u, DescriptorType::CombinedImageSampler, 1u, kShaderStageFragment},// uSkyBackdrop
            {7u, DescriptorType::UniformBuffer, 1u, kVertFrag},                  // ViewParams
            {8u, DescriptorType::UniformBuffer, 1u, kVertFrag},                  // ShallowWaterParams
            {9u, DescriptorType::StorageBuffer, 1u, kShaderStageFragment},       // ExposureHistory
            {10u, DescriptorType::UniformBuffer, 1u, kShaderStageFragment},      // ShallowShadowData
            {11u, DescriptorType::UniformBuffer, 1u, kShaderStageFragment},      // ShallowHeightFogParamsBlock
        };
        for (size_t i = 0u; i < 6u; ++i)
            set0.bindings[i].imageFilterableFloat = (i != 4u);
        set0.debugName = "ShallowWaterSurface.Set0";
        ApplyMetaImageShapeToLayout(surfPkg.meta, set0);

        m_SurfaceSet0Desc = {};
        m_SurfaceSet0Desc.layout = set0;
        m_SurfaceSet0Desc.transient = true;
        m_SurfaceSet0Desc.debugName = "ShallowWaterSurface.Set0.DS";

        PipelineDesc pipe{};
        pipe.type = PipelineType::Graphics;
        pipe.vertexShader = surfPkg.stageBytes.at("vs");
        pipe.pixelShader = surfPkg.stageBytes.at("fs");
        pipe.descriptorSetLayouts.push_back(set0);
        pipe.rasterizationSamples = 1u;
        pipe.EnableDepthTest(true, CompareOp::GreaterOrEqual);
        pipe.depthStencilState.depthWriteEnable = true;
        pipe.SetCullingMode(CullModeFlagBits::None);
        pipe.EnableBlending(true, BlendFactor::SrcAlpha, BlendFactor::OneMinusSrcAlpha);
        pipe.AddDynamicState(DynamicState::Viewport);
        pipe.AddDynamicState(DynamicState::Scissor);
        pipe.debugName = "ShallowWaterSurface_Pipe";
        m_SurfacePipelineId = PipelineDescTranslator::InternGraphics(device, pipe);
    }

    // 2. Breaking sheet pipeline (double-sided translucent film with screen-space bevel).
    {
        DescriptorSetLayoutDesc set0{};
        set0.bindings = {
            {0u, DescriptorType::CombinedImageSampler, 1u, kShaderStageFragment},// uSceneColor
            {1u, DescriptorType::CombinedImageSampler, 1u, kShaderStageFragment},// uSkyBackdrop
            {2u, DescriptorType::StorageBuffer, 1u, kShaderStageVertex},         // SheetVertices
            {7u, DescriptorType::UniformBuffer, 1u, kVertFrag},                  // ViewParams
            {8u, DescriptorType::UniformBuffer, 1u, kVertFrag},                  // ShallowWaterParams
            {9u, DescriptorType::StorageBuffer, 1u, kShaderStageFragment},       // ExposureHistory
        };
        set0.bindings[0].imageFilterableFloat = true;
        set0.bindings[1].imageFilterableFloat = true;
        set0.debugName = "ShallowWaterSheet.Set0";
        ApplyMetaImageShapeToLayout(sheetPkg.meta, set0);

        m_SheetSet0Desc = {};
        m_SheetSet0Desc.layout = set0;
        m_SheetSet0Desc.transient = true;
        m_SheetSet0Desc.debugName = "ShallowWaterSheet.Set0.DS";

        PipelineDesc pipe{};
        pipe.type = PipelineType::Graphics;
        pipe.vertexShader = sheetPkg.stageBytes.at("vs");
        pipe.pixelShader = sheetPkg.stageBytes.at("fs");
        pipe.descriptorSetLayouts.push_back(set0);
        pipe.rasterizationSamples = 1u;
        pipe.EnableDepthTest(true, CompareOp::GreaterOrEqual);
        pipe.depthStencilState.depthWriteEnable = true;
        pipe.SetCullingMode(CullModeFlagBits::None);
        pipe.EnableBlending(true, BlendFactor::SrcAlpha, BlendFactor::OneMinusSrcAlpha);
        pipe.AddDynamicState(DynamicState::Viewport);
        pipe.AddDynamicState(DynamicState::Scissor);
        pipe.debugName = "ShallowWaterSheet_Pipe";
        m_SheetPipelineId = PipelineDescTranslator::InternGraphics(device, pipe);
    }

    // 3. Ballistic spray droplet pipeline (double-refraction stretched spheres).
    {
        DescriptorSetLayoutDesc set0{};
        set0.bindings = {
            {0u, DescriptorType::CombinedImageSampler, 1u, kShaderStageFragment},// uSceneColor
            {1u, DescriptorType::CombinedImageSampler, 1u, kShaderStageFragment},// uSkyBackdrop
            {2u, DescriptorType::StorageBuffer, 1u, kShaderStageVertex},         // Droplets
            {7u, DescriptorType::UniformBuffer, 1u, kVertFrag},                  // ViewParams
            {8u, DescriptorType::UniformBuffer, 1u, kVertFrag},                  // ShallowWaterParams
            {9u, DescriptorType::StorageBuffer, 1u, kShaderStageFragment},       // ExposureHistory
        };
        set0.bindings[0].imageFilterableFloat = true;
        set0.bindings[1].imageFilterableFloat = true;
        set0.debugName = "ShallowWaterDroplet.Set0";
        ApplyMetaImageShapeToLayout(dropPkg.meta, set0);

        m_DropletSet0Desc = {};
        m_DropletSet0Desc.layout = set0;
        m_DropletSet0Desc.transient = true;
        m_DropletSet0Desc.debugName = "ShallowWaterDroplet.Set0.DS";

        PipelineDesc pipe{};
        pipe.type = PipelineType::Graphics;
        pipe.vertexShader = dropPkg.stageBytes.at("vs");
        pipe.pixelShader = dropPkg.stageBytes.at("fs");
        pipe.descriptorSetLayouts.push_back(set0);
        pipe.rasterizationSamples = 1u;
        pipe.EnableDepthTest(true, CompareOp::GreaterOrEqual);
        pipe.depthStencilState.depthWriteEnable = true;
        pipe.SetCullingMode(CullModeFlagBits::None);
        pipe.EnableBlending(true, BlendFactor::SrcAlpha, BlendFactor::OneMinusSrcAlpha);
        pipe.AddDynamicState(DynamicState::Viewport);
        pipe.AddDynamicState(DynamicState::Scissor);
        pipe.debugName = "ShallowWaterDroplet_Pipe";
        m_DropletPipelineId = PipelineDescTranslator::InternGraphics(device, pipe);
    }

    m_PipelinesReady = m_SurfacePipelineId.IsValid() && m_SheetPipelineId.IsValid() && m_DropletPipelineId.IsValid();
    return m_PipelinesReady;
}

void ShallowWaterRenderFeature::DeclarePlanarReflectionForView(Engine::Renderer::Pipeline::ViewDeclare& d)
{
    if (d.View.purpose == ::GameEngine::Rendering::ViewPurpose::UtilityCapture ||
        m_PlanarReflection.IsReflectionView(d.View.id))
    {
        return;
    }

    const auto* mainCam = d.Services.Views().FindCameraData(d.View.cameraId);
    if (!mainCam)
        return;
    const Mathematics::Vector3 camPos{
        static_cast<float>(mainCam->cameraPos.x),
        static_cast<float>(mainCam->cameraPos.y),
        static_cast<float>(mainCam->cameraPos.z)};

    auto selectNearest = [this](uint64_t worldId, const Mathematics::Vector3& pos,
                                float& outY, float& outScale) -> bool
    {
        bool found = false;
        float bestDistSq = std::numeric_limits<float>::max();
        for (const auto& [key, state] : m_Bodies)
        {
            if (key.WorldId != worldId || !state.Snapshot.Settings.PlanarReflections ||
                state.Snapshot.Settings.Reflections <= 0.001f)
            {
                continue;
            }
            const float distSq = DistanceSqToBounds(state.Snapshot, pos.x, pos.y, pos.z);
            if (!found || distSq < bestDistSq)
            {
                found = true;
                bestDistSq = distSq;
                outY = state.Snapshot.Center.y;
                outScale = state.Snapshot.Settings.PlanarReflectionScale;
            }
        }
        return found;
    };

    float waterY = 0.0f;
    float scale = 0.8f;
    bool wantsPlanar = false;
    {
        std::lock_guard lock(m_Mutex);
        wantsPlanar = selectNearest(d.View.worldId, camPos, waterY, scale);
        if (wantsPlanar)
            m_ViewPlanarY.GetOrInsert(d.View.id) = waterY;
    }
    if (!wantsPlanar)
        return;

    m_PlanarReflection.EnsureCullViewProvider(
        d.Services.Views(),
        [this, selectNearest](const ::GameEngine::Rendering::ViewDesc& source,
                              const ::GameEngine::Rendering::CameraData& camera,
                              std::vector<Engine::Renderer::ViewRegistry::DerivedCullView>& out)
        {
            if (source.purpose == ::GameEngine::Rendering::ViewPurpose::UtilityCapture ||
                m_PlanarReflection.IsReflectionView(source.id))
            {
                return;
            }
            const Mathematics::Vector3 pos{
                static_cast<float>(camera.cameraPos.x),
                static_cast<float>(camera.cameraPos.y),
                static_cast<float>(camera.cameraPos.z)};
            float targetY = 0.0f, unusedScale = 0.8f;
            {
                std::lock_guard lock(m_Mutex);
                if (!selectNearest(source.worldId, pos, targetY, unusedScale))
                    return;
            }
            m_PlanarReflection.AppendMirrorCullView(source.id, camera, targetY, out);
        });

    m_PlanarReflection.DeclareForView(d, waterY, scale);
}

void ShallowWaterRenderFeature::RequestRenderPipelines(Rendering::IDevice& device,
                                                       const Rendering::PipelineFormatKey& colorTargetsFormats,
                                                       const Rendering::PipelineFormatKey* grabSourceFormats)
{
    if (grabSourceFormats)
    {
        m_SceneGrab.RequestPipeline(device, *grabSourceFormats);
        m_SprayGrab.RequestPipeline(device, *grabSourceFormats);
    }
    if (EnsurePipelines(device))
    {
        device.RequestGraphicsPipeline(m_SurfacePipelineId, colorTargetsFormats);
        device.RequestGraphicsPipeline(m_SheetPipelineId, colorTargetsFormats);
        device.RequestGraphicsPipeline(m_DropletPipelineId, colorTargetsFormats);
    }
}

bool ShallowWaterRenderFeature::DeclareFallbackTextureRG(Rendering::RenderGraph::RGFrame& frame,
                                                         Rendering::IDevice& device,
                                                         Rendering::RenderGraph::RGTexture& outFallback)
{
    using namespace Rendering;
    TextureDesc fbDesc{};
    fbDesc.width = 1u;
    fbDesc.height = 1u;
    fbDesc.depth = 1u;
    fbDesc.mipLevels = 1u;
    fbDesc.arrayLayers = 1u;
    fbDesc.sampleCount = 1u;
    fbDesc.format = static_cast<uint32_t>(TextureFormat::RGBA8_UNORM);
    fbDesc.usage = static_cast<uint32_t>(TextureUsage::TransferDst | TextureUsage::ShaderResource);
    fbDesc.persistent = true;
    fbDesc.debugName = "ShallowWater.BlackFallback";
    outFallback = frame.ImportPersistentTexture("ShallowWater.BlackFallback", fbDesc);
    if (!outFallback.IsValid())
        return false;
    const TextureHandle physicalFb = frame.PhysicalTexture(outFallback);
    if (!physicalFb.IsValid())
        return false;
    if (!m_FallbackUploaded || physicalFb != m_LastFallbackHandle)
    {
        const size_t rowAlign = std::max<size_t>(4u, device.GetCapabilities().textureCopyRowPitchAlignment);
        const auto staging = frame.AllocUpload(rowAlign, std::max<uint64_t>(rowAlign, 16u));
        if (staging.Valid())
        {
            std::memset(staging.Ptr, 0, rowAlign);
            const auto rgTex = outFallback;
            frame.AddPass(
                "ShallowWater.BlackFallback.Upload", PassPhase::kDefault,
                [rgTex](RenderGraph::RGPassBuilder& p) { p.Write(rgTex, RenderGraph::RGTextureWrite::CopyDst); },
                [staging, rgTex, rowAlign](RenderGraph::RGContext& ctx)
                {
                    if (!ctx.Cmd)
                        return;
                    const auto tex = ctx.GetTexture(rgTex);
                    if (!tex.IsValid())
                        return;
                    ctx.Cmd->CopyBufferToTextureSubresource(staging.Buffer, tex, 0u, 0u, 1u, 1u,
                                                            staging.Offset, rowAlign, 1u, 0u, 0u, 0u,
                                                            ResourceState::CopyDest);
                });
            frame.MarkPersistentTextureInitialized(outFallback);
            m_LastFallbackHandle = physicalFb;
            m_FallbackUploaded = true;
        }
    }
    return true;
}

bool ShallowWaterRenderFeature::DeclareWaveFieldUploadLocked(Rendering::RenderGraph::RGFrame& frame,
                                                             Rendering::IDevice& device,
                                                             BodyState& state,
                                                             Rendering::RenderGraph::RGTexture& outWaveField)
{
    using namespace Rendering;
    const uint32_t side = state.Sim.Resolution();
    TextureDesc desc{};
    desc.width = side;
    desc.height = side;
    desc.depth = 1u;
    desc.mipLevels = 1u;
    desc.arrayLayers = 1u;
    desc.sampleCount = 1u;
    desc.format = static_cast<uint32_t>(TextureFormat::R16G16B16A16_FLOAT);
    desc.usage = static_cast<uint32_t>(TextureUsage::TransferDst | TextureUsage::ShaderResource);
    desc.persistent = true;
    desc.debugName = state.TextureName.c_str();
    outWaveField = frame.ImportPersistentTexture(state.TextureName.c_str(), desc);
    if (!outWaveField.IsValid())
        return false;
    const TextureHandle physical = frame.PhysicalTexture(outWaveField);
    if (!physical.IsValid())
        return false;

    const size_t expectedHalfs = static_cast<size_t>(side) * static_cast<size_t>(side) * 4u;
    if (state.PendingRgba16f.size() != expectedHalfs)
    {
        state.Sim.PackHalfFloatRGBA(state.PendingRgba16f);
        state.PackedRevision = state.Sim.Revision();
    }

    const bool needsUpload = (physical != state.LastPhysicalHandle) || (state.UploadedRevision != state.PackedRevision);
    if (needsUpload && state.PendingRgba16f.size() == expectedHalfs)
    {
        const size_t srcRowBytes = static_cast<size_t>(side) * 8u; // 4 x uint16_t
        const size_t rowAlign = std::max<size_t>(4u, device.GetCapabilities().textureCopyRowPitchAlignment);
        const size_t rowPitch = ((srcRowBytes + rowAlign - 1u) / rowAlign) * rowAlign;
        const auto staging = frame.AllocUpload(rowPitch * static_cast<size_t>(side), std::max<uint64_t>(rowAlign, 16u));
        if (staging.Valid())
        {
            auto* dst = static_cast<uint8_t*>(staging.Ptr);
            const auto* src = reinterpret_cast<const uint8_t*>(state.PendingRgba16f.data());
            for (uint32_t y = 0u; y < side; ++y)
                std::memcpy(dst + static_cast<size_t>(y) * rowPitch, src + static_cast<size_t>(y) * srcRowBytes, srcRowBytes);

            const auto rgTex = outWaveField;
            const std::string passName = state.TextureName + ".Upload";
            frame.AddPass(
                passName.c_str(), PassPhase::kDefault,
                [rgTex](RenderGraph::RGPassBuilder& p) { p.Write(rgTex, RenderGraph::RGTextureWrite::CopyDst); },
                [staging, rgTex, side, rowPitch](RenderGraph::RGContext& ctx)
                {
                    if (!ctx.Cmd)
                        return;
                    const auto tex = ctx.GetTexture(rgTex);
                    if (!tex.IsValid())
                        return;
                    ctx.Cmd->CopyBufferToTextureSubresource(staging.Buffer, tex, 0u, 0u, side, side,
                                                            staging.Offset, rowPitch, 1u, 0u, 0u, 0u,
                                                            ResourceState::CopyDest);
                });
            frame.MarkPersistentTextureInitialized(outWaveField);
            state.LastPhysicalHandle = physical;
            state.UploadedRevision = state.PackedRevision;
        }
    }
    return true;
}

void ShallowWaterRenderFeature::DeclareShallowWaterRenderRG(Engine::Renderer::Pipeline::ViewDeclare& d,
                                                            Rendering::RenderGraph::RGTexture refractionSource,
                                                            Rendering::RenderGraph::RGTexture sceneDepthRG,
                                                            Engine::Renderer::RainWaterGrid* rain)
{
    using namespace Rendering;
    auto* device = d.Services.GetDevice();
    if (!device || !d.ViewColor.IsValid())
        return;

    const auto viewParams = d.ResolveBuffer(Engine::Renderer::Pipeline::Names::Res::ViewParams);
    const auto exposureHistory = Engine::Renderer::Pipeline::ResolveViewExposureHistory(d);
    if (!viewParams.IsValid() || !exposureHistory.IsValid())
        return;
    if (!EnsurePipelines(*device))
        return;

    const SamplerHandle linearRepeatSampler = d.Services.Textures().GetSampler(SamplerPreset::LinearRepeat);
    const SamplerHandle linearClampSampler = d.Services.Textures().GetSampler(SamplerPreset::LinearClamp);
    const SamplerHandle pointClampSampler = d.Services.Textures().GetSampler(SamplerPreset::PointClamp);
    const SamplerHandle shadowSampler = d.Services.GetCascadeShadowSampler();
    if (!linearRepeatSampler.IsValid() || !linearClampSampler.IsValid() ||
        !pointClampSampler.IsValid() || !shadowSampler.IsValid())
    {
        return;
    }

    struct DrawBodyItem
    {
        RenderGraph::RGTexture WaveFieldRG{};
        BufferHandle ParamsBuf{};
        uint64_t ParamsOff = 0u;
        uint32_t SurfaceVertexCount = 0u;
        uint32_t ActiveSheets = 0u;
        uint32_t ActiveDroplets = 0u;
        BufferHandle SheetBuf{};
        uint64_t SheetOff = 0u;
        uint64_t SheetSize = 0u;
        BufferHandle DropletBuf{};
        uint64_t DropletOff = 0u;
        uint64_t DropletSize = 0u;
    };

    const auto* mirror = m_PlanarReflection.Find(d.View.id);
    const bool mirrorReady = mirror && mirror->IsReady(d.Frame.FrameIndex());
    const auto planarRG = mirrorReady ? m_PlanarReflection.ImportForSampling(d.Frame, d.View.id) : RenderGraph::RGTexture{};

    Mathematics::Matrix4x4 mirrorViewProjRel = Mathematics::Matrix4x4::Identity();
    if (mirrorReady)
    {
        // MakeMirrorCaptureCamera updates view/proj/viewProj without rebasing viewRel;
        // compute mirrorViewRel explicitly in the main view's render-origin sector.
        const auto* mainCam = d.Services.Views().FindCameraData(d.View.cameraId);
        const auto* mirrorCam = d.Services.Views().FindCameraData(mirror->Capture.Camera);
        if (mainCam && mirrorCam)
        {
            const auto origin = Engine::Renderer::SectorToWorld(Engine::Renderer::CameraRenderOriginSector(*mainCam));
            const glm::dmat4 mView(mirrorCam->view.GetGLM());
            const glm::dmat4 mProj(mirrorCam->proj.GetGLM());
            glm::dmat4 mViewRel = mView;
            mViewRel[3] = mView * glm::dvec4(static_cast<double>(origin.x),
                                             static_cast<double>(origin.y),
                                             static_cast<double>(origin.z), 1.0);
            const glm::mat4 mvp(mProj * mViewRel);
            std::memcpy(&mirrorViewProjRel, &mvp, sizeof(mirrorViewProjRel));
        }
    }

    const auto shadowData = d.ResolveBuffer(Engine::Renderer::Pipeline::Names::Res::ShadowData);
    const auto shadowArray = d.Services.GetShadowMapArrayRG(d.Frame, d.View.id);
    const bool hasSunShadows = shadowData.IsValid() && shadowArray.IsValid();
    const TextureHandle shadowFallbackTex = d.Services.GetCascadeShadowFallbackTexture();

    const auto fogParams = d.ResolveBuffer(Engine::Renderer::Pipeline::Names::Res::HeightFogParams);
    const auto skyBackdropRG = d.ResolveTexture(Engine::Renderer::Pipeline::Names::Res::SkyBackdrop);
    const bool hasHeightFog = fogParams.IsValid() && skyBackdropRG.IsValid();

    // Classify sky backdrop independently of height fog so water & spray always reflect the live sky.
    float skyBackdropMode = 0.0f;
    if (skyBackdropRG.IsValid())
    {
        if (const auto* sky = d.Services.GetFeature<Engine::Renderer::SkyRenderFeature>();
            sky && sky->IsInitialized() && sky->HasActiveSettings())
        {
            const auto kind = Engine::Renderer::ClassifySkyBackdrop(sky->GetSettings());
            if (kind == Engine::Renderer::SkyBackdropKind::Atmosphere)
                skyBackdropMode = 1.0f;
            else if (kind == Engine::Renderer::SkyBackdropKind::Hdri)
                skyBackdropMode = 2.0f;
        }
    }

    std::vector<DrawBodyItem> drawItems;
    bool anySpray = false;
    {
        std::lock_guard lock(m_Mutex);
        const auto* meta = m_Worlds.Find(d.View.worldId);
        ShallowWaterLightingState lighting = meta ? meta->Lighting : ShallowWaterLightingState{};
        const float* capturedY = m_ViewPlanarY.Find(d.View.id);

        for (auto& [key, state] : m_Bodies)
        {
            if (key.WorldId != d.View.worldId || !state.Sim.IsConfigured())
                continue;

            const auto* weather = d.Services.FindWorldWeatherWind(d.View.worldId);
            const float ice = weather ? weather->Snow.Cover.w : 0.0f;
            if (ice >= 1.0f && state.IceFraction < 1.0f)
            {
                state.Sim.Clear();
                state.Spray.Clear();
                state.Sim.PackHalfFloatRGBA(state.PendingRgba16f);
                state.PackedRevision = state.Sim.Revision();
                state.HasPrimaryBody = false;
            }
            state.IceFraction = ice;
            RenderGraph::RGTexture waveFieldRG{};
            if (!DeclareWaveFieldUploadLocked(d.Frame, *device, state, waveFieldRG))
                continue;

            const auto paramsAlloc = d.Frame.AllocUpload(sizeof(ShallowWaterParamsGPU), 256u);
            if (!paramsAlloc.Valid())
                continue;

            const bool sameElev = !capturedY || (std::abs(state.Snapshot.Center.y - *capturedY) <= kMultiElevationToleranceMeters);
            const bool usePlanar = mirrorReady && planarRG.IsValid() && state.Snapshot.Settings.PlanarReflections && sameElev;
            FillParamsGPU(state.Snapshot, lighting, state.Sim.Time(), usePlanar, mirrorViewProjRel,
                          hasSunShadows, hasHeightFog, skyBackdropMode, state.HasPrimaryBody,
                          state.PrimaryBodyWorldPos, state.PrimaryBodyRadius,
                          *static_cast<ShallowWaterParamsGPU*>(paramsAlloc.Ptr));

            auto& params = *static_cast<ShallowWaterParamsGPU*>(paramsAlloc.Ptr);
            if (weather)
            {
                params.Winter = weather->Snow.Cover;
                params.Winter.x *= weather->Snow.Optics.w;
                params.Layers1.x *= 1.0f - params.Winter.w;
                params.Layers1.w *= 1.0f - params.Winter.w;
            }
            const uint32_t divs = state.Sim.Segments();
            DrawBodyItem item{};
            item.WaveFieldRG = waveFieldRG;
            item.ParamsBuf = paramsAlloc.Buffer;
            item.ParamsOff = paramsAlloc.Offset;
            item.SurfaceVertexCount = divs * divs * 6u;

            if (rain)
            {
                const auto& snap = state.Snapshot;
                const float hx = params.ExtentsSin.x;
                const float hz = params.ExtentsSin.y;
                for (size_t i = 0; i < rain->Centers.size(); ++i)
                {
                    const auto& p = rain->Centers[i];
                    float x, z;
                    if (!InsideFootprint(snap, p.x, p.y, x, z))
                        continue;
                    const float edge = snap.Settings.Shape == Components::ShallowWaterShape::Rectangle
                        ? std::max(std::abs(x / hx), std::abs(z / hz)) : std::hypot(x / hx, z / hz);
                    const float fade = 1.0f - Math::SmoothStep(1.0f - 2.5f * std::max(0.02f, params.ExtentsSin.w),
                                                               1.0f, edge);
                    float height, dx, dz;
                    state.Sim.SampleHeightAndSlopeLocal(x, z, height, dx, dz);
                    for (const auto& swell : params.Swells)
                        height += swell.w * params.GridShapeTime.w *
                                  std::sin(x * swell.x + z * swell.y + params.GridShapeTime.z * swell.z);
                    rain->Hits[i].SetSurface(snap.Center.y + height * params.Layers1.x * fade,
                        (1.0f - edge) * std::min(hx, hz), fade * (1.0f - params.Winter.w));
                }
            }
            if (params.Winter.w < 0.95f && state.Snapshot.Settings.Spray > 0.001f && state.Spray.HasVisibleGeometry())
            {
                const auto sheets = state.Spray.SheetVertices();
                if (!sheets.empty() && state.Spray.ActiveSheetCount() > 0u)
                {
                    const uint64_t bytes = sheets.size() * sizeof(ShallowWaterSheetVertexGPU);
                    const auto sAlloc = d.Frame.AllocUpload(bytes, 16u);
                    if (sAlloc.Valid())
                    {
                        std::memcpy(sAlloc.Ptr, sheets.data(), static_cast<size_t>(bytes));
                        item.ActiveSheets = state.Spray.ActiveSheetCount();
                        item.SheetBuf = sAlloc.Buffer;
                        item.SheetOff = sAlloc.Offset;
                        item.SheetSize = bytes;
                        anySpray = true;
                    }
                }
                const auto drops = state.Spray.DropletsGPU();
                if (!drops.empty())
                {
                    const uint64_t bytes = drops.size() * sizeof(ShallowWaterDropletGPU);
                    const auto dAlloc = d.Frame.AllocUpload(bytes, 16u);
                    if (dAlloc.Valid())
                    {
                        std::memcpy(dAlloc.Ptr, drops.data(), static_cast<size_t>(bytes));
                        item.ActiveDroplets = static_cast<uint32_t>(drops.size());
                        item.DropletBuf = dAlloc.Buffer;
                        item.DropletOff = dAlloc.Offset;
                        item.DropletSize = bytes;
                        anySpray = true;
                    }
                }
            }
            drawItems.push_back(item);
        }
    }
    if (drawItems.empty())
        return;

    RenderGraph::RGTexture fallbackRG{};
    if (!DeclareFallbackTextureRG(d.Frame, *device, fallbackRG))
        return;

    const auto grabRG = refractionSource.IsValid() ? m_SceneGrab.DeclareForView(d, refractionSource) : RenderGraph::RGTexture{};
    const RenderGraph::RGTexture sceneColorReadRG = grabRG.IsValid() ? grabRG : fallbackRG;
    const RenderGraph::RGTexture planarReadRG = planarRG.IsValid() ? planarRG : fallbackRG;
    const RenderGraph::RGTexture skyBackdropReadRG = skyBackdropRG.IsValid() ? skyBackdropRG : fallbackRG;
    const RenderGraph::RGTexture depthReadRG =
        sceneDepthRG.IsValid()
            ? sceneDepthRG
            : d.Frame.ImportExternalTexture("ShallowWater.SceneDepthFallback",
                                            d.Services.GetAreaShadowFallbackTexture(),
                                            ResourceState::DepthSampled, TextureFormat::D32_FLOAT);

    BufferHandle dummyShadowBuf{};
    uint64_t dummyShadowOff = 0u;
    if (!hasSunShadows)
    {
        const auto alloc = d.Frame.AllocUpload(kShadowPrefixBytes, 256u);
        if (!alloc.Valid())
            return;
        std::memset(alloc.Ptr, 0, kShadowPrefixBytes);
        dummyShadowBuf = alloc.Buffer;
        dummyShadowOff = alloc.Offset;
    }

    BufferHandle dummyFogBuf{};
    uint64_t dummyFogOff = 0u;
    if (!hasHeightFog)
    {
        const auto alloc = d.Frame.AllocUpload(sizeof(Engine::Renderer::HeightFogParamsUBO), 256u);
        if (!alloc.Valid())
            return;
        const Engine::Renderer::HeightFogParamsUBO defaultFog{};
        std::memcpy(alloc.Ptr, &defaultFog, sizeof(defaultFog));
        dummyFogBuf = alloc.Buffer;
        dummyFogOff = alloc.Offset;
    }

    bool canResolveColor = false;
    bool collapseToResolve = false;
    if (d.ViewColor.IsValid() && d.ViewResolve.IsValid() && d.ViewResolve.Id != d.ViewColor.Id)
    {
        const auto& colorInfo = d.Frame.Graph().ResourceDesc(d.ViewColor.Id);
        const auto& resolveInfo = d.Frame.Graph().ResourceDesc(d.ViewResolve.Id);
        if (resolveInfo.SampleCount == 1u)
        {
            if (colorInfo.SampleCount > 1u)
            {
                canResolveColor = Rendering::Passes::CanResolveMsaaColor(
                    static_cast<TextureFormat>(colorInfo.Format), colorInfo.SampleCount,
                    static_cast<TextureFormat>(resolveInfo.Format), resolveInfo.SampleCount);
            }
            else if (d.ResolveFromPipeline)
            {
                collapseToResolve = true;
            }
        }
    }

    const RenderGraph::RGTexture colorTarget = collapseToResolve ? d.ViewResolve : d.ViewColor;
    const auto& colorDesc = d.Frame.Graph().ResourceDesc(colorTarget.Id);
    const uint32_t vpW = colorDesc.Width;
    const uint32_t vpH = colorDesc.Height;
    if (vpW == 0u || vpH == 0u)
        return;

    const bool hasDepth = d.ViewDepth.IsValid();
    const auto depthTarget = d.ViewDepth;
    const GraphicsPipelineId surfPipeId = m_SurfacePipelineId;
    const DescriptorSetDesc surfSet0Desc = m_SurfaceSet0Desc;

    const auto surfPass = d.Frame.AddPass(
        d.PassName("ShallowWaterSurfaces").c_str(), PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& p)
        {
            p.UsePipeline(surfPipeId);
            for (const auto& item : drawItems)
                p.Read(item.WaveFieldRG, RenderGraph::RGTextureRead::SampledVertex);
            p.Read(sceneColorReadRG, RenderGraph::RGTextureRead::Sampled);
            p.Read(depthReadRG, RenderGraph::RGTextureRead::Sampled);
            p.Read(planarReadRG, RenderGraph::RGTextureRead::Sampled);
            p.Read(skyBackdropReadRG, RenderGraph::RGTextureRead::Sampled);
            if (hasSunShadows)
            {
                p.Read(shadowArray, RenderGraph::RGTextureRead::Sampled);
                if (shadowData.Graph.IsValid())
                    p.Read(shadowData.Graph, RenderGraph::RGBufferRead::Uniform);
            }
            if (hasHeightFog && fogParams.Graph.IsValid())
                p.Read(fogParams.Graph, RenderGraph::RGBufferRead::Uniform);
            if (exposureHistory.Graph.IsValid())
                p.Read(exposureHistory.Graph, RenderGraph::RGBufferRead::Storage);
            p.AttachColor(0u, colorTarget, {.Load = RenderGraph::RGLoadOp::Load, .Store = RenderGraph::RGStoreOp::Store});
            if (hasDepth)
            {
                p.AttachDepth(depthTarget,
                              {.Load = RenderGraph::RGLoadOp::Load, .Store = RenderGraph::RGStoreOp::Store},
                              RenderGraph::RGDepthAccess::ReadWrite);
            }
        },
        [drawItems, sceneColorReadRG, depthReadRG, planarReadRG, skyBackdropReadRG,
         shadowArray, shadowData, fogParams, viewParams, exposureHistory,
         hasSunShadows, hasHeightFog, shadowFallbackTex, shadowSampler,
         dummyShadowBuf, dummyShadowOff, dummyFogBuf, dummyFogOff,
         linearClampSampler, pointClampSampler,
         vpW, vpH, surfPipeId, surfSet0Desc](RenderGraph::RGContext& ctx)
        {
            auto* dev = ctx.GetDevice();
            auto* cl = ctx.Cmd;
            if (!dev || !cl)
                return;
            const auto pipe = ctx.GetOrCreatePipelineVariant(surfPipeId);
            if (!pipe.IsValid())
                return;
            const auto sceneColorTex = ctx.GetTexture(sceneColorReadRG);
            const auto sceneDepthTex = ctx.GetTexture(depthReadRG);
            const auto planarTex = ctx.GetTexture(planarReadRG);
            const auto skyTex = ctx.GetTexture(skyBackdropReadRG);
            const auto shadowTex = hasSunShadows ? ctx.GetTexture(shadowArray) : shadowFallbackTex;
            const auto shadowBuf =
                hasSunShadows ? (shadowData.Graph.IsValid() ? ctx.GetBuffer(shadowData.Graph) : shadowData.Buffer)
                              : dummyShadowBuf;
            const uint64_t shadowOff = hasSunShadows ? shadowData.Offset : dummyShadowOff;
            const uint64_t shadowRange = hasSunShadows ? shadowData.Size : kShadowPrefixBytes;
            const auto fogBuf =
                hasHeightFog ? (fogParams.Graph.IsValid() ? ctx.GetBuffer(fogParams.Graph) : fogParams.Buffer)
                             : dummyFogBuf;
            const uint64_t fogOff = hasHeightFog ? fogParams.Offset : dummyFogOff;
            const uint64_t fogRange = hasHeightFog ? fogParams.Size : sizeof(Engine::Renderer::HeightFogParamsUBO);
            if (!sceneColorTex.IsValid() || !sceneDepthTex.IsValid() || !planarTex.IsValid() ||
                !skyTex.IsValid() || !shadowTex.IsValid() || !shadowBuf.IsValid() || !fogBuf.IsValid())
            {
                return;
            }

            cl->SetPipeline(pipe);
            cl->SetViewport(0.0f, 0.0f, static_cast<float>(vpW), static_cast<float>(vpH));
            cl->SetScissor(0, 0, vpW, vpH);

            for (const auto& item : drawItems)
            {
                const auto waveTex = ctx.GetTexture(item.WaveFieldRG);
                if (!waveTex.IsValid())
                    continue;
                auto ds = dev->CreateDescriptorSet(surfSet0Desc);
                if (!ds.IsValid())
                    continue;
                dev->UpdateCombinedImageSamplerBinding(ds, 0u, waveTex, linearClampSampler);
                dev->UpdateCombinedImageSamplerBinding(ds, 1u, sceneColorTex, linearClampSampler);
                dev->UpdateCombinedImageSamplerBinding(ds, 2u, sceneDepthTex, pointClampSampler);
                dev->UpdateCombinedImageSamplerBinding(ds, 3u, planarTex, linearClampSampler);
                dev->UpdateCombinedImageSamplerBinding(ds, 4u, shadowTex, shadowSampler);
                dev->UpdateCombinedImageSamplerBinding(ds, 5u, skyTex, linearClampSampler);
                dev->UpdateBufferBinding(ds, 7u, viewParams.Buffer, viewParams.Offset, viewParams.Size);
                dev->UpdateBufferBinding(ds, 8u, item.ParamsBuf, item.ParamsOff, sizeof(ShallowWaterParamsGPU));
                dev->UpdateStorageBufferBinding(ds, 9u, exposureHistory.Buffer, exposureHistory.Offset, exposureHistory.Size);
                dev->UpdateBufferBinding(ds, 10u, shadowBuf, shadowOff, shadowRange);
                dev->UpdateBufferBinding(ds, 11u, fogBuf, fogOff, fogRange);
                cl->BindDescriptorSet(0u, ds, pipe);
                cl->Draw(item.SurfaceVertexCount, 1u, 0u, 0u);
            }
        });

    if (anySpray && surfPass.IsValid())
    {
        const auto sprayGrabRG = m_SprayGrab.DeclareForView(d, colorTarget);
        const RenderGraph::RGTexture sprayColorReadRG = sprayGrabRG.IsValid() ? sprayGrabRG : fallbackRG;
        const GraphicsPipelineId sheetPipeId = m_SheetPipelineId;
        const DescriptorSetDesc sheetSet0Desc = m_SheetSet0Desc;
        const GraphicsPipelineId dropPipeId = m_DropletPipelineId;
        const DescriptorSetDesc dropSet0Desc = m_DropletSet0Desc;

        d.Frame.AddPass(
            d.PassName("ShallowWaterSpray").c_str(), PassPhase::kDefault,
            [&](RenderGraph::RGPassBuilder& p)
            {
                p.UsePipeline(sheetPipeId);
                p.UsePipeline(dropPipeId);
                p.Read(sprayColorReadRG, RenderGraph::RGTextureRead::Sampled);
                p.Read(skyBackdropReadRG, RenderGraph::RGTextureRead::Sampled);
                if (exposureHistory.Graph.IsValid())
                    p.Read(exposureHistory.Graph, RenderGraph::RGBufferRead::Storage);
                p.AttachColor(0u, colorTarget, {.Load = RenderGraph::RGLoadOp::Load, .Store = RenderGraph::RGStoreOp::Store});
                if (hasDepth)
                {
                    p.AttachDepth(depthTarget,
                                  {.Load = RenderGraph::RGLoadOp::Load, .Store = RenderGraph::RGStoreOp::Store},
                                  RenderGraph::RGDepthAccess::ReadWrite);
                }
            },
            [drawItems, sprayColorReadRG, skyBackdropReadRG, viewParams, exposureHistory,
             linearClampSampler, vpW, vpH, sheetPipeId, sheetSet0Desc, dropPipeId, dropSet0Desc](RenderGraph::RGContext& ctx)
            {
                auto* dev = ctx.GetDevice();
                auto* cl = ctx.Cmd;
                if (!dev || !cl)
                    return;
                const auto backTex = ctx.GetTexture(sprayColorReadRG);
                const auto skyTex = ctx.GetTexture(skyBackdropReadRG);
                if (!backTex.IsValid() || !skyTex.IsValid())
                    return;

                cl->SetViewport(0.0f, 0.0f, static_cast<float>(vpW), static_cast<float>(vpH));
                cl->SetScissor(0, 0, vpW, vpH);

                const auto sheetPipe = ctx.GetOrCreatePipelineVariant(sheetPipeId);
                if (sheetPipe.IsValid())
                {
                    cl->SetPipeline(sheetPipe);
                    for (const auto& item : drawItems)
                    {
                        if (item.ActiveSheets == 0u || !item.SheetBuf.IsValid())
                            continue;
                        auto ds = dev->CreateDescriptorSet(sheetSet0Desc);
                        if (!ds.IsValid())
                            continue;
                        dev->UpdateCombinedImageSamplerBinding(ds, 0u, backTex, linearClampSampler);
                        dev->UpdateCombinedImageSamplerBinding(ds, 1u, skyTex, linearClampSampler);
                        dev->UpdateStorageBufferBinding(ds, 2u, item.SheetBuf, item.SheetOff, item.SheetSize);
                        dev->UpdateBufferBinding(ds, 7u, viewParams.Buffer, viewParams.Offset, viewParams.Size);
                        dev->UpdateBufferBinding(ds, 8u, item.ParamsBuf, item.ParamsOff, sizeof(ShallowWaterParamsGPU));
                        dev->UpdateStorageBufferBinding(ds, 9u, exposureHistory.Buffer, exposureHistory.Offset, exposureHistory.Size);
                        cl->BindDescriptorSet(0u, ds, sheetPipe);
                        cl->Draw(item.ActiveSheets * kShallowWaterSheetVerticesPerSheet, 1u, 0u, 0u);
                    }
                }

                const auto dropPipe = ctx.GetOrCreatePipelineVariant(dropPipeId);
                if (dropPipe.IsValid())
                {
                    cl->SetPipeline(dropPipe);
                    for (const auto& item : drawItems)
                    {
                        if (item.ActiveDroplets == 0u || !item.DropletBuf.IsValid())
                            continue;
                        auto ds = dev->CreateDescriptorSet(dropSet0Desc);
                        if (!ds.IsValid())
                            continue;
                        dev->UpdateCombinedImageSamplerBinding(ds, 0u, backTex, linearClampSampler);
                        dev->UpdateCombinedImageSamplerBinding(ds, 1u, skyTex, linearClampSampler);
                        dev->UpdateStorageBufferBinding(ds, 2u, item.DropletBuf, item.DropletOff, item.DropletSize);
                        dev->UpdateBufferBinding(ds, 7u, viewParams.Buffer, viewParams.Offset, viewParams.Size);
                        dev->UpdateBufferBinding(ds, 8u, item.ParamsBuf, item.ParamsOff, sizeof(ShallowWaterParamsGPU));
                        dev->UpdateStorageBufferBinding(ds, 9u, exposureHistory.Buffer, exposureHistory.Offset, exposureHistory.Size);
                        cl->BindDescriptorSet(0u, ds, dropPipe);
                        constexpr uint32_t kDropletVerts = 6u * 4u * 6u;
                        cl->Draw(kDropletVerts, item.ActiveDroplets, 0u, 0u);
                    }
                }
            });
    }

    if (canResolveColor && surfPass.IsValid())
    {
        const auto resolveView = Engine::Renderer::Pipeline::MsaaResolveViewBuffersFor(
            viewParams, exposureHistory, d.Services.GetDefaultPlaceholderBuffer());
        Rendering::Passes::AddMsaaColorResolvePassRG(
            d.Frame, d.ViewColor, d.ViewResolve, d.ViewBloomSampleDelta, resolveView,
            d.PassName("ShallowWaterColorResolve").c_str());
    }
}

} // namespace GameEngine::Ocean
