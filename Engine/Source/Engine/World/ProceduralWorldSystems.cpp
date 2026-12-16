#include "Engine/World/ProceduralWorldSystems.h"

#include "AI/FlockingSystem.h"
#include "Components/Transform.h"
#include "Components/TransformDirtyFeed.h"
#include "Components/World/ConveyorBelt.h"
#include "Components/World/FlockAgent.h"
#include "Components/World/RotorDownwash.h"
#include "Components/World/VesselWake.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "Engine/Rendering/RenderServices.h"
#include "Ocean/WaterRippleFeature.h"
#include "Physics/PhysicsWorld.h"
#include "PhysicsECS/Components/ClothSurface.h"
#include "PhysicsECS/Components/PhysicsBody.h"
#include "PhysicsECS/PhysicsWorldService.h"
#include "Wind/DownwashField.h"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

namespace GameEngine::Engine::WorldSystems
{

namespace
{

Mathematics::Vector3 WorldPosToFloat3(const Mathematics::WorldPosition& wp)
{
    return Mathematics::Vector3{static_cast<float32>(wp.X),
                                static_cast<float32>(wp.Y),
                                static_cast<float32>(wp.Z)};
}

} // namespace

void FlockUpdateSystem::Update(ECS::World& world, float32 deltaTime)
{
    if (deltaTime <= 0.0f)
        return;

    struct AgentRef
    {
        ECS::EntityHandle Entity{};
        uint32 IndexInSim = 0u;
    };

    struct GroupBucket
    {
        AI::FlockSimulation Sim;
        std::vector<AgentRef> Refs;
    };

    FlatMap<uint32, GroupBucket> groups;

    world.Query<ECS::Read<Components::Transform>, ECS::Read<Components::FlockAgent>>()
        .Without<ECS::Disabled>()
        .Each([&](ECS::EntityHandle e,
                  const Components::Transform& xf,
                  const Components::FlockAgent& agent)
              {
                  if (!agent.Active)
                      return;
                  GroupBucket* bucket = groups.Find(agent.GroupId);
                  if (!bucket)
                  {
                      AI::FlockSettings settings{};
                      settings.MaxSpeed = std::max(agent.MaxSpeed, 0.1f);
                      settings.NeighborRadius = std::max(agent.NeighborRadius, 0.5f);
                      settings.SeparationWeight = agent.SeparationWeight;
                      settings.AlignmentWeight = agent.AlignmentWeight;
                      settings.CohesionWeight = agent.CohesionWeight;
                      bucket = &groups.InsertOrAssign(agent.GroupId, GroupBucket{AI::FlockSimulation(settings), {}});
                  }
                  const uint32 idx = static_cast<uint32>(bucket->Refs.size());
                  bucket->Sim.AddAgent(WorldPosToFloat3(xf.Position), agent.Velocity, false);
                  bucket->Refs.push_back(AgentRef{e, idx});
              });

    for (auto& kv : groups)
    {
        GroupBucket& bucket = kv.second;
        if (bucket.Refs.empty())
            continue;
        bucket.Sim.Step(deltaTime);
        const auto& outAgents = bucket.Sim.GetAgents();
        for (const AgentRef& ref : bucket.Refs)
        {
            if (ref.IndexInSim >= outAgents.size())
                continue;
            const AI::BoidAgent& boid = outAgents[ref.IndexInSim];
            if (auto* agent = world.GetComponentForWrite<Components::FlockAgent>(ref.Entity))
                agent->Velocity = boid.Velocity;
            if (auto* xf = world.GetComponentForWrite<Components::Transform>(ref.Entity))
            {
                xf->Position = Mathematics::WorldPosition::FromVector3(boid.Position);
            }
            if (auto* wt = world.GetComponentForWrite<Components::WorldTransform>(ref.Entity))
            {
                wt->Position = Mathematics::WorldPosition::FromVector3(boid.Position);
                Components::BumpWorldTransform(world, ref.Entity, *wt);
            }
        }
    }
}

void DownwashUpdateSystem::Update(ECS::World& world, float32 /*deltaTime*/)
{
    std::vector<Wind::RotorDownwashSource> sources;
    std::vector<Renderer::ParticleMediaStamp> dustStamps;

    world.Query<ECS::Read<Components::RotorDownwash>, ECS::Optional<Components::WorldTransform>,
                ECS::Optional<Components::Transform>>()
        .Without<ECS::Disabled>()
        .Each([&](ECS::EntityHandle /*e*/,
                  const Components::RotorDownwash& dw,
                  const Components::WorldTransform* wt,
                  const Components::Transform* xf)
              {
                  if (!dw.Active)
                      return;
                  const Mathematics::Vector3 pos =
                      wt ? WorldPosToFloat3(wt->Position)
                         : (xf ? WorldPosToFloat3(xf->Position) : Mathematics::Vector3{});
                  Wind::RotorDownwashSource src{};
                  src.HubPosition = pos;
                  src.ThrustAxis = dw.ThrustAxis;
                  src.RotorRadiusMeters = dw.RotorRadiusMeters;
                  src.InducedVelocityMps = dw.InducedVelocityMps;
                  src.GroundY = dw.GroundY;
                  src.MaxRangeMeters = dw.MaxRangeMeters;
                  src.Active = true;
                  sources.push_back(src);

                  if (dw.EmitDustMedia && m_RenderServices)
                  {
                      Renderer::ParticleMediaStamp stamp{};
                      stamp.PositionWS = Mathematics::Vector3{pos.x, dw.GroundY + 0.5f, pos.z};
                      stamp.RadiusMeters = std::max(dw.RotorRadiusMeters * 1.25f, 1.0f);
                      stamp.Density = std::clamp(dw.InducedVelocityMps * 0.04f, 0.05f, 2.0f);
                      stamp.ScatteringAlbedo = Mathematics::Vector3{0.72f, 0.66f, 0.58f};
                      dustStamps.push_back(stamp);
                  }
              });

    if (m_RenderServices && !dustStamps.empty())
    {
        const uint64 worldId = world.GetWorldId();
        for (const auto& stamp : dustStamps)
            m_RenderServices->SubmitParticleMediaStamp(worldId, stamp);
    }

    if (sources.empty())
        return;

    world.Query<ECS::Write<Components::ClothSurface>, ECS::Optional<Components::WorldTransform>,
                ECS::Optional<Components::Transform>>()
        .Without<ECS::Disabled>()
        .Each([&](ECS::EntityHandle /*e*/,
                  Components::ClothSurface& cloth,
                  const Components::WorldTransform* wt,
                  const Components::Transform* xf)
              {
                  if (!cloth.enabled)
                      return;
                  const Mathematics::Vector3 samplePos =
                      wt ? WorldPosToFloat3(wt->Position)
                         : (xf ? WorldPosToFloat3(xf->Position) : Mathematics::Vector3{});
                  const Mathematics::Vector3 vel = Wind::EvaluateCombinedDownwashVelocity(sources, samplePos);
                  if (vel.LengthSquared() > 1.0e-6f)
                  {
                      cloth.windX = vel.x;
                      cloth.windY = vel.y;
                      cloth.windZ = vel.z;
                  }
              });
}

void VesselWakeSystem::Update(ECS::World& world, float32 deltaTime)
{
    const uint64 worldId = world.GetWorldId();
    auto* rippleFeature = m_RenderServices ? m_RenderServices->GetFeature<Ocean::WaterRippleFeature>() : nullptr;
    const bool hasPools = rippleFeature && rippleFeature->HasPoolsInWorld(worldId);

    world.Query<ECS::Read<Components::VesselWake>, ECS::Optional<Components::Transform>,
                ECS::Optional<Components::WorldTransform>>()
        .Without<ECS::Disabled>()
        .Each([&](ECS::EntityHandle entity,
                  const Components::VesselWake& wake,
                  Components::Transform* xf,
                  Components::WorldTransform* wt)
              {
                  if (!wake.Active)
                      return;

                  if (deltaTime > 0.0f && wake.Velocity.LengthSquared() > 1.0e-6f)
                  {
                      const Mathematics::Vector3 step = wake.Velocity * deltaTime;
                      if (xf)
                          xf->Position = xf->Position + step;
                      if (wt)
                      {
                          wt->Position = wt->Position + step;
                          Components::BumpWorldTransform(world, entity, *wt);
                      }
                  }

                  const Mathematics::Vector3 pos =
                      wt ? WorldPosToFloat3(wt->Position)
                         : (xf ? WorldPosToFloat3(xf->Position) : Mathematics::Vector3{});
                  const uint64 key = entity.Bits();
                  bool movedEnough = wake.Velocity.LengthSquared() > 1.0e-4f;
                  if (const auto* prev = m_PrevPositions.Find(key))
                  {
                      const Mathematics::Vector3 delta = pos - *prev;
                      if (delta.x * delta.x + delta.z * delta.z >= 0.0004f)
                          movedEnough = true;
                  }
                  m_PrevPositions.InsertOrAssign(key, pos);

                  if (hasPools && movedEnough)
                  {
                      rippleFeature->InjectSplash(
                          worldId, pos.x, pos.y - wake.DraftMeters * 0.5f, pos.z,
                          std::max(wake.BeamMeters * 0.5f, 0.25f), wake.ImpulseStrength);
                  }
              });
}

void ConveyorBeltSystem::Update(ECS::World& world, float32 deltaTime)
{
    if (deltaTime <= 0.0f)
        return;

    struct ActiveBelt
    {
        ECS::EntityHandle Entity{};
        Mathematics::Vector3 Center{};
        Mathematics::Vector3 AxisX{1.0f, 0.0f, 0.0f};
        Mathematics::Vector3 AxisY{0.0f, 1.0f, 0.0f};
        Mathematics::Vector3 AxisZ{0.0f, 0.0f, 1.0f};
        Mathematics::Vector3 HalfExtents{1.0f, 0.5f, 4.0f};
        Mathematics::Vector3 Velocity{};
    };

    std::vector<ActiveBelt> belts;
    world.Query<ECS::Read<Components::ConveyorBelt>, ECS::Optional<Components::WorldTransform>,
                ECS::Optional<Components::Transform>>()
        .Without<ECS::Disabled>()
        .Each([&](ECS::EntityHandle e,
                  const Components::ConveyorBelt& belt,
                  const Components::WorldTransform* wt,
                  const Components::Transform* xf)
              {
                  if (!belt.Active || std::abs(belt.SpeedMps) <= 1.0e-5f)
                      return;
                  const glm::mat3 basis = wt ? wt->Basis.GetGLM() : (xf ? xf->Basis.GetGLM() : glm::mat3(1.0f));
                  const Mathematics::Vector3 pos =
                      wt ? WorldPosToFloat3(wt->Position)
                         : (xf ? WorldPosToFloat3(xf->Position) : Mathematics::Vector3{});

                  ActiveBelt b{};
                  b.Entity = e;
                  b.Center = pos;
                  b.AxisX = Mathematics::Vector3{basis[0].x, basis[0].y, basis[0].z}.NormalizeOr(
                      Mathematics::Vector3{1.0f, 0.0f, 0.0f});
                  b.AxisY = Mathematics::Vector3{basis[1].x, basis[1].y, basis[1].z}.NormalizeOr(
                      Mathematics::Vector3{0.0f, 1.0f, 0.0f});
                  b.AxisZ = Mathematics::Vector3{basis[2].x, basis[2].y, basis[2].z}.NormalizeOr(
                      Mathematics::Vector3{0.0f, 0.0f, 1.0f});
                  b.HalfExtents = belt.HalfExtents;
                  const Mathematics::Vector3 dirWorld =
                      (b.AxisX * belt.DirectionLocal.x + b.AxisY * belt.DirectionLocal.y +
                       b.AxisZ * belt.DirectionLocal.z)
                          .NormalizeOr(b.AxisZ);
                  b.Velocity = dirWorld * belt.SpeedMps;
                  belts.push_back(b);
              });

    if (belts.empty())
        return;

    auto* pw = PhysicsECS::PhysicsWorldService::TryGet();

    world.Query<ECS::Optional<Components::Transform>, ECS::Optional<Components::WorldTransform>,
                ECS::Optional<Components::PhysicsBody>>()
        .Without<ECS::Disabled, Components::ConveyorBelt>()
        .Each([&](ECS::EntityHandle e,
                  Components::Transform* xf,
                  Components::WorldTransform* wt,
                  const Components::PhysicsBody* pb)
              {
                  if (!xf && !wt)
                      return;
                  const Mathematics::Vector3 pos =
                      wt ? WorldPosToFloat3(wt->Position) : WorldPosToFloat3(xf->Position);

                  for (const ActiveBelt& belt : belts)
                  {
                      const Mathematics::Vector3 rel = pos - belt.Center;
                      const float32 lx = std::abs(Mathematics::Vector3::Dot(rel, belt.AxisX));
                      const float32 ly = std::abs(Mathematics::Vector3::Dot(rel, belt.AxisY));
                      const float32 lz = std::abs(Mathematics::Vector3::Dot(rel, belt.AxisZ));
                      if (lx <= belt.HalfExtents.x && lz <= belt.HalfExtents.z &&
                          ly <= (belt.HalfExtents.y + 0.5f))
                      {
                          if (pb && pb->initialized && pw && pw->IsBodyValid(pb->body))
                          {
                              const Mathematics::Vector3 cur = pw->GetLinearVelocity(pb->body);
                              pw->SetLinearVelocity(pb->body,
                                                    Mathematics::Vector3{belt.Velocity.x, cur.y, belt.Velocity.z});
                          }
                          else
                          {
                              const Mathematics::Vector3 step = belt.Velocity * deltaTime;
                              if (xf)
                                  xf->Position = xf->Position + step;
                              if (wt)
                              {
                                  wt->Position = wt->Position + step;
                                  Components::BumpWorldTransform(world, e, *wt);
                              }
                          }
                          break;
                      }
                  }
              });
}

} // namespace GameEngine::Engine::WorldSystems
