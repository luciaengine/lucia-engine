#include "RasterStudioAiManager.h"

#include "Assets/AssetManager.h"
#include "Assets/AssetRegistry.h"
#include "Core/ApplicationPaths.h"
#include "Core/Engine.h"
#include "Editor/Registries/EditorMenuRegistry.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Editor/Settings/EditorSettingsRegistry.h"
#include "Editor/Settings/SettingsStore.h"
#include "Logger/Logger.h"
#include "Types/ScopedSubscription.h"
#include "UI/UIElement.h"

#include <filesystem>
#include <memory>
#include <string>

namespace GameEngine::RasterStudio
{
namespace
{

constexpr const char* kPackageId = "raster-studio";
constexpr const char* kAssetSourceAlias = "raster-studio";
constexpr const char* kPanelId = "RasterStudio";
constexpr const char* kTabIconClass = "dock-raster-studio-icon";
constexpr const char* kChromeStyleAssetPath = "UI/RasterStudioChrome.css";
constexpr const char* kSettingsCategoryId = "rasterStudio";
constexpr const char* kCustomBgUrlPrefKey = "rasterStudio.customBackgroundModelUrl";

std::filesystem::path ResolveSourceWebAppDirectory()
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

std::filesystem::path ResolveWebAppDirectory()
{
    const auto sourceDir = ResolveSourceWebAppDirectory();
    const auto runtimeDir = GetDefaultRuntimeWebAppDirectory();
    RasterStudioAiManager::Get().SetRuntimeDirectory(runtimeDir);

    std::string syncError;
    if (SyncRuntimeWebApp(sourceDir, runtimeDir, syncError))
        return runtimeDir;

    Logger::Log::Warning("RasterStudio: failed to sync runtime WebApp cache ({}); using staged directory.", syncError);
    return sourceDir;
}

std::string LoadCustomBackgroundUrl()
{
    auto prefs = Editor::OpenEditorPreferences();
    std::string err;
    (void)prefs.Load(&err);
    std::string value;
    (void)prefs.TryGetString(kCustomBgUrlPrefKey, value);
    return value;
}

std::string BuildStatusSummary(const AiModelStatus& status)
{
    std::string text;
    text += "ONNX Runtime WASM: ";
    text += status.RuntimeInstalled ? "Installed (offline ready)\n" : "Not installed\n";
    text += "Background Removal: ";
    text += status.BackgroundInstalled
        ? ("Installed — " + (status.BackgroundSource.empty() ? "local model" : status.BackgroundSource) + " (offline ready)\n")
        : "Not installed\n";
    text += "Object Removal / Inpaint: ";
    text += status.InpaintInstalled ? "Installed — MI-GAN (offline ready)" : "Not installed";
    if (!status.StatusMessage.empty())
        text += "\n\nLast status: " + status.StatusMessage;
    return text;
}

void RegisterRasterStudioSettings()
{
    Editor::SettingsCategoryDescriptor category;
    category.CategoryId = kSettingsCategoryId;
    category.Title = "Raster Studio";
    category.Group = Editor::SettingsCategoryGroup::UserSettings;
    category.TreeRowClass = "raster-studio-settings-row";
    category.SearchKeywords = "raster studio minipaint background removal hugging face ai onnx inpaint psd";
    category.DescriptionAlwaysVisible = true;
    category.PrepareFields = [](Editor::SettingsCategoryDescriptor& working) {
        const auto status = RasterStudioAiManager::Get().GetStatus();
        working.Description = BuildStatusSummary(status);
        working.Fields.clear();

        {
            Editor::SettingsFieldDescriptor row;
            row.Label = "Background Removal (IS-Net)";
            row.Tooltip = "Downloads the ONNX Runtime WebAssembly binary (28.7 MB, MIT) and IS-Net background removal model (44.2 MB, Apache-2.0 / MIT ONNX export) from Hugging Face into your local cache for offline use.";
            row.SectionHeader = "AI Models (Hugging Face)";
            row.SectionDescription = "Raster Studio runs fully offline by default. Install optional ONNX models once into your user cache — images never leave your computer.";
            row.Control = Editor::SettingsFieldDescriptor::ButtonField{
                status.BackgroundInstalled ? "Reinstall Background Removal (Hugging Face)" : "Install Background Removal (Hugging Face)",
                [] {
                    (void)RasterStudioAiManager::Get().StartInstallBackgroundRemoval();
                },
            };
            working.Fields.push_back(std::move(row));
        }

        {
            Editor::SettingsFieldDescriptor row;
            row.Label = "Object Removal / Inpaint (MI-GAN)";
            row.Tooltip = "Downloads the ONNX Runtime WebAssembly binary (28.7 MB, MIT) and MI-GAN inpaint model (29.5 MB, MIT) from Hugging Face into your local cache for offline use.";
            row.Control = Editor::SettingsFieldDescriptor::ButtonField{
                status.InpaintInstalled ? "Reinstall Object Removal / Inpaint (Hugging Face)" : "Install Object Removal / Inpaint (Hugging Face)",
                [] {
                    (void)RasterStudioAiManager::Get().StartInstallInpaint();
                },
            };
            working.Fields.push_back(std::move(row));
        }

        {
            Editor::SettingsFieldDescriptor row;
            row.Label = "Custom Background Model URL";
            row.PrefKey = kCustomBgUrlPrefKey;
            row.Tooltip = "HTTPS URL on huggingface.co or hf.co pointing to an IS-Net compatible .onnx model file.";
            row.SectionHeader = "Custom Hugging Face Model";
            row.Control = Editor::SettingsFieldDescriptor::StringField{
                "",
                nullptr,
                nullptr,
                [](const std::string& candidate) -> std::string {
                    if (candidate.empty())
                        return {};
                    std::string error;
                    return ValidateHuggingFaceModelUrl(candidate, error) ? std::string{} : error;
                },
                "https://huggingface.co/.../resolve/main/model.onnx",
            };
            working.Fields.push_back(std::move(row));
        }

        {
            Editor::SettingsFieldDescriptor row;
            row.Label = "Install Custom Model";
            row.Tooltip = "Downloads the configured Hugging Face .onnx URL into the local cache as the active background removal model.";
            row.Control = Editor::SettingsFieldDescriptor::ButtonField{
                "Install Custom Background Model",
                [] {
                    const std::string url = LoadCustomBackgroundUrl();
                    (void)RasterStudioAiManager::Get().StartInstallCustomBackgroundModel(url);
                },
            };
            working.Fields.push_back(std::move(row));
        }

        {
            Editor::SettingsFieldDescriptor row;
            row.Label = "Local AI Cache";
            row.Tooltip = "Deletes downloaded ONNX models and WebAssembly runtime files from your user cache.";
            row.Control = Editor::SettingsFieldDescriptor::ButtonField{
                "Remove Downloaded AI Models",
                [] {
                    std::string error;
                    if (!RasterStudioAiManager::Get().RemoveModels(error))
                        Logger::Log::Warning("RasterStudio AI: {}", error);
                },
            };
            working.Fields.push_back(std::move(row));
        }
    };

    Editor::EditorSettingsRegistry::Get().RegisterCategory(std::move(category));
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
        RasterStudioAiManager::Get().SetRuntimeDirectory(GetDefaultRuntimeWebAppDirectory());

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

        RegisterRasterStudioSettings();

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
