#include "FireSimulationPanel.h"

#include "Editor/Registries/EditorPanelRegistry.h"
#include "Editor/Registries/EditorPluginRegistry.h"
#include "PluginAPI/EnginePlugin.h"
#include "UI/UIManagerRef.h"

#include <memory>

namespace GameEngine::FireSimulationEditor
{
namespace
{

class FireSimulationEditorPlugin final : public Editor::IEditorPlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor descriptor{
            "com.lucia.fire-simulation.editor",
            "Fire Simulation Editor",
            "0.1.0",
            true
        };
        return descriptor;
    }

    void SetPanel(UIElement::WeakRef<FireSimulationPanel> panel)
    {
        m_Panel = std::move(panel);
    }

    UIElement::WeakRef<FireSimulationPanel> GetPanel() const { return m_Panel; }

private:
    UIElement::WeakRef<FireSimulationPanel> m_Panel;
};

FireSimulationEditorPlugin s_EditorPlugin;

struct FireSimulationEditorModuleRegistrar
{
    FireSimulationEditorModuleRegistrar()
    {
        Editor::EditorPanelDescriptor panel;
        panel.PanelId = FireSimulationPanel::kPanelId;
        panel.Title = "Fire Simulation";
        panel.AssetSourceAlias = FireSimulationPanel::kAssetAlias;
        panel.LayoutAssetPath = FireSimulationPanel::kLayoutAssetPath;
        panel.StyleAssetPath = FireSimulationPanel::kStyleAssetPath;
        panel.ShowOnTopToolbarByDefault = true;
        panel.Factory = []() {
            auto created = std::make_unique<FireSimulationPanel>();
            s_EditorPlugin.SetPanel(UIElement::MakeWeakRef(created.get()));
            return created;
        };
        Editor::EditorPanelRegistry::Get().RegisterPanel(std::move(panel));
        Editor::EditorPluginRegistry::Get().RegisterPlugin(s_EditorPlugin);
    }
};

FireSimulationEditorModuleRegistrar s_FireSimulationEditorRegistrar;

} // namespace
} // namespace GameEngine::FireSimulationEditor
