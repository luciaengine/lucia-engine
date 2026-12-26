#include "ActiveRagdollComponent.h"
#include "ActiveRagdollInspector.h"

#include "ECS/ECS.h"
#include "Editor/Entities/EditorComponentTraits.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Editor/Registries/EditorPluginRegistry.h"
#include "InspectorRegistry.h"
#include "PluginAPI/EnginePlugin.h"

namespace GameEngine::ActiveRagdoll
{
namespace
{

constexpr const char* kAssetSourceAlias = "active-ragdoll";
constexpr const char* kChromeStyleAssetPath = "UI/ActiveRagdollChrome.css";

class ActiveRagdollEditorPlugin final : public Editor::IEditorPlugin
{
  public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor descriptor{
            "com.lucia.active-ragdoll.editor",
            "Active Ragdoll Editor",
            "0.1.0",
            true,
        };
        return descriptor;
    }

    void RegisterInspectors() override
    {
        InspectorRegistry::Get().RegisterComponentInspector<Components::ActiveRagdoll>(
            [](const InspectorContext& ctx) { BuildActiveRagdollInspector(ctx); });
    }
};

ActiveRagdollEditorPlugin& GetPlugin()
{
    static ActiveRagdollEditorPlugin plugin;
    return plugin;
}

struct ActiveRagdollEditorModuleRegistrar
{
    ActiveRagdollEditorModuleRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {kAssetSourceAlias, kChromeStyleAssetPath});

        Editor::EditorComponentTraits traits;
        traits.DisplayName = "Active Ragdoll";
        traits.InspectorCategory = "Physics";
        traits.InspectorIconClass = "active-ragdoll-inspector-icon";
        traits.InspectorTooltip =
            "Procedural multi-limb gait planning, capture-point balance recovery, and protective fall bracing.";
        Editor::EditorComponentTraitsRegistry::Get().Register(
            ECS::GetComponentTypeId<Components::ActiveRagdoll>(), std::move(traits));

        Editor::EditorPluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

ActiveRagdollEditorModuleRegistrar s_ActiveRagdollEditorModuleRegistrar;

} // namespace
} // namespace GameEngine::ActiveRagdoll
