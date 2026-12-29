#include "SpecialtyShowcasePanel.h"

#include "Editor/Registries/EditorMenuRegistry.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Types/ScopedSubscription.h"

#include <memory>

namespace GameEngine::SpecialtyShowcase
{
namespace
{

std::unique_ptr<UIElement> MakeSpecialtyShowcasePanel()
{
    return std::make_unique<SpecialtyShowcasePanel>();
}

struct SpecialtyShowcaseEditorRegistrar
{
    ScopedSubscription MenuSubscription;

    SpecialtyShowcaseEditorRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {SpecialtyShowcasePanel::kAssetSourceAlias, SpecialtyShowcasePanel::kChromeStyleAssetPath});

        Editor::EditorPanelDescriptor panel;
        panel.PanelId = SpecialtyShowcasePanel::kPanelId;
        panel.Title = "Specialty Showcase";
        panel.TabIconClass = SpecialtyShowcasePanel::kTabIconClass;
        panel.AssetSourceAlias = SpecialtyShowcasePanel::kAssetSourceAlias;
        panel.LayoutAssetPath = SpecialtyShowcasePanel::kLayoutAssetPath;
        panel.StyleAssetPath = SpecialtyShowcasePanel::kStyleAssetPath;
        panel.DefaultDockAnchorPanelId = "Inspector";
        panel.ShowOnTopToolbarByDefault = false;
        panel.Factory = &MakeSpecialtyShowcasePanel;
        Editor::EditorPanelRegistry::Get().RegisterPanel(std::move(panel));

        MenuSubscription = Editor::EditorMenuRegistry::Get().RegisterMenuItem({
            "Tools/Specialty Showcase",
            0,
            [] { Editor::EditorPanelRegistry::Get().OpenPanel(SpecialtyShowcasePanel::kPanelId); }
        });
    }
};

SpecialtyShowcaseEditorRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::SpecialtyShowcase
