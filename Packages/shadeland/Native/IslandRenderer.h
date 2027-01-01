#pragma once

#include "Rendering/Core/Pipeline/PipelineTypes.h"
#include "Rendering/Core/RenderGraph/RGFrame.h"
#include <memory>
#include <nlohmann/json_fwd.hpp>

namespace GameEngine::Shadeland
{
struct Brush;
struct IslandOutput
{
    Rendering::TextureHandle Color, Depth, Info;
    Rendering::RenderGraph::RGTexture ColorTarget, DepthTarget, InfoTarget;
    Rendering::RenderGraph::RGFrameStamp RenderedFor;
};
class IslandRenderer
{
  public:
    explicit IslandRenderer(Rendering::IDevice& device);
    ~IslandRenderer();
    std::string Paint(const Brush& brush, std::string_view phase, float x, float y, bool shift);
    void CommitStroke(uint64_t parent, uint64_t revision);
    void Restore(uint32_t seed, uint64_t from, uint64_t to, bool seedChanged, bool alpine = false, float bearing = 0, float tide = 0);
    bool Render(Rendering::RenderGraph::RGFrame& graph, uint32_t width, uint32_t height,
                const nlohmann::json& camera, const nlohmann::json& settings, float time, float beat,
                IslandOutput& output);

  private:
    struct Resources;
    std::shared_ptr<Resources> m_Resources;
};
} // namespace GameEngine::Shadeland
