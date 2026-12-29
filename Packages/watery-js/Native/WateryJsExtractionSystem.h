#pragma once

#include "ECS/Systems.h"
#include "Engine/Rendering/ShadowCasterChanges.h"
#include "Types/FlatMap.h"
#include "WateryJsMeshBuilder.h"

#include <cstdint>
#include <memory>
#include <vector>

namespace GameEngine::Engine::Renderer
{
class RenderServices;
class ShadowCasterChangeStage;
}

namespace GameEngine::WateryJs
{

class WateryJsExtractionSystem : public ECS::ISystem
{
public:
    explicit WateryJsExtractionSystem(Engine::Renderer::RenderServices* renderServices = nullptr);
    ~WateryJsExtractionSystem() override = default;

    const char* GetName() const override { return "WateryJsExtractionSystem"; }
    bool RequiresExclusiveUpdate() const override { return true; }
    void Update(ECS::World& world, float32 deltaTime) override;

protected:
    bool HasScheduledWork(ECS::World& world) override;

private:
    struct EntityKey
    {
        std::uint64_t WorldId = 0u;
        std::uint64_t EntityBits = 0u;

        bool operator<(const EntityKey& other) const noexcept
        {
            if (WorldId != other.WorldId)
                return WorldId < other.WorldId;
            return EntityBits < other.EntityBits;
        }

        bool operator==(const EntityKey& other) const noexcept
        {
            return WorldId == other.WorldId && EntityBits == other.EntityBits;
        }
    };

    struct CachedMeshEntry
    {
        std::uint64_t Revision = 0u;
        WateryJsMeshOutput Output;
        bool SeenThisFrame = false;
    };

    Engine::Renderer::RenderServices* m_RenderServices = nullptr;
    std::shared_ptr<Engine::Renderer::ShadowCasterChangeStage> m_CasterChangeStage;
    std::vector<Engine::Renderer::ShadowCasterChangeSphere> m_ChangedCasters;
    FlatMap<EntityKey, CachedMeshEntry> m_Cache;
};

} // namespace GameEngine::WateryJs
