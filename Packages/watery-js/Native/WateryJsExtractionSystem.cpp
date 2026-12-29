#include "WateryJsExtractionSystem.h"

#include "Components/Rendering/LocalBounds.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Engine/Rendering/ProceduralMeshInstanceService.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/ShadowCasterChangeStage.h"
#include "WateryJsComponent.h"

#include <utility>
#include <vector>

namespace GameEngine::WateryJs
{

WateryJsExtractionSystem::WateryJsExtractionSystem(
    Engine::Renderer::RenderServices* renderServices)
    : m_RenderServices(renderServices)
    , m_CasterChangeStage(renderServices ? renderServices->CreateShadowCasterChangeStage() : nullptr)
{
}

bool WateryJsExtractionSystem::HasScheduledWork(ECS::World& world)
{
    if (!m_Cache.Empty())
        return true;
    return world.Query<ECS::Read<Components::WateryWaterBody>>().Count() != 0u;
}

void WateryJsExtractionSystem::Update(ECS::World& world, float32 /*deltaTime*/)
{
    const std::uint64_t worldId = world.GetWorldId();
    for (auto& [key, entry] : m_Cache)
    {
        if (key.WorldId == worldId)
            entry.SeenThisFrame = false;
    }

    m_ChangedCasters.clear();
    std::vector<std::pair<ECS::EntityHandle, Components::LocalBounds>> updatedBounds;
    auto& service = Engine::Renderer::ProceduralMeshInstanceService::Get();

    world.Query<ECS::Read<Components::WateryWaterBody>, ECS::Read<Components::WorldTransform>>().Each(
        [&](ECS::EntityHandle entity,
            const Components::WateryWaterBody& comp,
            const Components::WorldTransform& worldTransform)
        {
            const std::uint64_t revision = HashWateryWaterBody(comp);
            const EntityKey key{worldId, entity.Bits()};
            CachedMeshEntry& cached = m_Cache.GetOrInsert(key);
            cached.SeenThisFrame = true;

            if (cached.Revision != revision || !cached.Output.CpuMesh)
            {
                cached.Output = BuildWateryWaterBodyMesh(comp);
                cached.Revision = revision;

                Components::LocalBounds lb{};
                lb.Box = cached.Output.LocalBounds;
                updatedBounds.emplace_back(entity, lb);
            }

            Engine::Renderer::ProceduralMeshPayload payload{};
            payload.CpuMesh = cached.Output.CpuMesh;
            payload.LocalBounds = cached.Output.LocalBounds;
            payload.GeometryRevision = cached.Revision;
            payload.BaseColor = cached.Output.BaseColor;
            payload.Roughness = cached.Output.Roughness;
            payload.Metallic = cached.Output.Metallic;
            payload.DoubleSided = cached.Output.DoubleSided;
            payload.IsTreeOrFoliage = cached.Output.IsTreeOrFoliage;
            payload.CastsShadows = comp.CastsShadows;

            service.UpsertEntityMesh(kWateryJsProviderId,
                                     m_RenderServices,
                                     world,
                                     entity,
                                     worldTransform,
                                     payload,
                                     &m_ChangedCasters);
        });

    for (const auto& [entity, lb] : updatedBounds)
        world.AddComponent(entity, lb);

    m_Cache.EraseIf([&](const EntityKey& key, const CachedMeshEntry& entry) {
        if (key.WorldId == worldId && !entry.SeenThisFrame)
        {
            service.ReleaseEntity(kWateryJsProviderId,
                                  key.WorldId,
                                  ECS::EntityHandle::FromBits(key.EntityBits),
                                  m_RenderServices);
            return true;
        }
        return false;
    });

    if (!m_ChangedCasters.empty() && m_CasterChangeStage)
        m_CasterChangeStage->Post(worldId, m_ChangedCasters);
}

} // namespace GameEngine::WateryJs
