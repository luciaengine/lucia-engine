#pragma once

#include "IntertidalSettings.h"
#include "IntertidalSession.h"

#include "Editor/Registries/EditorPanelRegistry.h"
#include "UI/AssetBoundDockPanel.h"
#include "UndoRedo/UndoRedoService.h"

#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace GameEngine
{
class Label;
class UIElement;
class UIManager;
namespace Rendering::RenderGraph
{
class RGFrame;
}
} // namespace GameEngine

namespace GameEngine::IntertidalEditor
{

class IntertidalPanel final : public Editor::AssetBoundDockPanel, public Editor::IPanelUndoRedo
{
public:
    static constexpr const char* kPanelId = "IntertidalWater";
    static constexpr const char* kAssetSourceAlias = "intertidal";
    static constexpr const char* kLayoutAssetPath = "UI/IntertidalPanel.uxml";
    static constexpr const char* kStyleAssetPath = "UI/IntertidalPanel.css";
    static constexpr const char* kChromeStyleAssetPath = "UI/IntertidalChrome.css";
    static constexpr const char* kTabIconClass = "intertidal-tab-icon";
    static constexpr const char* kViewportTextureName = "intertidal_viewport";

    IntertidalPanel();
    ~IntertidalPanel() override;

    void SetUndoRedoService(Editor::UndoRedoService* undo) override { m_Undo = undo; }

    static void TickActivePanels(std::uint64_t windowId, UIManager* ui,
                                 Rendering::RenderGraph::RGFrame& frame);
    static void NotifyEditorShutdown();

private:
    void OnLayoutBound() override;
    void OnLayoutReconciled() override;
    void RebuildControls();
    void BindViewportEvents(UIElement& viewport);
    void RenderTick(UIManager* ui, Rendering::RenderGraph::RGFrame& frame);
    void EnsureSessionInitialized();
    void UpdateStatusLabel();
    void SpawnEntityInScene();
    void ApplyImmediateReset();
    void BeginEdit(const std::string& label);
    void CommitEdit();

    Intertidal::IntertidalSession m_Session;
    Intertidal::IntertidalSettings m_Settings{};
    Intertidal::IntertidalSolver m_Solver = Intertidal::IntertidalSolver::Adaptive;
    Intertidal::IntertidalQuality m_Quality = Intertidal::IntertidalQuality::Medium;
    Intertidal::IntertidalViewMode m_ViewMode = Intertidal::IntertidalViewMode::Beauty;
    float m_Split = 0.36f;
    float m_PlaybackSpeed = 1.0f;
    float m_ResolutionScale = 0.0f;
    bool m_Paused = false;
    bool m_DayCycle = false;

    bool m_InitAttempted = false;
    std::string m_InitError;
    bool m_Dragging = false;
    bool m_Stirring = false;
    bool m_DraggingSplit = false;
    float m_LastPointerX = 0.0f;
    float m_LastPointerY = 0.0f;
    bool m_HasLastStir = false;
    Mathematics::Vector3 m_LastStirPoint{};
    std::chrono::steady_clock::time_point m_LastStirTime{};
    std::chrono::steady_clock::time_point m_LastTickTime{};
    std::chrono::steady_clock::time_point m_LastClickTime{};

    std::mutex m_PixelMutex;
    std::vector<std::uint8_t> m_Pixels;
    std::uint32_t m_PixelWidth = 0u;
    std::uint32_t m_PixelHeight = 0u;
    std::uint64_t m_FrameRevision = 0u;

    UIElement* m_Viewport = nullptr;
    Label* m_StatusLabel = nullptr;
    Editor::UndoRedoService* m_Undo = nullptr;
    std::shared_ptr<bool> m_Alive;
};

} // namespace GameEngine::IntertidalEditor
