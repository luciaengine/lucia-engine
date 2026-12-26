#include "Ocean/LakeRenderFeature.h"
#include "Engine/Rendering/RainWaterGrid.h"

#include "Engine/Rendering/HeightFogParamsUBO.h"
#include "Engine/Rendering/Pipeline/PipelineResourceNames.h"
#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"
#include "Engine/Rendering/Pipeline/ViewExposureHistory.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/TextureService.h"
#include "Logger/Logger.h"
#include "Ocean/LakeSimulationMath.h"
#include "Ocean/RainImpact.h"
#include "Engine/Rendering/PostProcessSettings.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/Pipeline/PipelineDescTranslator.h"
#include "Rendering/Materials/Shader/ShaderLayoutShape.h"
#include "Rendering/Passes/MsaaColorResolvePass.h"
#include "Rendering/ShaderCache/ShaderPackageIO.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <new>

namespace GameEngine::Ocean
{
namespace
{
constexpr uint32_t kAtlasSize = 256u;
constexpr uint32_t kAtlasMipLevels = 9u;
constexpr uint32_t kShadowPrefixBytes = 288u; // mat4[4] + vec4 + vec4
constexpr float kMultiElevationToleranceMeters = 0.35f;

void BuildWrapBoxMip(const std::vector<uint8_t>& src, uint32_t srcSize, std::vector<uint8_t>& dst)
{
    const uint32_t dstSize = std::max(1u, srcSize >> 1u);
    dst.resize(static_cast<size_t>(dstSize) * dstSize * 4u);
    for (uint32_t y = 0; y < dstSize; ++y)
    {
        const uint32_t sy0 = (y * 2u) % srcSize;
        const uint32_t sy1 = (y * 2u + 1u) % srcSize;
        for (uint32_t x = 0; x < dstSize; ++x)
        {
            const uint32_t sx0 = (x * 2u) % srcSize;
            const uint32_t sx1 = (x * 2u + 1u) % srcSize;
            const size_t i00 = (static_cast<size_t>(sy0) * srcSize + sx0) * 4u;
            const size_t i10 = (static_cast<size_t>(sy0) * srcSize + sx1) * 4u;
            const size_t i01 = (static_cast<size_t>(sy1) * srcSize + sx0) * 4u;
            const size_t i11 = (static_cast<size_t>(sy1) * srcSize + sx1) * 4u;
            const size_t out = (static_cast<size_t>(y) * dstSize + x) * 4u;
            for (size_t c = 0; c < 4u; ++c)
            {
                const uint32_t sum = static_cast<uint32_t>(src[i00 + c]) + src[i10 + c] +
                                     src[i01 + c] + src[i11 + c] + 2u;
                dst[out + c] = static_cast<uint8_t>(sum >> 2u);
            }
        }
    }
}

bool EvaluateFootprintAtWorldXZ(const LakeSnapshot& snap,
                                float wx,
                                float wz,
                                float& outLocalX,
                                float& outLocalZ,
                                float& outShoreFade,
                                float& outDistanceToShore)
{
    const float dx = wx - snap.Center.x;
    const float dz = wz - snap.Center.z;
    const float c = std::cos(snap.YawRadians);
    const float s = std::sin(snap.YawRadians);
    outLocalX = c * dx + s * dz;
    outLocalZ = -s * dx + c * dz;

    const float hx = std::max(0.25f, snap.ScaledHalfExtents.x);
    const float hz = std::max(0.25f, snap.ScaledHalfExtents.y);
    const float feather = std::clamp(snap.Surface.EdgeFeather, 0.0f, 0.5f);

    if (snap.Surface.Shape == Components::LakeShape::Spline && snap.SplinePolygonLocalXZ.size() >= 3u)
    {
        const float sdf = EvaluatePolygonSignedDistance2D(outLocalX, outLocalZ, snap.SplinePolygonLocalXZ);
        if (sdf >= 0.0f)
            return false;
        outDistanceToShore = -sdf;
        const float featherMeters = std::max(0.35f, feather * std::min(hx, hz) * 2.5f);
        outShoreFade = Math::SmoothStep(0.0f, featherMeters, outDistanceToShore);
        return true;
    }

    const float nx = outLocalX / hx;
    const float nz = outLocalZ / hz;
    const float bd = (snap.Surface.Shape == Components::LakeShape::Rectangle)
        ? std::max(std::abs(nx), std::abs(nz))
        : std::hypot(nx, nz);
    if (bd >= 1.0f)
        return false;

    const float rimFrac = std::max(0.0f, 1.0f - std::max(0.02f, feather) * 2.5f);
    outShoreFade = 1.0f - Math::SmoothStep(rimFrac, 1.0f, bd);
    outDistanceToShore = (1.0f - bd) * std::min(hx, hz);
    return true;
}

float DistanceSqToLakeBounds(const LakeSnapshot& snap, float camX, float camY, float camZ)
{
    const float dx = camX - snap.Center.x;
    const float dz = camZ - snap.Center.z;
    const float c = std::cos(snap.YawRadians);
    const float s = std::sin(snap.YawRadians);
    const float lx = (c * dx + s * dz) - snap.LocalBoundsCenterXZ.x;
    const float lz = (-s * dx + c * dz) - snap.LocalBoundsCenterXZ.y;
    const float hx = std::max(0.25f, snap.ScaledHalfExtents.x);
    const float hz = std::max(0.25f, snap.ScaledHalfExtents.y);
    const float cx = std::max(0.0f, std::abs(lx) - hx);
    const float cz = std::max(0.0f, std::abs(lz) - hz);
    const float dy = camY - snap.Center.y;
    return cx * cx + cz * cz + dy * dy;
}

bool SelectNearestPlanarLake(std::span<const LakeSnapshot> lakes,
                             const Mathematics::Vector3& camPos,
                             float& outWaterY,
                             float& outScale)
{
    bool found = false;
    float bestDistSq = std::numeric_limits<float>::max();
    for (const auto& lake : lakes)
    {
        if (!lake.Surface.PlanarReflections)
            continue;
        const float distSq = DistanceSqToLakeBounds(lake, camPos.x, camPos.y, camPos.z);
        if (!found || distSq < bestDistSq)
        {
            found = true;
            bestDistSq = distSq;
            outWaterY = lake.Center.y;
            outScale = lake.Surface.PlanarReflectionScale;
        }
    }
    return found;
}

void FillLakeParamsGPU(const LakeSnapshot& snap,
                       const LakeLightingState& lighting,
                       bool planarAvailable,
                       bool hasSunShadows,
                       bool hasHeightFog,
                       const WaterRippleGpuBinding& rippleBinding,
                       LakeParamsGPU& out)
{
    const auto& s = snap.Surface;
    const float cosYaw = std::cos(snap.YawRadians);
    const float sinYaw = std::sin(snap.YawRadians);
    const float hx = std::max(0.25f, snap.ScaledHalfExtents.x);
    const float hz = std::max(0.25f, snap.ScaledHalfExtents.y);
    const uint32_t divs = std::clamp(s.GridDivisions, 16u, 192u);
    constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;
    const float windRad = s.WindDirectionDegrees * kDegToRad;

    const bool useSpline =
        (s.Shape == Components::LakeShape::Spline && snap.SplinePolygonLocalXZ.size() >= 3u);
    const float shapeCode = useSpline
        ? 2.0f
        : (s.Shape == Components::LakeShape::Rectangle ? 1.0f : 0.0f);

    out.CenterYaw = {snap.Center.x, snap.Center.y, snap.Center.z, cosYaw};
    out.ExtentsSin = {hx, hz, sinYaw, std::clamp(s.EdgeFeather, 0.0f, 0.5f)};
    out.GridShapeWind = {static_cast<float>(divs),
                         shapeCode,
                         std::clamp(s.WindSpeed, 0.0f, 3.0f),
                         windRad};
    out.TimeClarity = {lighting.TimeSeconds,
                       std::clamp(s.Clarity, 0.1f, 4.0f),
                       std::clamp(s.SwellAmplitude, 0.0f, 3.0f),
                       std::clamp(s.RippleStrength, 0.0f, 2.5f)};
    out.AbsorptionRefr = {std::max(0.0f, s.Absorption.r),
                          std::max(0.0f, s.Absorption.g),
                          std::max(0.0f, s.Absorption.b),
                          std::clamp(s.RefractionStrength, 0.0f, 2.0f)};
    out.BasinTintPolar = {std::max(0.0f, s.BasinTint.r),
                          std::max(0.0f, s.BasinTint.g),
                          std::max(0.0f, s.BasinTint.b),
                          s.PolarizingFilter ? 1.0f : 0.0f};
    out.SkyReturnTintCaustics = {std::max(0.0f, s.SkyReturnTint.r),
                                 std::max(0.0f, s.SkyReturnTint.g),
                                 std::max(0.0f, s.SkyReturnTint.b),
                                 std::clamp(s.CausticsStrength, 0.0f, 3.0f)};
    out.ShoreReflect = {std::clamp(s.ShoreFoamWidth, 0.0f, 2.0f),
                        std::clamp(s.ShoreFoamStrength, 0.0f, 2.0f),
                        std::clamp(s.PlanarReflectionStrength, 0.0f, 2.0f),
                        planarAvailable ? 1.0f : 0.0f};
    out.GlitterMisc = {std::clamp(s.SunGlitterStrength, 0.0f, 3.0f),
                       std::clamp(s.WetShoreHeight, 0.0f, 1.5f),
                       hasSunShadows ? 1.0f : 0.0f,
                       hasHeightFog ? 1.0f : 0.0f};

    const float sunLen = std::max(1e-5f, lighting.SunDirToLight.Length());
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
    out.WhirlpoolPose = {s.WhirlpoolOffsetXZ.x,
                         s.WhirlpoolOffsetXZ.y,
                         std::clamp(s.WhirlpoolRadius, 0.3f, 20.0f),
                         std::clamp(s.WhirlpoolDepth, 0.1f, 10.0f)};
    out.WhirlpoolCtrl = {s.WhirlpoolEnabled ? 1.0f : 0.0f,
                         std::clamp(s.WhirlpoolStrength, 0.0f, 2.0f),
                         0.0f,
                         0.0f};

    out.RippleBoundsXZ = rippleBinding.BoundsXZ;
    const float activeRippleAmp =
        rippleBinding.Texture.IsValid() ? rippleBinding.WaterParams.y : 0.0f;
    out.RippleParams = {rippleBinding.WaterParams.x, rippleBinding.InteractionHeightBand,
                        rippleBinding.WaterParams.z, activeRippleAmp};

    if (useSpline)
    {
        const uint32_t count = std::min<uint32_t>(static_cast<uint32_t>(snap.SplinePolygonLocalXZ.size()),
                                                  kMaxLakeSplinePolygonPoints);
        const float featherM = std::max(0.08f, std::clamp(s.EdgeFeather, 0.0f, 0.5f) * std::min(hx, hz));
        out.PolygonInfo = {static_cast<float>(count), snap.LocalBoundsCenterXZ.x, snap.LocalBoundsCenterXZ.y, featherM};
        for (uint32_t i = 0u; i < (kMaxLakeSplinePolygonPoints / 2u); ++i)
            out.PolygonPts[i] = {0.0f, 0.0f, 0.0f, 0.0f};
        for (uint32_t i = 0u; i < count; ++i)
        {
            const auto& pt = snap.SplinePolygonLocalXZ[i];
            auto& slot = out.PolygonPts[i >> 1u];
            if ((i & 1u) == 0u)
            {
                slot.x = pt.x;
                slot.y = pt.y;
            }
            else
            {
                slot.z = pt.x;
                slot.w = pt.y;
            }
        }
    }
    else
    {
        out.PolygonInfo = {0.0f, 0.0f, 0.0f, 0.0f};
        for (uint32_t i = 0u; i < (kMaxLakeSplinePolygonPoints / 2u); ++i)
            out.PolygonPts[i] = {0.0f, 0.0f, 0.0f, 0.0f};
    }
}

void FillUnderwaterParamsGPU(const LakeSnapshot& snap,
                             const LakeLightingState& lighting,
                             const Mathematics::Vector3& camPos,
                             float submergedDepth,
                             LakeUnderwaterParamsGPU& out)
{
    const auto& s = snap.Surface;
    constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;
    const float windRad = s.WindDirectionDegrees * kDegToRad;
    const float sunLen = std::max(1e-5f, lighting.SunDirToLight.Length());

    const Mathematics::Vector3 irradiance{
        lighting.SunColor.x * 0.25f + lighting.SkyHorizon.x * 0.45f + lighting.SkyZenith.x * 0.20f,
        lighting.SunColor.y * 0.25f + lighting.SkyHorizon.y * 0.45f + lighting.SkyZenith.y * 0.20f,
        lighting.SunColor.z * 0.25f + lighting.SkyHorizon.z * 0.45f + lighting.SkyZenith.z * 0.20f};

    out.InvViewProj = Mathematics::Matrix4x4::Identity();
    out.CameraPos = {camPos.x, camPos.y, camPos.z, lighting.TimeSeconds};
    out.SurfaceMeta = {snap.Center.y, std::clamp(s.Clarity, 0.1f, 4.0f), std::max(0.0f, submergedDepth), 0.038f};
    out.AbsorptionRefr = {std::max(0.0f, s.Absorption.r),
                          std::max(0.0f, s.Absorption.g),
                          std::max(0.0f, s.Absorption.b),
                          std::clamp(s.RefractionStrength, 0.0f, 2.0f)};
    out.DeepTint = {s.BasinTint.r * std::max(0.15f, irradiance.x) * 3.5f,
                    s.BasinTint.g * std::max(0.15f, irradiance.y) * 3.5f,
                    s.BasinTint.b * std::max(0.15f, irradiance.z) * 3.5f,
                    std::clamp(s.WindSpeed, 0.0f, 3.0f)};
    out.ShallowTint = {(s.BasinTint.r * 1.8f + s.SkyReturnTint.r * 0.85f) * std::max(0.25f, irradiance.x) * 2.2f,
                       (s.BasinTint.g * 1.8f + s.SkyReturnTint.g * 0.85f) * std::max(0.25f, irradiance.y) * 2.2f,
                       (s.BasinTint.b * 1.8f + s.SkyReturnTint.b * 0.85f) * std::max(0.25f, irradiance.z) * 2.2f,
                       std::clamp(s.CausticsStrength, 0.0f, 3.0f)};
    out.SunDir = {lighting.SunDirToLight.x / sunLen,
                  lighting.SunDirToLight.y / sunLen,
                  lighting.SunDirToLight.z / sunLen,
                  windRad};
    out.SunColor = {std::max(0.0f, lighting.SunColor.x),
                    std::max(0.0f, lighting.SunColor.y),
                    std::max(0.0f, lighting.SunColor.z),
                    1.0f};
}

} // namespace

void LakeRenderFeature::SyncLakes(Engine::Renderer::RenderServices& services, uint64_t worldId,
                                  std::span<const LakeSnapshot> lakes, const LakeLightingState& lighting,
                                  const RainFrame* rain, float dt)
{
    std::lock_guard lock(m_Mutex);
    m_Services = &services;
    if (rain)
    {
        std::vector<WaterRipplePoolSnapshot> domains;
        std::vector<WaterRippleImpulse> impacts;
        const auto* pools = services.GetFeature<WaterRippleFeature>();
        for (const auto& lake : lakes)
        {
            const size_t first = impacts.size();
            for (const auto& drop : rain->Drops)
            {
                float x, z, fade, shore;
                const auto p = drop.Position;
                if (!EvaluateFootprintAtWorldXZ(lake, p.x, p.y, x, z, fade, shore) ||
                    !drop.Exposed(rain->World, lake.Center.y))
                    continue;
                WaterRippleImpulse hit{};
                hit.ToX = p.x;
                hit.ToZ = p.y;
                hit.RainTarget = lake.EntityBits;
                hit.DropDiameter = drop.Diameter;
                hit.Strength = fade;
                // An authored pool already contributes its displacement to this lake.
                if (pools && pools->ResolveRainResponse(worldId, p.x, lake.Center.y, p.y, drop.Selection,
                                                        hit.DropDiameter, hit.Strength))
                    continue;
                impacts.push_back(hit);
            }
            if (first == impacts.size() && !m_RainWaves.HasPool(worldId, lake.EntityBits))
                continue;
            WaterRipplePoolSnapshot domain{};
            domain.EntityBits = lake.EntityBits;
            domain.WaterY = lake.Center.y;
            domain.LakeRain = true;
            domain.RenderStandaloneSurface = false;
            domain.NormalStrength = 1.0f;
            domain.Desc.MaxAmplitude = 0.04f;
            domain.Desc.WaveSpeed = 0.64f;
            domain.Desc.Damping = 3.6f;
            // Keep a stable grid on small lakes and bound memory on large ones.
            const float span = std::clamp(2.0f * lake.ScaledHalfExtents.Length() + 2.0f, 4.0f, 36.0f);
            const auto anchor = [span](float center, float eye) {
                return span < 36.0f ? center : std::round(eye / 6.0f) * 6.0f;
            };
            const Mathematics::Vector2 center{anchor(lake.Center.x, rain->Focus.x), anchor(lake.Center.z, rain->Focus.y)};
            const Mathematics::Vector2 half{span * 0.5f, span * 0.5f};
            domain.Desc.BoundsMinXZ = center - half;
            domain.Desc.BoundsMaxXZ = center + half;
            domain.Desc.Width = domain.Desc.Height = static_cast<uint32_t>(std::ceil(span * 9));
            domains.push_back(domain);
        }
        const float speed = std::clamp(services.GetWorldPostProcessSettings(worldId).WaterRippleSpeed, 0.0f, 4.0f);
        m_RainWaves.SyncPools(services, worldId, domains, impacts, dt * speed);
    }
    if (lakes.empty())
    {
        m_Worlds.Erase(worldId);
        return;
    }
    auto& entry = m_Worlds.GetOrInsert(worldId);
    entry.Lakes.assign(lakes.begin(), lakes.end());
    entry.Lighting = lighting;
}

void LakeRenderFeature::ClearWorld(uint64_t worldId)
{
    m_RainWaves.ClearWorld(worldId);
    std::lock_guard lock(m_Mutex);
    m_Worlds.Erase(worldId);
}

bool LakeRenderFeature::HasLakesInWorld(uint64_t worldId) const
{
    std::lock_guard lock(m_Mutex);
    const auto* entry = m_Worlds.Find(worldId);
    return entry && !entry->Lakes.empty();
}

bool LakeRenderFeature::IsPlanarReflectionView(::GameEngine::Rendering::ViewId viewId) const
{
    return m_PlanarReflection.IsReflectionView(viewId);
}

bool LakeRenderFeature::SampleSurface(uint64_t worldId,
                                      const Mathematics::WorldPosition& point,
                                      LakeSurfaceSample& outSample) const
{
    outSample = {};
    std::vector<LakeSnapshot> lakes;
    LakeLightingState lighting{};
    Engine::Renderer::RenderServices* services = nullptr;
    {
        std::lock_guard lock(m_Mutex);
        const auto* entry = m_Worlds.Find(worldId);
        if (!entry || entry->Lakes.empty())
            return false;
        lakes = entry->Lakes;
        lighting = entry->Lighting;
        services = m_Services;
    }

    const float wx = static_cast<float>(point.X);
    const float wz = static_cast<float>(point.Z);
    constexpr float kDegToRad = 3.14159265358979323846f / 180.0f;

    bool hit = false;
    float bestHeight = std::numeric_limits<float>::lowest();
    WaterRippleFeature* rippleFeature = services ? services->GetFeature<WaterRippleFeature>() : nullptr;

    for (const auto& snap : lakes)
    {
        float lx = 0.0f;
        float lz = 0.0f;
        float shoreFade = 0.0f;
        float distToShore = 0.0f;
        if (!EvaluateFootprintAtWorldXZ(snap, wx, wz, lx, lz, shoreFade, distToShore))
            continue;

        const float windRad = snap.Surface.WindDirectionDegrees * kDegToRad;
        const float windForce = std::clamp(snap.Surface.WindSpeed, 0.0f, 3.0f);
        const float swellAmp = std::clamp(snap.Surface.SwellAmplitude, 0.0f, 3.0f);

        float disp = EvaluateLakeSwellHeight(lx, lz, lighting.TimeSeconds, windRad, windForce, swellAmp, shoreFade);
        constexpr float kEps = 0.15f;
        const float hxPlus =
            EvaluateLakeSwellHeight(lx + kEps, lz, lighting.TimeSeconds, windRad, windForce, swellAmp, shoreFade);
        const float hxMinus =
            EvaluateLakeSwellHeight(lx - kEps, lz, lighting.TimeSeconds, windRad, windForce, swellAmp, shoreFade);
        const float hzPlus =
            EvaluateLakeSwellHeight(lx, lz + kEps, lighting.TimeSeconds, windRad, windForce, swellAmp, shoreFade);
        const float hzMinus =
            EvaluateLakeSwellHeight(lx, lz - kEps, lighting.TimeSeconds, windRad, windForce, swellAmp, shoreFade);

        float localVelX = 0.0f;
        float localVelZ = 0.0f;
        if (snap.Surface.WhirlpoolEnabled && snap.Surface.WhirlpoolStrength > 1e-4f)
        {
            const float dx = lx - snap.Surface.WhirlpoolOffsetXZ.x;
            const float dz = lz - snap.Surface.WhirlpoolOffsetXZ.y;
            const float drop = EvaluateLakeWhirlpoolDrop(
                std::hypot(dx, dz), snap.Surface.WhirlpoolRadius, snap.Surface.WhirlpoolDepth,
                snap.Surface.WhirlpoolStrength);
            disp += drop * shoreFade;
            const auto swirlVel = EvaluateLakeWhirlpoolVelocityXZ(
                dx, dz, snap.Surface.WhirlpoolRadius, snap.Surface.WhirlpoolStrength);
            localVelX = swirlVel.x * shoreFade;
            localVelZ = swirlVel.y * shoreFade;
        }

        if (rippleFeature && rippleFeature->HasPoolsInWorld(worldId))
            disp += rippleFeature->SampleAnyHeightWorld(worldId, wx, snap.Center.y, wz) * shoreFade;

        disp += m_RainWaves.SampleHeightWorld(worldId, snap.EntityBits, wx, wz) * shoreFade;
        const float y = snap.Center.y + disp;
        if (!hit || y >= bestHeight)
        {
            hit = true;
            bestHeight = y;
            const float slx = (hxPlus - hxMinus) / (2.0f * kEps);
            const float slz = (hzPlus - hzMinus) / (2.0f * kEps);
            const float cYaw = std::cos(snap.YawRadians);
            const float sYaw = std::sin(snap.YawRadians);
            float wSlopeX = cYaw * slx - sYaw * slz;
            float wSlopeZ = sYaw * slx + cYaw * slz;
            if (m_RainWaves.HasPool(worldId, snap.EntityBits))
            {
                const auto wave = [&](float x, float z) {
                    return m_RainWaves.SampleHeightWorld(worldId, snap.EntityBits, x, z);
                };
                wSlopeX += (wave(wx + kEps, wz) - wave(wx - kEps, wz)) * shoreFade / (2 * kEps);
                wSlopeZ += (wave(wx, wz + kEps) - wave(wx, wz - kEps)) * shoreFade / (2 * kEps);
            }
            Mathematics::Vector3 n{-wSlopeX, 1.0f, -wSlopeZ};
            const float nLen = std::max(1e-5f, n.Length());
            outSample.Valid = true;
            outSample.Height = y;
            outSample.Normal = n * (1.0f / nLen);
            outSample.VelocityWS = {cYaw * localVelX - sYaw * localVelZ, 0.0f,
                                    sYaw * localVelX + cYaw * localVelZ};
            outSample.DistanceToShore = distToShore;
            outSample.LakeEntityBits = snap.EntityBits;
        }
    }
    return hit;
}

void LakeRenderFeature::OnDeviceRebuilt(Rendering::IDevice* /*device*/)
{
    m_PipelineDevice = nullptr;
    m_LakePipelineId = {};
    m_PipelineAttempted = false;
    m_PipelineReady = false;
    m_UnderwaterPipelineId = {};
    m_UnderwaterPipelineAttempted = false;
    m_UnderwaterPipelineReady = false;
    m_LastAtlasHandle = {};
    m_LastFallbackHandle = {};
    m_AtlasUploaded = false;
    m_FallbackUploaded = false;
    m_SceneGrab.OnDeviceRebuilt();
    m_UnderwaterGrab.OnDeviceRebuilt();
}

void LakeRenderFeature::EnsureAtlasMipData()
{
    if (!m_AtlasMips.empty())
        return;
    m_AtlasMips.resize(kAtlasMipLevels);
    m_AtlasMips[0] = GenerateLakeSurfaceAtlas(kAtlasSize);
    uint32_t size = kAtlasSize;
    for (uint32_t mip = 1; mip < kAtlasMipLevels; ++mip)
    {
        BuildWrapBoxMip(m_AtlasMips[mip - 1u], size, m_AtlasMips[mip]);
        size = std::max(1u, size >> 1u);
    }
}

bool LakeRenderFeature::EnsureRenderPipeline(Rendering::IDevice& device)
{
    using namespace Rendering;
    if (m_PipelineDevice != &device)
    {
        m_PipelineDevice = &device;
        m_LakePipelineId = {};
        m_PipelineAttempted = false;
        m_PipelineReady = false;
        m_UnderwaterPipelineId = {};
        m_UnderwaterPipelineAttempted = false;
        m_UnderwaterPipelineReady = false;
    }
    if (m_PipelineAttempted)
        return m_PipelineReady;
    m_PipelineAttempted = true;

    ShaderPackage pkg{};
    std::string err;
    if (!LoadShaderPkg("Shaders/lake_surface.shaderpkg", device.PreferredShaderSource(), pkg, &err))
    {
        Logger::Log::Warning("LakeRenderFeature: failed to load Shaders/lake_surface.shaderpkg: {}", err);
        return false;
    }
    const auto itVs = pkg.stageBytes.find("vs");
    const auto itFs = pkg.stageBytes.find("fs");
    if (itVs == pkg.stageBytes.end() || itVs->second.empty() ||
        itFs == pkg.stageBytes.end() || itFs->second.empty())
    {
        Logger::Log::Warning("LakeRenderFeature: incomplete stages in Shaders/lake_surface.shaderpkg");
        return false;
    }

    constexpr uint32_t kVertFrag = kShaderStageVertex | kShaderStageFragment;
    DescriptorSetLayoutDesc set0{};
    set0.bindings = {
        {0u, DescriptorType::CombinedImageSampler, 1u, kVertFrag},           // uSurfaceAtlas
        {1u, DescriptorType::CombinedImageSampler, 1u, kShaderStageFragment},// uSceneColor
        {2u, DescriptorType::CombinedImageSampler, 1u, kShaderStageFragment},// uSceneDepth
        {3u, DescriptorType::CombinedImageSampler, 1u, kShaderStageFragment},// uPlanarReflection
        {4u, DescriptorType::CombinedImageSampler, 1u, kShaderStageFragment},// shadowMap
        {5u, DescriptorType::CombinedImageSampler, 1u, kShaderStageFragment},// uSkyBackdrop
        {6u, DescriptorType::CombinedImageSampler, 1u, kVertFrag},           // uWaterRipplePool
        {7u, DescriptorType::UniformBuffer, 1u, kVertFrag},                  // ViewParams
        {8u, DescriptorType::UniformBuffer, 1u, kVertFrag},                  // LakeParams
        {9u, DescriptorType::StorageBuffer, 1u, kShaderStageFragment},       // ExposureHistory
        {10u, DescriptorType::UniformBuffer, 1u, kShaderStageFragment},      // LakeShadowData
        {11u, DescriptorType::UniformBuffer, 1u, kShaderStageFragment},      // LakeHeightFogParamsBlock
        {12u, DescriptorType::CombinedImageSampler, 1u, kVertFrag},          // uRainWaves
    };
    set0.bindings[12].imageFilterableFloat = true;
    for (size_t i = 0; i < 7u; ++i)
        set0.bindings[i].imageFilterableFloat = (i != 4u);
    set0.debugName = "LakeSurface.Set0";
    ApplyMetaImageShapeToLayout(pkg.meta, set0);

    m_LakeSet0Desc = {};
    m_LakeSet0Desc.layout = set0;
    m_LakeSet0Desc.transient = true;
    m_LakeSet0Desc.debugName = "LakeSurface.Set0.DS";

    PipelineDesc pipe{};
    pipe.type = PipelineType::Graphics;
    pipe.vertexShader = itVs->second;
    pipe.pixelShader = itFs->second;
    pipe.descriptorSetLayouts.push_back(set0);
    pipe.rasterizationSamples = 1u;
    pipe.EnableDepthTest(true, CompareOp::GreaterOrEqual);
    pipe.depthStencilState.depthWriteEnable = false;
    pipe.SetCullingMode(CullModeFlagBits::None);
    pipe.EnableBlending(true, BlendFactor::SrcAlpha, BlendFactor::OneMinusSrcAlpha);
    pipe.AddDynamicState(DynamicState::Viewport);
    pipe.AddDynamicState(DynamicState::Scissor);
    pipe.debugName = "LakeSurface_Pipe";

    m_LakePipelineId = PipelineDescTranslator::InternGraphics(device, pipe);
    m_PipelineReady = m_LakePipelineId.IsValid();
    return m_PipelineReady;
}

bool LakeRenderFeature::EnsureUnderwaterPipeline(Rendering::IDevice& device)
{
    using namespace Rendering;
    if (m_PipelineDevice != &device)
    {
        m_PipelineDevice = &device;
        m_LakePipelineId = {};
        m_PipelineAttempted = false;
        m_PipelineReady = false;
        m_UnderwaterPipelineId = {};
        m_UnderwaterPipelineAttempted = false;
        m_UnderwaterPipelineReady = false;
    }
    if (m_UnderwaterPipelineAttempted)
        return m_UnderwaterPipelineReady;
    m_UnderwaterPipelineAttempted = true;

    ShaderPackage pkg{};
    std::string err;
    if (!LoadShaderPkg("Shaders/lake_underwater.shaderpkg", device.PreferredShaderSource(), pkg, &err))
    {
        Logger::Log::Warning("LakeRenderFeature: failed to load Shaders/lake_underwater.shaderpkg: {}", err);
        return false;
    }
    const auto itVs = pkg.stageBytes.find("vs");
    const auto itFs = pkg.stageBytes.find("fs");
    if (itVs == pkg.stageBytes.end() || itVs->second.empty() ||
        itFs == pkg.stageBytes.end() || itFs->second.empty())
    {
        Logger::Log::Warning("LakeRenderFeature: incomplete stages in Shaders/lake_underwater.shaderpkg");
        return false;
    }

    DescriptorSetLayoutDesc set0{};
    set0.bindings = {
        {0u, DescriptorType::CombinedImageSampler, 1u, kShaderStageFragment}, // uSceneColor
        {1u, DescriptorType::CombinedImageSampler, 1u, kShaderStageFragment}, // uSceneDepth
        {2u, DescriptorType::CombinedImageSampler, 1u, kShaderStageFragment}, // uSurfaceAtlas
        {7u, DescriptorType::UniformBuffer, 1u, kShaderStageFragment},        // ViewParams
        {8u, DescriptorType::UniformBuffer, 1u, kShaderStageFragment},        // LakeUnderwaterParams
        {9u, DescriptorType::StorageBuffer, 1u, kShaderStageFragment},        // ExposureHistory
    };
    set0.bindings[0].imageFilterableFloat = true;
    set0.bindings[1].imageFilterableFloat = true;
    set0.bindings[2].imageFilterableFloat = true;
    set0.debugName = "LakeUnderwater.Set0";
    ApplyMetaImageShapeToLayout(pkg.meta, set0);

    m_UnderwaterSet0Desc = {};
    m_UnderwaterSet0Desc.layout = set0;
    m_UnderwaterSet0Desc.transient = true;
    m_UnderwaterSet0Desc.debugName = "LakeUnderwater.Set0.DS";

    PipelineDesc pipe{};
    pipe.type = PipelineType::Graphics;
    pipe.vertexShader = itVs->second;
    pipe.pixelShader = itFs->second;
    pipe.descriptorSetLayouts.push_back(set0);
    pipe.rasterizationSamples = 1u;
    pipe.SetCullingMode(CullModeFlagBits::None);
    pipe.depthStencilState.depthTestEnable = false;
    pipe.depthStencilState.depthWriteEnable = false;
    pipe.EnableBlending(false);
    pipe.AddDynamicState(DynamicState::Viewport);
    pipe.AddDynamicState(DynamicState::Scissor);
    pipe.debugName = "LakeUnderwater_Pipe";

    m_UnderwaterPipelineId = PipelineDescTranslator::InternGraphics(device, pipe);
    m_UnderwaterPipelineReady = m_UnderwaterPipelineId.IsValid();
    return m_UnderwaterPipelineReady;
}

void LakeRenderFeature::DeclarePlanarReflectionForView(Engine::Renderer::Pipeline::ViewDeclare& d)
{
    if (d.View.purpose == ::GameEngine::Rendering::ViewPurpose::UtilityCapture ||
        m_PlanarReflection.IsReflectionView(d.View.id))
    {
        return;
    }

    auto& rs = d.Services;
    const auto* mainCam = rs.Views().FindCameraData(d.View.cameraId);
    if (!mainCam)
        return;
    const Mathematics::Vector3 camPos{
        static_cast<float>(mainCam->cameraPos.x),
        static_cast<float>(mainCam->cameraPos.y),
        static_cast<float>(mainCam->cameraPos.z)};

    float waterY = 0.0f;
    float scale = 0.5f;
    bool wantsPlanar = false;
    {
        std::lock_guard lock(m_Mutex);
        const auto* entry = m_Worlds.Find(d.View.worldId);
        if (!entry || entry->Lakes.empty())
            return;
        wantsPlanar = SelectNearestPlanarLake(entry->Lakes, camPos, waterY, scale);
        if (wantsPlanar)
            m_ViewPlanarY.GetOrInsert(d.View.id) = waterY;
    }
    if (!wantsPlanar)
        return;

    m_PlanarReflection.EnsureCullViewProvider(
        rs.Views(),
        [this](const ::GameEngine::Rendering::ViewDesc& source,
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
            float lakeY = 0.0f;
            float unusedScale = 0.5f;
            {
                std::lock_guard lock(m_Mutex);
                const auto* entry = m_Worlds.Find(source.worldId);
                if (!entry || entry->Lakes.empty())
                    return;
                if (!SelectNearestPlanarLake(entry->Lakes, pos, lakeY, unusedScale))
                    return;
            }
            m_PlanarReflection.AppendMirrorCullView(source.id, camera, lakeY, out);
        });

    m_PlanarReflection.DeclareForView(d, waterY, scale);
}

void LakeRenderFeature::RequestRenderPipelines(Rendering::IDevice& device,
                                               const Rendering::PipelineFormatKey& colorTargetsFormats,
                                               const Rendering::PipelineFormatKey* grabSourceFormats)
{
    if (grabSourceFormats)
    {
        m_SceneGrab.RequestPipeline(device, *grabSourceFormats);
        m_UnderwaterGrab.RequestPipeline(device, *grabSourceFormats);
    }
    if (EnsureRenderPipeline(device))
        device.RequestGraphicsPipeline(m_LakePipelineId, colorTargetsFormats);
    if (EnsureUnderwaterPipeline(device))
    {
        Rendering::PipelineFormatKey underwaterFormats = colorTargetsFormats;
        underwaterFormats.DepthFormat = Rendering::TextureFormat{};
        device.RequestGraphicsPipeline(m_UnderwaterPipelineId, underwaterFormats);
    }
}

bool LakeRenderFeature::DeclareSharedTexturesRG(Rendering::RenderGraph::RGFrame& frame,
                                                Rendering::IDevice& device,
                                                Rendering::RenderGraph::RGTexture& outAtlas,
                                                Rendering::RenderGraph::RGTexture& outFallback)
{
    using namespace Rendering;
    EnsureAtlasMipData();

    TextureDesc atlasDesc{};
    atlasDesc.width = kAtlasSize;
    atlasDesc.height = kAtlasSize;
    atlasDesc.depth = 1u;
    atlasDesc.mipLevels = kAtlasMipLevels;
    atlasDesc.arrayLayers = 1u;
    atlasDesc.sampleCount = 1u;
    atlasDesc.format = static_cast<uint32_t>(TextureFormat::RGBA8_UNORM);
    atlasDesc.usage = static_cast<uint32_t>(TextureUsage::TransferDst | TextureUsage::ShaderResource);
    atlasDesc.persistent = true;
    atlasDesc.debugName = "Lake.SurfaceAtlas";
    outAtlas = frame.ImportPersistentTexture("Lake.SurfaceAtlas", atlasDesc);
    if (!outAtlas.IsValid())
        return false;

    const TextureHandle physicalAtlas = frame.PhysicalTexture(outAtlas);
    if (!physicalAtlas.IsValid())
        return false;

    if (!m_AtlasUploaded || physicalAtlas != m_LastAtlasHandle)
    {
        const size_t rowAlign = std::max<size_t>(4u, device.GetCapabilities().textureCopyRowPitchAlignment);
        struct MipUpload
        {
            BufferHandle Buffer{};
            uint64_t Offset = 0u;
            uint32_t Mip = 0u;
            uint32_t Size = 0u;
            size_t RowPitch = 0u;
        };
        std::vector<MipUpload> uploads;
        uploads.reserve(kAtlasMipLevels);

        for (uint32_t mip = 0u; mip < kAtlasMipLevels; ++mip)
        {
            const uint32_t mipSize = std::max(1u, kAtlasSize >> mip);
            const size_t rawRow = static_cast<size_t>(mipSize) * 4u;
            const size_t rowPitch = ((rawRow + rowAlign - 1u) / rowAlign) * rowAlign;
            const auto staging = frame.AllocUpload(rowPitch * mipSize, 16u);
            if (!staging.Valid())
                continue;
            const auto& mipBytes = m_AtlasMips[mip];
            for (uint32_t y = 0u; y < mipSize; ++y)
            {
                std::memcpy(static_cast<uint8_t*>(staging.Ptr) + static_cast<size_t>(y) * rowPitch,
                            mipBytes.data() + static_cast<size_t>(y) * rawRow, rawRow);
            }
            uploads.push_back({staging.Buffer, staging.Offset, mip, mipSize, rowPitch});
        }

        if (uploads.size() == kAtlasMipLevels)
        {
            const auto rgTex = outAtlas;
            frame.AddPass(
                "Lake.SurfaceAtlas.Upload", PassPhase::kDefault,
                [rgTex](RenderGraph::RGPassBuilder& p)
                {
                    p.Write(rgTex, RenderGraph::RGTextureWrite::CopyDst);
                },
                [uploads = std::move(uploads), rgTex](RenderGraph::RGContext& ctx)
                {
                    if (!ctx.Cmd)
                        return;
                    const auto tex = ctx.GetTexture(rgTex);
                    if (!tex.IsValid())
                        return;
                    for (const auto& u : uploads)
                    {
                        ctx.Cmd->CopyBufferToTextureSubresource(
                            u.Buffer, tex, u.Mip, 0u, u.Size, u.Size, u.Offset, u.RowPitch,
                            1u, 0u, 0u, 0u, ResourceState::CopyDest);
                    }
                });
            frame.MarkPersistentTextureInitialized(outAtlas);
            m_LastAtlasHandle = physicalAtlas;
            m_AtlasUploaded = true;
        }
    }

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
    fbDesc.debugName = "Lake.BlackFallback";
    outFallback = frame.ImportPersistentTexture("Lake.BlackFallback", fbDesc);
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
                "Lake.BlackFallback.Upload", PassPhase::kDefault,
                [rgTex](RenderGraph::RGPassBuilder& p)
                {
                    p.Write(rgTex, RenderGraph::RGTextureWrite::CopyDst);
                },
                [staging, rgTex, rowAlign](RenderGraph::RGContext& ctx)
                {
                    if (!ctx.Cmd)
                        return;
                    const auto tex = ctx.GetTexture(rgTex);
                    if (!tex.IsValid())
                        return;
                    ctx.Cmd->CopyBufferToTextureSubresource(
                        staging.Buffer, tex, 0u, 0u, 1u, 1u, staging.Offset, rowAlign,
                        1u, 0u, 0u, 0u, ResourceState::CopyDest);
                });
            frame.MarkPersistentTextureInitialized(outFallback);
            m_LastFallbackHandle = physicalFb;
            m_FallbackUploaded = true;
        }
    }
    return true;
}

