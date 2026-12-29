#include "VoxelWorldExtractionSystem.h"

#include "VoxelWorldComponent.h"

#include "Assets/ModelAsset.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/Entity.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Engine/Rendering/ProceduralMeshInstanceService.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/ShadowCasterChangeStage.h"
#include "Physics/PhysicsShapes.h"
#include "PhysicsECS/PhysicsWorldService.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <cmath>
#include <mutex>
#include <unordered_set>

namespace GameEngine::VoxelWorld
{
namespace
{

struct ColliderKey
{
    std::uint64_t WorldId = 0u;
    std::uint64_t EntityBits = 0u;

    bool operator==(const ColliderKey& other) const noexcept
    {
        return WorldId == other.WorldId && EntityBits == other.EntityBits;
    }
};

struct ColliderKeyHash
{
    std::size_t operator()(const ColliderKey& k) const noexcept
    {
        std::uint64_t h = Hashing::HashCombine(k.WorldId, k.EntityBits);
        return static_cast<std::size_t>(h);
    }
};

struct ColliderState
{
    Physics::BodyHandle Body{};
    Physics::ShapeHandle Shape{};
    std::uint64_t PhysicsWorldGen = 0u;
    std::uint64_t Revision = 0u;
    Mathematics::WorldPosition Position{};
    Mathematics::Quaternion Rotation = Mathematics::Quaternion::Identity();
    Mathematics::Vector3 Scale{1.0f, 1.0f, 1.0f};
    bool HasPose = false;
};

std::mutex g_ColliderMutex;
std::unordered_map<ColliderKey, ColliderState, ColliderKeyHash> g_Colliders;

void DestroyColliderResources(ColliderState& state)
{
    if (auto* pw = PhysicsECS::PhysicsWorldService::TryGet())
    {
        if (state.Body.IsValid())
            pw->DestroyBody(state.Body);
        if (state.Shape.IsValid())
            pw->DestroyShape(state.Shape);
    }
    state.Body = {};
    state.Shape = {};
    state.PhysicsWorldGen = 0u;
    state.Revision = 0u;
    state.HasPose = false;
}

void SyncCollider(std::uint64_t worldId,
                  ECS::EntityHandle entity,
                  const Components::VoxelWorldVolume& comp,
                  const Mesh* cpuMesh,
                  std::uint64_t revision,
                  const Components::WorldTransform& wt)
{
    if (!comp.GenerateCollider || !cpuMesh || cpuMesh->Vertices.empty() || cpuMesh->Indices.size() < 3u)
    {
        ReleaseVoxelWorldCollider(worldId, entity);
        return;
    }

    auto* pw = PhysicsECS::PhysicsWorldService::TryGet();
    if (!pw)
        return;

    const std::uint64_t gen = PhysicsECS::PhysicsWorldService::GetWorldGeneration();

    Components::Transform pose{};
    pose.Position = wt.Position;
    pose.Basis = wt.Basis;
    const Mathematics::Vector3 rawScale = pose.GetScale();
    const Mathematics::Vector3 absScale(
        std::max(0.01f, std::abs(rawScale.x)),
        std::max(0.01f, std::abs(rawScale.y)),
        std::max(0.01f, std::abs(rawScale.z)));
    const Mathematics::Quaternion worldRot = pose.GetRotation();

    const ColliderKey key{worldId, entity.Bits()};
    std::lock_guard<std::mutex> lock(g_ColliderMutex);
    ColliderState& state = g_Colliders[key];

    const bool scaleChanged = !state.HasPose || (state.Scale - absScale).LengthSquared() > 1e-6f;
    const bool needsRebuild = !state.Body.IsValid() ||
                              state.PhysicsWorldGen != gen ||
                              state.Revision != revision ||
                              scaleChanged;
    if (needsRebuild)
    {
        DestroyColliderResources(state);

        Physics::MeshShapeDef shapeDef{};
        shapeDef.vertices.reserve(cpuMesh->Vertices.size());
        for (const Vertex& v : cpuMesh->Vertices)
        {
            shapeDef.vertices.emplace_back(
                v.Position[0] * absScale.x,
                v.Position[1] * absScale.y,
                v.Position[2] * absScale.z);
        }
        shapeDef.indices.assign(cpuMesh->Indices.begin(), cpuMesh->Indices.end());

        const Physics::ShapeHandle shape = pw->CreateShape(shapeDef);
        if (!shape.IsValid())
            return;

        Physics::BodySettings body{};
        body.position = wt.Position;
        body.rotation = worldRot;
        body.shape = shape;
        body.motionType = Physics::MotionType::Static;
        body.layer = Physics::Layers::Static;
        body.userData = entity.Bits();

        const Physics::BodyHandle handle = pw->CreateBody(body);
        if (!handle.IsValid())
        {
            pw->DestroyShape(shape);
            return;
        }

        state.Body = handle;
        state.Shape = shape;
        state.PhysicsWorldGen = gen;
        state.Revision = revision;
        state.Position = wt.Position;
        state.Rotation = worldRot;
        state.Scale = absScale;
        state.HasPose = true;
        return;
    }

    const double dx = wt.Position.X - state.Position.X;
    const double dy = wt.Position.Y - state.Position.Y;
    const double dz = wt.Position.Z - state.Position.Z;
    const float posDistSq = static_cast<float>(dx * dx + dy * dy + dz * dz);
    const float rotDot = std::abs(glm::dot(worldRot.GetGLM(), state.Rotation.GetGLM()));
    if (posDistSq > 1e-6f || rotDot < 0.999999f)
    {
        pw->SetBodyTransform(state.Body,
                             Physics::Transform{wt.Position, worldRot},
                             Physics::ActivationMode::DontActivate);
        state.Position = wt.Position;
        state.Rotation = worldRot;
    }
}

} // namespace

void ReleaseVoxelWorldCollider(std::uint64_t worldId, ECS::EntityHandle entity)
{
    if (!entity.IsValid())
        return;
    const ColliderKey key{worldId, entity.Bits()};
    std::lock_guard<std::mutex> lock(g_ColliderMutex);
    const auto it = g_Colliders.find(key);
    if (it == g_Colliders.end())
        return;
    DestroyColliderResources(it->second);
    g_Colliders.erase(it);
}

void ReleaseAllVoxelWorldColliders()
{
    std::lock_guard<std::mutex> lock(g_ColliderMutex);
    for (auto& [key, state] : g_Colliders)
    {
        (void)key;
        DestroyColliderResources(state);
    }
    g_Colliders.clear();
}

std::size_t VoxelWorldExtractionSystem::EntityKeyHash::operator()(const EntityKey& k) const noexcept
{
    return static_cast<std::size_t>(Hashing::HashCombine(k.WorldId, k.EntityBits));
}

VoxelWorldExtractionSystem::VoxelWorldExtractionSystem(Engine::Renderer::RenderServices* renderServices)
    : m_RenderServices(renderServices)
    , m_CasterChangeStage(renderServices ? renderServices->CreateShadowCasterChangeStage() : nullptr)
{
}

bool VoxelWorldExtractionSystem::HasScheduledWork(ECS::World& world)
{
    if (!m_Cache.empty())
        return true;
    return world.Query<ECS::Read<Components::VoxelWorldVolume>>().Count() != 0u;
}

void VoxelWorldExtractionSystem::Update(ECS::World& world, float /*deltaTime*/)
{
    const std::uint64_t worldId = world.GetWorldId();
    auto& meshService = Engine::Renderer::ProceduralMeshInstanceService::Get();

    m_ChangedCasters.clear();
    std::unordered_set<std::uint64_t> seenEntities;

    world.Query<ECS::Read<Components::VoxelWorldVolume>, ECS::Read<Components::WorldTransform>>().Each(
        [&](ECS::EntityHandle entity,
            const Components::VoxelWorldVolume& comp,
            const Components::WorldTransform& wt)
        {
            if (!ECS::Entity(&world, entity).IsEnabled<Components::VoxelWorldVolume>())
                return;

            seenEntities.insert(entity.Bits());

            const std::uint64_t revision = ComputeVoxelWorldVolumeRevision(comp);
            const EntityKey key{worldId, entity.Bits()};
            CachedEntry& cached = m_Cache[key];

            if (cached.Revision != revision || !cached.MeshOutput.CpuMesh)
            {
                cached.MeshOutput = BuildVoxelWorldMesh(comp);
                cached.Revision = cached.MeshOutput.Revision;
                cached.LocalBounds = cached.MeshOutput.CpuMesh
                    ? Engine::Renderer::ProceduralMeshInstanceService::ComputeBoundingBox(*cached.MeshOutput.CpuMesh)
                    : Mathematics::BoundingBox{};
            }

            Engine::Renderer::ProceduralMeshPayload payload{};
            payload.CpuMesh = cached.MeshOutput.CpuMesh;
            payload.LocalBounds = cached.LocalBounds;
            payload.GeometryRevision = cached.Revision;
            payload.BaseColor = cached.MeshOutput.BaseColor;
            payload.Roughness = cached.MeshOutput.Roughness;
            payload.Metallic = cached.MeshOutput.Metallic;
            payload.DoubleSided = false;
            payload.IsTreeOrFoliage = false;
            payload.CastsShadows = true;

            meshService.UpsertEntityMesh(
                kVoxelWorldProviderId,
                m_RenderServices,
                world,
                entity,
                wt,
                payload,
                m_RenderServices ? &m_ChangedCasters : nullptr);

            SyncCollider(worldId, entity, comp, cached.MeshOutput.CpuMesh.get(), cached.Revision, wt);
        });

    for (auto it = m_Cache.begin(); it != m_Cache.end();)
    {
        if (it->first.WorldId == worldId && seenEntities.find(it->first.EntityBits) == seenEntities.end())
        {
            const ECS::EntityHandle stale = ECS::EntityHandle::FromBits(it->first.EntityBits);
            ReleaseVoxelWorldCollider(worldId, stale);
            meshService.ReleaseEntity(kVoxelWorldProviderId, worldId, stale, m_RenderServices);
            it = m_Cache.erase(it);
        }
        else
        {
            ++it;
        }
    }

    if (m_RenderServices && !m_ChangedCasters.empty() && m_CasterChangeStage)
        m_CasterChangeStage->Post(worldId, m_ChangedCasters);
}

} // namespace GameEngine::VoxelWorld
