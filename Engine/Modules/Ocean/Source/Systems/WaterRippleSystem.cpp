#include "Ocean/Systems/WaterRippleSystem.h"

#include "Components/Rendering/WaterRipplePool.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "Engine/Rendering/RenderServices.h"
#include "Ocean/WaterRippleFeature.h"

#include <cmath>
#include <set>
#include <vector>

namespace GameEngine::Ocean
{
namespace
{
Mathematics::Vector3 ExtractBasisScale(const Components::WorldTransform& transform)
{
    const float* b = transform.Basis.Data();
    const float sx = std::sqrt(b[0] * b[0] + b[1] * b[1] + b[2] * b[2]);
    const float sy = std::sqrt(b[3] * b[3] + b[4] * b[4] + b[5] * b[5]);
    const float sz = std::sqrt(b[6] * b[6] + b[7] * b[7] + b[8] * b[8]);
    return {sx > 1e-6f ? sx : 1.0f, sy > 1e-6f ? sy : 1.0f, sz > 1e-6f ? sz : 1.0f};
}
} // namespace

void WaterRippleSystem::Update(ECS::World& world, float32 deltaTime)
{
    if (!m_Services)
        return;

    std::vector<WaterRipplePoolSnapshot> pools;
    world.Query<ECS::Read<Components::WaterRipplePool>, ECS::Read<Components::WorldTransform>>()
        .Without<ECS::Disabled>()
        .Each([&](ECS::EntityHandle entity, const Components::WaterRipplePool& pool,
                  const Components::WorldTransform& transform) {
            const Mathematics::Vector3 scale = ExtractBasisScale(transform);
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
            pools.push_back(snap);
        });

    auto* feature = m_Services->GetFeature<WaterRippleFeature>();
    if (!feature && pools.empty())
        return;
    if (!feature)
        feature = &m_Services->EnsureFeature<WaterRippleFeature>();

    std::vector<WaterRippleImpulse> impulses;
    std::set<uint64_t> seenSplashers;
    if (!pools.empty())
    {
        world.Query<ECS::Read<Components::WaterRippleSplasher>, ECS::Read<Components::WorldTransform>>()
            .Without<ECS::Disabled>()
            .Each([&](ECS::EntityHandle entity, const Components::WaterRippleSplasher& splasher,
                      const Components::WorldTransform& transform) {
                const uint64_t key = entity.Bits();
                seenSplashers.insert(key);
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
    }

    m_PrevSplasherPos.EraseIf([&seenSplashers](uint64_t key, const Mathematics::Vector3&) {
        return !seenSplashers.contains(key);
    });

    feature->SyncPools(*m_Services, world.GetWorldId(), pools, impulses, deltaTime);
}

} // namespace GameEngine::Ocean
