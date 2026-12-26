#include "BotanicalGrowthComponent.h"
#include "BotanicalGrowthInspector.h"

#include "Editor/Entities/EditorComponentTraits.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Editor/Registries/EditorPluginRegistry.h"
#include "InspectorRegistry.h"
#include "PluginAPI/EnginePlugin.h"

namespace GameEngine::BotanicalGrowth
{
namespace
{

constexpr const char* kAssetSourceAlias = "botanical-growth";
constexpr const char* kChromeStyleAssetPath = "UI/BotanicalGrowthChrome.css";

class BotanicalGrowthEditorPlugin final : public Editor::IEditorPlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "com.lucia.botanical-growth.editor",
            "Botanical Growth Editor",
            "0.1.0",
            true};
        return kDescriptor;
    }

    void RegisterInspectors() override
    {
        InspectorRegistry::Get().RegisterComponentInspector<Components::BotanicalGrowth>(
            [](const InspectorContext& ctx) { BuildBotanicalGrowthInspector(ctx); });
    }
};

BotanicalGrowthEditorPlugin& GetPlugin()
{
    static BotanicalGrowthEditorPlugin plugin;
    return plugin;
}

struct BotanicalGrowthEditorRegistrar
{
    BotanicalGrowthEditorRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {kAssetSourceAlias, kChromeStyleAssetPath});

        Editor::EditorComponentTraits traits;
        traits.DisplayName = "Botanical Growth";
        traits.InspectorCategory = "Environment";
        traits.InspectorIconClass = "botanical-growth-inspector-icon";
        traits.InspectorTooltip =
            "Growth birth times, causal morph rigs, trellis climbing, Hermite collar welding, analytic bark sculpting, and differential growth sheets.";
        Editor::EditorComponentTraitsRegistry::Get().Register(
            ECS::GetComponentTypeId<Components::BotanicalGrowth>(),
            std::move(traits));

        Editor::EditorPluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

BotanicalGrowthEditorRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::BotanicalGrowth
