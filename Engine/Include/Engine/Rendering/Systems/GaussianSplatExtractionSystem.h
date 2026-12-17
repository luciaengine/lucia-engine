#pragma once

#include "ECS/Systems.h"
#include "GaussianSplatting/SplatCloud.h"
#include "Types/FlatMap.h"
#include "Types/Types.h"

#include <memory>
#include <string>
#include <vector>

namespace GameEngine::Engine::Renderer
{
class RenderServices;

// Extracts GaussianSplatRenderer components each frame, loads cached .ply/.sog clouds +
// SplatLodChain levels, transforms them into world submissions, and feeds GaussianSplattingNode.
class GaussianSplatExtractionSystem : public ECS::ISystem
{
  public:
    explicit GaussianSplatExtractionSystem(RenderServices* renderServices);

    const char* GetName() const override { return "GaussianSplatExtraction"; }
    void Update(ECS::World& world, float32 deltaTime) override;

    static std::shared_ptr<const GaussianSplatting::SplatCloud> LoadSplatCloudFromAssetPath(
        const std::string& assetPath, std::string* outError = nullptr);

  private:
    struct CachedLodCloud
    {
        std::vector<std::shared_ptr<const GaussianSplatting::SplatCloud>> Levels;
    };

    const CachedLodCloud* GetOrLoadCached(const std::string& assetPath);

    RenderServices* m_RenderServices = nullptr;
    FlatMap<std::string, CachedLodCloud> m_CloudCache;
};

} // namespace GameEngine::Engine::Renderer
