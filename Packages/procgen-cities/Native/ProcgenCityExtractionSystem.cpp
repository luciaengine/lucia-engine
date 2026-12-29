#include "ProcgenCityExtractionSystem.h"

#include "Components/Rendering/LocalBounds.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Engine/Rendering/ProceduralMeshInstanceService.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/ShadowCasterChangeStage.h"
#include "ProcgenCityComponent.h"
#include "ProcgenCityMeshBuilder.h"

#include <unordered_set>
#include <utility>
#include <vector>

namespace GameEngine::ProcgenCities
{

ProcgenCityExtractionSystem::ProcgenCityExtractionSystem(
    Engine::Renderer::RenderServices* renderServices)
    : m_RenderServices(renderServices)
    , m_CasterChangeStage(renderServices ? renderServices->CreateShadowCasterChangeStage() : nullptr)
{
}

ProcgenCityExtractionSystem::~ProcgenCityExtractionSystem() = default;

bool ProcgenCityExtractionSystem::HasScheduledWork(ECS::World& world)
{
    if (!m_Cache.empty())
        return true;
    return world.Query<ECS::Read<Components::ProcgenCity>>().Count() != 0u;
}

void ProcgenCityExtractionSystem::Update(ECS::World& world, float /*deltaTime*/)
{
    const uint64_t worldId = world.GetWorldId();
    m_ChangedCasters.clear();

    std::unordered_set<uint64_t> seenEntities;
    std::vector<std::pair<ECS::EntityHandle, Components::LocalBounds>> updatedBounds;

    world.Query<ECS::Read<Components::ProcgenCity>>().Each(
        [&](ECS::EntityHandle entity, const Components::ProcgenCity& comp)
        {
            if (comp.UseRichSceneHierarchy)
            {
                Engine::Renderer::ProceduralMeshInstanceService::Get().ReleaseEntity(
                    kProcgenCityProviderId, worldId, entity, m_RenderServices);
                return;
            }
            const uint64_t entityBits = entity.Bits();
            seenEntities.insert(entityBits);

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
            const uint64_t desiredRev = HashProcgenCity(comp);
            auto it = m_Cache.find(key);
            if (it == m_Cache.end() || it->second.Revision != desiredRev)
            {
                ProcgenCityCpuMesh built = BuildProcgenCity(comp);
                CachedMesh entry{};
                entry.Revision = built.Revision;
                entry.CpuMesh = std::move(built.CpuMesh);
                entry.LocalBounds = built.LocalBounds;
                entry.BaseColor = built.BaseColor;
                entry.Roughness = built.Roughness;
                entry.Metallic = built.Metallic;
                it = m_Cache.insert_or_assign(key, std::move(entry)).first;

                Components::LocalBounds lb{};
                lb.Box = it->second.LocalBounds;
                updatedBounds.emplace_back(entity, lb);
            }

            Engine::Renderer::ProceduralMeshPayload payload{};
            payload.CpuMesh = it->second.CpuMesh;
            payload.LocalBounds = it->second.LocalBounds;
            payload.GeometryRevision = it->second.Revision;
            payload.BaseColor = it->second.BaseColor;
            payload.Roughness = it->second.Roughness;
            payload.Metallic = it->second.Metallic;
            payload.DoubleSided = false;
            payload.IsTreeOrFoliage = false;
            payload.CastsShadows = comp.CastsShadows;

            Engine::Renderer::ProceduralMeshInstanceService::Get().UpsertEntityMesh(
                kProcgenCityProviderId,
                m_RenderServices,
                world,
                entity,
                worldTransform,
                payload,
                &m_ChangedCasters);
        });

    for (const auto& [entity, lb] : updatedBounds)
        world.AddComponent(entity, lb);

    for (auto it = m_Cache.begin(); it != m_Cache.end(); )
    {
        if (it->first.WorldId == worldId && !seenEntities.contains(it->first.EntityBits))
            it = m_Cache.erase(it);
        else
            ++it;
    }

    if (!m_ChangedCasters.empty() && m_CasterChangeStage)
        m_CasterChangeStage->Post(worldId, m_ChangedCasters);
}

} // namespace GameEngine::ProcgenCities
