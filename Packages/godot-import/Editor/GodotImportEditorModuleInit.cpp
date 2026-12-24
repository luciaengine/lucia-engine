// Editor-module entry: registers the "Import Godot Scene" modal overlay, its Tools menu entry,
// and its Assets panel context-menu item when the godot-import editor module loads.

#include "GodotImportModal.h"

#include "Editor/EditorPaths.h"
#include "Editor/Registries/EditorMenuRegistry.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Editor/Registries/EditorSceneCommands.h"
#include "Logger/Logger.h"
#include "Types/PathUtils.h"
#include "Types/ScopedSubscription.h"
#include "Types/StringUtils.h"

#include <filesystem>
#include <memory>
#include <system_error>

namespace
{

GameEngine::GodotImport::GodotImportModal* g_Modal = nullptr;

struct TrackedGodotImportModal final : GameEngine::GodotImport::GodotImportModal
{
    ~TrackedGodotImportModal() override
    {
        if (g_Modal == this)
            g_Modal = nullptr;
    }
};

std::filesystem::path ResolveProjectAssetsDir(const GameEngine::Editor::EditorProjectPaths& pp)
{
    std::error_code ec;
    if (std::filesystem::exists(pp.projectRoot / "Assets", ec))
        return pp.projectRoot / "Assets";
    return pp.projectRoot / "assets";
}

void ShowImportModal(const std::filesystem::path& sourcePath)
{
    if (!g_Modal)
    {
        Logger::Log::Error(
            "GodotImport: modal requested before the overlay attached; check the editor log");
        return;
    }
    const GameEngine::Editor::EditorProjectPaths pp = GameEngine::Editor::GetCurrentEditorProjectPaths();
    g_Modal->SetProjectContext(ResolveProjectAssetsDir(pp), pp.projectCacheRoot);
    g_Modal->Show(sourcePath);
}

bool IsGodotSourceFile(const std::filesystem::path& file)
{
    const std::string ext = GameEngine::LowerCaseExtension(file);
    if (ext == ".tscn")
        return true;
    return GameEngine::ToLowerAscii(file.filename().string()) == "project.godot";
}

struct GodotImportEditorModuleRegistrar
{
    GameEngine::ScopedSubscription ToolsMenuSubscription;

    GodotImportEditorModuleRegistrar()
    {
        using namespace GameEngine;

        Editor::EditorPanelRegistry::Get().RegisterOverlay(
            {"godotImport.modal", []() -> std::unique_ptr<UIElement> {
                 auto modal = std::make_unique<TrackedGodotImportModal>();
                 g_Modal = modal.get();
                 modal->SetOnOpenScene([](const std::filesystem::path& scenePath) {
                     Editor::EditorSceneCommands::Get().OpenScene(scenePath);
                 });
                 modal->SetOnAssetsChanged([](const std::vector<std::filesystem::path>& movedFiles) {
                     const size_t failed =
                         Editor::EditorSceneCommands::Get().RegisterImportedAssets(movedFiles);
                     if (failed > 0)
                     {
                         Logger::Log::Warning(
                             "GodotImport: {} of {} imported file(s) failed to register",
                             failed, movedFiles.size());
                     }
                 });
                 return modal;
             }});

        ToolsMenuSubscription = Editor::EditorMenuRegistry::Get().RegisterMenuItem(
            {"Tools/Import Godot Scene...", 0, []() { ShowImportModal({}); }, {}, {}, false});

        Editor::EditorMenuRegistry::Get().RegisterAssetFileMenuItem(
            {"Import Godot Scene...", 0, {}, IsGodotSourceFile, ShowImportModal});
    }
};

GodotImportEditorModuleRegistrar s_GodotImportRegistrar;

} // namespace
