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

namespace GameEngine::GeoloJs
{

class GeoloJsExtractionSystem : public ECS::ISystem
{
public:
    explicit GeoloJsExtractionSystem(Engine::Renderer::RenderServices* renderServices);
    ~GeoloJsExtractionSystem() override;

    const char* GetName() const override { return "GeoloJsExtractionSystem"; }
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
            return (WorldId != other.WorldId) ? (WorldId < other.WorldId) : (EntityBits < other.EntityBits);
        }
    };

    struct CachedMesh
    {
        uint64_t Revision = 0u;
        std::shared_ptr<Mesh> CpuMesh;
        Mathematics::BoundingBox LocalBounds{};
        Mathematics::Vector4 BaseColor{0.301f, 0.143f, 0.098f, 1.0f};
        float Roughness = 0.91f;
        float Metallic = 0.0f;
    };

    Engine::Renderer::RenderServices* m_RenderServices = nullptr;
    std::shared_ptr<Engine::Renderer::ShadowCasterChangeStage> m_CasterChangeStage;
    FlatMap<EntityKey, CachedMesh> m_Cache;
    std::vector<Engine::Renderer::ShadowCasterChangeSphere> m_ChangedCasters;
};

} // namespace GameEngine::GeoloJs
