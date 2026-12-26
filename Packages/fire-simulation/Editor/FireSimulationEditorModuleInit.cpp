#include "FireSimulationPanel.h"

#include "Editor/Registries/EditorMenuRegistry.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Editor/Registries/EditorPluginRegistry.h"
#include "PluginAPI/EnginePlugin.h"
#include "Types/ScopedSubscription.h"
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
    ScopedSubscription MenuSubscription;

    FireSimulationEditorModuleRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {FireSimulationPanel::kAssetAlias, "UI/FireSimulationChrome.css"});

        Editor::EditorPanelDescriptor panel;
        panel.PanelId = FireSimulationPanel::kPanelId;
        panel.Title = "Fire Simulation";
        panel.TabIconClass = "fire-simulation-tab-icon";
        panel.AssetSourceAlias = FireSimulationPanel::kAssetAlias;
        panel.LayoutAssetPath = FireSimulationPanel::kLayoutAssetPath;
        panel.StyleAssetPath = FireSimulationPanel::kStyleAssetPath;
        panel.ShowOnTopToolbarByDefault = false;
        panel.Factory = []() {
            auto created = std::make_unique<FireSimulationPanel>();
            s_EditorPlugin.SetPanel(UIElement::MakeWeakRef(created.get()));
            return created;
        };
        Editor::EditorPanelRegistry::Get().RegisterPanel(std::move(panel));
        Editor::EditorPluginRegistry::Get().RegisterPlugin(s_EditorPlugin);

        MenuSubscription = Editor::EditorMenuRegistry::Get().RegisterMenuItem({
            "Tools/Fire Simulation",
            0,
            [] { Editor::EditorPanelRegistry::Get().OpenPanel(FireSimulationPanel::kPanelId); }
        });
    }

    ~FireSimulationEditorModuleRegistrar()
    {
        MenuSubscription.Reset();
    }
};

FireSimulationEditorModuleRegistrar s_FireSimulationEditorRegistrar;

} // namespace
} // namespace GameEngine::FireSimulationEditor
