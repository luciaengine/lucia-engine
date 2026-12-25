#include "Assets/AssetManager.h"
#include "Assets/AssetRegistry.h"
#include "Core/ApplicationPaths.h"
#include "Core/Engine.h"
#include "Editor/Registries/EditorMenuRegistry.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Types/ScopedSubscription.h"
#include "UI/UIElement.h"

#include <filesystem>
#include <memory>

namespace GameEngine::BitmapperyStudio
{
namespace
{

constexpr const char* kPackageId = "bitmappery-studio";
constexpr const char* kAssetSourceAlias = "bitmappery-studio";
constexpr const char* kPanelId = "BitmapperyStudio";
constexpr const char* kTabIconClass = "dock-bitmappery-studio-icon";
constexpr const char* kChromeStyleAssetPath = "UI/BitmapperyStudioChrome.css";

std::filesystem::path ResolveWebAppDirectory()
{
    std::error_code ec;
    if (auto* assets = EngineCore::GetInstance().TryGetAssetManager())
    {
        const auto root = assets->GetRegistry().GetSourceRoot(kAssetSourceAlias);
        const auto webApp = root / "WebApp";
        if (!root.empty() && std::filesystem::is_regular_file(webApp / "index.html", ec))
            return webApp;
    }

    return ApplicationPaths::GetExecutableDirectory() / "Packages" / kPackageId / "Assets" / "WebApp";
}

std::unique_ptr<UIElement> MakeBitmapperyStudioPanel()
{
    Editor::BundledWebAppPanelOptions options;
    options.Title = "Layer Studio";
    options.TabIconClass = kTabIconClass;
    options.AppDirectory = ResolveWebAppDirectory();
    options.AllowedSaveExtensions = {".png", ".jpg", ".jpeg", ".webp", ".gif", ".psd", ".bpy"};
    options.SaveModalIdPrefix = "bitmappery-studio";
    return Editor::EditorPanelRegistry::Get().CreateBundledWebAppPanel(options);
}

struct BitmapperyStudioEditorRegistrar
{
    ScopedSubscription MenuSubscription;

    BitmapperyStudioEditorRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {kAssetSourceAlias, kChromeStyleAssetPath});

        Editor::EditorPanelDescriptor panel;
        panel.PanelId = kPanelId;
        panel.Title = "Layer Studio";
        panel.TabIconClass = kTabIconClass;
        panel.DefaultDockAnchorPanelId = "SceneView";
        panel.ShowOnTopToolbarByDefault = true;
        panel.Factory = &MakeBitmapperyStudioPanel;
        Editor::EditorPanelRegistry::Get().RegisterPanel(std::move(panel));

        MenuSubscription = Editor::EditorMenuRegistry::Get().RegisterMenuItem({
            "Tools/Layer Studio",
            0,
            [] { Editor::EditorPanelRegistry::Get().OpenPanel(kPanelId); }
        });
    }
};

BitmapperyStudioEditorRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::BitmapperyStudio
