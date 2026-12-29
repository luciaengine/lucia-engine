#include "BotanicalGrowthExtractionSystem.h"

#include "BotanicalGrowthComponent.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Engine/Rendering/ProceduralMeshInstanceService.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Rendering/ShadowCasterChangeStage.h"
#include "Types/Fnv1a.h"

namespace GameEngine::BotanicalGrowth
{

std::size_t BotanicalGrowthExtractionSystem::EntityKeyHash::operator()(const EntityKey& k) const noexcept
{
    std::uint64_t h = Hashing::HashCombine(Hashing::kFnv1a64OffsetBasis, k.WorldId);
    h = Hashing::HashCombine(h, k.EntityBits);
    return static_cast<std::size_t>(h);
}

BotanicalGrowthExtractionSystem::BotanicalGrowthExtractionSystem(
    Engine::Renderer::RenderServices* renderServices)
    : m_RenderServices(renderServices)
    , m_CasterChangeStage(renderServices ? renderServices->CreateShadowCasterChangeStage() : nullptr)
{
}

bool BotanicalGrowthExtractionSystem::HasScheduledWork(ECS::World& world)
{
    if (!m_Cache.empty())
        return true;
    return world.Query<ECS::Read<Components::BotanicalGrowth>>().Count() != 0u;
}

void BotanicalGrowthExtractionSystem::Update(ECS::World& world, float32 /*deltaTime*/)
{
    const std::uint64_t worldId = world.GetWorldId();
    for (auto& [key, entry] : m_Cache)
    {
        if (key.WorldId == worldId)
            entry.SeenThisFrame = false;
    }

    m_ChangedCasters.clear();
    auto& service = Engine::Renderer::ProceduralMeshInstanceService::Get();

    world.Query<ECS::Read<Components::BotanicalGrowth>, ECS::Read<Components::WorldTransform>>().Each(
        [&](ECS::EntityHandle entity,
            const Components::BotanicalGrowth& comp,
            const Components::WorldTransform& worldTransform)
        {
            const std::uint64_t revision = HashBotanicalGrowthMesh(comp);
            const EntityKey key{worldId, entity.Bits()};
            CachedMeshEntry& cached = m_Cache[key];
            cached.SeenThisFrame = true;

            if (cached.Revision != revision || !cached.Output.CpuMesh)
            {
                cached.Output = BuildBotanicalGrowthMesh(comp);
                cached.Revision = revision;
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
            payload.CastsShadows = true;

            service.UpsertEntityMesh(kProceduralProviderId,
                                     m_RenderServices,
                                     world,
                                     entity,
                                     worldTransform,
                                     payload,
                                     &m_ChangedCasters);
        });

    for (auto it = m_Cache.begin(); it != m_Cache.end();)
    {
        if (it->first.WorldId == worldId && !it->second.SeenThisFrame)
        {
            service.ReleaseEntity(kProceduralProviderId,
                                  it->first.WorldId,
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

} // namespace GameEngine::BotanicalGrowth
