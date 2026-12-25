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

namespace GameEngine::RasterStudio
{
namespace
{

constexpr const char* kPackageId = "raster-studio";
constexpr const char* kAssetSourceAlias = "raster-studio";
constexpr const char* kPanelId = "RasterStudio";
constexpr const char* kTabIconClass = "dock-raster-studio-icon";
constexpr const char* kChromeStyleAssetPath = "UI/RasterStudioChrome.css";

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

std::unique_ptr<UIElement> MakeRasterStudioPanel()
{
    Editor::BundledWebAppPanelOptions options;
    options.Title = "Raster Studio";
    options.TabIconClass = kTabIconClass;
    options.AppDirectory = ResolveWebAppDirectory();
    options.AllowedSaveExtensions = {".png", ".jpg", ".jpeg", ".webp", ".psd", ".gif", ".bmp", ".json"};
    options.SaveModalIdPrefix = "raster-studio";
    return Editor::EditorPanelRegistry::Get().CreateBundledWebAppPanel(options);
}

struct RasterStudioEditorRegistrar
{
    ScopedSubscription MenuSubscription;

    RasterStudioEditorRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {kAssetSourceAlias, kChromeStyleAssetPath});

        Editor::EditorPanelDescriptor panel;
        panel.PanelId = kPanelId;
        panel.Title = "Raster Studio";
        panel.TabIconClass = kTabIconClass;
        panel.DefaultDockAnchorPanelId = "SceneView";
        panel.ShowOnTopToolbarByDefault = true;
        panel.Factory = &MakeRasterStudioPanel;
        Editor::EditorPanelRegistry::Get().RegisterPanel(std::move(panel));

        MenuSubscription = Editor::EditorMenuRegistry::Get().RegisterMenuItem({
            "Tools/Raster Studio",
            0,
            [] { Editor::EditorPanelRegistry::Get().OpenPanel(kPanelId); }
        });
    }
};

RasterStudioEditorRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::RasterStudio
