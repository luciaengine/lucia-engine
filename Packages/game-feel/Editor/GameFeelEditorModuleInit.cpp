#include "Editor/Entities/EditorComponentTraits.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Editor/Registries/EditorPluginRegistry.h"
#include "GameFeelComponent.h"
#include "GameFeelInspector.h"
#include "InspectorRegistry.h"
#include "PluginAPI/EnginePlugin.h"

namespace GameEngine::GameFeel
{
namespace
{

constexpr const char* kAssetSourceAlias = "game-feel";
constexpr const char* kChromeStyleAssetPath = "UI/GameFeelChrome.css";

class GameFeelEditorPlugin final : public Editor::IEditorPlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "com.lucia.game-feel.editor",
            "Game Feel Editor",
            "0.1.0",
            true};
        return kDescriptor;
    }

    void RegisterInspectors() override
    {
        InspectorRegistry::Get().RegisterComponentInspector<Components::GameFeel>(
            &BuildGameFeelInspector);
    }
};

GameFeelEditorPlugin& GetPlugin()
{
    static GameFeelEditorPlugin plugin;
    return plugin;
}

struct GameFeelEditorRegistrar
{
    GameFeelEditorRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {kAssetSourceAlias, kChromeStyleAssetPath});

        Editor::EditorComponentTraits traits;
        traits.DisplayName = "Game Feel";
        traits.InspectorCategory = "Gameplay";
        traits.InspectorIconClass = "game-feel-inspector-icon";
        traits.InspectorTooltip = "Hitstop freeze-frames, coyote time, input buffer, volume-preserving squash-and-stretch spring, flash, and trauma-squared shake.";
        Editor::EditorComponentTraitsRegistry::Get().Register(
            ECS::GetComponentTypeId<Components::GameFeel>(), std::move(traits));

        Editor::EditorPluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

GameFeelEditorRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::GameFeel
