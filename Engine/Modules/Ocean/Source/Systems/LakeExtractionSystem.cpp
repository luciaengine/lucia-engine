#include "Ocean/Systems/LakeExtractionSystem.h"

#include "Components/Rendering/Lake.h"
#include "Components/Rendering/Light.h"
#include "Components/Rendering/LightPhotometry.h"
#include "Components/Spline/SplineComponent.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/SkyRenderFeature.h"
#include "Ocean/LakeRenderFeature.h"
#include "Ocean/RainImpact.h"
#include "Ocean/LakeSimulationMath.h"
#include "Spline/SplineData.h"
#include "Spline/SplineEvaluator.h"
#include "SplineECS/SplineService.h"
#include "WindECS/Systems/SceneWindSystem.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

namespace GameEngine::Ocean
{
namespace
{
constexpr float kRadToDeg = 57.2957795130823208768f;

Mathematics::Vector3 ResolveScale(const Components::WorldTransform& transform)
{
    const glm::mat3& m = transform.Basis.GetGLM();
    const float sx = glm::length(m[0]);
    const float sy = glm::length(m[1]);
    const float sz = glm::length(m[2]);
    return {sx > 1e-6f ? sx : 1.0f, sy > 1e-6f ? sy : 1.0f, sz > 1e-6f ? sz : 1.0f};
}

float ResolveYawRadians(const Components::WorldTransform& transform)
{
    const glm::mat3& m = transform.Basis.GetGLM();
    const glm::vec3 xAxis = m[0];
    const float len = std::hypot(xAxis.x, xAxis.z);
    if (len < 1e-5f)
        return 0.0f;
    return std::atan2(xAxis.z / len, xAxis.x / len);
}

void ExtractSplinePolygon(ECS::World& world,
                          ECS::EntityHandle entity,
                          const Components::WorldTransform& transform,
                          float yawRadians,
                          float edgeFeather,
                          LakeSnapshot& snap)
{
    if (snap.Surface.Shape != Components::LakeShape::Spline)
        return;

    const auto* splineComp = world.GetComponent<Components::SplineComponent>(entity);
    auto* splineService = SplineECS::SplineService::TryGet();
    if (!splineComp || !splineService)
        return;

    const Spline::SplineData* data = splineService->GetSplineData(
        SplineECS::SplineHandle(splineComp->SplineDataIndex, splineComp->SplineDataGeneration));
    if (!data || data->Points.size() < 3u || data->TotalArcLength <= 1e-3f)
        return;

    const uint32_t sampleCount = std::clamp<uint32_t>(
        static_cast<uint32_t>(std::ceil(data->TotalArcLength / 2.5f)),
        8u,
        kMaxLakeSplinePolygonPoints);
    std::vector<Spline::SplineFrame> frames;
    Spline::SampleUniform(*data, sampleCount, frames);
    if (frames.size() < 3u)
        return;

    const glm::mat3& basis = transform.Basis.GetGLM();
    const float cYaw = std::cos(yawRadians);
    const float sYaw = std::sin(yawRadians);

    float minX = std::numeric_limits<float>::max();
    float maxX = std::numeric_limits<float>::lowest();
    float minZ = std::numeric_limits<float>::max();
    float maxZ = std::numeric_limits<float>::lowest();

    snap.SplinePolygonLocalXZ.clear();
    snap.SplinePolygonLocalXZ.reserve(std::min<size_t>(frames.size(), kMaxLakeSplinePolygonPoints));
    for (size_t i = 0; i < frames.size() && snap.SplinePolygonLocalXZ.size() < kMaxLakeSplinePolygonPoints; ++i)
    {
        const glm::vec3 worldOffset = basis * glm::vec3(frames[i].Position.x, frames[i].Position.y, frames[i].Position.z);
        const float lx = cYaw * worldOffset.x + sYaw * worldOffset.z;
        const float lz = -sYaw * worldOffset.x + cYaw * worldOffset.z;
        snap.SplinePolygonLocalXZ.emplace_back(lx, lz);
        minX = std::min(minX, lx);
        maxX = std::max(maxX, lx);
        minZ = std::min(minZ, lz);
        maxZ = std::max(maxZ, lz);
    }

    if (snap.SplinePolygonLocalXZ.size() >= 3u)
    {
        const float pad = std::max(0.5f, std::clamp(edgeFeather, 0.0f, 0.5f) * 8.0f);
        snap.LocalBoundsCenterXZ = {0.5f * (minX + maxX), 0.5f * (minZ + maxZ)};
        snap.ScaledHalfExtents = {std::max(0.5f, 0.5f * (maxX - minX) + pad),
                                  std::max(0.5f, 0.5f * (maxZ - minZ) + pad)};
    }
}

} // namespace

bool LakeExtractionSystem::HasScheduledWork(ECS::World& world)
{
    if (m_HoldsLakes)
        return true;
    return world.Query<ECS::Read<Components::LakeSurface>>().Count() != 0u;
}

void LakeExtractionSystem::Update(ECS::World& world, float32 deltaTime)
{
    if (!m_Services)
        return;

    m_Time += std::max(0.0f, deltaTime);

    const Wind::WindQuery sceneWind = WindECS::SceneWindQuery(world);

    std::vector<LakeSnapshot> lakes;
    world.Query<ECS::Read<Components::LakeSurface>, ECS::Read<Components::WorldTransform>>()
        .Without<ECS::Disabled>()
        .Each(
            [&](ECS::EntityHandle entity, const Components::LakeSurface& lake,
                const Components::WorldTransform& transform)
            {
                const Mathematics::Vector3 scale = ResolveScale(transform);
                const float yawRadians = ResolveYawRadians(transform);
                LakeSnapshot snap{};
                snap.EntityBits = entity.Bits();
                snap.Center = {static_cast<float>(transform.Position.X),
                               static_cast<float>(transform.Position.Y),
                               static_cast<float>(transform.Position.Z)};
                snap.YawRadians = yawRadians;
                snap.ScaledHalfExtents = {std::abs(lake.HalfExtents.x * scale.x),
                                          std::abs(lake.HalfExtents.y * scale.z)};
                snap.Surface = lake;

                if (lake.UseSceneWind)
                {
                    const Wind::WindSample ws = sceneWind.SampleMean(transform.Position);
                    const float speed = std::hypot(ws.Velocity.x, ws.Velocity.z);
                    snap.Surface.WindSpeed = std::clamp(speed / 8.0f, 0.0f, 3.0f);
                    if (speed > 1e-3f)
                        snap.Surface.WindDirectionDegrees = std::atan2(ws.Velocity.z, ws.Velocity.x) * kRadToDeg;
                }

                ExtractSplinePolygon(world, entity, transform, yawRadians, lake.EdgeFeather, snap);
                lakes.push_back(std::move(snap));
            });

    auto* feature = m_Services->GetFeature<LakeRenderFeature>();
    if (lakes.empty() && !m_HoldsLakes && !feature)
        return;
    if (!feature)
        feature = &m_Services->EnsureFeature<LakeRenderFeature>();

    if (lakes.empty())
    {
        if (m_HoldsLakes)
        {
            feature->ClearWorld(world.GetWorldId());
            m_HoldsLakes = false;
        }
        return;
    }
    m_HoldsLakes = true;

    LakeLightingState lighting{};
    lighting.TimeSeconds = m_Time;

    bool foundSun = false;
    world.Query<ECS::Read<Components::Light>, ECS::Read<Components::WorldTransform>>()
        .Each(
            [&](ECS::EntityHandle, const Components::Light& light,
                const Components::WorldTransform& wt)
            {
                if (foundSun || !light.CastsLight ||
                    light.Type != Components::LightType::Directional)
                {
                    return;
                }
                foundSun = true;
                const Mathematics::Vector3 toSun = Mathematics::Vector3(wt.Basis[2]) * -1.0f;
                const float len = std::max(1e-6f, toSun.Length());
                lighting.SunDirToLight = toSun * (1.0f / len);
                float sunColor[3]{};
                float sunIntensity = 0.0f;
                Components::ResolveLightColorIntensity(light, sunColor, sunIntensity);
                lighting.SunColor = {sunColor[0] * sunIntensity,
                                     sunColor[1] * sunIntensity,
                                     sunColor[2] * sunIntensity};
            });

    if (const auto* sky = m_Services->GetFeature<Engine::Renderer::SkyRenderFeature>();
        sky && sky->HasActiveSettings())
    {
        const auto& s = sky->GetSettings();
        if (!foundSun)
        {
            const Mathematics::Vector3 sd{s.scatteringSunDir[0], s.scatteringSunDir[1], s.scatteringSunDir[2]};
            const float len = sd.Length();
            if (len > 1e-4f)
            {
                lighting.SunDirToLight = sd * (1.0f / len);
                const float si = std::max(0.2f, s.sunSourceIntensity);
                lighting.SunColor = {si, si * 0.97f, si * 0.92f};
            }
        }
        if (s.skyMode == 1u)
        {
            lighting.SkyHorizon = {s.gradientSkyHorizonColor.r,
                                   s.gradientSkyHorizonColor.g,
                                   s.gradientSkyHorizonColor.b};
            lighting.SkyZenith = {s.gradientSkyTopColor.r,
                                  s.gradientSkyTopColor.g,
                                  s.gradientSkyTopColor.b};
        }
        else
        {
            const float sunScale = std::max({lighting.SunColor.x, lighting.SunColor.y, lighting.SunColor.z, 1.0f});
            const float skyScale = sunScale * 0.08f;
            lighting.SkyHorizon = {0.48f * skyScale, 0.58f * skyScale, 0.66f * skyScale};
            lighting.SkyZenith = {0.16f * skyScale, 0.29f * skyScale, 0.48f * skyScale};
        }
    }
    else
    {
        const float sunScale = std::max({lighting.SunColor.x, lighting.SunColor.y, lighting.SunColor.z, 1.0f});
        const float skyScale = sunScale * 0.28f;
        lighting.SkyHorizon = {0.48f * skyScale, 0.58f * skyScale, 0.66f * skyScale};
        lighting.SkyZenith = {0.16f * skyScale, 0.29f * skyScale, 0.48f * skyScale};
    }

    const RainFrame rain(world, *m_Services, deltaTime, m_LastRainTime);
    feature->SyncLakes(*m_Services, world.GetWorldId(), lakes, lighting, &rain, deltaTime);
}

} // namespace GameEngine::Ocean
