#pragma once

#include "ECS/Systems.h"
#include "Engine/Rendering/ShadowCasterChanges.h"
#include "TreadmarksField.h"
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

namespace GameEngine::Treadmarks
{

inline constexpr const char* kTreadmarksProviderId = "TreadmarksJs";

class TreadmarksExtractionSystem : public ECS::ISystem
{
  public:
    explicit TreadmarksExtractionSystem(Engine::Renderer::RenderServices* renderServices);
    ~TreadmarksExtractionSystem() override;

    const char* GetName() const override { return "TreadmarksExtractionSystem"; }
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

        bool operator<(const EntityKey& other) const noexcept
        {
            if (WorldId != other.WorldId)
                return WorldId < other.WorldId;
            return EntityBits < other.EntityBits;
        }
    };

    struct CachedSurface
    {
        TreadmarksField Field{};
        SurfaceKind Kind = SurfaceKind::Snow;
        std::uint32_t Resolution = 128u;
        std::uint32_t Levels = 2u;
        float CellSize = 0.02f;
        float MaxSink = 0.095f;
        float Wetness = 0.0f;
        float SnowCohesion = 0.54f;
        float WeatherRefillRate = 0.0f;
        std::uint32_t LastActionNonce = 0u;
        std::uint64_t GeometryRevision = 0u;
        std::shared_ptr<Mesh> CpuMesh;
    };

    Engine::Renderer::RenderServices* m_RenderServices = nullptr;
    std::shared_ptr<Engine::Renderer::ShadowCasterChangeStage> m_CasterChangeStage;
    FlatMap<EntityKey, CachedSurface> m_Cache;
    std::vector<Engine::Renderer::ShadowCasterChangeSphere> m_ChangedCasters;
};

} // namespace GameEngine::Treadmarks
