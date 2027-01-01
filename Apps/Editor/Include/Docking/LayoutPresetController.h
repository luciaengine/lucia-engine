#pragma once

#include <span>
#include <string>

namespace GameEngine
{
class DockNode;
class DockingManager;
class UIManager;

namespace Editor
{

/// Coordinates layout-preset edits with the main dockspace and toolbar.
/// Preset UI/model policy stays out of EditorApplication and DockingManager.
class LayoutPresetController
{
  public:
    static bool Apply(DockingManager& docking,
                      UIManager* mainUi,
                      const DockNode* preset,
                      bool rebuildDockspace,
                      std::span<const std::string> packagePanels = {});
    static bool IsCurrentLayoutDirty(DockingManager& docking,
                                     UIManager* mainUi,
                                     const DockNode* preset,
                                     std::span<const std::string> packagePanels = {});
    static void SetActiveToolbarIndex(UIManager* mainUi, int activeIndex);
    /// Synchronizes splitter positions and returns the full layout when a pane is maximized.
    static const DockNode* ReadCurrentLayout(DockingManager& docking, UIManager* mainUi);
};

} // namespace Editor
} // namespace GameEngine
