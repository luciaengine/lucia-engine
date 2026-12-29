#pragma once

#include "VoxelWorldMeshBuilder.h"

#include "ECS/ECS.h"
#include "ECS/Systems.h"
#include "Engine/Rendering/ShadowCasterChanges.h"
#include "Mathematics/Geometry.h"

#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

namespace GameEngine::Engine::Renderer
{
class RenderServices;
class ShadowCasterChangeStage;
}

namespace GameEngine::VoxelWorld
{

void ReleaseVoxelWorldCollider(std::uint64_t worldId, ECS::EntityHandle entity);
void ReleaseAllVoxelWorldColliders();

class VoxelWorldExtractionSystem : public ECS::ISystem
{
public:
    explicit VoxelWorldExtractionSystem(Engine::Renderer::RenderServices* renderServices = nullptr);
    ~VoxelWorldExtractionSystem() override = default;

    const char* GetName() const override { return "VoxelWorldExtractionSystem"; }
    bool RequiresExclusiveUpdate() const override { return true; }
    void Update(ECS::World& world, float deltaTime) override;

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

    struct CachedEntry
    {
        std::uint64_t Revision = 0u;
        VoxelWorldMeshOutput MeshOutput;
        Mathematics::BoundingBox LocalBounds{};
    };

    Engine::Renderer::RenderServices* m_RenderServices = nullptr;
    std::shared_ptr<Engine::Renderer::ShadowCasterChangeStage> m_CasterChangeStage;
    std::vector<Engine::Renderer::ShadowCasterChangeSphere> m_ChangedCasters;
    std::unordered_map<EntityKey, CachedEntry, EntityKeyHash> m_Cache;
};

} // namespace GameEngine::VoxelWorld
