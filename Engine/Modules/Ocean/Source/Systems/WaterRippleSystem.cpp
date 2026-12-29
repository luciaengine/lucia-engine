#include "Ocean/Systems/WaterRippleSystem.h"
#include "Ocean/RainImpact.h"

#include "Components/Rendering/WaterRipplePool.h"
#include "Components/Transform.h"
#include "Components/Weather/WeatherManager.h"
#include "ECS/ECSTemplates.h"
#include "Engine/Rendering/PostProcessSettings.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Weather/RainShelter.h"
#include "Engine/Weather/WeatherSystem.h"
#include "Mathematics/Interpolation.h"
#include "Ocean/WaterRippleFeature.h"
#include "PhysicsECS/Components/CharacterController.h"
#include "PhysicsECS/Components/PhysicsBody.h"
#include "Types/FlatSet.h"
#include "Types/Fnv1a.h"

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

float NextRainRand01(uint32_t& state)
{
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return static_cast<float>(state & 0x00FFFFFFu) / static_cast<float>(0x01000000u);
}

struct RainPoolControl
{
    uint64_t EntityBits = 0u;
    Mathematics::Vector2 BoundsMinXZ{};
    Mathematics::Vector2 BoundsMaxXZ{};
    float WaterY = 0.0f;
    float DropRate = 0.0f;
    float SplashStrength = 0.0f;
    float SplashRadius = 0.0f;
};
} // namespace

bool WaterRippleSystem::HasScheduledWork(ECS::World& world)
{
    if (!m_PrevSplasherPos.Empty() || !m_PoolRainState.Empty())
        return true;
    return world.Query<ECS::Read<Components::WaterRipplePool>>().Count() != 0u;
}

