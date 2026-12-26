#include "ECS/Component/ComponentRegistry.h"
#include "Editor/Entities/EditorComponentTraits.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Editor/Registries/EditorPluginRegistry.h"
#include "GameplayAbilitiesComponent.h"
#include "GameplayAbilitiesInspector.h"
#include "InspectorRegistry.h"
#include "PluginAPI/EnginePlugin.h"

namespace GameEngine::GameplayAbilities
{
namespace
{

constexpr const char* kAssetSourceAlias = "gameplay-abilities";
constexpr const char* kChromeStyleAssetPath = "UI/GameplayAbilitiesChrome.css";

class GameplayAbilitiesEditorPlugin final : public Editor::IEditorPlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "com.lucia.gameplay-abilities.editor",
            "Gameplay Abilities Editor",
            "0.1.0",
            true};
        return kDescriptor;
    }

    void RegisterInspectors() override
    {
        InspectorRegistry::Get().RegisterComponentInspector<Components::GameplayAbilities>(
            [](const InspectorContext& ctx) { BuildGameplayAbilitiesInspector(ctx); });
    }
};

GameplayAbilitiesEditorPlugin& GetPlugin()
{
    static GameplayAbilitiesEditorPlugin s_Plugin;
    return s_Plugin;
}

struct GameplayAbilitiesEditorRegistrar
{
    GameplayAbilitiesEditorRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {kAssetSourceAlias, kChromeStyleAssetPath});

        Editor::EditorComponentTraits traits;
        traits.DisplayName = "Gameplay Abilities";
        traits.InspectorCategory = "Gameplay";
        traits.InspectorIconClass = "gameplay-abilities-inspector-icon";
        traits.InspectorTooltip = "Hierarchical gameplay tags, attribute overrides, presets, and ability graph settings.";
        Editor::EditorComponentTraitsRegistry::Get().Register(
            ECS::GetComponentTypeId<Components::GameplayAbilities>(), std::move(traits));

        Editor::EditorPluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

GameplayAbilitiesEditorRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::GameplayAbilities
