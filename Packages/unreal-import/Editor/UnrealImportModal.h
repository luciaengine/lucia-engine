#pragma once

#include "UI/UIElement.h"

#include <atomic>
#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace GameEngine {

class Button;
class Checkbox;
class Label;
class ScrollView;
class TextField;

struct UnrealImportOutput {
    std::string Path;
    std::string Kind;
};

struct UnrealImportSceneResult {
    std::string Name;
    std::string Output;
    std::filesystem::path RemappedOutput;
    std::vector<std::string> Dropped;
    long long Entities = 0;
    long long ResolvedMeshes = 0;
    long long UnresolvedMeshes = 0;
    long long SeededMeshes = 0;
    long long UnbakedProceduralEntities = 0;
};

// In-editor "Import Unreal Assets" modal.
//
// Full-screen blocking overlay mirroring UnityImportModal: selects an uncooked
// .uasset/.umap folder or cooked .pak/.utoc archive -> lists maps and assets ->
// lets the user pick scenes/options (UE version, optional AES key / .usmap for
// cooked archives, unbaked procedural preservation enabled by default) -> runs
// UnrealConverter.dll on Lucia's hosted CoreCLR into a cache stage -> collision
// check -> move pass into Assets/ -> AssetRegistry registration gate -> summary
// with Open Scene buttons.
class UnrealImportModal : public UIElement {
public:
    UnrealImportModal();
    ~UnrealImportModal() override;

    void SetConverterDll(std::filesystem::path dll) { m_ConverterDll = std::move(dll); }
    void SetProjectContext(std::filesystem::path defaultDestination,
                           std::filesystem::path cacheRoot,
                           std::filesystem::path assetDbPath);
    void SetOnOpenScene(std::function<void(const std::filesystem::path&)> cb) { m_OnOpenScene = std::move(cb); }
    void SetOnOpenHumanoid(std::function<void(const std::filesystem::path&)> cb) { m_OnOpenHumanoid = std::move(cb); }
    void SetOnAssetsChanged(std::function<void(const std::vector<std::filesystem::path>&)> cb) { m_OnAssetsChanged = std::move(cb); }

    void Show(const std::filesystem::path& sourcePath);
    void Hide();

private:
    enum class State { Config, Busy, Complete, Error };

    void BuildUI();
    void ShowSection(State state);

    void OnBrowseFile();
    void OnBrowseFolder();
    void OnBrowseUsmap();
    void OnBrowseDestination();
    void OnImport();
    void OnCancel();
    void Dismiss();

    void StartListInventory(const std::filesystem::path& source);
    void PopulateInventory(const std::string& inventoryJson);
    void UpdateSelectedCount();
    void StartConversion(const std::vector<std::string>& sceneArgs);
    void ApplyProgressToUI();
    void OnConversionFinished();

    void CollisionCheckAndMove();
    void OnCollisionScanDone(std::filesystem::path dest,
                             std::filesystem::path stageAssets,
                             std::vector<UnrealImportOutput> outputs,
                             std::vector<UnrealImportSceneResult> scenes,
                             std::vector<std::filesystem::path> collisions);
    void FinalizeMoveAndRegister(std::filesystem::path dest,
                                 std::filesystem::path stageAssets,
                                 std::vector<UnrealImportOutput> outputs,
                                 std::vector<UnrealImportSceneResult> scenes);
    static std::filesystem::path RemapStagePath(const std::string& absPath,
                                                const std::filesystem::path& stageAssets,
                                                const std::filesystem::path& dest);
    void ShowComplete(size_t unmovedOutputs);
    void RefreshOpenSceneRow();
    void ShowError(const std::string& message);

    void CleanupStage();
    std::filesystem::path DestinationDir() const;

    std::filesystem::path m_ConverterDll;
    std::filesystem::path m_DefaultDestination;
    std::filesystem::path m_CacheRoot;
    std::filesystem::path m_AssetDbPath;
    std::function<void(const std::filesystem::path&)> m_OnOpenScene;
    std::function<void(const std::filesystem::path&)> m_OnOpenHumanoid;
    std::function<void(const std::vector<std::filesystem::path>&)> m_OnAssetsChanged;

    State m_State = State::Config;
    bool m_Visible = false;
    std::filesystem::path m_SourcePath;
    std::filesystem::path m_StageDir;
    std::filesystem::path m_StageAssetsDir;

    std::thread m_Worker;
    std::atomic<bool> m_Busy{false};
    std::atomic<bool> m_CancelRequested{false};
    std::mutex m_Mutex;

    std::string m_SourceMode;
    std::string m_ProgressPhase;
    std::string m_ProgressDetail;
    long long m_ProgressStep = 0;
    long long m_ProgressTotal = -1;
    bool m_ConversionSpawned = false;
    int m_ConversionExit = -1;
    bool m_ConversionOk = false;
    std::string m_StderrTail;
    std::vector<UnrealImportOutput> m_Outputs;
    std::vector<UnrealImportSceneResult> m_Scenes;
    long long m_MatGenerated = 0;
    long long m_ShaderGraphsGenerated = 0;
    long long m_ProceduralGraphsGenerated = 0;
    long long m_SplinesPreserved = 0;
    long long m_TerrainsPreserved = 0;
    long long m_TexCopied = 0;
    long long m_ModelsSeeded = 0;
    long long m_SkeletalMeshesConverted = 0;
    long long m_AnimationsConverted = 0;
    long long m_MorphTargetsPreserved = 0;
    long long m_GroomsConverted = 0;
    long long m_HumanoidDocumentsGenerated = 0;
    long long m_ParticleStacksGenerated = 0;
    long long m_TimelinesGenerated = 0;
    long long m_AudioClipsGenerated = 0;
    long long m_MetaSoundsSynthesized = 0;
    std::vector<std::string> m_Diagnostics;
    std::vector<std::filesystem::path> m_MovedHumanoids;
    bool m_RegistrationPending = false;
    bool m_HasAssetOnlySelection = false;

    UIElement* m_ConfigSection = nullptr;
    UIElement* m_BusySection = nullptr;
    UIElement* m_CompleteSection = nullptr;
    UIElement* m_ErrorSection = nullptr;

    TextField* m_SourceField = nullptr;
    Label* m_ModeBadgeLabel = nullptr;
    Label* m_SceneHeaderLabel = nullptr;
    ScrollView* m_SceneListScroll = nullptr;
    UIElement* m_SceneListContainer = nullptr;
    Label* m_AssetCountsLabel = nullptr;
    TextField* m_UeVersionField = nullptr;
    TextField* m_AesKeyField = nullptr;
    TextField* m_UsmapField = nullptr;
    Checkbox* m_UnbakedCheckbox = nullptr;
    TextField* m_DestField = nullptr;
    Label* m_ConfigWarningLabel = nullptr;

    UIElement* m_ProgressFill = nullptr;
    Label* m_PhaseLabel = nullptr;
    Label* m_SubProgressLabel = nullptr;

    Label* m_SummaryLabel = nullptr;
    UIElement* m_OpenSceneRow = nullptr;
    Label* m_ErrorLabel = nullptr;

    struct SceneRow {
        Checkbox* Box = nullptr;
        std::string Name;
        std::string Path;
        std::string Kind;
    };
    std::vector<SceneRow> m_SceneRows;
};

} // namespace GameEngine
