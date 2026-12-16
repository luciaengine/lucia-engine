#pragma once

#include "ECS/Entity.h"
#include "Editor/Registries/EditorPluginRegistry.h"
#include "Types/ScopedSubscription.h"

#include <array>
#include <chrono>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>

namespace GameEngine
{
class FileWatcher;
class UIManager;
namespace Input
{
class InputSystem;
}
namespace Components
{
struct ThreeJsScene;
}
namespace Rendering::RenderGraph
{
class RGFrame;
}
} // namespace GameEngine

namespace GameEngine::ThreeJsRuntime
{

class ThreeJsSession;
struct WebGLPathTracingSettings;

class ThreeJsEditorPlugin final : public Editor::IEditorPlugin
{
public:
    ThreeJsEditorPlugin();
    ~ThreeJsEditorPlugin() override;

    const Plugins::PluginDescriptor& GetDescriptor() const override;
    void RegisterInspectors() override;
    void OnEditorAttach(const Editor::EditorHostServices& host) override;
    void OnEditorUpdate() override;
    void OnSceneInvalidated() override;
    void OnPlayModeStateChanged(Editor::EditorPlayModePhase phase) override;
    void OnEditorShutdown() override;
    bool TryInvokeCommand(std::string_view method, const nlohmann::json& params, nlohmann::json& outResult) override;
    bool ContributesSelectionMask() const override { return true; }
    void CollectSelectionMaskParts(ECS::World& world, ECS::EntityHandle entity,
                                   std::vector<Editor::SelectionMaskPart>& outParts) override;

private:
    bool StartSession(const std::filesystem::path& entryScript, const std::filesystem::path& explicitThree,
                      const std::filesystem::path& explicitWeb, int32_t width, int32_t height,
                      double devicePixelRatio, std::string& outError, ECS::EntityHandle existingRoot = {},
                      bool fromAutoBoot = false);
    void StopSession(bool userInitiated);
    void TryAutoStartFromWorld();
    void NotifyMirrorStructureChanged();
    void NotifyRootComponentEdited(ECS::EntityHandle rootEntity);
    void TickRenderGraph(uint64_t windowId, UIManager* ui, Rendering::RenderGraph::RGFrame& frame);
    void ForwardInputToSession();
    void ReleaseForwardedInputs();
    void EnsureScrollActionsRegistered(Input::InputSystem& input);
    void SetScrollContextEnabled(bool enabled);
    void StartEntryFileWatcher(const std::filesystem::path& entryScript);
    void StopEntryFileWatcher();
    void ClearExternalViewportOverride();
    void AttachSceneMirrorIfNeeded();
    void SyncEditCameraToSession();
    void ApplyPathTracingSettingsFromComponent(const Components::ThreeJsScene& comp);
    void SyncPathTracingSettingsToRootComponent(const WebGLPathTracingSettings& settings);
    bool ShouldUseSceneViewCameraInPlayMode(const Editor::EditorViewportState& vpState, bool cameraChanged);

    Editor::EditorHostServices m_Host{};
    std::unique_ptr<ThreeJsSession> m_Session;
    std::chrono::steady_clock::time_point m_LastUpdate{};
    bool m_HasLastUpdate = false;
    bool m_Attached = false;
    bool m_ExternalViewportActive = false;
    bool m_SeededSceneViewCamera = false;
    bool m_WasInPlayMode = false;
    bool m_NeedsPausedRedraw = false;
    bool m_PausedByPlayMode = false;
    bool m_InPlayModePhase = false;
    bool m_RunningBeforePlay = false;
    bool m_ResumeAfterEnterPlay = false;
    bool m_ResumeAfterExitPlay = false;
    bool m_PlayModeSceneViewActive = false;
    bool m_LastUsedSceneViewCamera = false;
    bool m_HasLastSceneViewCamera = false;
    Editor::EditorSceneViewCameraSnapshot m_LastSceneViewCamera{};
    std::shared_ptr<bool> m_Alive;
    ScopedSubscription m_RunDemoMenuItem;
    ScopedSubscription m_StopMenuItem;
    ScopedSubscription m_TogglePathTracingMenuItem;
    uint64_t m_RenderGraphTick = 0;

    uint32_t m_LastViewportW = 0;
    uint32_t m_LastViewportH = 0;
    float m_ResolutionScale = 1.0f;

    ECS::EntityHandle m_MirrorRootEntity{};
    ECS::EntityHandle m_ManuallyStoppedRoot{};
    std::string m_FailedAutoStartKey;
    std::filesystem::path m_LastEntry;
    std::filesystem::path m_LastThreeRoot;
    std::filesystem::path m_LastWebRoot;
    int32_t m_LastWidth = 1280;
    int32_t m_LastHeight = 720;
    double m_LastDpr = 1.0;
    bool m_HasLastStart = false;
    bool m_PendingPlayModeRestart = false;

    static constexpr size_t kTrackedKeyCount = 23;
    std::array<bool, kTrackedKeyCount> m_PrevKeyDown{};
    std::array<bool, 3> m_PrevMouseButtons{};
    float m_PrevMouseX = 0.0f;
    float m_PrevMouseY = 0.0f;
    bool m_HasPrevMousePos = false;
    bool m_ScrollContextRegistered = false;
    std::chrono::steady_clock::time_point m_LastLeftClickTime{};
    float m_LastLeftClickX = 0.0f;
    float m_LastLeftClickY = 0.0f;
    bool m_HasLastLeftClick = false;

    std::unique_ptr<FileWatcher> m_EntryWatcher;
    std::filesystem::path m_WatchedDir;
    std::filesystem::path m_WatchedEntry;
    std::mutex m_WatcherMutex;
    bool m_PendingHotReload = false;
    std::chrono::steady_clock::time_point m_HotReloadQueuedAt{};
};

} // namespace GameEngine::ThreeJsRuntime
