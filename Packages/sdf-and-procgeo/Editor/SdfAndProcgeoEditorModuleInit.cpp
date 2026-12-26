#include "SdfAndProcgeoComponent.h"
#include "SdfAndProcgeoInspector.h"

#include "Editor/Entities/EditorComponentTraits.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Editor/Registries/EditorPluginRegistry.h"
#include "InspectorRegistry.h"
#include "PluginAPI/EnginePlugin.h"

namespace GameEngine::SdfAndProcgeo
{
namespace
{

constexpr const char* kAssetSourceAlias = "sdf-and-procgeo";
constexpr const char* kChromeStyleAssetPath = "UI/SdfAndProcgeoChrome.css";

class SdfAndProcgeoEditorPlugin final : public Editor::IEditorPlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "com.lucia.sdf-and-procgeo.editor",
            "SDF & Procedural Geometry Editor",
            "0.1.0",
            true};
        return kDescriptor;
    }

    void RegisterInspectors() override
    {
        InspectorRegistry::Get().RegisterComponentInspector<Components::SdfProceduralGeometry>(
            [](const InspectorContext& ctx) { BuildSdfAndProcgeoInspector(ctx); });
    }
};

SdfAndProcgeoEditorPlugin& GetPlugin()
{
    static SdfAndProcgeoEditorPlugin plugin;
    return plugin;
}

struct SdfAndProcgeoEditorRegistrar
{
    SdfAndProcgeoEditorRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {kAssetSourceAlias, kChromeStyleAssetPath});

        Editor::EditorComponentTraits traits;
        traits.DisplayName = "SDF & Procedural Geometry";
        traits.InspectorCategory = "Procedural";
        traits.InspectorIconClass = "sdf-and-procgeo-inspector-icon";
        traits.InspectorTooltip =
            "Flat CSG bytecode raymarching, watertight rock formations, Bezier road junctions, branching SDF growth, and genome-driven organisms.";
        Editor::EditorComponentTraitsRegistry::Get().Register(
            ECS::GetComponentTypeId<Components::SdfProceduralGeometry>(),
            std::move(traits));

        Editor::EditorPluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

SdfAndProcgeoEditorRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::SdfAndProcgeo
