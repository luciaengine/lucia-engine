#include "ECS/Component/ComponentRegistry.h"
#include "Editor/Entities/EditorComponentTraits.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Editor/Registries/EditorPluginRegistry.h"
#include "InspectorRegistry.h"
#include "PluginAPI/EnginePlugin.h"
#include "StylizedRenderingComponent.h"
#include "StylizedRenderingInspector.h"

namespace GameEngine::StylizedRendering
{
namespace
{

constexpr const char* kAssetSourceAlias = "stylized-rendering";
constexpr const char* kChromeStyleAssetPath = "UI/StylizedRenderingChrome.css";

class StylizedRenderingEditorPlugin final : public Editor::IEditorPlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "com.lucia.stylized-rendering.editor",
            "Stylized Rendering Editor",
            "0.1.0",
            true};
        return kDescriptor;
    }

    void RegisterInspectors() override
    {
        InspectorRegistry::Get().RegisterComponentInspector<Components::StylizedRendering>(
            [](const InspectorContext& ctx) { BuildStylizedRenderingInspector(ctx); });
    }
};

StylizedRenderingEditorPlugin& GetPlugin()
{
    static StylizedRenderingEditorPlugin s_Plugin;
    return s_Plugin;
}

struct StylizedRenderingEditorRegistrar
{
    StylizedRenderingEditorRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {kAssetSourceAlias, kChromeStyleAssetPath});

        Editor::EditorComponentTraits traits;
        traits.DisplayName = "Stylized Rendering";
        traits.InspectorCategory = "Rendering";
        traits.InspectorIconClass = "stylized-rendering-inspector-icon";
        traits.InspectorTooltip = "Contour pixel-art scaling, perceptual downsampling, gradient upscaling, toon ramp, and retro palette settings.";
        Editor::EditorComponentTraitsRegistry::Get().Register(
            ECS::GetComponentTypeId<Components::StylizedRendering>(), std::move(traits));

        Editor::EditorPluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

StylizedRenderingEditorRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::StylizedRendering
