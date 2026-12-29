#pragma once

#include "ECS/ECS.h"
#include "ECS/Systems.h"
#include "Engine/Rendering/ShadowCasterChanges.h"
#include "Mathematics/Geometry.h"
#include "Mathematics/Vector4.h"

#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

namespace GameEngine
{
struct Mesh;
}

namespace GameEngine::Engine::Renderer
{
class RenderServices;
class ShadowCasterChangeStage;
}

namespace GameEngine::SdfAndProcgeo
{

class SdfAndProcgeoExtractionSystem : public ECS::ISystem
{
public:
    explicit SdfAndProcgeoExtractionSystem(Engine::Renderer::RenderServices* renderServices = nullptr);
    ~SdfAndProcgeoExtractionSystem() override = default;

    const char* GetName() const override { return "SdfAndProcgeoExtractionSystem"; }
    bool RequiresExclusiveUpdate() const override { return true; }
    void Update(ECS::World& world, float32 deltaTime) override;

    void ReleaseEntityCache(uint64_t worldId, ECS::EntityHandle entity);
    void ClearCache();

protected:
    bool HasScheduledWork(ECS::World& world) override;

private:
    struct EntityKey
    {
        uint64_t WorldId = 0u;
        uint64_t EntityBits = 0u;

        bool operator==(const EntityKey& other) const noexcept
        {
            return WorldId == other.WorldId && EntityBits == other.EntityBits;
        }
    };

    struct EntityKeyHash
    {
        std::size_t operator()(const EntityKey& key) const noexcept;
    };

    struct CachedMesh
    {
        uint64_t Revision = 0u;
        std::shared_ptr<Mesh> CpuMesh;
        Mathematics::BoundingBox LocalBounds{};
        Mathematics::Vector4 BaseColor{0.62f, 0.62f, 0.62f, 1.0f};
        float Roughness = 0.65f;
        float Metallic = 0.0f;
    };

    Engine::Renderer::RenderServices* m_RenderServices = nullptr;
    std::shared_ptr<Engine::Renderer::ShadowCasterChangeStage> m_CasterChangeStage;
    std::vector<Engine::Renderer::ShadowCasterChangeSphere> m_ChangedCasters;
    std::unordered_map<EntityKey, CachedMesh, EntityKeyHash> m_Cache;
};

} // namespace GameEngine::SdfAndProcgeo
