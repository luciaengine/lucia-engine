#pragma once

#include "UI/UIElement.h"
#include "UI/ViewOverlay/ViewOverlay.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace GameEngine
{
class Label;
struct EditorContext;
} // namespace GameEngine

namespace GameEngine::Editor
{

/// Formats the Scene View top-center background processing pill text for on-demand shader compiles
/// and pending texture preparation; returns empty when neither is active.
std::string BackgroundProcessingBannerText(bool shadersActive, uint64_t shadersDone, uint64_t shadersTotal,
                                           size_t texturesPreparing);

/// Reports on-demand shader compiles and pending texture preparation on the Scene View using one
/// shared pill. Holds the final "M / M" shader count briefly after the queue drains so a fast burst
/// does not strobe, and stays hidden while an opened scene resolves (SceneLoadProgressOverlay takes
/// precedence). Logs shader batch progress as "[ShaderWarmup]" lines.
class ShaderCompileProgressOverlay final : public ViewOverlay
{
  public:
    explicit ShaderCompileProgressOverlay(const EditorContext& context);

    void Present(ViewOverlayView view, UIElement& layer, const ViewOverlayCamera& camera) override;
    void Update() override;

  private:
    void Show(const std::string& text);
    void Hide();
    void LogProgress(uint64_t done, uint64_t total);

    const EditorContext& m_Context;
    std::vector<UIElement::WeakRef<Label>> m_Banners;
    bool m_Shown = false;
    std::string m_ShownText;
    // The batch: opened on the idle-to-busy edge, with the completed count then as its baseline.
    bool m_BatchActive = false;
    uint64_t m_BatchBaseCompleted = 0;
    // The post-drain hold of the final count.
    bool m_Draining = false;
    std::chrono::steady_clock::time_point m_DrainedAt{};
    // The last progress logged, so the log gets one line per change.
    uint64_t m_LoggedDone = ~0ull;
    uint64_t m_LoggedTotal = ~0ull;
};

} // namespace GameEngine::Editor
