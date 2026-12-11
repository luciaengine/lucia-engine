#pragma once

#include "Editor/RenderGraphTickRegistry.h"
#include "Engine/Rendering/ForestStageVisualization.h"
#include "UI/UIElement.h"
#include "UI/ViewOverlay/ViewOverlay.h"

#include <optional>
#include <vector>

namespace GameEngine { struct EditorContext; }

namespace GameEngine::Editor
{
/// Reports the packed forest representations and culling used by the Scene View camera.
class ForestStageOverlay final : public ViewOverlay
{
public:
    explicit ForestStageOverlay(const EditorContext& context);
    ~ForestStageOverlay() override;
    void Present(ViewOverlayView view, UIElement& layer, const ViewOverlayCamera& camera) override;
    void Update() override;

private:
    struct View
    {
        UIElement::WeakRef<UIElement> Panel;
        ViewOverlayCamera Camera;
    };
    void SetForestHandoff(float percent);
    void UpdateImpostorEnd();
    void SyncForestRanges(UIElement& panel);
    void TickBenchmark(uint64_t windowId, Rendering::RenderGraph::RGFrame& frame);

    const EditorContext& m_Context;
    Engine::Renderer::ForestStageControls m_Controls;
    RenderGraphTickRegistry::Handle m_Tick = RenderGraphTickRegistry::kInvalidHandle;
    std::vector<View> m_Views;
    std::optional<float> m_RequestedImpostorEnd;
    bool m_SyncingRanges = false;
    bool m_OwnsProfiling = false;
    bool m_AwaitingProfiling = false;
    unsigned m_WarmupFrames = 0;
    unsigned m_BaselineSamples = 0;
    unsigned m_LiveSamples = 0;
    double m_BaselineMs = 0.0;
    double m_LiveMs = 0.0;
};
} // namespace GameEngine::Editor
