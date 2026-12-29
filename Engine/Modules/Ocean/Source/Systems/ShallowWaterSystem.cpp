#include "Ocean/Systems/ShallowWaterSystem.h"
#include "Ocean/RainImpact.h"

#include "Components/Rendering/Light.h"
#include "Components/Rendering/LightPhotometry.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Rendering/ShallowWater.h"
#include "Components/Rendering/WaterRipplePool.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/SkyRenderFeature.h"
#include "Ocean/ShallowWaterRenderFeature.h"
#include "PhysicsECS/Components/BoxColliderShape.h"
#include "PhysicsECS/Components/CapsuleColliderShape.h"
#include "PhysicsECS/Components/CharacterController.h"
#include "PhysicsECS/Components/PhysicsBody.h"
#include "PhysicsECS/Components/SphereColliderShape.h"
#include "Types/FlatSet.h"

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
    return (len < 1e-5f) ? 0.0f : std::atan2(xAxis.z / len, xAxis.x / len);
}

float EstimateBodyRadius(ECS::World& world, ECS::EntityHandle entity,
                         const Components::WorldTransform& transform, float fallbackRadius)
{
    const Mathematics::Vector3 scale = ResolveScale(transform);
    const float maxXZ = std::max(scale.x, scale.z);
    if (const auto* sphere = world.GetComponent<Components::SphereColliderShape>(entity))
        return std::max(0.05f, sphere->radius * maxXZ);
    if (const auto* capsule = world.GetComponent<Components::CapsuleColliderShape>(entity))
        return std::max(0.05f, capsule->radius * maxXZ);
    if (const auto* box = world.GetComponent<Components::BoxColliderShape>(entity))
        return std::max(0.05f, std::max(box->halfExtentsX * scale.x, box->halfExtentsZ * scale.z));
    if (const auto* cc = world.GetComponent<Components::CharacterController>(entity))
        return std::max(0.05f, cc->radius);
    if (const auto* splasher = world.GetComponent<Components::WaterRippleSplasher>(entity))
        return std::max(0.05f, splasher->SplashRadius);
    if (world.GetComponent<Components::MeshRenderer>(entity) != nullptr)
        return std::max(0.05f, 0.5f * maxXZ);
    return std::max(0.05f, fallbackRadius);
}

bool NearAnyShallowWater(const std::vector<ShallowWaterSnapshot>& pools,
                         const Mathematics::Vector3& pos, float radius,
                         float& outWaterY, bool& outOversized)
{
    outOversized = false;
    bool hit = false;
    for (const auto& p : pools)
    {
        if (!p.Settings.AutoSplashPhysicsBodies)
            continue;
        const float minHalf = std::min(p.ScaledHalfExtents.x, p.ScaledHalfExtents.y);
        if (radius > minHalf * 0.85f)
        {
            outOversized = true;
            continue;
        }
        const float dx = pos.x - p.Center.x;
        const float dz = pos.z - p.Center.z;
        const float c = std::cos(p.YawRadians);
        const float s = std::sin(p.YawRadians);
        const float lx = c * dx + s * dz;
        const float lz = -s * dx + c * dz;
        if (std::abs(lx) <= p.ScaledHalfExtents.x + radius &&
            std::abs(lz) <= p.ScaledHalfExtents.y + radius &&
            std::abs(pos.y - p.Center.y) <= p.Settings.InteractionHeightBand + radius)
        {
            outWaterY = p.Center.y;
            hit = true;
            break;
        }
    }
    return hit;
}

} // namespace

bool ShallowWaterSystem::HasScheduledWork(ECS::World& world)
{
    if (m_HoldsBodies || !m_PrevBodies.Empty())
        return true;
    return world.Query<ECS::Read<Components::ShallowWater>>().Count() != 0u;
}

