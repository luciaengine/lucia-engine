#include "FireyJsExtractionSystem.h"

#include "Components/Rendering/LocalBounds.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Engine/Rendering/ProceduralMeshInstanceService.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/ShadowCasterChangeStage.h"
#include "FireyJsComponent.h"
#include "FireyJsMeshBuilder.h"
#include "Types/FlatSet.h"

#include <utility>
#include <vector>

namespace GameEngine::FireyJs
{

FireyJsExtractionSystem::FireyJsExtractionSystem(
    Engine::Renderer::RenderServices* renderServices)
    : m_RenderServices(renderServices)
    , m_CasterChangeStage(renderServices ? renderServices->CreateShadowCasterChangeStage() : nullptr)
{
}

FireyJsExtractionSystem::~FireyJsExtractionSystem() = default;

bool FireyJsExtractionSystem::HasScheduledWork(ECS::World& world)
{
    if (!m_Cache.Empty())
        return true;
    return world.Query<ECS::Read<Components::FireyEffect>>().Count() != 0u;
}

void FireyJsExtractionSystem::Update(ECS::World& world, float /*deltaTime*/)
{
    const uint64_t worldId = world.GetWorldId();
    m_ChangedCasters.clear();

    FlatSet<uint64_t> seenEntities;
    std::vector<std::pair<ECS::EntityHandle, Components::LocalBounds>> updatedBounds;

    world.Query<ECS::Read<Components::FireyEffect>>().Each(
        [&](ECS::EntityHandle entity, const Components::FireyEffect& comp)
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
            const uint64_t desiredRev = HashFireyComponent(comp);
            CachedMesh* entry = m_Cache.Find(key);
            if (!entry || entry->Revision != desiredRev)
            {
                FireyCpuMesh built = BuildFireyMesh(comp);
                CachedMesh next{};
                next.Revision = built.Revision;
                next.CpuMesh = std::move(built.CpuMesh);
                next.LocalBounds = built.LocalBounds;
                next.BaseColor = built.BaseColor;
                next.Roughness = built.Roughness;
                next.Metallic = built.Metallic;
                next.DoubleSided = built.DoubleSided;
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
            payload.DoubleSided = entry->DoubleSided;
            payload.IsTreeOrFoliage = false;
            payload.CastsShadows = comp.CastsShadows;

            Engine::Renderer::ProceduralMeshInstanceService::Get().UpsertEntityMesh(
                kFireyJsProviderId,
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
        return key.WorldId == worldId && !seenEntities.Contains(key.EntityBits);
    });

    if (!m_ChangedCasters.empty() && m_CasterChangeStage)
        m_CasterChangeStage->Post(worldId, m_ChangedCasters);
}

} // namespace GameEngine::FireyJs
