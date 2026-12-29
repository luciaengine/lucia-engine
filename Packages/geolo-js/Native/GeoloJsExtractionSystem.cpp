#include "GeoloJsExtractionSystem.h"

#include "Components/Rendering/LocalBounds.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Engine/Rendering/ProceduralMeshInstanceService.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/ShadowCasterChangeStage.h"
#include "GeoloJsComponent.h"
#include "GeoloJsMeshBuilder.h"
#include "Types/FlatSet.h"

#include <utility>
#include <vector>

namespace GameEngine::GeoloJs
{

GeoloJsExtractionSystem::GeoloJsExtractionSystem(
    Engine::Renderer::RenderServices* renderServices)
    : m_RenderServices(renderServices)
    , m_CasterChangeStage(renderServices ? renderServices->CreateShadowCasterChangeStage() : nullptr)
{
}

GeoloJsExtractionSystem::~GeoloJsExtractionSystem() = default;

bool GeoloJsExtractionSystem::HasScheduledWork(ECS::World& world)
{
    if (!m_Cache.Empty())
        return true;
    return world.Query<ECS::Read<Components::GeoloFormation>>().Count() != 0u;
}

void GeoloJsExtractionSystem::Update(ECS::World& world, float /*deltaTime*/)
{
    const uint64_t worldId = world.GetWorldId();
    m_ChangedCasters.clear();

    FlatSet<uint64_t> seenEntities;
    std::vector<std::pair<ECS::EntityHandle, Components::LocalBounds>> updatedBounds;

    world.Query<ECS::Read<Components::GeoloFormation>>().Each(
        [&](ECS::EntityHandle entity, const Components::GeoloFormation& comp)
        {
            const uint64_t entityBits = entity.Bits();
            seenEntities.Insert(entityBits);

            Components::WorldTransform worldTransform{};
            if (const auto* wt = world.GetComponent<Components::WorldTransform>(entity))
            {
                worldTransform = *wt;
            }
            else if (const auto* tf = world.GetComponent<Components::Transform>(entity))
            {
                worldTransform.Position = tf->Position;
                worldTransform.Basis = tf->Basis;
                worldTransform.Version = 1u;
            }

            const EntityKey key{worldId, entityBits};
            const uint64_t desiredRev = HashGeoloFormation(comp);
            CachedMesh* entry = m_Cache.Find(key);
            if (!entry || entry->Revision != desiredRev || !entry->CpuMesh)
            {
                GeoloCpuMeshOutput built = BuildGeoloFormationMesh(comp);
                CachedMesh next{};
                next.Revision = built.Revision;
                next.CpuMesh = std::move(built.CpuMesh);
                next.LocalBounds = built.LocalBounds;
                next.BaseColor = built.BaseColor;
                next.Roughness = built.Roughness;
                next.Metallic = built.Metallic;
                entry = &m_Cache.InsertOrAssign(key, std::move(next));

                Components::LocalBounds lb{};
                lb.Box = entry->LocalBounds;
                updatedBounds.emplace_back(entity, lb);
            }

            Engine::Renderer::ProceduralMeshPayload payload{};
            payload.CpuMesh = entry->CpuMesh;
            payload.LocalBounds = entry->LocalBounds;
            payload.GeometryRevision = entry->Revision;
            payload.BaseColor = entry->BaseColor;
            payload.Roughness = entry->Roughness;
            payload.Metallic = entry->Metallic;
            payload.DoubleSided = false;
            payload.IsTreeOrFoliage = false;
            payload.CastsShadows = comp.CastsShadows;

            Engine::Renderer::ProceduralMeshInstanceService::Get().UpsertEntityMesh(
                kGeoloJsProviderId,
                m_RenderServices,
                world,
                entity,
                worldTransform,
                payload,
                &m_ChangedCasters);
        });

    for (const auto& [entity, lb] : updatedBounds)
        world.AddComponent(entity, lb);

    m_Cache.EraseIf([&](const EntityKey& key, const CachedMesh&) {
        if (key.WorldId == worldId && !seenEntities.Contains(key.EntityBits))
        {
            Engine::Renderer::ProceduralMeshInstanceService::Get().ReleaseEntity(
                kGeoloJsProviderId,
                worldId,
                ECS::EntityHandle::FromBits(key.EntityBits),
                m_RenderServices);
            return true;
        }
        return false;
    });

    if (!m_ChangedCasters.empty() && m_CasterChangeStage)
        m_CasterChangeStage->Post(worldId, m_ChangedCasters);
}

} // namespace GameEngine::GeoloJs
