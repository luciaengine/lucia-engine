#include "IntertidalComponent.h"
#include "IntertidalInspector.h"
#include "IntertidalPanel.h"

#include "Editor/Entities/EditorComponentTraits.h"
#include "Editor/Registries/EditorMenuRegistry.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Editor/Registries/EditorPluginRegistry.h"
#include "InspectorRegistry.h"
#include "PluginAPI/EnginePlugin.h"
#include "Types/ScopedSubscription.h"

#include <memory>

namespace GameEngine::IntertidalEditor
{
namespace
{

std::unique_ptr<UIElement> MakeIntertidalPanel()
{
    return std::make_unique<IntertidalPanel>();
}

class IntertidalEditorPlugin final : public Editor::IEditorPlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "com.lucia.intertidal.editor",
            "Intertidal Water Editor",
            "0.1.0",
            true};
        return kDescriptor;
    }

    void RegisterInspectors() override
    {
        InspectorRegistry::Get().RegisterComponentInspector<Components::IntertidalWater>(
            [](const InspectorContext& ctx) { BuildIntertidalInspector(ctx); });
    }

    void OnEditorAttach(const Editor::EditorHostServices& host) override
    {
        m_Host = host;
        if (m_Host.RegisterRenderGraphTick && m_TickHandle == 0u)
        {
            m_TickHandle = m_Host.RegisterRenderGraphTick(
                [](std::uint64_t windowId, UIManager* ui, Rendering::RenderGraph::RGFrame& frame) {
                    IntertidalPanel::TickActivePanels(windowId, ui, frame);
                },
                []() { IntertidalPanel::NotifyEditorShutdown(); });
        }
    }

    void OnEditorShutdown() override
    {
        if (m_TickHandle != 0u && m_Host.UnregisterRenderGraphTick)
            m_Host.UnregisterRenderGraphTick(m_TickHandle);
        m_TickHandle = 0u;
        IntertidalPanel::NotifyEditorShutdown();
    }

private:
    Editor::EditorHostServices m_Host{};
    std::uint64_t m_TickHandle = 0u;
};

IntertidalEditorPlugin& GetPlugin()
{
    static IntertidalEditorPlugin plugin;
    return plugin;
}

struct IntertidalEditorRegistrar
{
    ScopedSubscription MenuSubscription;

    IntertidalEditorRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {IntertidalPanel::kAssetSourceAlias, IntertidalPanel::kChromeStyleAssetPath});

        Editor::EditorComponentTraits traits;
        traits.DisplayName = "Intertidal Water";
        traits.InspectorCategory = "Environment";
        traits.InspectorIconClass = "intertidal-inspector-icon";
        traits.InspectorTooltip =
            "Standalone WebGPU breaking-wave simulation with adaptive PIC/APIC and SPH solvers, spray, foam, and bubbles.";
        Editor::EditorComponentTraitsRegistry::Get().Register(
            ECS::GetComponentTypeId<Components::IntertidalWater>(),
            std::move(traits));

        Editor::EditorPanelDescriptor panel;
        panel.PanelId = IntertidalPanel::kPanelId;
        panel.Title = "Intertidal Water";
        panel.TabIconClass = IntertidalPanel::kTabIconClass;
        panel.AssetSourceAlias = IntertidalPanel::kAssetSourceAlias;
        panel.LayoutAssetPath = IntertidalPanel::kLayoutAssetPath;
        panel.StyleAssetPath = IntertidalPanel::kStyleAssetPath;
        panel.ShowOnTopToolbarByDefault = false;
        panel.Factory = &MakeIntertidalPanel;
        Editor::EditorPanelRegistry::Get().RegisterPanel(std::move(panel));

        MenuSubscription = Editor::EditorMenuRegistry::Get().RegisterMenuItem({
            "Tools/Intertidal Water",
            0,
            [] { Editor::EditorPanelRegistry::Get().OpenPanel(IntertidalPanel::kPanelId); }
        });

        Editor::EditorPluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

IntertidalEditorRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::IntertidalEditor