void ShallowWaterSystem::Update(ECS::World& world, float32 deltaTime)
{
    if (!m_Services)
        return;

    const float dt = std::max(0.0f, deltaTime);
    m_Time += dt;

    std::vector<ShallowWaterSnapshot> bodies;
    FlatSet<uint64_t> waterEntities;
    world.Query<ECS::Read<Components::ShallowWater>, ECS::Read<Components::WorldTransform>>()
        .Without<ECS::Disabled>()
        .Each([&](ECS::EntityHandle entity, const Components::ShallowWater& settings,
                  const Components::WorldTransform& transform)
              {
                  const Mathematics::Vector3 scale = ResolveScale(transform);
                  ShallowWaterSnapshot snap{};
                  snap.EntityBits = entity.Bits();
                  snap.Center = {static_cast<float>(transform.Position.X),
                                 static_cast<float>(transform.Position.Y),
                                 static_cast<float>(transform.Position.Z)};
                  snap.YawRadians = ResolveYawRadians(transform);
                  snap.ScaledHalfExtents = {std::abs(settings.HalfExtents.x * scale.x),
                                            std::abs(settings.HalfExtents.y * scale.z)};
                  snap.Settings = settings;
                  bodies.push_back(snap);
                  waterEntities.Insert(entity.Bits());
              });

    auto* feature = m_Services->GetFeature<ShallowWaterRenderFeature>();
    if (bodies.empty() && !m_HoldsBodies && !feature)
        return;
    if (!feature)
        feature = &m_Services->EnsureFeature<ShallowWaterRenderFeature>();

    if (bodies.empty())
    {
        if (m_HoldsBodies)
        {
            feature->ClearWorld(world.GetWorldId());
            m_PrevBodies.Clear();
            m_HoldsBodies = false;
        }
        return;
    }
    m_HoldsBodies = true;

    std::vector<ShallowWaterInteractor> interactors;
    FlatSet<uint64_t> seenEntities;
    const float invDt = (dt > 1.0e-4f) ? (1.0f / dt) : 60.0f;

    auto trackEntity = [&](ECS::EntityHandle entity, const Components::WorldTransform& transform, bool alwaysTrack)
    {
        const uint64_t bits = entity.Bits();
        if (waterEntities.Contains(bits) || seenEntities.Contains(bits))
            return;
        seenEntities.Insert(bits);

        const Mathematics::Vector3 pos{static_cast<float>(transform.Position.X),
                                       static_cast<float>(transform.Position.Y),
                                       static_cast<float>(transform.Position.Z)};
        const float radius = EstimateBodyRadius(world, entity, transform, bodies.front().Settings.BodyRadius);
        float waterY = bodies.front().Center.y;
        bool oversized = false;
        const bool inZone = NearAnyShallowWater(bodies, pos, radius, waterY, oversized);

        auto* prev = m_PrevBodies.Find(bits);
        if (!prev)
        {
            m_PrevBodies.InsertOrAssign(bits, PrevBodyState{pos});
            if (alwaysTrack && inZone && !oversized)
                interactors.push_back({bits, pos, {0.0f, 0.0f, 0.0f}, std::min(radius, 2.0f), false});
            return;
        }

        const Mathematics::Vector3 vel = (pos - prev->Pos) * invDt;
        const float speedSq = vel.x * vel.x + vel.y * vel.y + vel.z * vel.z;
        const bool entered = (prev->Pos.y > waterY + 0.02f) && (pos.y <= waterY + radius * 0.5f) && (vel.y < -0.15f);
        prev->Pos = pos;

        if (!inZone || oversized)
            return;
        if (!alwaysTrack && speedSq < 0.0025f && !entered)
            return;

        interactors.push_back({bits, pos, vel, std::min(radius, 2.0f), entered});
    };

    // Priority 1: physics bodies, character controllers, and explicit splashers (also get meniscus/shadow).
    world.Query<ECS::Read<Components::PhysicsBody>, ECS::Read<Components::WorldTransform>>()
        .Without<ECS::Disabled>()
        .Each([&](ECS::EntityHandle e, const Components::PhysicsBody&, const Components::WorldTransform& wt)
              { trackEntity(e, wt, true); });
    world.Query<ECS::Read<Components::CharacterController>, ECS::Read<Components::WorldTransform>>()
        .Without<ECS::Disabled>()
        .Each([&](ECS::EntityHandle e, const Components::CharacterController&, const Components::WorldTransform& wt)
              { trackEntity(e, wt, true); });
    world.Query<ECS::Read<Components::WaterRippleSplasher>, ECS::Read<Components::WorldTransform>>()
        .Without<ECS::Disabled>()
        .Each([&](ECS::EntityHandle e, const Components::WaterRippleSplasher&, const Components::WorldTransform& wt)
              { trackEntity(e, wt, true); });

    // Priority 2: any other moving mesh entity automatically deforms and splashes on contact.
    world.Query<ECS::Read<Components::MeshRenderer>, ECS::Read<Components::WorldTransform>>()
        .Without<ECS::Disabled>()
        .Each([&](ECS::EntityHandle e, const Components::MeshRenderer&, const Components::WorldTransform& wt)
              { trackEntity(e, wt, false); });

    m_PrevBodies.EraseIf([&seenEntities](uint64_t key, const PrevBodyState&) {
        return !seenEntities.Contains(key);
    });

    ShallowWaterLightingState lighting{};
    lighting.TimeSeconds = m_Time;
    bool foundSun = false;
    world.Query<ECS::Read<Components::Light>, ECS::Read<Components::WorldTransform>>()
        .Each([&](ECS::EntityHandle, const Components::Light& light, const Components::WorldTransform& wt)
              {
                  if (foundSun || !light.CastsLight || light.Type != Components::LightType::Directional)
                      return;
                  foundSun = true;
                  const Mathematics::Vector3 toSun = Mathematics::Vector3(wt.Basis[2]) * -1.0f;
                  const float len = std::max(1.0e-6f, toSun.Length());
                  lighting.SunDirToLight = toSun * (1.0f / len);
                  float sunColor[3]{};
                  float sunIntensity = 0.0f;
                  Components::ResolveLightColorIntensity(light, sunColor, sunIntensity);
                  lighting.SunColor = {sunColor[0] * sunIntensity, sunColor[1] * sunIntensity, sunColor[2] * sunIntensity};
              });

    if (const auto* sky = m_Services->GetFeature<Engine::Renderer::SkyRenderFeature>(); sky && sky->HasActiveSettings())
    {
        const auto& s = sky->GetSettings();
        if (!foundSun)
        {
            const Mathematics::Vector3 sd{s.scatteringSunDir[0], s.scatteringSunDir[1], s.scatteringSunDir[2]};
            const float len = sd.Length();
            if (len > 1.0e-4f)
            {
                lighting.SunDirToLight = sd * (1.0f / len);
                const float si = std::max(0.2f, s.sunSourceIntensity);
                lighting.SunColor = {si, si * 0.97f, si * 0.92f};
            }
        }
        if (s.skyMode == 1u)
        {
            lighting.SkyHorizon = {s.gradientSkyHorizonColor.r, s.gradientSkyHorizonColor.g, s.gradientSkyHorizonColor.b};
            lighting.SkyZenith = {s.gradientSkyTopColor.r, s.gradientSkyTopColor.g, s.gradientSkyTopColor.b};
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

    RainFrame rain(world, *m_Services, dt, m_LastRainTime);
    feature->SyncShallowWaters(*m_Services, world.GetWorldId(), bodies, interactors, lighting, dt,
                               world.GetJobSystem(), &rain);
}

} // namespace GameEngine::Ocean
