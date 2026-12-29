#include "SdfAndProcgeoExtractionSystem.h"

#include "Assets/ModelAsset.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Engine/Rendering/ProceduralMeshInstanceService.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/ShadowCasterChangeStage.h"
#include "SdfAndProcgeoComponent.h"
#include "SdfAndProcgeoMeshBuilder.h"
#include "Types/Fnv1a.h"

#include <unordered_set>

namespace GameEngine::SdfAndProcgeo
{

std::size_t SdfAndProcgeoExtractionSystem::EntityKeyHash::operator()(const EntityKey& key) const noexcept
{
    uint64_t h = Hashing::HashCombine(Hashing::kFnv1a64OffsetBasis, key.WorldId);
    h = Hashing::HashCombine(h, key.EntityBits);
    return static_cast<std::size_t>(h);
}

SdfAndProcgeoExtractionSystem::SdfAndProcgeoExtractionSystem(
    Engine::Renderer::RenderServices* renderServices)
    : m_RenderServices(renderServices)
    , m_CasterChangeStage(renderServices ? renderServices->CreateShadowCasterChangeStage() : nullptr)
{
}

void SdfAndProcgeoExtractionSystem::ReleaseEntityCache(uint64_t worldId, ECS::EntityHandle entity)
{
    if (!entity.IsValid())
        return;
    const EntityKey key{worldId, entity.Bits()};
    m_Cache.erase(key);
}

void SdfAndProcgeoExtractionSystem::ClearCache()
{
    m_Cache.clear();
}

bool SdfAndProcgeoExtractionSystem::HasScheduledWork(ECS::World& world)
{
    if (!m_Cache.empty())
        return true;
    return world.Query<ECS::Read<Components::SdfProceduralGeometry>>().Count() != 0u;
}

void SdfAndProcgeoExtractionSystem::Update(ECS::World& world, float32 /*deltaTime*/)
{
    m_ChangedCasters.clear();

    const uint64_t worldId = world.GetWorldId();
    auto& service = Engine::Renderer::ProceduralMeshInstanceService::Get();

    std::unordered_set<uint64_t> activeEntities;
    world.Query<ECS::Read<Components::WorldTransform>, ECS::Read<Components::SdfProceduralGeometry>>().Each(
        [&](ECS::EntityHandle entity,
            const Components::WorldTransform& wt,
            const Components::SdfProceduralGeometry& comp)
        {
            const uint64_t entityBits = entity.Bits();
            activeEntities.insert(entityBits);

            const EntityKey key{worldId, entityBits};
            const uint64_t revision = HashSdfAndProcgeoMesh(comp);

            auto it = m_Cache.find(key);
            if (it == m_Cache.end() || it->second.Revision != revision || !it->second.CpuMesh)
            {
                const SdfAndProcgeoMeshOutput output = BuildSdfAndProcgeoMeshOutput(comp);
                CachedMesh cached{};
                cached.Revision = output.Revision;
                cached.CpuMesh = output.CpuMesh;
                if (cached.CpuMesh && !cached.CpuMesh->Vertices.empty())
                {
                    cached.LocalBounds =
                        Engine::Renderer::ProceduralMeshInstanceService::ComputeBoundingBox(*cached.CpuMesh);
                }
                cached.BaseColor = output.BaseColor;
                cached.Roughness = output.Roughness;
                cached.Metallic = output.Metallic;
                it = m_Cache.insert_or_assign(key, std::move(cached)).first;
            }

            if (!it->second.CpuMesh ||
                it->second.CpuMesh->Vertices.empty() ||
                it->second.CpuMesh->Indices.empty())
            {
                service.ReleaseEntity(kSdfAndProcgeoProviderId, worldId, entity, m_RenderServices);
                return;
            }

            Engine::Renderer::ProceduralMeshPayload payload{};
            payload.CpuMesh = it->second.CpuMesh;
            payload.LocalBounds = it->second.LocalBounds;
            payload.GeometryRevision = it->second.Revision;
            payload.BaseColor = it->second.BaseColor;
            payload.Roughness = it->second.Roughness;
            payload.Metallic = it->second.Metallic;
            payload.DoubleSided = (comp.Mode == SdfAndProcgeoMode::RoadJunction);
            payload.IsTreeOrFoliage = false;
            payload.CastsShadows = true;

            service.UpsertEntityMesh(kSdfAndProcgeoProviderId,
                                     m_RenderServices,
                                     world,
                                     entity,
                                     wt,
                                     payload,
                                     &m_ChangedCasters);
        });

    for (auto it = m_Cache.begin(); it != m_Cache.end();)
    {
        if (it->first.WorldId == worldId && !activeEntities.contains(it->first.EntityBits))
        {
            service.ReleaseEntity(kSdfAndProcgeoProviderId,
                                  worldId,
                                  ECS::EntityHandle::FromBits(it->first.EntityBits),
                                  m_RenderServices);
            it = m_Cache.erase(it);
        }
        else
        {
            ++it;
        }
    }

    if (!m_ChangedCasters.empty() && m_CasterChangeStage)
        m_CasterChangeStage->Post(worldId, m_ChangedCasters);
}

} // namespace GameEngine::SdfAndProcgeo
