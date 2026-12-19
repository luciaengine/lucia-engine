#include "HumanoidPanel.h"

#include "Editor/Registries/EditorPanelRegistry.h"

namespace GameEngine::Humanoid
{
namespace
{
struct Registrar
{
    Registrar()
    {
        Editor::EditorPanelDescriptor panel;
        panel.PanelId = "Humanoid";
        panel.Title = "Humanoid";
        panel.AssetSourceAlias = "humanoid";
        panel.LayoutAssetPath = HumanoidPanel::kLayout;
        panel.StyleAssetPath = HumanoidPanel::kStyle;
        panel.ShowOnTopToolbarByDefault = true;
        panel.Factory = [] { return std::make_unique<HumanoidPanel>(); };
        Editor::EditorPanelRegistry::Get().RegisterPanel(std::move(panel));
    }
};

Registrar s_Registrar;
}
}
