#pragma once

#include "ECS/Systems.h"
#include "Engine/Rendering/ShadowCasterChanges.h"
#include "NedoBakerComponent.h"
#include "Types/FlatMap.h"

#include <cstdint>
#include <memory>
#include <string>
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

namespace GameEngine::NedoBaker
{

inline constexpr const char* kNedoBakerProviderId = "NedoBaker";

class NedoBakerExtractionSystem : public ECS::ISystem
{
  public:
    explicit NedoBakerExtractionSystem(Engine::Renderer::RenderServices* renderServices);
    ~NedoBakerExtractionSystem() override;

    const char* GetName() const override { return "NedoBakerExtractionSystem"; }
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

    struct CachedCloth
    {
        Components::NedoPresetId Preset = Components::NedoPresetId::Swatch;
        std::string CustomScenePath;
        std::string OutputDir;
        std::uint32_t BakeRevision = 0u;
        bool UsingBakedFrames = false;
        std::uint32_t Frames = 0u;
        std::uint32_t Vertices = 0u;
        float Fps = 30.0f;
        std::vector<float> AllPositionsXyz;
        std::vector<std::uint32_t> Triangles;
        float LastFrame = -1.0f;
        std::uint64_t GeometryRevision = 0u;
        std::shared_ptr<Mesh> CpuMesh;
    };

    Engine::Renderer::RenderServices* m_RenderServices = nullptr;
    std::shared_ptr<Engine::Renderer::ShadowCasterChangeStage> m_CasterChangeStage;
    FlatMap<EntityKey, CachedCloth> m_Cache;
    std::vector<Engine::Renderer::ShadowCasterChangeSphere> m_ChangedCasters;
};

} // namespace GameEngine::NedoBaker
