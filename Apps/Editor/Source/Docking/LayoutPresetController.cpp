#include "Docking/LayoutPresetController.h"

#include "EditorDockNodeJson.h"
#include "UI/Controls/DockspaceElement.h"
#include "UI/Controls/LayoutPresetToolbar.h"
#include "UI/Layout/DockLayoutController.h"
#include "UI/Layout/Docking.h"
#include "UI/UIElement.h"
#include "UI/UIManager.h"

namespace GameEngine::Editor
{
namespace
{
UIElement* GetMainRoot(UIManager* mainUi)
{
    return mainUi ? mainUi->GetRootElement() : nullptr;
}

DockspaceElement* GetDockspace(UIManager* mainUi)
{
    UIElement* root = GetMainRoot(mainUi);
    return root ? dynamic_cast<DockspaceElement*>(root->FindById("dock"_sid)) : nullptr;
}

LayoutPresetToolbar* GetToolbar(UIManager* mainUi)
{
    UIElement* root = GetMainRoot(mainUi);
    return root
               ? dynamic_cast<LayoutPresetToolbar*>(root->FindById("LayoutButtonContainer"_sid))
               : nullptr;
}
} // namespace

bool LayoutPresetController::Apply(DockingManager& docking,
                                   UIManager* mainUi,
                                   const DockNode* preset,
                                   bool rebuildDockspace,
                                   std::span<const std::string> packagePanels)
{
    DockLayoutController layoutController(docking);
    if (!layoutController.ApplyForRegisteredPanels(preset, packagePanels))
        return false;

    if (auto* dockspace = GetDockspace(mainUi))
    {
        dockspace->ClearMaximizedLayout();
        if (rebuildDockspace)
            dockspace->RequestRebuildFromModel();
    }
    return true;
}

bool LayoutPresetController::IsCurrentLayoutDirty(DockingManager& docking,
                                                  UIManager* mainUi,
                                                  const DockNode* preset,
                                                  std::span<const std::string> packagePanels)
{
    const DockNode* layout = ReadCurrentLayout(docking, mainUi);

    DockLayoutController layoutController(docking);
    auto sanitized = layoutController.CloneForRegisteredPanels(preset, packagePanels);
    return DockNodeToJson(layout) != DockNodeToJson(sanitized.get());
}

void LayoutPresetController::SetActiveToolbarIndex(UIManager* mainUi, int activeIndex)
{
    if (auto* toolbar = GetToolbar(mainUi))
        toolbar->SetActiveIndex(activeIndex);
}

const DockNode* LayoutPresetController::ReadCurrentLayout(DockingManager& docking, UIManager* mainUi)
{
    if (auto* dockspace = GetDockspace(mainUi))
    {
        dockspace->SyncSplitRatiosFromUI();
        return dockspace->GetLayoutForPersistence();
    }
    return docking.GetRoot();
}

} // namespace GameEngine::Editor
