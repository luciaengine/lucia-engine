#pragma once

#include "ECS/Systems.h"
#include "GaussianSplatting/SplatCloud.h"
#include "Types/Types.h"

#include <memory>
#include <string>
#include <unordered_map>

namespace GameEngine::Engine::Renderer
{
class RenderServices;

// Extracts GaussianSplatRenderer components each frame, loads cached .ply/.sog clouds,
// transforms them into world submissions, and feeds GaussianSplattingNode via RenderServices.
class GaussianSplatExtractionSystem : public ECS::ISystem
{
  public:
    explicit GaussianSplatExtractionSystem(RenderServices* renderServices);

    const char* GetName() const override { return "GaussianSplatExtraction"; }
    void Update(ECS::World& world, float32 deltaTime) override;

    static std::shared_ptr<const GaussianSplatting::SplatCloud> LoadSplatCloudFromAssetPath(
        const std::string& assetPath, std::string* outError = nullptr);

  private:
    std::shared_ptr<const GaussianSplatting::SplatCloud> GetOrLoadCached(const std::string& assetPath);

    RenderServices* m_RenderServices = nullptr;
    std::unordered_map<std::string, std::shared_ptr<const GaussianSplatting::SplatCloud>> m_CloudCache;
};

} // namespace GameEngine::Engine::Renderer
