#include "Editor/Entities/EditorComponentTraits.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Editor/Registries/EditorPluginRegistry.h"
#include "InspectorRegistry.h"
#include "InventorySystemComponent.h"
#include "InventorySystemInspector.h"
#include "PluginAPI/EnginePlugin.h"

namespace GameEngine::InventorySystem
{
namespace
{

constexpr const char* kAssetSourceAlias = "inventory-system";
constexpr const char* kChromeStyleAssetPath = "UI/InventorySystemChrome.css";

class InventorySystemEditorPlugin final : public Editor::IEditorPlugin
{
public:
    const Plugins::PluginDescriptor& GetDescriptor() const override
    {
        static const Plugins::PluginDescriptor kDescriptor{
            "com.lucia.inventory-system.editor",
            "Inventory System Editor",
            "0.1.0",
            true};
        return kDescriptor;
    }

    void RegisterInspectors() override
    {
        InspectorRegistry::Get().RegisterComponentInspector<Components::InventorySystem>(
            &BuildInventorySystemInspector);
    }
};

InventorySystemEditorPlugin& GetPlugin()
{
    static InventorySystemEditorPlugin plugin;
    return plugin;
}

struct InventorySystemEditorRegistrar
{
    InventorySystemEditorRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {kAssetSourceAlias, kChromeStyleAssetPath});

        Editor::EditorComponentTraits traits;
        traits.DisplayName = "Inventory System";
        traits.InspectorCategory = "Gameplay";
        traits.InspectorIconClass = "inventory-system-inspector-icon";
        traits.InspectorTooltip = "Constraint-based 2D grid inventory, weight limits, stack rules, and typed equipment slots.";
        Editor::EditorComponentTraitsRegistry::Get().Register(
            ECS::GetComponentTypeId<Components::InventorySystem>(), std::move(traits));

        Editor::EditorPluginRegistry::Get().RegisterPlugin(GetPlugin());
    }
};

InventorySystemEditorRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::InventorySystem
