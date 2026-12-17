#include "Engine/Physics/GranularSimulationSystem.h"

#include "Components/Transform.h"
#include "Components/World/GranularEmitter.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Engine/Rendering/RenderServices.h"
#include "PhysicsECS/Components/BoxColliderShape.h"
#include "PhysicsECS/Components/PlaneColliderShape.h"
#include "Types/FlatSet.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Engine::PhysicsSystems
{

uint32 GranularSimulationSystem::GetTotalGrainCount() const
{
    uint32 total = 0u;
    for (const auto& [id, sys] : m_Emitters)
        total += sys.GrainCount();
    return total;
}

const Physics::GranularSystem* GranularSimulationSystem::FindEmitterState(uint64 entityBits) const
{
    return m_Emitters.Find(entityBits);
}

void GranularSimulationSystem::Update(ECS::World& world, float32 deltaTime)
{
    const float32 dt = std::clamp(deltaTime, 0.0f, 1.0f / 20.0f);
    if (dt <= 0.0f)
        return;

    std::vector<Physics::GranularPlaneCollider> planes;
    std::vector<Physics::GranularBoxCollider> boxes;

    world.Query<ECS::Read<Components::PlaneColliderShape>>()
        .Each([&](ECS::EntityHandle, const Components::PlaneColliderShape& p)
              {
                  Physics::GranularPlaneCollider col{};
                  col.normal = Mathematics::Vector3(p.normalX, p.normalY, p.normalZ);
                  col.distance = p.d;
                  planes.push_back(col);
              });

    world.Query<ECS::Read<Components::WorldTransform>, ECS::Read<Components::BoxColliderShape>>()
        .Each([&](ECS::EntityHandle,
                  const Components::WorldTransform& wt,
                  const Components::BoxColliderShape& b)
              {
                  Physics::GranularBoxCollider col{};
                  col.center = Mathematics::Vector3{
                      static_cast<float32>(wt.Position.X),
                      static_cast<float32>(wt.Position.Y),
                      static_cast<float32>(wt.Position.Z),
                  };
                  const glm::mat3& m = wt.Basis.GetGLM();
                  col.halfExtents = Mathematics::Vector3{
                      b.halfExtentsX * std::max(glm::length(m[0]), 0.001f),
                      b.halfExtentsY * std::max(glm::length(m[1]), 0.001f),
                      b.halfExtentsZ * std::max(glm::length(m[2]), 0.001f),
                  };
                  boxes.push_back(col);
              });

    FlatSet<uint64> activeIds;
    const uint64 worldId = world.GetWorldId();

    world.Query<ECS::Read<Components::WorldTransform>, ECS::Read<Components::GranularEmitter>>()
        .Each([&](ECS::EntityHandle e,
                  const Components::WorldTransform& wt,
                  const Components::GranularEmitter& emitter)
              {
                  const uint64 id = e.Bits();
                  if (!emitter.Enabled)
                      return;
                  activeIds.Insert(id);

                  Physics::GranularSystem* sys = m_Emitters.Find(id);
                  if (!sys)
                  {
                      sys = &m_Emitters.GetOrInsert(id);
                      Physics::GranularSettings settings{};
                      settings.grainRadius = std::clamp(emitter.GrainRadius, 0.01f, 0.5f);
                      settings.maxGrains = std::clamp(emitter.MaxGrains, 16u, 16384u);
                      sys->Initialize(settings);
                  }

                  Physics::GranularChuteEmitter chute{};
                  chute.origin = Mathematics::Vector3{
                      static_cast<float32>(wt.Position.X),
                      static_cast<float32>(wt.Position.Y),
                      static_cast<float32>(wt.Position.Z),
                  };
                  chute.direction = Mathematics::Vector3(0.0f, -1.0f, 0.0f);
                  chute.nozzleRadius = std::max(emitter.NozzleRadius, 0.01f);
                  chute.speed = std::max(emitter.Speed, 0.0f);
                  chute.emitRatePerSecond = std::max(emitter.EmitRate, 0.0f);
                  (void)sys->EmitFromChute(chute, dt);

                  // Include emitter's fallback floor plane alongside scene colliders.
                  std::vector<Physics::GranularPlaneCollider> effectivePlanes = planes;
                  Physics::GranularPlaneCollider floorPlane{};
                  floorPlane.normal = Mathematics::Vector3(0.0f, 1.0f, 0.0f);
                  floorPlane.distance = -emitter.FloorY;
                  effectivePlanes.push_back(floorPlane);

                  sys->Step(dt, Mathematics::Vector3(0.0f, -9.81f, 0.0f), effectivePlanes, boxes);

                  if (m_RenderServices && emitter.EmitMediaStamps && sys->GrainCount() > 0u)
                  {
                      const auto& positions = sys->GetPositions();
                      const uint32 count = static_cast<uint32>(positions.size());
                      const uint32 stride = std::max(1u, count / 32u);
                      for (uint32 i = 0; i < count; i += stride)
                      {
                          Renderer::ParticleMediaStamp stamp{};
                          stamp.PositionWS = positions[i];
                          stamp.RadiusMeters = std::max(emitter.GrainRadius * 3.0f, 0.1f);
                          stamp.Density = 0.6f;
                          stamp.TemperatureKelvin = 0.0f;
                          stamp.ScatteringAlbedo = emitter.GrainColor;
                          m_RenderServices->SubmitParticleMediaStamp(worldId, stamp);
                      }
                  }
              });

    m_Emitters.EraseIf([&activeIds](uint64 key, Physics::GranularSystem&)
                       { return !activeIds.Contains(key); });
}

} // namespace GameEngine::Engine::PhysicsSystems
