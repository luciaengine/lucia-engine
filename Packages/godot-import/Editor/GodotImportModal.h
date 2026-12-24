#pragma once

#include "GodotTypes.h"
#include "UI/UIElement.h"

#include <atomic>
#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace GameEngine
{
class Button;
class Checkbox;
class Label;
class ProgressBar;
class ScrollView;
class TextField;
}

namespace GameEngine::GodotImport
{

/// Full-screen editor modal for discovering and importing Godot projects and `.tscn` scenes
/// into the active Lucia project's `Assets/` tree.
class GodotImportModal : public UIElement
{
public:
    static constexpr const char* kAssetSourceAlias = "godot-import";
    static constexpr const char* kLayoutAssetPath = "Editor/UI/GodotImportModal.uxml";
    static constexpr const char* kStyleAssetPath = "Editor/UI/GodotImportModal.css";

    GodotImportModal();
    ~GodotImportModal() override;

    void SetProjectContext(std::filesystem::path assetsRoot,
                           std::filesystem::path cacheRoot);
    void SetOnOpenScene(std::function<void(const std::filesystem::path&)> cb);
    void SetOnAssetsChanged(std::function<void(const std::vector<std::filesystem::path>&)> cb);

    void Show(const std::filesystem::path& initialSource = {});
    void Hide();

private:
    enum class ModalState
    {
        Config,
        Busy,
        Complete,
        Error,
    };

    struct SceneRow
    {
        Checkbox* Box = nullptr;
        std::filesystem::path Path;
    };

    bool EnsureLayoutBound();
    void WireControls();
    void ShowSection(ModalState state);
    void SetWarning(const std::string& message);
    void SetError(const std::string& message);

    void OnBrowseSource();
    void OnBrowseDestination();
    void OnImportClicked();
    void OnCancelClicked();

    void StartScan(const std::filesystem::path& sourcePath);
    void PopulateSceneList(const GodotProjectInfo& info, const std::filesystem::path& preferredScene);
    void StartImport(std::vector<std::filesystem::path> selectedScenes,
                     std::filesystem::path destDir,
                     bool importColliders);
    void RefreshOpenSceneButtons();
    void CleanupStage();

    std::filesystem::path m_AssetsRoot;
    std::filesystem::path m_CacheRoot;
    std::filesystem::path m_SourcePath;
    std::filesystem::path m_StageDir;
    std::filesystem::path m_StageAssetsDir;

    std::function<void(const std::filesystem::path&)> m_OnOpenScene;
    std::function<void(const std::vector<std::filesystem::path>&)> m_OnAssetsChanged;

    bool m_LayoutBound = false;
    bool m_Visible = false;
    std::atomic<bool> m_Busy{false};
    std::atomic<bool> m_RegistrationPending{false};

    std::mutex m_Mutex;
    GodotProjectInfo m_ProjectInfo;
    GodotImportReport m_LastReport;
    std::vector<std::filesystem::path> m_FinalScenePaths;

    UIElement* m_ConfigSection = nullptr;
    UIElement* m_BusySection = nullptr;
    UIElement* m_CompleteSection = nullptr;
    UIElement* m_ErrorSection = nullptr;
    TextField* m_SourceField = nullptr;
    Label* m_ScenesHeaderLabel = nullptr;
    ScrollView* m_ScenesScroll = nullptr;
    UIElement* m_ScenesList = nullptr;
    TextField* m_DestField = nullptr;
    Checkbox* m_CollidersCheckbox = nullptr;
    Label* m_WarningLabel = nullptr;
    Label* m_PhaseLabel = nullptr;
    ProgressBar* m_ProgressBar = nullptr;
    Label* m_SummaryLabel = nullptr;
    UIElement* m_OpenRow = nullptr;
    Label* m_ErrorLabel = nullptr;

    std::vector<SceneRow> m_SceneRows;
};

} // namespace GameEngine::GodotImport