void WaterRippleSystem::Update(ECS::World& world, float32 deltaTime)
{
    if (!m_Services)
        return;

    std::vector<WaterRipplePoolSnapshot> pools;
    std::vector<AutoSplashPoolZone> autoZones;
    std::vector<RainPoolControl> rainPools;
    FlatSet<uint64_t> seenPools;
    bool anyRainReactive = false;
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
            snap.Rain = {pool.ReactToRain ? pool.RainDropRate : 0.0f, pool.RainSplashRadius, pool.RainSplashStrength};
            pools.push_back(snap);
            seenPools.Insert(entity.Bits());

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

            if (pool.ReactToRain && pool.RainDropRate > 0.0f &&
                pool.RainSplashStrength > 0.0f && pool.RainSplashRadius > 0.0f)
            {
                anyRainReactive = true;
                RainPoolControl rc{};
                rc.EntityBits = entity.Bits();
                rc.BoundsMinXZ = snap.Desc.BoundsMinXZ;
                rc.BoundsMaxXZ = snap.Desc.BoundsMaxXZ;
                rc.WaterY = cy;
                rc.DropRate = pool.RainDropRate;
                rc.SplashStrength = pool.RainSplashStrength;
                rc.SplashRadius = pool.RainSplashRadius;
                rainPools.push_back(rc);
            }
        });

    m_PoolRainState.EraseIf([&seenPools](uint64_t key, const PoolRainState&) {
        return !seenPools.Contains(key);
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

    const Engine::Renderer::PostProcessSettings& pp = m_Services->GetWorldPostProcessSettings(world.GetWorldId());
    const float rippleSpeed = std::clamp(pp.WaterRippleSpeed, 0.0f, 4.0f);
    const float dropSizeScale = std::clamp(pp.WaterDropSize, 0.25f, 2.0f);

    if (anyRainReactive && pp.RainSettingsActive)
    {
        const RainFrame rain(world, *m_Services, deltaTime, m_LastRainTime);
        for (const auto& pool : pools)
        {
            const float probability = pool.Rain.Probability(pool.Desc);
            for (const auto& drop : rain.Drops)
            {
                const auto p = drop.Position;
                if (drop.Selection >= probability || p.x <= pool.Desc.BoundsMinXZ.x ||
                    p.y <= pool.Desc.BoundsMinXZ.y || p.x >= pool.Desc.BoundsMaxXZ.x ||
                    p.y >= pool.Desc.BoundsMaxXZ.y || !drop.Exposed(world, pool.WaterY))
                    continue;
                WaterRippleImpulse hit{};
                hit.ToX = p.x;
                hit.ToZ = p.y;
                hit.RainTarget = pool.EntityBits;
                hit.DropDiameter = drop.Diameter * pool.Rain.SizeScale();
                hit.Strength = pool.Rain.StrengthScale();
                if (hit.DropDiameter > 0)
                    impulses.push_back(hit);
            }
        }
    }

    // Visual rain supplies its own timed contacts. Keep the simulation-only
    // weather path for worlds without the falling rain effect.
    if (!pp.RainSettingsActive && anyRainReactive && deltaTime > 0.0f && rippleSpeed > 0.0f)
    {
        float rainIntensity = 0.0f;
        if (const ECS::EntityHandle mgrEntity = Engine::WeatherSystem::FindManager(world); mgrEntity.IsValid())
        {
            if (const auto* mgr = world.GetComponent<Components::WeatherManager>(mgrEntity))
                rainIntensity = Math::Clamp01(mgr->Rain + mgr->Hail * 0.6f);
        }

        if (rainIntensity > 0.01f)
        {
            const Engine::RainShelterField& shelter = Engine::CollectRainShelters(world);
            const float stepDt = std::min(deltaTime * rippleSpeed, 0.2f);
            for (const auto& rc : rainPools)
            {
                auto& rs = m_PoolRainState.GetOrInsert(rc.EntityBits);
                if (rs.RngState == 0u)
                {
                    const uint64_t h = Hashing::Fnv1a64Value(Hashing::kFnv1a64OffsetBasis, rc.EntityBits);
                    rs.RngState = static_cast<uint32_t>(h ^ (h >> 32)) | 1u;
                }
                rs.DropAccumulator = std::min(rs.DropAccumulator + rc.DropRate * rainIntensity * stepDt, 12.0f);
                const int emitCount = std::min(8, static_cast<int>(rs.DropAccumulator));
                rs.DropAccumulator = std::max(0.0f, rs.DropAccumulator - static_cast<float>(emitCount));
                const float marginX = std::min(rc.SplashRadius, 0.25f * (rc.BoundsMaxXZ.x - rc.BoundsMinXZ.x));
                const float marginZ = std::min(rc.SplashRadius, 0.25f * (rc.BoundsMaxXZ.y - rc.BoundsMinXZ.y));
                const float loX = rc.BoundsMinXZ.x + marginX;
                const float hiX = std::max(loX, rc.BoundsMaxXZ.x - marginX);
                const float loZ = rc.BoundsMinXZ.y + marginZ;
                const float hiZ = std::max(loZ, rc.BoundsMaxXZ.y - marginZ);
                for (int d = 0; d < emitCount; ++d)
                {
                    const float u = NextRainRand01(rs.RngState);
                    const float v = NextRainRand01(rs.RngState);
                    const float dropX = Math::Lerp(loX, hiX, u);
                    const float dropZ = Math::Lerp(loZ, hiZ, v);
                    if (shelter.Covers({dropX, rc.WaterY + 0.05f, dropZ}, rc.EntityBits))
                        continue;
                    WaterRippleImpulse imp{};
                    imp.ToX = dropX;
                    imp.ToZ = dropZ;
                    imp.WorldY = rc.WaterY;
                    imp.RadiusMeters = rc.SplashRadius * dropSizeScale;
                    imp.Strength = -rc.SplashStrength * (0.65f + 0.7f * rainIntensity);
                    imp.IsTrail = false;
                    impulses.push_back(imp);
                }
            }
        }
    }

    feature->SyncPools(*m_Services, world.GetWorldId(), pools, impulses, deltaTime * rippleSpeed);
}

} // namespace GameEngine::Ocean
