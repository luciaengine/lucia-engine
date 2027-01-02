#pragma once

#include "UI/Controls/DockPanel.h"

#include <atomic>
#include <string>

namespace GameEngine
{
class Button;
class Dropdown;
class Label;
class TextField;
class Toggle;
struct EditorContext;
} // namespace GameEngine

namespace GameEngine::NedoBakerEditor
{

class NedoBakerPanel final : public DockPanel
{
  public:
    static constexpr const char* kPanelId = "NedoBakerPanel";

    NedoBakerPanel();
    ~NedoBakerPanel() override = default;

    std::string_view DeclaredTabIconClass() const override { return "nedo-baker-panel-icon"; }
    void SetContext(const EditorContext* context) { m_Context = context; }

  private:
    void BuildUi();
    void RefreshStatus();
    void RunProbeAsync();
    void RunBakeAsync();
    void RunAnalyze();
    void RunCompare();
    void RunExport(const char* format);
    void SpawnBakedMesh();
    void SetStatus(const std::string& text);

    const EditorContext* m_Context = nullptr;
    Dropdown* m_PresetDropdown = nullptr;
    Dropdown* m_CheckpointDropdown = nullptr;
    Dropdown* m_PrecisionDropdown = nullptr;
    Toggle* m_DeterministicToggle = nullptr;
    TextField* m_CustomSceneField = nullptr;
    TextField* m_CompareDirField = nullptr;
    Label* m_GpuLabel = nullptr;
    Label* m_StatusLabel = nullptr;
    Label* m_MetricsLabel = nullptr;
    Button* m_BakeButton = nullptr;
    std::string m_LastBakeDir;
    std::atomic<bool> m_Busy{false};
};

} // namespace GameEngine::NedoBakerEditor
