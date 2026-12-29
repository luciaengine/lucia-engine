#pragma once

#include "ECS/Systems.h"
#include "Engine/Rendering/ShadowCasterChanges.h"
#include "Mathematics/Geometry.h"
#include "Mathematics/Vector4.h"
#include "Types/FlatMap.h"

#include <cstdint>
#include <memory>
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

namespace GameEngine::GroundsJs
{

class GroundsJsExtractionSystem : public ECS::ISystem
{
public:
    explicit GroundsJsExtractionSystem(Engine::Renderer::RenderServices* renderServices);
    ~GroundsJsExtractionSystem() override;

    const char* GetName() const override { return "GroundsJsExtractionSystem"; }
    bool RequiresExclusiveUpdate() const override { return true; }
    void Update(ECS::World& world, float deltaTime) override;

protected:
    bool HasScheduledWork(ECS::World& world) override;

private:
    struct EntityKey
    {
        uint64_t WorldId = 0u;
        uint64_t EntityBits = 0u;

        bool operator<(const EntityKey& other) const noexcept
        {
            if (WorldId != other.WorldId)
                return WorldId < other.WorldId;
            return EntityBits < other.EntityBits;
        }
    };

    struct CachedMesh
    {
        uint64_t Revision = 0u;
        std::shared_ptr<Mesh> CpuMesh;
        Mathematics::BoundingBox LocalBounds{};
        Mathematics::Vector4 BaseColor{0.82f, 0.85f, 0.89f, 1.0f};
        float Roughness = 0.68f;
        float Metallic = 0.0f;
    };

    Engine::Renderer::RenderServices* m_RenderServices = nullptr;
    std::shared_ptr<Engine::Renderer::ShadowCasterChangeStage> m_CasterChangeStage;
    FlatMap<EntityKey, CachedMesh> m_Cache;
    std::vector<Engine::Renderer::ShadowCasterChangeSphere> m_ChangedCasters;
};

} // namespace GameEngine::GroundsJs
