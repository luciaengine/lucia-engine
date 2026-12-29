#pragma once

#include "ECS/Systems.h"
#include "Engine/Rendering/ShadowCasterChanges.h"
#include "HydrologyRiversMeshBuilder.h"

#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

namespace GameEngine::Engine::Renderer
{
class RenderServices;
class ShadowCasterChangeStage;
}

namespace GameEngine::HydrologyRivers
{

class HydrologyRiversExtractionSystem : public ECS::ISystem
{
public:
    explicit HydrologyRiversExtractionSystem(Engine::Renderer::RenderServices* renderServices = nullptr);
    ~HydrologyRiversExtractionSystem() override = default;

    const char* GetName() const override { return "HydrologyRiversExtractionSystem"; }
    bool RequiresExclusiveUpdate() const override { return true; }
    void Update(ECS::World& world, float32 deltaTime) override;

protected:
    bool HasScheduledWork(ECS::World& world) override;

private:
    struct EntityKey
    {
        std::uint64_t WorldId = 0u;
        std::uint64_t EntityBits = 0u;

        bool operator==(const EntityKey& other) const noexcept
        {
            return WorldId == other.WorldId && EntityBits == other.EntityBits;
        }
    };

    struct EntityKeyHash
    {
        std::size_t operator()(const EntityKey& k) const noexcept;
    };

    struct CachedMeshEntry
    {
        std::uint64_t Revision = 0u;
        HydrologyRiversMeshOutput Output;
        bool SeenThisFrame = false;
    };

    Engine::Renderer::RenderServices* m_RenderServices = nullptr;
    std::shared_ptr<Engine::Renderer::ShadowCasterChangeStage> m_CasterChangeStage;
    std::vector<Engine::Renderer::ShadowCasterChangeSphere> m_ChangedCasters;
    std::unordered_map<EntityKey, CachedMeshEntry, EntityKeyHash> m_Cache;
};

} // namespace GameEngine::HydrologyRivers
