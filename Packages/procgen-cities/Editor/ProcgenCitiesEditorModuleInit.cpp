#include "ProcgenCitiesPanel.h"

#include "Editor/Registries/EditorAssetsVirtualLibraryRegistry.h"
#include "Editor/Registries/EditorMenuRegistry.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Types/ScopedSubscription.h"

#include <memory>

namespace GameEngine::ProcgenCities
{
namespace
{

std::unique_ptr<UIElement> MakeProcgenCitiesPanel()
{
    return std::make_unique<ProcgenCitiesPanel>();
}

struct ProcgenCitiesEditorRegistrar
{
    ScopedSubscription MenuSubscription;
    ScopedSubscription Presets;
    ScopedSubscription Examples;

    ProcgenCitiesEditorRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {ProcgenCitiesPanel::kAssetSourceAlias, ProcgenCitiesPanel::kChromeStyleAssetPath});

        Editor::EditorPanelDescriptor panel;
        panel.PanelId = ProcgenCitiesPanel::kPanelId;
        panel.Title = "Procgen Cities";
        panel.TabIconClass = ProcgenCitiesPanel::kTabIconClass;
        panel.AssetSourceAlias = ProcgenCitiesPanel::kAssetSourceAlias;
        panel.LayoutAssetPath = ProcgenCitiesPanel::kLayoutAssetPath;
        panel.StyleAssetPath = ProcgenCitiesPanel::kStyleAssetPath;
        panel.DefaultDockAnchorPanelId = "Inspector";
        panel.ShowOnTopToolbarByDefault = false;
        panel.Factory = &MakeProcgenCitiesPanel;
        Editor::EditorPanelRegistry::Get().RegisterPanel(std::move(panel));

        Editor::EditorPresetFolder folder{"cities", "Cities & Tracks", ProcgenCitiesPanel::kAssetSourceAlias, {}};
        Editor::EditorPresetFolder examples{"drawn-tracks", "Drawn Tracks", ProcgenCitiesPanel::kAssetSourceAlias, {}};
        for (std::size_t i = 0; i < kCityPresets.size(); ++i)
        {
            const auto& preset = kCityPresets[i];
            auto& target = static_cast<CityPlan>(i) >= CityPlan::DrawnCity ? examples : folder;
            target.Items.push_back({preset.Key, preset.Label, preset.Description,
                                    std::string("city-preset-") + preset.Key,
                                    std::string("UI/Presets/") + preset.Key + ".png",
                                    [i] { ProcgenCitiesPanel::OpenPreset(static_cast<CityPlan>(i)); }});
        }
        Presets = Editor::EditorAssetsVirtualLibraryRegistry::Get().RegisterPresetFolder(std::move(folder));

        Examples = Editor::EditorAssetsVirtualLibraryRegistry::Get().RegisterPresetFolder(std::move(examples));

        MenuSubscription = Editor::EditorMenuRegistry::Get().RegisterMenuItem({
            "Tools/Procgen Cities",
            0,
            [] { Editor::EditorPanelRegistry::Get().OpenPanel(ProcgenCitiesPanel::kPanelId); }
        });
    }
};

ProcgenCitiesEditorRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::ProcgenCities
