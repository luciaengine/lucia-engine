#include "AlltagExtractionSystem.h"

#include "AlltagComponent.h"
#include "AlltagMeshBuilder.h"
#include "Components/Rendering/LocalBounds.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Engine/Rendering/ProceduralMeshInstanceService.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/ShadowCasterChangeStage.h"
#include "Types/FlatSet.h"

#include <utility>
#include <vector>

namespace GameEngine::AlltagJs
{

AlltagExtractionSystem::AlltagExtractionSystem(Engine::Renderer::RenderServices* renderServices)
    : m_RenderServices(renderServices)
    , m_CasterChangeStage(renderServices ? renderServices->CreateShadowCasterChangeStage() : nullptr)
{
}

AlltagExtractionSystem::~AlltagExtractionSystem() = default;

bool AlltagExtractionSystem::HasScheduledWork(ECS::World& world)
{
    if (!m_Cache.Empty())
        return true;
    return world.Query<ECS::Read<Components::AlltagObject>>().Count() != 0u;
}

void AlltagExtractionSystem::Update(ECS::World& world, float /*deltaTime*/)
{
    const uint64_t worldId = world.GetWorldId();
    m_ChangedCasters.clear();

    FlatSet<uint64_t> seenEntities;
    std::vector<std::pair<ECS::EntityHandle, Components::LocalBounds>> updatedBounds;

    world.Query<ECS::Read<Components::AlltagObject>>().Each(
        [&](ECS::EntityHandle entity, const Components::AlltagObject& comp)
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
            const uint64_t desiredRev = HashAlltagObject(comp);
            CachedMesh* cached = m_Cache.Find(key);
            if (!cached || cached->Revision != desiredRev)
            {
                AlltagCpuMesh built = BuildAlltagMesh(comp);
                CachedMesh entry{};
                entry.Revision = built.Revision;
                entry.CpuMesh = std::move(built.CpuMesh);
                entry.LocalBounds = built.LocalBounds;
                entry.BaseColor = built.BaseColor;
                entry.Roughness = built.Roughness;
                entry.Metallic = built.Metallic;
                cached = &m_Cache.InsertOrAssign(key, std::move(entry));

                Components::LocalBounds lb{};
                lb.Box = cached->LocalBounds;
                updatedBounds.emplace_back(entity, lb);
            }

            Engine::Renderer::ProceduralMeshPayload payload{};
            payload.CpuMesh = cached->CpuMesh;
            payload.LocalBounds = cached->LocalBounds;
            payload.GeometryRevision = cached->Revision;
            payload.BaseColor = cached->BaseColor;
            payload.Roughness = cached->Roughness;
            payload.Metallic = cached->Metallic;
            payload.DoubleSided = false;
            payload.IsTreeOrFoliage = false;
            payload.CastsShadows = comp.CastsShadows;

            Engine::Renderer::ProceduralMeshInstanceService::Get().UpsertEntityMesh(
                kAlltagProviderId,
                m_RenderServices,
                world,
                entity,
                worldTransform,
                payload,
                &m_ChangedCasters);
        });

    for (const auto& [entity, lb] : updatedBounds)
        world.AddComponent(entity, lb);

    std::vector<EntityKey> staleKeys;
    for (const auto& [key, _] : m_Cache)
    {
        if (key.WorldId == worldId && !seenEntities.Contains(key.EntityBits))
            staleKeys.push_back(key);
    }
    for (const auto& key : staleKeys)
        m_Cache.Erase(key);

    if (!m_ChangedCasters.empty() && m_CasterChangeStage)
        m_CasterChangeStage->Post(worldId, m_ChangedCasters);
}

} // namespace GameEngine::AlltagJs
