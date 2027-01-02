#include "Audio2FaceComponent.h"
#include "Audio2FaceInspector.h"
#include "Audio2FacePanel.h"

#include "ECS/ECS.h"
#include "Editor/Entities/EditorComponentTraits.h"
#include "Editor/Registries/EditorMenuRegistry.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Editor/Registries/EditorPluginRegistry.h"
#include "InspectorRegistry.h"
#include "PluginAPI/EnginePlugin.h"
#include "Types/ScopedSubscription.h"

#include <memory>

namespace GameEngine::Audio2Face
{
namespace
{

std::unique_ptr<UIElement> MakeAudio2FacePanel()
{
    return std::make_unique<Audio2FacePanel>();
}

class Audio2FaceEditorPlugin final : public Editor::IEditorPlugin
{
  public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor descriptor{
            "com.lucia.audio2face.editor",
            "Audio2Face Editor",
            "0.1.0",
            true,
        };
        return descriptor;
    }

    void RegisterInspectors() override
    {
        InspectorRegistry::Get().RegisterComponentInspector<Components::Audio2Face>(
            [](const InspectorContext& ctx) { BuildAudio2FaceInspector(ctx); });
    }
};

Audio2FaceEditorPlugin& GetPlugin()
{
    static Audio2FaceEditorPlugin plugin;
    return plugin;
}

struct Audio2FaceEditorRegistrar
{
    ScopedSubscription MenuSubscription;

    Audio2FaceEditorRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {Audio2FacePanel::kAssetSourceAlias, Audio2FacePanel::kChromeStyleAssetPath});

        Editor::EditorComponentTraits traits;
        traits.DisplayName = "Audio2Face";
        traits.InspectorCategory = "Animation";
        traits.InspectorIconClass = "audio2face-inspector-icon";
        traits.InspectorTooltip =
            "Audio-driven 52-channel facial animation with formant viseme analysis, 6-axis emotion modulation, and PGD blendshape solving.";
        Editor::EditorComponentTraitsRegistry::Get().Register(
            ECS::GetComponentTypeId<Components::Audio2Face>(), std::move(traits));

        Editor::EditorPanelDescriptor panel;
        panel.PanelId = Audio2FacePanel::kPanelId;
        panel.Title = "Audio2Face";
        panel.TabIconClass = Audio2FacePanel::kTabIconClass;
        panel.AssetSourceAlias = Audio2FacePanel::kAssetSourceAlias;
        panel.LayoutAssetPath = Audio2FacePanel::kLayoutAssetPath;
        panel.StyleAssetPath = Audio2FacePanel::kStyleAssetPath;
        panel.DefaultDockAnchorPanelId = "Inspector";
        panel.ShowOnTopToolbarByDefault = false;
        panel.Factory = &MakeAudio2FacePanel;
        Editor::EditorPanelRegistry::Get().RegisterPanel(std::move(panel));

        MenuSubscription = Editor::EditorMenuRegistry::Get().RegisterMenuItem({
            "Tools/Animation/Audio2Face",
            0,
            [] { Editor::EditorPanelRegistry::Get().OpenPanel(Audio2FacePanel::kPanelId); }
        });

        Editor::EditorPluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

Audio2FaceEditorRegistrar s_Audio2FaceEditorRegistrar;

} // namespace
} // namespace GameEngine::Audio2Face
