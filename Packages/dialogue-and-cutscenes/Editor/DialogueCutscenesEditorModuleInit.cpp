#include "DialogueCutscenesPanel.h"

#include "Editor/Registries/EditorMenuRegistry.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Types/ScopedSubscription.h"

#include <memory>

namespace GameEngine::DialogueAndCutscenes
{
namespace
{

std::unique_ptr<UIElement> MakeDialogueCutscenesPanel()
{
    return std::make_unique<DialogueCutscenesPanel>();
}

struct DialogueCutscenesEditorRegistrar
{
    ScopedSubscription MenuSubscription;

    DialogueCutscenesEditorRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {DialogueCutscenesPanel::kAssetSourceAlias, DialogueCutscenesPanel::kChromeStyleAssetPath});

        Editor::EditorPanelDescriptor panel;
        panel.PanelId = DialogueCutscenesPanel::kPanelId;
        panel.Title = "Dialogue & Cutscenes";
        panel.TabIconClass = DialogueCutscenesPanel::kTabIconClass;
        panel.AssetSourceAlias = DialogueCutscenesPanel::kAssetSourceAlias;
        panel.LayoutAssetPath = DialogueCutscenesPanel::kLayoutAssetPath;
        panel.StyleAssetPath = DialogueCutscenesPanel::kStyleAssetPath;
        panel.DefaultDockAnchorPanelId = "Inspector";
        panel.ShowOnTopToolbarByDefault = false;
        panel.Factory = &MakeDialogueCutscenesPanel;
        Editor::EditorPanelRegistry::Get().RegisterPanel(std::move(panel));

        MenuSubscription = Editor::EditorMenuRegistry::Get().RegisterMenuItem({
            "Tools/Dialogue & Cutscenes",
            0,
            [] { Editor::EditorPanelRegistry::Get().OpenPanel(DialogueCutscenesPanel::kPanelId); }
        });
    }
};

DialogueCutscenesEditorRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::DialogueAndCutscenes