void LakeRenderFeature::DeclareLakesRenderRG(Engine::Renderer::Pipeline::ViewDeclare& d,
                                             Rendering::RenderGraph::RGTexture refractionSource,
                                             Rendering::RenderGraph::RGTexture sceneDepthRG,
                                             Engine::Renderer::RainWaterGrid* rain)
{
    using namespace Rendering;
    auto* device = d.Services.GetDevice();
    if (!device || !d.ViewColor.IsValid())
        return;

    std::vector<LakeSnapshot> lakes;
    LakeLightingState lighting{};
    float capturedPlanarY = 0.0f;
    bool hasCapturedPlanarY = false;
    {
        std::lock_guard lock(m_Mutex);
        const auto* entry = m_Worlds.Find(d.View.worldId);
        if (!entry || entry->Lakes.empty())
            return;
        lakes = entry->Lakes;
        lighting = entry->Lighting;
        if (const float* py = m_ViewPlanarY.Find(d.View.id))
        {
            capturedPlanarY = *py;
            hasCapturedPlanarY = true;
        }
    }

    const auto viewParams = d.ResolveBuffer(Engine::Renderer::Pipeline::Names::Res::ViewParams);
    const auto exposureHistory = Engine::Renderer::Pipeline::ResolveViewExposureHistory(d);
    if (!viewParams.IsValid() || !exposureHistory.IsValid())
        return;

    if (!EnsureRenderPipeline(*device))
        return;

    RenderGraph::RGTexture atlasRG{};
    RenderGraph::RGTexture fallbackRG{};
    if (!DeclareSharedTexturesRG(d.Frame, *device, atlasRG, fallbackRG))
        return;

    const auto grabRG = refractionSource.IsValid()
        ? m_SceneGrab.DeclareForView(d, refractionSource)
        : RenderGraph::RGTexture{};

    const auto* mirror = m_PlanarReflection.Find(d.View.id);
    const bool mirrorReady = mirror && mirror->IsReady(d.Frame.FrameIndex());
    const auto planarRG = mirrorReady
        ? m_PlanarReflection.ImportForSampling(d.Frame, d.View.id)
        : RenderGraph::RGTexture{};

    const RenderGraph::RGTexture sceneColorReadRG = grabRG.IsValid() ? grabRG : fallbackRG;
    const RenderGraph::RGTexture planarReadRG = planarRG.IsValid() ? planarRG : fallbackRG;
    const RenderGraph::RGTexture depthFallbackRG =
        sceneDepthRG.IsValid()
            ? sceneDepthRG
            : d.Frame.ImportExternalTexture("Lake.SceneDepthFallback",
                                            d.Services.GetAreaShadowFallbackTexture(),
                                            ResourceState::DepthSampled, TextureFormat::D32_FLOAT);

    const auto shadowData = d.ResolveBuffer(Engine::Renderer::Pipeline::Names::Res::ShadowData);
    const auto shadowArray = d.Services.GetShadowMapArrayRG(d.Frame, d.View.id);
    const bool hasSunShadows = shadowData.IsValid() && shadowArray.IsValid();
    const SamplerHandle shadowSampler = d.Services.GetCascadeShadowSampler();
    const TextureHandle shadowFallbackTex = d.Services.GetCascadeShadowFallbackTexture();

    const auto fogParams = d.ResolveBuffer(Engine::Renderer::Pipeline::Names::Res::HeightFogParams);
    const auto skyBackdropRG = d.ResolveTexture(Engine::Renderer::Pipeline::Names::Res::SkyBackdrop);
    const bool hasHeightFog = fogParams.IsValid() && skyBackdropRG.IsValid();
    const RenderGraph::RGTexture skyBackdropReadRG = hasHeightFog ? skyBackdropRG : fallbackRG;

    const auto* mainCam = d.Services.Views().FindCameraData(d.View.cameraId);
    const Mathematics::Vector3 focusPosWS = mainCam
        ? Mathematics::Vector3(static_cast<float>(mainCam->cameraPos.x),
                               static_cast<float>(mainCam->cameraPos.y),
                               static_cast<float>(mainCam->cameraPos.z))
        : lakes.front().Center;

    auto* rippleFeature = d.Services.GetFeature<WaterRippleFeature>();
    const bool hasWorldRipples = rippleFeature && rippleFeature->HasPoolsInWorld(d.View.worldId);

    BufferHandle dummyShadowBuf{};
    uint64_t dummyShadowOffset = 0u;
    if (!hasSunShadows)
    {
        const auto alloc = d.Frame.AllocUpload(kShadowPrefixBytes, 256u);
        if (!alloc.Valid())
            return;
        std::memset(alloc.Ptr, 0, kShadowPrefixBytes);
        dummyShadowBuf = alloc.Buffer;
        dummyShadowOffset = alloc.Offset;
    }

    BufferHandle dummyFogBuf{};
    uint64_t dummyFogOffset = 0u;
    if (!hasHeightFog)
    {
        const auto alloc = d.Frame.AllocUpload(sizeof(Engine::Renderer::HeightFogParamsUBO), 256u);
        if (!alloc.Valid())
            return;
        const Engine::Renderer::HeightFogParamsUBO defaultFog{};
        std::memcpy(alloc.Ptr, &defaultFog, sizeof(defaultFog));
        dummyFogBuf = alloc.Buffer;
        dummyFogOffset = alloc.Offset;
    }

    const SamplerHandle linearRepeatSampler = d.Services.Textures().GetSampler(SamplerPreset::LinearRepeat);
    const SamplerHandle linearClampSampler = d.Services.Textures().GetSampler(SamplerPreset::LinearClamp);
    const SamplerHandle pointClampSampler = d.Services.Textures().GetSampler(SamplerPreset::PointClamp);
    if (!linearRepeatSampler.IsValid() || !linearClampSampler.IsValid() ||
        !pointClampSampler.IsValid() || !shadowSampler.IsValid())
    {
        return;
    }

    struct DrawLakeItem
    {
        Rendering::BufferHandle Buffer{};
        uint64_t Offset = 0u;
        uint32_t VertexCount = 0u;
        RenderGraph::RGTexture RippleRG{};
        RenderGraph::RGTexture RainRG{};
    };
    std::vector<DrawLakeItem> drawItems;
    drawItems.reserve(lakes.size());
    for (const auto& snap : lakes)
    {
        const auto alloc = d.Frame.AllocUpload(sizeof(LakeParamsGPU), 256u);
        if (!alloc.Valid())
            continue;
        WaterRippleGpuBinding rippleBinding{};
        const bool hasLakeRipple =
            hasWorldRipples &&
            rippleFeature->DeclareActivePoolForWorldRG(d.Frame, d.View.worldId, snap.Center, rippleBinding) &&
            rippleBinding.Texture.IsValid();
        const bool sameElevation =
            !hasCapturedPlanarY || (std::abs(snap.Center.y - capturedPlanarY) <= kMultiElevationToleranceMeters);
        const bool usePlanar = mirrorReady && snap.Surface.PlanarReflections && planarRG.IsValid() && sameElevation;
        FillLakeParamsGPU(snap, lighting, usePlanar, hasSunShadows, hasHeightFog, rippleBinding,
                          *static_cast<LakeParamsGPU*>(alloc.Ptr));
        WaterRippleGpuBinding waves{};
        const bool hasWaves = m_RainWaves.DeclareUploadRG(d.Frame, d.View.worldId, snap.EntityBits, waves) &&
                              waves.Texture.IsValid();
        if (hasWaves)
            static_cast<LakeParamsGPU*>(alloc.Ptr)->RainBounds = waves.BoundsXZ;
        if (rain)
        {
            const auto& params = *static_cast<const LakeParamsGPU*>(alloc.Ptr);
            for (size_t i = 0; i < rain->Centers.size(); ++i)
            {
                const auto& p = rain->Centers[i];
                float x, z, fade, shore;
                if (!EvaluateFootprintAtWorldXZ(snap, p.x, p.y, x, z, fade, shore))
                    continue;
                float height = EvaluateLakeSwellHeight(x, z, lighting.TimeSeconds, params.GridShapeWind.w,
                                                       params.GridShapeWind.z, params.TimeClarity.z, fade);
                if (snap.Surface.WhirlpoolEnabled)
                    height += fade * EvaluateLakeWhirlpoolDrop(std::hypot(x - params.WhirlpoolPose.x,
                        z - params.WhirlpoolPose.y), params.WhirlpoolPose.z, params.WhirlpoolPose.w, params.WhirlpoolCtrl.y);
                if (hasWaves)
                    height += fade * m_RainWaves.SampleHeightWorld(d.View.worldId, snap.EntityBits, p.x, p.y);
                rain->Hits[i].SetSurface(snap.Center.y + height, shore, fade);
            }
        }
        const uint32_t divs = std::clamp(snap.Surface.GridDivisions, 16u, 192u);
        drawItems.push_back({alloc.Buffer, alloc.Offset, divs * divs * 6u,
                             hasLakeRipple ? rippleBinding.Texture : fallbackRG,
                             hasWaves ? waves.Texture : fallbackRG});
    }
    if (drawItems.empty())
        return;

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
    const GraphicsPipelineId pipeId = m_LakePipelineId;
    const DescriptorSetDesc set0Desc = m_LakeSet0Desc;

    const auto lakePass = d.Frame.AddPass(
        d.PassName("LakeSurfaces").c_str(), PassPhase::kDefault,
        [&](RenderGraph::RGPassBuilder& p)
        {
            p.UsePipeline(pipeId);
            p.Read(atlasRG, RenderGraph::RGTextureRead::SampledVertex);
            p.Read(sceneColorReadRG, RenderGraph::RGTextureRead::Sampled);
            p.Read(depthFallbackRG, RenderGraph::RGTextureRead::Sampled);
            p.Read(planarReadRG, RenderGraph::RGTextureRead::Sampled);
            p.Read(skyBackdropReadRG, RenderGraph::RGTextureRead::Sampled);
            for (const auto& item : drawItems)
            {
                if (item.RippleRG.IsValid())
                    p.Read(item.RippleRG, RenderGraph::RGTextureRead::SampledVertex);
                if (item.RainRG.IsValid() && item.RainRG.Id != item.RippleRG.Id)
                    p.Read(item.RainRG, RenderGraph::RGTextureRead::SampledVertex);
            }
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
            p.AttachColor(0u, colorTarget,
                          {.Load = RenderGraph::RGLoadOp::Load, .Store = RenderGraph::RGStoreOp::Store});
            if (hasDepth)
            {
                p.AttachDepth(depthTarget,
                              {.Load = RenderGraph::RGLoadOp::Load, .Store = RenderGraph::RGStoreOp::None},
                              RenderGraph::RGDepthAccess::ReadOnly);
            }
        },
        [drawItems = std::move(drawItems),
         atlasRG,
         sceneColorReadRG,
         depthFallbackRG,
         planarReadRG,
         skyBackdropReadRG,
         shadowArray,
         shadowData,
         fogParams,
         viewParams,
         exposureHistory,
         hasSunShadows,
         hasHeightFog,
         shadowFallbackTex,
         shadowSampler,
         dummyShadowBuf,
         dummyShadowOffset,
         dummyFogBuf,
         dummyFogOffset,
         linearRepeatSampler,
         linearClampSampler,
         pointClampSampler,
         vpW,
         vpH,
         pipeId,
         set0Desc](RenderGraph::RGContext& ctx)
        {
            auto* dev = ctx.GetDevice();
            auto* cl = ctx.Cmd;
            if (!dev || !cl)
                return;
            const auto pipe = ctx.GetOrCreatePipelineVariant(pipeId);
            if (!pipe.IsValid())
                return;

            const auto atlasTex = ctx.GetTexture(atlasRG);
            const auto sceneColorTex = ctx.GetTexture(sceneColorReadRG);
            const auto sceneDepthTex = ctx.GetTexture(depthFallbackRG);
            const auto planarTex = ctx.GetTexture(planarReadRG);
            const auto skyTex = ctx.GetTexture(skyBackdropReadRG);
            const auto shadowTex = hasSunShadows ? ctx.GetTexture(shadowArray) : shadowFallbackTex;
            const auto shadowBuf =
                hasSunShadows ? (shadowData.Graph.IsValid() ? ctx.GetBuffer(shadowData.Graph) : shadowData.Buffer)
                              : dummyShadowBuf;
            const uint64_t shadowOff = hasSunShadows ? shadowData.Offset : dummyShadowOffset;
            const uint64_t shadowRange = hasSunShadows ? shadowData.Size : kShadowPrefixBytes;

            const auto fogBuf =
                hasHeightFog ? (fogParams.Graph.IsValid() ? ctx.GetBuffer(fogParams.Graph) : fogParams.Buffer)
                             : dummyFogBuf;
            const uint64_t fogOff = hasHeightFog ? fogParams.Offset : dummyFogOffset;
            const uint64_t fogRange = hasHeightFog ? fogParams.Size : sizeof(Engine::Renderer::HeightFogParamsUBO);

            if (!atlasTex.IsValid() || !sceneColorTex.IsValid() || !sceneDepthTex.IsValid() ||
                !planarTex.IsValid() || !skyTex.IsValid() ||
                !shadowTex.IsValid() || !shadowBuf.IsValid() || !fogBuf.IsValid())
            {
                return;
            }

            cl->SetPipeline(pipe);
            cl->SetViewport(0.0f, 0.0f, static_cast<float>(vpW), static_cast<float>(vpH));
            cl->SetScissor(0, 0, vpW, vpH);

            for (const auto& item : drawItems)
            {
                const auto rippleTex = ctx.GetTexture(item.RippleRG);
                const auto wavesTex = ctx.GetTexture(item.RainRG);
                if (!rippleTex.IsValid() || !wavesTex.IsValid())
                    continue;
                auto ds = dev->CreateDescriptorSet(set0Desc);
                if (!ds.IsValid())
                    continue;
                dev->UpdateCombinedImageSamplerBinding(ds, 0u, atlasTex, linearRepeatSampler);
                dev->UpdateCombinedImageSamplerBinding(ds, 1u, sceneColorTex, linearClampSampler);
                dev->UpdateCombinedImageSamplerBinding(ds, 2u, sceneDepthTex, pointClampSampler);
                dev->UpdateCombinedImageSamplerBinding(ds, 3u, planarTex, linearClampSampler);
                dev->UpdateCombinedImageSamplerBinding(ds, 4u, shadowTex, shadowSampler);
                dev->UpdateCombinedImageSamplerBinding(ds, 5u, skyTex, linearClampSampler);
                dev->UpdateCombinedImageSamplerBinding(ds, 6u, rippleTex, linearClampSampler);
                dev->UpdateCombinedImageSamplerBinding(ds, 12u, wavesTex, linearClampSampler);
                dev->UpdateBufferBinding(ds, 7u, viewParams.Buffer, viewParams.Offset, viewParams.Size);
                dev->UpdateBufferBinding(ds, 8u, item.Buffer, item.Offset, sizeof(LakeParamsGPU));
                dev->UpdateStorageBufferBinding(ds, 9u, exposureHistory.Buffer,
                                                exposureHistory.Offset, exposureHistory.Size);
                dev->UpdateBufferBinding(ds, 10u, shadowBuf, shadowOff, shadowRange);
                dev->UpdateBufferBinding(ds, 11u, fogBuf, fogOff, fogRange);
                cl->BindDescriptorSet(0u, ds, pipe);
                cl->Draw(item.VertexCount, 1u, 0u, 0u);
            }
        });

    if (canResolveColor && lakePass.IsValid())
    {
        const auto resolveView = Engine::Renderer::Pipeline::MsaaResolveViewBuffersFor(
            viewParams, exposureHistory, d.Services.GetDefaultPlaceholderBuffer());
        Rendering::Passes::AddMsaaColorResolvePassRG(
            d.Frame, d.ViewColor, d.ViewResolve, d.ViewBloomSampleDelta, resolveView,
            d.PassName("LakeColorResolve").c_str());
    }

    // Underwater overlay pass when the active camera sits inside & below an active lake's surface.
    if (mainCam && lakePass.IsValid())
    {
        const LakeSnapshot* submergedLake = nullptr;
        float submergedDepth = 0.0f;
        for (const auto& snap : lakes)
        {
            if (!snap.Surface.UnderwaterTint)
                continue;
            float lx = 0.0f, lz = 0.0f, fade = 0.0f, shoreDist = 0.0f;
            if (!EvaluateFootprintAtWorldXZ(snap, focusPosWS.x, focusPosWS.z, lx, lz, fade, shoreDist))
                continue;
            const float depth = snap.Center.y - focusPosWS.y;
            if (depth >= -0.06f && (!submergedLake || depth > submergedDepth))
            {
                submergedLake = &snap;
                submergedDepth = std::max(0.0f, depth);
            }
        }

        if (submergedLake && EnsureUnderwaterPipeline(*device))
        {
            const RenderGraph::RGTexture underwaterSource = canResolveColor ? d.ViewResolve : colorTarget;
            const auto underwaterGrabRG = m_UnderwaterGrab.DeclareForView(d, underwaterSource);
            const auto uwAlloc = d.Frame.AllocUpload(sizeof(LakeUnderwaterParamsGPU), 256u);
            if (underwaterGrabRG.IsValid() && uwAlloc.Valid())
            {
                FillUnderwaterParamsGPU(*submergedLake, lighting, focusPosWS, submergedDepth,
                                        *static_cast<LakeUnderwaterParamsGPU*>(uwAlloc.Ptr));
                const GraphicsPipelineId uwPipeId = m_UnderwaterPipelineId;
                const DescriptorSetDesc uwSet0Desc = m_UnderwaterSet0Desc;
                const BufferHandle uwBuf = uwAlloc.Buffer;
                const uint64_t uwOff = uwAlloc.Offset;

                const auto uwPass = d.Frame.AddPass(
                    d.PassName("LakeUnderwater").c_str(), PassPhase::kDefault,
                    [&](RenderGraph::RGPassBuilder& p)
                    {
                        p.UsePipeline(uwPipeId);
                        p.Read(underwaterGrabRG, RenderGraph::RGTextureRead::Sampled);
                        p.Read(depthFallbackRG, RenderGraph::RGTextureRead::Sampled);
                        p.Read(atlasRG, RenderGraph::RGTextureRead::SampledVertex);
                        if (exposureHistory.Graph.IsValid())
                            p.Read(exposureHistory.Graph, RenderGraph::RGBufferRead::Storage);
                        p.AttachColor(0u, colorTarget,
                                      {.Load = RenderGraph::RGLoadOp::Load, .Store = RenderGraph::RGStoreOp::Store});
                    },
                    [underwaterGrabRG,
                     depthFallbackRG,
                     atlasRG,
                     viewParams,
                     exposureHistory,
                     uwBuf,
                     uwOff,
                     linearClampSampler,
                     linearRepeatSampler,
                     pointClampSampler,
                     vpW,
                     vpH,
                     uwPipeId,
                     uwSet0Desc](RenderGraph::RGContext& ctx)
                    {
                        auto* dev = ctx.GetDevice();
                        auto* cl = ctx.Cmd;
                        if (!dev || !cl)
                            return;
                        const auto pipe = ctx.GetOrCreatePipelineVariant(uwPipeId);
                        if (!pipe.IsValid())
                            return;
                        const auto sceneTex = ctx.GetTexture(underwaterGrabRG);
                        const auto depthTex = ctx.GetTexture(depthFallbackRG);
                        const auto atlasTex = ctx.GetTexture(atlasRG);
                        if (!sceneTex.IsValid() || !depthTex.IsValid() || !atlasTex.IsValid())
                            return;

                        auto ds = dev->CreateDescriptorSet(uwSet0Desc);
                        if (!ds.IsValid())
                            return;
                        dev->UpdateCombinedImageSamplerBinding(ds, 0u, sceneTex, linearClampSampler);
                        dev->UpdateCombinedImageSamplerBinding(ds, 1u, depthTex, pointClampSampler);
                        dev->UpdateCombinedImageSamplerBinding(ds, 2u, atlasTex, linearRepeatSampler);
                        dev->UpdateBufferBinding(ds, 7u, viewParams.Buffer, viewParams.Offset, viewParams.Size);
                        dev->UpdateBufferBinding(ds, 8u, uwBuf, uwOff, sizeof(LakeUnderwaterParamsGPU));
                        dev->UpdateStorageBufferBinding(ds, 9u, exposureHistory.Buffer,
                                                        exposureHistory.Offset, exposureHistory.Size);
                        cl->SetPipeline(pipe);
                        cl->SetViewport(0.0f, 0.0f, static_cast<float>(vpW), static_cast<float>(vpH));
                        cl->SetScissor(0, 0, vpW, vpH);
                        cl->BindDescriptorSet(0u, ds, pipe);
                        cl->Draw(3u, 1u, 0u, 0u);
                    });

                if (canResolveColor && uwPass.IsValid())
                {
                    const auto resolveView = Engine::Renderer::Pipeline::MsaaResolveViewBuffersFor(
                        viewParams, exposureHistory, d.Services.GetDefaultPlaceholderBuffer());
                    Rendering::Passes::AddMsaaColorResolvePassRG(
                        d.Frame, d.ViewColor, d.ViewResolve, d.ViewBloomSampleDelta, resolveView,
                        d.PassName("LakeUnderwaterResolve").c_str());
                }
            }
        }
    }
}

} // namespace GameEngine::Ocean
