#include "Ocean/Systems/WaterRippleSystem.h"

#include "Components/Rendering/WaterRipplePool.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "Engine/Rendering/RenderServices.h"
#include "Ocean/WaterRippleFeature.h"
#include "PhysicsECS/Components/CharacterController.h"
#include "PhysicsECS/Components/PhysicsBody.h"
#include "Types/FlatSet.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace GameEngine::Ocean
{
namespace
{
struct AutoSplashPoolZone
{
    Mathematics::Vector2 MinXZ{0.0f, 0.0f};
    Mathematics::Vector2 MaxXZ{0.0f, 0.0f};
    float WaterY = 0.0f;
    float Band = 1.0f;
    float Radius = 0.35f;
    float Strength = 0.08f;
    float MinMove = 0.04f;
};

Mathematics::Vector3 ResolvePoolScale(const Components::WorldTransform& transform)
{
    const glm::mat3& m = transform.Basis.GetGLM();
    const float sx = glm::length(m[0]);
    const float sy = glm::length(m[1]);
    const float sz = glm::length(m[2]);
    return {sx > 1e-6f ? sx : 1.0f, sy > 1e-6f ? sy : 1.0f, sz > 1e-6f ? sz : 1.0f};
}

const AutoSplashPoolZone* FindContainingAutoSplashPool(const std::vector<AutoSplashPoolZone>& zones,
                                                       const Mathematics::Vector3& pos)
{
    for (const auto& z : zones)
    {
        if (pos.x >= z.MinXZ.x && pos.x <= z.MaxXZ.x &&
            pos.z >= z.MinXZ.y && pos.z <= z.MaxXZ.y &&
            std::abs(pos.y - z.WaterY) <= z.Band)
        {
            return &z;
        }
    }
    return nullptr;
}
} // namespace

void WaterRippleSystem::Update(ECS::World& world, float32 deltaTime)
{
    if (!m_Services)
        return;

    std::vector<WaterRipplePoolSnapshot> pools;
    std::vector<AutoSplashPoolZone> autoZones;
    world.Query<ECS::Read<Components::WaterRipplePool>, ECS::Read<Components::WorldTransform>>()
        .Without<ECS::Disabled>()
        .Each([&](ECS::EntityHandle entity, const Components::WaterRipplePool& pool,
                  const Components::WorldTransform& transform) {
            const Mathematics::Vector3 scale = ResolvePoolScale(transform);
            const float cx = static_cast<float>(transform.Position.X);
            const float cy = static_cast<float>(transform.Position.Y);
            const float cz = static_cast<float>(transform.Position.Z);
            const float hx = std::abs(pool.HalfExtents.x * scale.x);
            const float hz = std::abs(pool.HalfExtents.y * scale.z);

            WaterRipplePoolSnapshot snap{};
            snap.EntityBits = entity.Bits();
            snap.Desc.BoundsMinXZ = {cx - hx, cz - hz};
            snap.Desc.BoundsMaxXZ = {cx + hx, cz + hz};
            snap.Desc.Width = pool.Resolution;
            snap.Desc.Height = pool.Resolution;
            snap.Desc.WaveSpeed = pool.WaveSpeed;
            snap.Desc.Damping = pool.Damping;
            snap.Desc.MaxAmplitude = pool.MaxAmplitude;
            snap.WaterY = cy;
            snap.NormalStrength = pool.NormalStrength;
            snap.InteractionHeightBand = pool.InteractionHeightBand;
            snap.RenderStandaloneSurface = pool.RenderStandaloneSurface;
            pools.push_back(snap);

            if (pool.AutoSplashPhysicsBodies)
            {
                AutoSplashPoolZone z{};
                z.MinXZ = snap.Desc.BoundsMinXZ;
                z.MaxXZ = snap.Desc.BoundsMaxXZ;
                z.WaterY = cy;
                z.Band = std::max(0.05f, pool.InteractionHeightBand);
                z.Radius = std::clamp(pool.AutoSplashRadius, 0.05f, 5.0f);
                z.Strength = std::clamp(pool.AutoSplashStrength, -1.0f, 1.0f);
                z.MinMove = std::max(1e-4f, pool.AutoSplashMinMove);
                autoZones.push_back(z);
            }
        });

    auto* feature = m_Services->GetFeature<WaterRippleFeature>();
    if (!feature && pools.empty())
        return;
    if (!feature)
        feature = &m_Services->EnsureFeature<WaterRippleFeature>();

    std::vector<WaterRippleImpulse> impulses;
    FlatSet<uint64_t> seenSplashers;
    if (!pools.empty())
    {
        world.Query<ECS::Read<Components::WaterRippleSplasher>, ECS::Read<Components::WorldTransform>>()
            .Without<ECS::Disabled>()
            .Each([&](ECS::EntityHandle entity, const Components::WaterRippleSplasher& splasher,
                      const Components::WorldTransform& transform) {
                const uint64_t key = entity.Bits();
                seenSplashers.Insert(key);
                const Mathematics::Vector3 pos{static_cast<float>(transform.Position.X),
                                               static_cast<float>(transform.Position.Y),
                                               static_cast<float>(transform.Position.Z)};
                if (auto* prev = m_PrevSplasherPos.Find(key))
                {
                    const float dx = pos.x - prev->x;
                    const float dz = pos.z - prev->z;
                    const float movedSq = dx * dx + dz * dz;
                    const float minMove = std::max(1e-4f, splasher.MinMoveDistance);
                    if (movedSq >= minMove * minMove)
                    {
                        WaterRippleImpulse imp{};
                        imp.FromX = prev->x;
                        imp.FromZ = prev->z;
                        imp.ToX = pos.x;
                        imp.ToZ = pos.z;
                        imp.WorldY = pos.y;
                        imp.RadiusMeters = splasher.SplashRadius;
                        imp.Strength = splasher.SplashStrength;
                        imp.IsTrail = true;
                        impulses.push_back(imp);
                        *prev = pos;
                    }
                }
                else
                {
                    m_PrevSplasherPos.InsertOrAssign(key, pos);
                }
            });

        if (!autoZones.empty())
        {
            auto trackAutoBody = [&](ECS::EntityHandle entity, const Components::WorldTransform& transform) {
                const uint64_t key = entity.Bits();
                if (seenSplashers.Contains(key))
                    return;
                seenSplashers.Insert(key);
                const Mathematics::Vector3 pos{static_cast<float>(transform.Position.X),
                                               static_cast<float>(transform.Position.Y),
                                               static_cast<float>(transform.Position.Z)};
                if (auto* prev = m_PrevSplasherPos.Find(key))
                {
                    if (const auto* zone = FindContainingAutoSplashPool(autoZones, pos))
                    {
                        const float dx = pos.x - prev->x;
                        const float dz = pos.z - prev->z;
                        const float horizSq = dx * dx + dz * dz;
                        const bool crossedSurface =
                            (prev->y > zone->WaterY && pos.y <= zone->WaterY) ||
                            (prev->y < zone->WaterY && pos.y >= zone->WaterY);
                        if (crossedSurface)
                        {
                            WaterRippleImpulse imp{};
                            imp.ToX = pos.x;
                            imp.ToZ = pos.z;
                            imp.WorldY = zone->WaterY;
                            imp.RadiusMeters = zone->Radius;
                            imp.Strength = zone->Strength * 1.5f;
                            imp.IsTrail = false;
                            impulses.push_back(imp);
                            *prev = pos;
                        }
                        else if (horizSq >= zone->MinMove * zone->MinMove)
                        {
                            WaterRippleImpulse imp{};
                            imp.FromX = prev->x;
                            imp.FromZ = prev->z;
                            imp.ToX = pos.x;
                            imp.ToZ = pos.z;
                            imp.WorldY = pos.y;
                            imp.RadiusMeters = zone->Radius;
                            imp.Strength = zone->Strength;
                            imp.IsTrail = true;
                            impulses.push_back(imp);
                            *prev = pos;
                        }
                    }
                    else
                    {
                        *prev = pos;
                    }
                }
                else
                {
                    m_PrevSplasherPos.InsertOrAssign(key, pos);
                }
            };

            world.Query<ECS::Read<Components::PhysicsBody>, ECS::Read<Components::WorldTransform>>()
                .Without<ECS::Disabled>()
                .Each([&](ECS::EntityHandle entity, const Components::PhysicsBody& body,
                          const Components::WorldTransform& transform) {
                    if (body.motionType == Physics::MotionType::Static)
                        return;
                    trackAutoBody(entity, transform);
                });

            world.Query<ECS::Read<Components::CharacterController>, ECS::Read<Components::WorldTransform>>()
                .Without<ECS::Disabled>()
                .Each([&](ECS::EntityHandle entity, const Components::CharacterController&,
                          const Components::WorldTransform& transform) {
                    trackAutoBody(entity, transform);
                });
        }
    }

    m_PrevSplasherPos.EraseIf([&seenSplashers](uint64_t key, const Mathematics::Vector3&) {
        return !seenSplashers.Contains(key);
    });

    feature->SyncPools(*m_Services, world.GetWorldId(), pools, impulses, deltaTime);
}

} // namespace GameEngine::Ocean
