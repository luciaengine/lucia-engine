#include "Settings/TripoStudioSettingsPage.h"
#include "TripoStudioPlugin.h"

#include "Editor/Registries/EditorPanelRegistry.h"
#include "Editor/Settings/EditorSettingsRegistry.h"

#include <memory>

namespace
{
GameEngine::TripoStudio::TripoStudioPlugin s_Plugin;

GameEngine::Editor::SettingsCategoryDescriptor SettingsCategory()
{
    GameEngine::Editor::SettingsCategoryDescriptor category;
    category.CategoryId = "TripoStudio";
    category.Title = "Tripo Studio";
    category.Group = GameEngine::Editor::SettingsCategoryGroup::UserSettings;
    category.TreeRowClass = "tripo-studio-row";
    // The page's own rows are not registry fields, so their names are search words here.
    category.SearchKeywords = "tripo studio 3d model generation text to 3d image to 3d sign in sign out account "
                              "credits ai assistant mcp";
    category.CreateContent = [] {
        return std::unique_ptr<GameEngine::UIElement>(std::make_unique<GameEngine::TripoStudio::TripoStudioSettingsPage>());
    };
    return category;
}

struct TripoStudioEditorModuleRegistrar
{
    TripoStudioEditorModuleRegistrar()
    {
        GameEngine::Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {"tripo-studio", "Editor/UI/TripoStudioChrome.css"});
        GameEngine::Editor::EditorPluginRegistry::Get().RegisterPlugin(s_Plugin);
        GameEngine::Editor::EditorSettingsRegistry::Get().RegisterCategory(SettingsCategory());
    }
};

TripoStudioEditorModuleRegistrar s_Registrar;
} // namespace
