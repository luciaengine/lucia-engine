#include "Ocean/Systems/LakeExtractionSystem.h"

#include "Components/Rendering/Lake.h"
#include "Components/Rendering/Light.h"
#include "Components/Rendering/LightPhotometry.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/SkyRenderFeature.h"
#include "Ocean/LakeRenderFeature.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace GameEngine::Ocean
{
namespace
{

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

} // namespace

void LakeExtractionSystem::Update(ECS::World& world, float32 deltaTime)
{
    if (!m_Services)
        return;

    m_Time += std::max(0.0f, deltaTime);

    std::vector<LakeSnapshot> lakes;
    world.Query<ECS::Read<Components::LakeSurface>, ECS::Read<Components::WorldTransform>>()
        .Without<ECS::Disabled>()
        .Each(
            [&](ECS::EntityHandle entity, const Components::LakeSurface& lake,
                const Components::WorldTransform& transform)
            {
                const Mathematics::Vector3 scale = ResolveScale(transform);
                LakeSnapshot snap{};
                snap.EntityBits = entity.Bits();
                snap.Center = {static_cast<float>(transform.Position.X),
                               static_cast<float>(transform.Position.Y),
                               static_cast<float>(transform.Position.Z)};
                snap.YawRadians = ResolveYawRadians(transform);
                snap.ScaledHalfExtents = {std::abs(lake.HalfExtents.x * scale.x),
                                          std::abs(lake.HalfExtents.y * scale.z)};
                snap.Surface = lake;
                lakes.push_back(snap);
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

    feature->SyncLakes(*m_Services, world.GetWorldId(), lakes, lighting);
}

} // namespace GameEngine::Ocean
