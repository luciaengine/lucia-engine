// Adapted from felixpy/tailfin (MIT License, Copyright (c) 2026 Felix Yang).

#include "Engine/Rendering/Pipeline/Nodes/VolumetricCloudsParamsUploadNode.h"

#include "Engine/Rendering/FogSunLightingResolver.h"
#include "Engine/Rendering/Pipeline/RenderPipeline.h"
#include "Engine/Rendering/RenderOrigin.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/TailfinCloudNoise.h"
#include "Engine/Rendering/VolumetricCloudsParamsUBO.h"
#include "Engine/Weather/LightningFeature.h"
#include "Mathematics/Interpolation.h"
#include "Mathematics/WorldPosition.h"

#include <algorithm>
#include <cmath>
#include <nlohmann/json.hpp>

namespace GameEngine::Engine::Renderer::Pipeline::Nodes
{
using namespace ::GameEngine::Rendering;

namespace
{
// Hashes sun and cloud volume lighting inputs only (excluding camera motion/noise origin)
// so pure camera movement stays Converged while sun/weather scrubbing triggers fast preview -> refine.
uint64_t HashCloudLightingDigest(const VolumetricCloudsParamsUBO& ubo)
{
    uint64_t h = 14695981039346656037ull;
    h = MixQuantizedSkyDigest(h, ubo.sunDirX, 1e-3f);
    h = MixQuantizedSkyDigest(h, ubo.sunDirY, 1e-3f);
    h = MixQuantizedSkyDigest(h, ubo.sunDirZ, 1e-3f);
    h = MixQuantizedSkyDigest(h, ubo.sunColorR, 5e-3f);
    h = MixQuantizedSkyDigest(h, ubo.sunColorG, 5e-3f);
    h = MixQuantizedSkyDigest(h, ubo.sunColorB, 5e-3f);
    h = MixQuantizedSkyDigest(h, ubo.sunIntensity, 1e-2f);
    h = MixQuantizedSkyDigest(h, ubo.densityMultiplier, 5e-3f);
    h = MixQuantizedSkyDigest(h, ubo.densityOffset, 1e-2f);
    h = MixQuantizedSkyDigest(h, ubo.cloudScale, 5e-3f);
    h = MixQuantizedSkyDigest(h, ubo.altitude, 1.0f);
    h = MixQuantizedSkyDigest(h, ubo.thickness, 1.0f);
    return h;
}
} // namespace

bool VolumetricCloudsParamsUploadNode::Initialize(std::string nodeId, std::string nodeJson,
                                                  std::string* outError)
{
    m_Id = std::move(nodeId);
    m_Json = std::move(nodeJson);

    try
    {
        auto j = nlohmann::json::parse(m_Json);
        if (j.is_object() && j.contains("buffer") && j["buffer"].is_string())
            m_BufferRef = j["buffer"].get<std::string>();
    }
    catch (const std::exception& e)
    {
        if (outError)
            *outError = std::string("JSON parse failed: ") + e.what();
        return false;
    }

    return true;
}

void VolumetricCloudsParamsUploadNode::DeclareForView(ViewDeclare& d)
{
    const PostProcessSettings& pp =
        d.Services.GetEffectivePostProcessSettings(d.View.id, d.View.worldId);
    // No clouds: no ring allocation and no light resolve. Every consumer of
    // this buffer carries the same gate, so publishing nothing is inert.
    if (!pp.IsVolumetricCloudsActive())
        return;

    // Dissolved into the upload ring: settings resolved + written at
    // declaration; no pass, no graph declaration (host-coherent).
    auto alloc = d.Frame.AllocUpload<VolumetricCloudsParamsUBO>();
    if (!alloc.Valid())
        return;

    VolumetricCloudsParamsUBO ubo{};
    FillVolumetricCloudsParamsUBO(pp, ubo);

    Mathematics::Vector3Int renderOriginSector{};
    const CameraData* camera = d.Services.Views().FindCameraData(d.View.cameraId);
    if (camera)
    {
        renderOriginSector = CameraRenderOriginSector(*camera);
        FillVolumetricCloudsNoiseOrigin(renderOriginSector, ubo);
    }

    const ActiveWorldLightning lightning = LightningFeature::Get().GetActiveState(d.View.worldId);
    if (lightning.Flash.Active && lightning.Flash.IlluminanceLux > 1.0f)
    {
        const double sectorSize = Mathematics::kWorldSectorSize;
        const double originX = static_cast<double>(renderOriginSector.X) * sectorSize;
        const double originY = static_cast<double>(renderOriginSector.Y) * sectorSize;
        const double originZ = static_cast<double>(renderOriginSector.Z) * sectorSize;
        ubo.lightningPosX = static_cast<float>(static_cast<double>(lightning.Flash.CloudOriginWS.x) - originX);
        ubo.lightningPosY = static_cast<float>(static_cast<double>(lightning.Flash.CloudOriginWS.y) - originY);
        ubo.lightningPosZ = static_cast<float>(static_cast<double>(lightning.Flash.CloudOriginWS.z) - originZ);
        ubo.lightningRadius = 4500.0f;
        ubo.lightningColorR = 0.78f;
        ubo.lightningColorG = 0.88f;
        ubo.lightningColorB = 1.0f;
        ubo.lightningIntensity = std::clamp(lightning.Flash.IlluminanceLux / 8000.0f, 0.0f, 4.0f);
        Mathematics::Vector3 boltAxis = lightning.Flash.GroundTargetWS - lightning.Flash.CloudOriginWS;
        const float axisLenSq = boltAxis.LengthSquared();
        if (axisLenSq > 1.0e-4f)
            boltAxis = boltAxis / std::sqrt(axisLenSq);
        else
            boltAxis = Mathematics::Vector3(0.0f, -1.0f, 0.0f);
        ubo.lightningAxisX = boltAxis.x;
        ubo.lightningAxisY = boltAxis.y;
        ubo.lightningAxisZ = boltAxis.z;
    }

    const ResolvedFogSun fallback{Mathematics::Vector3(ubo.sunDirX, ubo.sunDirY, ubo.sunDirZ),
                                  ColorLinear(ubo.sunColorR, ubo.sunColorG, ubo.sunColorB), ubo.sunIntensity};
    const ResolvedFogSun sun = ResolveFogSunLighting(
        d.Services, d.View.id, /*trackDirectionalLight*/ true, /*sunIntensityScale*/ 1.0f, fallback);
    ubo.sunDirX = sun.Direction.x;
    ubo.sunDirY = sun.Direction.y;
    ubo.sunDirZ = sun.Direction.z;

    const float animTime = d.Services.GetShaderAnimationTimeSeconds();
    ubo.shaderAnimationTime = animTime;

    // Couple cloud advection to the shared world wind vector (trees + rain slant).
    // Fall back to the default diagonal drift when no world wind volume is active.
    const float effectiveSpeed = pp.CloudsTimeScale * pp.CloudsBaseSpeed;
    double driftDirX = 80.0;
    double driftDirZ = -56.0;
    if (const auto* ww = d.Services.FindWorldWeatherWind(d.View.worldId); ww && ww->Count[0] >= 1.0f)
    {
        const float wx = ww->Volumes[0].VelocityWeight[0];
        const float wz = ww->Volumes[0].VelocityWeight[2];
        const float speed = std::hypot(wx, wz);
        if (speed > 1e-4f)
        {
            const float advectScale = 48.0f + std::min(speed, 25.0f) * 2.2f;
            driftDirX = -static_cast<double>(wx / speed) * static_cast<double>(advectScale);
            driftDirZ = -static_cast<double>(wz / speed) * static_cast<double>(advectScale);
        }
    }
    const double windMetersX = static_cast<double>(animTime) * static_cast<double>(effectiveSpeed) * driftDirX;
    const double windMetersZ = static_cast<double>(animTime) * static_cast<double>(effectiveSpeed) * driftDirZ;

    const double sectorSize = Mathematics::kWorldSectorSize;
    const double originX = static_cast<double>(renderOriginSector.X) * sectorSize;
    const double originZ = static_cast<double>(renderOriginSector.Z) * sectorSize;
    const double camWorldX = camera ? camera->Eye.X : 0.0;
    const double camWorldY = camera ? camera->Eye.Y : 0.0;
    const double camWorldZ = camera ? camera->Eye.Z : 0.0;

    // Convert Lucia's relative world positions into Tailfin weather coordinates:
    // pWeather.xz = rayPosRel.xz + windOffsetRelXZ == worldPos.xz + windMetersXZ.
    ubo.windOffsetRelX = static_cast<float>(originX + windMetersX);
    ubo.windOffsetRelZ = static_cast<float>(originZ + windMetersZ);

    // Snap cascade centers in weather world space so overlapping regions keep identical texel centers.
    constexpr double kNearSnap = static_cast<double>(kTailfinNearCascadeSpacing) * 16.0;
    constexpr double kFarSnap = static_cast<double>(kTailfinFarCascadeSpacing) * 16.0;
    const double camWeatherX = camWorldX + windMetersX;
    const double camWeatherZ = camWorldZ + windMetersZ;
    ubo.nearCenterRelX = static_cast<float>(std::round(camWeatherX / kNearSnap) * kNearSnap);
    ubo.nearCenterRelZ = static_cast<float>(std::round(camWeatherZ / kNearSnap) * kNearSnap);
    ubo.farCenterRelX = static_cast<float>(std::round(camWeatherX / kFarSnap) * kFarSnap);
    ubo.farCenterRelZ = static_cast<float>(std::round(camWeatherZ / kFarSnap) * kFarSnap);

    const float altMeters = static_cast<float>(std::max(0.0, camWorldY));
    ubo.earthHorizonDip =
        std::sqrt(static_cast<float>(2.0 * static_cast<double>(altMeters) / kTailfinEarthRadiusM));

    // Temporal frame / subpixel jitter / angular motion / per-frame wind delta.
    const uint32_t viewKey = static_cast<uint32_t>(d.View.id);
    ViewTemporalState& ts = m_ViewTemporal.GetOrInsert(viewKey);
    const uint32_t frameIdx = ts.FrameIndex;
    ts.FrameIndex = (frameIdx + 1u) % 4096u;
    ubo.temporalFrame = static_cast<float>(frameIdx);
    GetTailfinCloudSubpixel(frameIdx, ubo.subpixelX, ubo.subpixelY);

    if (ts.HasLastWind)
    {
        ubo.windAdvectStepX = static_cast<float>(windMetersX) - ts.LastWindX;
        ubo.windAdvectStepZ = static_cast<float>(windMetersZ) - ts.LastWindZ;
    }
    ts.LastWindX = static_cast<float>(windMetersX);
    ts.LastWindZ = static_cast<float>(windMetersZ);
    ts.HasLastWind = true;

    if (camera)
    {
        float rotMotion = 0.0f;
        const auto& m = camera->viewRel.GetGLM();
        const Mathematics::Vector3 fwd =
            Mathematics::Vector3(m[0][2], m[1][2], m[2][2]).NormalizeOrZero();
        if (ts.HasLastForward && fwd.LengthSquared() > 1e-6f && ts.LastForward.LengthSquared() > 1e-6f)
        {
            const float cosAngle = std::clamp(Mathematics::Vector3::Dot(fwd, ts.LastForward), -1.0f, 1.0f);
            const float turn = std::acos(cosAngle);
            rotMotion = Math::Clamp01(turn / 0.02f);
        }
        ts.LastForward = fwd;
        ts.HasLastForward = true;

        float transMotion = 0.0f;
        if (ts.HasLastCamPos)
        {
            const double dx = camWorldX - ts.LastCamX;
            const double dy = camWorldY - ts.LastCamY;
            const double dz = camWorldZ - ts.LastCamZ;
            const float posDelta = static_cast<float>(std::sqrt(dx * dx + dy * dy + dz * dz));
            const float refDist = std::max(120.0f, std::abs(static_cast<float>(camWorldY) - ubo.cloudBase));
            transMotion = Math::Clamp01(posDelta / (refDist * 0.06f));
        }
        ts.LastCamX = camWorldX;
        ts.LastCamY = camWorldY;
        ts.LastCamZ = camWorldZ;
        ts.HasLastCamPos = true;

        ubo.motionFactor = std::max(rotMotion, transMotion);
    }

    // Update Tailfin sky/cloud palette in Lucia's scene-linear radiance units.
    static constexpr float kRadToDeg = 180.0f / 3.14159265359f;
    static constexpr float kCloudSunRadianceScale = 0.35f;
    const float sunElevationDeg = std::asin(std::clamp(sun.Direction.y, -1.0f, 1.0f)) * kRadToDeg;
    TailfinSkyPalette palette{};
    UpdateTailfinSkyPalette(palette, sunElevationDeg, altMeters, ubo.overcastMix, ubo.stormDarkening, 1.0f, 1.0f);

    const float radianceScale = std::max(sun.Intensity, 0.15f) * kCloudSunRadianceScale;
    const float sunBoost = std::clamp(palette.SunLightIntensity / 3.1f, 0.75f, 1.25f);
    const float ambientScale = std::clamp(palette.HemiIntensity * 0.66f, 0.48f, 0.80f);
    const float cloudAmbientScale = radianceScale * ambientScale;
    ubo.sunColorR = sun.Color.r;
    ubo.sunColorG = sun.Color.g;
    ubo.sunColorB = sun.Color.b;
    ubo.sunIntensity = sun.Intensity * kCloudSunRadianceScale * sunBoost;

    ubo.zenithColorR = palette.ZenithColor.r * radianceScale;
    ubo.zenithColorG = palette.ZenithColor.g * radianceScale;
    ubo.zenithColorB = palette.ZenithColor.b * radianceScale;
    ubo.midSkyColorR = palette.MidSkyColor.r * radianceScale;
    ubo.midSkyColorG = palette.MidSkyColor.g * radianceScale;
    ubo.midSkyColorB = palette.MidSkyColor.b * radianceScale;
    ubo.horizonColorR = palette.HorizonColor.r * radianceScale;
    ubo.horizonColorG = palette.HorizonColor.g * radianceScale;
    ubo.horizonColorB = palette.HorizonColor.b * radianceScale;
    ubo.horizonWarmColorR = palette.HorizonWarmColor.r * radianceScale;
    ubo.horizonWarmColorG = palette.HorizonWarmColor.g * radianceScale;
    ubo.horizonWarmColorB = palette.HorizonWarmColor.b * radianceScale;
    ubo.cloudTopAmbientR = palette.CloudTopAmbient.r * cloudAmbientScale;
    ubo.cloudTopAmbientG = palette.CloudTopAmbient.g * cloudAmbientScale;
    ubo.cloudTopAmbientB = palette.CloudTopAmbient.b * cloudAmbientScale;
    ubo.cloudBaseAmbientR = palette.CloudBaseAmbient.r * cloudAmbientScale;
    ubo.cloudBaseAmbientG = palette.CloudBaseAmbient.g * cloudAmbientScale;
    ubo.cloudBaseAmbientB = palette.CloudBaseAmbient.b * cloudAmbientScale;
    ubo.groundBounceColorR = palette.GroundBounceColor.r * cloudAmbientScale;
    ubo.groundBounceColorG = palette.GroundBounceColor.g * cloudAmbientScale;
    ubo.groundBounceColorB = palette.GroundBounceColor.b * cloudAmbientScale;

    const ProgressiveSkyRefineDecision refine =
        m_ViewRefine.GetOrInsert(viewKey).Advance(HashCloudLightingDigest(ubo));
    const float baseStepSize = std::max(ubo.stepSize, 0.5f);
    ApplyProgressiveRefineToCloudParams(refine, ubo.stepSize, ubo.historyWeight, ubo.numStepsLight);
    const float refineScale = std::clamp(ubo.stepSize / baseStepSize, 1.0f, 3.0f);
    ubo.marchStepScale = std::clamp(ubo.marchStepScale * refineScale, 0.45f, 3.0f);

    *alloc.Ptr = ubo;
    d.PublishBuffer(m_BufferRef,
                    {alloc.Buffer, alloc.Offset, sizeof(VolumetricCloudsParamsUBO), /*Graph*/ {}});
}

} // namespace GameEngine::Engine::Renderer::Pipeline::Nodes
