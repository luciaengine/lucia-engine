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

namespace GameEngine::PaintStudio
{
namespace
{

constexpr const char* kPackageId = "paint-studio";
constexpr const char* kAssetSourceAlias = "paint-studio";
constexpr const char* kPanelId = "PaintStudio";
constexpr const char* kTabIconClass = "dock-paint-studio-icon";
constexpr const char* kChromeStyleAssetPath = "UI/PaintStudioChrome.css";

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

std::unique_ptr<UIElement> MakePaintStudioPanel()
{
    Editor::BundledWebAppPanelOptions options;
    options.Title = "Paint Studio";
    options.TabIconClass = kTabIconClass;
    options.AppDirectory = ResolveWebAppDirectory();
    options.AllowedSaveExtensions = {".png", ".psd", ".jpg", ".jpeg", ".webp"};
    options.SaveModalIdPrefix = "paint-studio";
    return Editor::EditorPanelRegistry::Get().CreateBundledWebAppPanel(options);
}

struct PaintStudioEditorRegistrar
{
    ScopedSubscription MenuSubscription;

    PaintStudioEditorRegistrar()
    {
        Editor::EditorPanelRegistry::Get().RegisterEditorStyleSheet(
            {kAssetSourceAlias, kChromeStyleAssetPath});

        Editor::EditorPanelDescriptor panel;
        panel.PanelId = kPanelId;
        panel.Title = "Paint Studio";
        panel.TabIconClass = kTabIconClass;
        panel.DefaultDockAnchorPanelId = "SceneView";
        panel.ShowOnTopToolbarByDefault = true;
        panel.Factory = &MakePaintStudioPanel;
        Editor::EditorPanelRegistry::Get().RegisterPanel(std::move(panel));

        MenuSubscription = Editor::EditorMenuRegistry::Get().RegisterMenuItem({
            "Tools/Paint Studio",
            0,
            [] { Editor::EditorPanelRegistry::Get().OpenPanel(kPanelId); }
        });
    }
};

PaintStudioEditorRegistrar s_Registrar;

} // namespace
} // namespace GameEngine::PaintStudio
