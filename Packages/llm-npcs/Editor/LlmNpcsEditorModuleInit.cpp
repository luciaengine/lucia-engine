#include "Editor/Entities/EditorComponentTraits.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Editor/Registries/EditorPluginRegistry.h"
#include "InspectorRegistry.h"
#include "LlmNpcComponent.h"
#include "LlmNpcInspector.h"
#include "PluginAPI/EnginePlugin.h"

namespace GameEngine::LlmNpcs
{
namespace
{

constexpr const char* kAssetSourceAlias = "llm-npcs";
constexpr const char* kChromeStyleAssetPath = "UI/LlmNpcsChrome.css";

class LlmNpcsEditorPlugin final : public Editor::IEditorPlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "com.lucia.llm-npcs.editor",
            "LLM NPCs Editor",
            "0.1.0",
            true};
        return kDescriptor;
    }

    void RegisterInspectors() override
    {
        InspectorRegistry::Get().RegisterComponentInspector<Components::LlmNpc>(
            &BuildLlmNpcInspector);
    }
};

LlmNpcsEditorPlugin& GetPlugin()
{
    static LlmNpcsEditorPlugin plugin;
    return plugin;
}

struct LlmNpcsEditorRegistrar
{
    LlmNpcsEditorRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {kAssetSourceAlias, kChromeStyleAssetPath});

        Editor::EditorComponentTraits traits;
        traits.DisplayName = "LLM NPC";
        traits.InspectorCategory = "AI";
        traits.InspectorIconClass = "llm-npcs-inspector-icon";
        traits.InspectorTooltip = "Autonomous NPC persona, weighted memory retrieval, reflection thresholds, and budgeted conversation settings.";
        Editor::EditorComponentTraitsRegistry::Get().Register(
            ECS::GetComponentTypeId<Components::LlmNpc>(), std::move(traits));

        Editor::EditorPluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

LlmNpcsEditorRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::LlmNpcs
