#pragma once

#include "Engine/Rendering/Pipeline/RenderPipelineNodes.h"
#include "Mathematics/Vector2.h"
#include "Types/FlatMap.h"

#include <memory>

namespace GameEngine::CBTTerrainECS
{
class CBTRenderFeature;

/// Orthographic material capture of the planar terrain drawn in a view.
class TerrainCapture
{
  public:
    bool Initialize(const std::string& nodeJson, std::string* error);
    void Declare(Engine::Renderer::Pipeline::ViewDeclare& view, CBTRenderFeature& feature);

  private:
    struct CachedView
    {
        uint64_t Digest = 0;
        bool Submitted = false;
    };
    FlatMap<Rendering::ViewId, std::shared_ptr<CachedView>> m_Views;
    std::vector<uint8> m_Params;
    std::vector<uint8> m_Materials;
    uint32_t m_Resolution = 0;
    float m_Size = 0;
    Mathematics::Vector2 m_Center{};
    bool m_FollowCamera = false;
};
}
