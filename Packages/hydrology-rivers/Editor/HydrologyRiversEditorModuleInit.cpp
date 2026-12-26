#include "HydrologyRiversComponent.h"
#include "HydrologyRiversInspector.h"

#include "Editor/Entities/EditorComponentTraits.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Editor/Registries/EditorPluginRegistry.h"
#include "InspectorRegistry.h"
#include "PluginAPI/EnginePlugin.h"

namespace GameEngine::HydrologyRivers
{
namespace
{

constexpr const char* kAssetSourceAlias = "hydrology-rivers";
constexpr const char* kChromeStyleAssetPath = "UI/HydrologyRiversChrome.css";

class HydrologyRiversEditorPlugin final : public Editor::IEditorPlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "com.lucia.hydrology-rivers.editor",
            "Hydrology & Rivers Editor",
            "0.1.0",
            true};
        return kDescriptor;
    }

    void RegisterInspectors() override
    {
        InspectorRegistry::Get().RegisterComponentInspector<Components::HydrologyRiver>(
            [](const InspectorContext& ctx) { BuildHydrologyRiversInspector(ctx); });
    }
};

HydrologyRiversEditorPlugin& GetPlugin()
{
    static HydrologyRiversEditorPlugin plugin;
    return plugin;
}

struct HydrologyRiversEditorRegistrar
{
    HydrologyRiversEditorRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {kAssetSourceAlias, kChromeStyleAssetPath});

        Editor::EditorComponentTraits traits;
        traits.DisplayName = "Hydrology River";
        traits.InspectorCategory = "Environment";
        traits.InspectorIconClass = "hydrology-rivers-inspector-icon";
        traits.InspectorTooltip =
            "Priority-flood drainage, lake water balance, vector river networks, confined meander migration, and valley carving.";
        Editor::EditorComponentTraitsRegistry::Get().Register(
            ECS::GetComponentTypeId<Components::HydrologyRiver>(),
            std::move(traits));

        Editor::EditorPluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

HydrologyRiversEditorRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::HydrologyRivers
