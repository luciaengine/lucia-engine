#pragma once

#include "UI/Controls/DockPanel.h"

#include <memory>
#include <string>

namespace GameEngine
{
class Dropdown;
class Label;
class Slider;
struct EditorContext;
} // namespace GameEngine

namespace GameEngine::Treadmarks
{
class TreadmarksField;
}

namespace GameEngine::TreadmarksEditor
{

class TreadmarksPanel final : public DockPanel
{
  public:
    static constexpr const char* kPanelId = "TreadmarksPanel";

    TreadmarksPanel();
    ~TreadmarksPanel() override;

    std::string_view DeclaredTabIconClass() const override { return "treadmarks-panel-icon"; }
    void SetContext(const EditorContext* context) { m_Context = context; }

  private:
    void BuildUi();
    void ApplySelectedPreset();
    void RunStampDemo();
    void RunDriveTest();
    void ClearSurface();
    void SpawnInScene();
    void RefreshReadout();

    const EditorContext* m_Context = nullptr;
    std::unique_ptr<Treadmarks::TreadmarksField> m_PreviewField;
    Dropdown* m_PresetDropdown = nullptr;
    Dropdown* m_ContactDropdown = nullptr;
    Dropdown* m_TreadDropdown = nullptr;
    Dropdown* m_SoleDropdown = nullptr;
    Slider* m_SinkSlider = nullptr;
    Slider* m_WetnessSlider = nullptr;
    Label* m_StatusLabel = nullptr;
    Label* m_MetricsLabel = nullptr;
};

} // namespace GameEngine::TreadmarksEditor
