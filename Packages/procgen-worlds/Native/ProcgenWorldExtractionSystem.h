#pragma once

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

namespace GameEngine::ProcgenWorlds
{

class ProcgenWorldExtractionSystem : public ECS::ISystem
{
public:
    explicit ProcgenWorldExtractionSystem(Engine::Renderer::RenderServices* renderServices);
    ~ProcgenWorldExtractionSystem() override;

    const char* GetName() const override { return "ProcgenWorldExtractionSystem"; }
    bool RequiresExclusiveUpdate() const override { return true; }
    void Update(ECS::World& world, float deltaTime) override;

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
        size_t operator()(const EntityKey& k) const noexcept
        {
            return static_cast<size_t>((k.WorldId * 11400714819323198485ull) ^ (k.EntityBits + 0x9e3779b97f4a7c15ull));
        }
    };

    struct CachedMesh
    {
        uint64_t Revision = 0u;
        std::shared_ptr<Mesh> CpuMesh;
        Mathematics::BoundingBox LocalBounds{};
        Mathematics::Vector4 BaseColor{0.42f, 0.56f, 0.44f, 1.0f};
        float Roughness = 0.86f;
        float Metallic = 0.0f;
    };

    Engine::Renderer::RenderServices* m_RenderServices = nullptr;
    std::shared_ptr<Engine::Renderer::ShadowCasterChangeStage> m_CasterChangeStage;
    std::unordered_map<EntityKey, CachedMesh, EntityKeyHash> m_Cache;
    std::vector<Engine::Renderer::ShadowCasterChangeSphere> m_ChangedCasters;
};

} // namespace GameEngine::ProcgenWorlds
