#pragma once

#include "Panels/GraphPanel.h"
#include "Particles/VfxGraph/VfxGraph.h"
#include "Particles/VfxGraph/VfxGraphCompiler.h"

#include <memory>
#include <string_view>
#include <vector>

namespace GameEngine
{

class Button;
class Label;
class TextArea;
class UIElement;
class VfxGraphPreviewHost;

/// Graph kind id registered for GPU VFX particle graphs.
inline constexpr std::string_view kKindIdVfx = "vfx";

/// Node-graph editor panel for GPU VFX particle graphs, reusing Lucia's shared
/// GraphPanel chrome, GraphCanvas, node-graph.css tokens, and VfxGraphCompiler.
class VfxGraphPanel final : public GraphPanel
{
  public:
    VfxGraphPanel();
    ~VfxGraphPanel() override;

    /// Populates a default wired GPU VFX particle graph for new or sample documents.
    static bool BuildSampleGraph(Graph::Model& model);

  private:
    void Init();
    void ContributeChrome(GraphPanelRegion region, UIElement& host);
    std::vector<GraphToolbarEntry> ToolbarEntries();
    GraphCanvas::NodeFactoryFn NodeCatalog();
    void ContributeStatusLabel(UIElement& toolbar);
    void ContributeDiagnosticsStrip(UIElement& container);
    void ContributeCodeDrawer(UIElement& body);
    void OnModelChanged();
    void Compile();
    void TogglePreview();
    void ToggleCodeDrawer();
    void SetPreviewTarget(Particles::VfxShaderTarget target);
    void ToggleDiagnosticsExpanded();
    void ApplyDiagnosticsExpandedState();
    void ShowCompileResult(const Particles::VfxGraphCompileResult& result,
                           const std::vector<Particles::VfxDiagnostic>& extraDiagnostics,
                           const FlatMap<uint32_t, std::string>& graphNodeIds,
                           const std::vector<std::string>& errorNodeIds);
    void RefreshCodeDrawer();
    void SyncCompileStatusDot(bool upToDate);

    Particles::VfxGraphCompileResult m_LastCompile{};
    Particles::VfxShaderTarget m_PreviewTarget = Particles::VfxShaderTarget::GlslCompute;
    bool m_PreviewOpen = true;
    bool m_CodeDrawerOpen = false;
    bool m_DiagnosticsExpanded = false;
    bool m_DiagnosticsExpandable = false;
    bool m_CompileScheduled = false;

    Label* m_CompileStatusLabel = nullptr;
    UIElement* m_CompileStatusDot = nullptr;
    Button* m_CompileButton = nullptr;
    UIElement* m_DiagnosticsStrip = nullptr;
    UIElement* m_DiagnosticsSummary = nullptr;
    UIElement* m_DiagnosticsChevron = nullptr;
    Label* m_DiagnosticsSummaryText = nullptr;
    UIElement* m_DiagnosticsList = nullptr;
    UIElement* m_DiagnosticsListContent = nullptr;
    UIElement* m_CodeDrawer = nullptr;
    Label* m_CodeMetaLabel = nullptr;
    Button* m_GlslTabButton = nullptr;
    Button* m_WgslTabButton = nullptr;
    TextArea* m_CodeOutput = nullptr;
    std::unique_ptr<VfxGraphPreviewHost> m_PreviewHost;
};

} // namespace GameEngine
