#include "GarmentClothComponent.h"
#include "GarmentClothInspector.h"

#include "ECS/ECS.h"
#include "Editor/Entities/EditorComponentTraits.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Editor/Registries/EditorPluginRegistry.h"
#include "InspectorRegistry.h"
#include "PluginAPI/EnginePlugin.h"

namespace GameEngine::GarmentCloth
{
namespace
{

constexpr const char* kAssetSourceAlias = "garment-cloth";
constexpr const char* kChromeStyleAssetPath = "UI/GarmentClothChrome.css";

class GarmentClothEditorPlugin final : public Editor::IEditorPlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor descriptor{
            "com.lucia.garment-cloth.editor",
            "Garment Cloth Editor",
            "0.1.0",
            true,
        };
        return descriptor;
    }

    void RegisterInspectors() override
    {
        InspectorRegistry::Get().RegisterComponentInspector<Components::GarmentCloth>(
            [](const InspectorContext& ctx) { BuildGarmentClothInspector(ctx); });
    }
};

GarmentClothEditorPlugin& GetPlugin()
{
    static GarmentClothEditorPlugin plugin;
    return plugin;
}

struct GarmentClothEditorRegistrar
{
    GarmentClothEditorRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {kAssetSourceAlias, kChromeStyleAssetPath});

        Editor::EditorComponentTraits traits;
        traits.DisplayName = "Garment Cloth";
        traits.InspectorCategory = "Physics";
        traits.InspectorIconClass = "garment-cloth-inspector-icon";
        traits.InspectorTooltip =
            "Automatic cloth rig building, proxy mesh skinning, hand-cloth probes, and constrained Delaunay sewing patterns.";
        Editor::EditorComponentTraitsRegistry::Get().Register(
            ECS::GetComponentTypeId<Components::GarmentCloth>(), std::move(traits));

        Editor::EditorPluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

GarmentClothEditorRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::GarmentCloth
