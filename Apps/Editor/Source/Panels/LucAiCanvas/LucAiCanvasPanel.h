#pragma once

#include "Panels/LucAiCanvas/Generation/CanvasImageGenerator.h"
#include "Panels/LucAiCanvas/CanvasWorkflow/CanvasWorkflow.h"
#include "Graph/GraphCanvas.h"
#include "Mathematics/Rect.h"
#include "UI/AssetBoundDockPanel.h"
#include "UI/Interaction/DropTarget.h"
#include "UndoRedo/UndoRedoService.h"
#include "JobSystem/TaskHandle.h"
#include "Types/FlatMap.h"

#include <atomic>
#include <memory>
#include <optional>

namespace JobSystem
{
class JobChannel;
}

namespace GameEngine
{
namespace Platform
{
class SpeechInput;
}

class INativeContextMenu;

namespace Editor { class SceneCollaborationSession; }

namespace Editor::LucAi
{
class CanvasBoardCollaboration;
class LucAiGraphNode;
enum class TextResizePhase;
class LucAiCanvasPanel final : public AssetBoundDockPanel, public UI::Interaction::IDropTarget
{
public:
    LucAiCanvasPanel();
    ~LucAiCanvasPanel() override;
    void SetUndoRedoService(UndoRedoService* undo);
    void Update();
    void SetCollaborationSession(SceneCollaborationSession* session) { m_Session = session; }
    std::string_view DeclaredTabIconClass() const override { return "ai-board-icon"; }

private:
    struct TaskStatus
    {
        std::string Label;
        std::string Detail;
    };

    struct TextResize
    {
        std::string NodeId;
        Mathematics::Vector2 StartSize;
        float Zoom;
        std::optional<Graph::GraphValue> OriginalHeight;
        std::optional<Graph::GraphValue> OriginalWidth;
        UndoRedoService::InteractiveEdit Undo;
    };

    UndoRedoService::SnapshotTarget MakeHistoryTarget();
    void ApplyBoardModel(Graph::Model model);
    bool ApplySharedBoard(Graph::Model model, bool conflict);
    void UpdateCollaboration();
    void Edit(std::string title, std::function<void()> mutate);
    void EditText(std::string title, std::string key, std::function<void()> mutate);
    void OnLayoutBound() override;
    void OnLayoutReconciled() override;
    void BindLayout();
    void LoadWorkflow();
    void SwitchBoard(std::string room);
    std::string m_SharedBoardId;
    bool m_BoardReadOnly = false;
    bool SaveWorkflow();
    void ExportBoard();
    void ChooseBoardToImport();
    void ImportBoard(const std::filesystem::path& file);
    void PullFromOhMyGame();
    void PushToOhMyGame();
    void UpdateOhMyGameSync();
    void SetCanvasPanTool(bool pan);
    void RefreshWireSettings();
    void RefreshFloatingZoom();
    void RefreshMinimapVisibility();
    void ZoomAroundCenter(float factor);
    void SaveRevisionSnapshot();
    void RefreshRevisionMenu();
    void RestoreRevision(const std::filesystem::path& file);
    void OpenFrameColorMenu(UIElement* anchor, const std::string& frameId);
    void OpenMediaContextMenu(Mathematics::Vector2 screenPos, const std::string& nodeId,
                              const std::filesystem::path& file);
    void ApplyFrameColorVisuals(const std::string& id, UIElement* frame, UIElement* outlineEl);
    void AddNode(const char* type, std::optional<Mathematics::Vector2> position = {});
    void DeleteSelection();
    void GroupSelection();
    void SelectFrame(const std::string& id);
    void RemoveFrame(const std::string& id);
    void BeginNodeMove();
    void EndNodeMove();
    void MeasureFrames(const Graph::GraphObject& frames, const GraphCanvas& canvas);
    void UpdateFrameTargets(const GraphCanvas& canvas, const UIElement& layer);
    void PinFrame(const std::string& id);
    void RefreshFrames(bool reconcile);
    std::unique_ptr<UIElement> MakeFrame(const std::string& id, const std::string& name);
    bool AcceptsPayload(UI::Interaction::PayloadTypeId typeId) const override;
    bool HitTestDropTarget(float x, float y, UI::Interaction::DropHit& hit) const override;
    UI::Interaction::DropFeedback CanDrop(const UI::Interaction::DropRequest& request) const override;
    void PerformDrop(const UI::Interaction::DropRequest& request) override;
    void SetDropPreview(const UI::Interaction::DropPreviewState& state) override;
    void AddDroppedAssets(const std::vector<std::filesystem::path>& paths, Mathematics::Vector2 location, size_t total,
                          const std::string& targetReferenceNodeId = {});
    void OnWireDrop(const GraphCanvas::WireDrop& drop);
    struct CanvasMenuItem
    {
        std::string Label;
        const char* Icon = nullptr;
        StringId Tint = {};
        std::function<void()> Action;
    };
    void ShowCanvasMenu(Mathematics::Vector2 position, std::vector<CanvasMenuItem> items, bool wireDrop = false);
    void OpenCreateMenu(Mathematics::Vector2 position, const std::string& nodeId);
    void SelectView(bool list);
    void ApplyView();
    void OpenComparison(const std::string& reference = {});
    std::vector<std::string> ComparisonItems(const Graph::Node& node) const;
    void RefreshComparison(const Graph::Node& node, const std::vector<std::string>& items,
                           const std::string& reference = {});
    void RefreshTakePreview(bool left);
    std::string ComparedItem(bool left);
    void ChooseComparedReference(bool left);
    void RefreshReferenceVersions(const Graph::Node* node);
    void RefreshList();
    void RefreshResults();
    void SelectTask(const std::string& id);
    void JumpToNode(const std::string& id);
    void RefreshMinimap();
    void ConfirmCancelTask(const std::string& id);
    void CancelOrRemoveTask(const std::string& id);
    void EditNodePrompt(const std::string& id, const std::string& value);
    bool ResizeTextNode(const std::string& id, TextResizePhase phase, Mathematics::Vector2 delta);
    void SelectNodeTake(const std::string& id, const std::string& file);
    void RefreshSelection();
    void RefreshRunControls();
    void RefreshHistoryButtons();
    void OnGraphChanged();
    void SetParameter(const char* key, const std::string& value);
    Graph::Node* SelectedNode();
    const Graph::Node* SelectedNode() const;
    void ChooseReference(const std::string& nodeId = {});
    void TogglePromptDictation();
    void StopPromptDictation(bool commit);
    void ChooseImageLora();
    void RefreshImageLoraOptions(const std::string& selectedPath);
    void OpenPreview();
    std::filesystem::path SelectedOutput();
    std::filesystem::path TaskOutput(const Graph::Node& node) const;
    std::string ResolveFastPanPreviewPath(const Graph::Node& node);
    void SetStatus(const std::string& status);

    void StartUpscale(const std::string& id, size_t preset);
    void QueueTasks(std::vector<GenerationTask> tasks, bool selectedOnly, bool compareTake);
    bool m_PauseQueue = false;
    void PlayPreview(bool fullscreen, bool restart);
    void ShowFullscreenImage(const std::filesystem::path& file);
    void CloseFullscreenImage();
    void StartRun(bool selectedOnly, bool compareTake = true, const std::string& frame = {});
    void TogglePauseQueue();
    void StopRun();
    void StartNextTask();
    void FinishTask();
    void FinishRun();

    Graph::Model m_Graph;
    std::filesystem::path m_ProjectRoot;
    std::filesystem::path m_WorkflowPath;
    WeakRef<GraphCanvas> m_Canvas;
    WeakRef<UIElement> m_FrameLayer;
    WeakRef<UIElement> m_FrameOutlineLayer;
    WeakRef<UIElement> m_Minimap;
    WeakRef<UIElement> m_FullscreenOverlay;
    WeakRef<UIElement> m_InspectorDropZone;
    std::unique_ptr<Platform::SpeechInput> m_SpeechInput;
    std::string m_DictationNodeId;
    std::string m_DictationBase;
    std::string m_DictationTranscript;
    std::filesystem::path m_FullscreenPath;
    mutable Mathematics::Vector2 m_DropPosition;
    mutable std::string m_DropTargetNodeId;
    std::unique_ptr<INativeContextMenu> m_ContextMenu;
    SceneCollaborationSession* m_Session = nullptr;
    std::unique_ptr<CanvasBoardCollaboration> m_Collaboration;
    UndoRedoService* m_Undo = nullptr;
    EventSubscription m_HistoryChanged;
    struct FrameBounds
    {
        Mathematics::Rect Area;
        Mathematics::Vector2 MinimumSize{};
        bool Selected = false;
    };
    struct MovingNode
    {
        std::string Id;
        Mathematics::Vector2 Start;
        std::string Target;
    };
    FlatMap<std::string, FrameBounds> m_FrameBounds;
    FlatMap<std::string, UIElement*> m_FrameWidgets;
    FlatMap<std::string, UIElement*> m_FrameOutlines;
    struct PendingContextMedia
    {
        std::string NodeId;
        std::filesystem::path File;
        float X = 0.0f;
        float Y = 0.0f;
    };
    PendingContextMedia m_PendingContextMedia;
    std::string m_HighlightedSelectionId;
    std::vector<MovingNode> m_MovingNodes;
    struct FrameMove
    {
        std::string Id;
        float StartX;
        float StartY;
        float Zoom;
        float AppliedDx = 0.0f;
        float AppliedDy = 0.0f;
    };
    std::optional<FrameMove> m_FrameMove;
    struct FrameResize
    {
        std::string Id;
        float Width;
        float Height;
        float Zoom;
    };
    std::optional<FrameResize> m_FrameResize;
    UndoRedoService::InteractiveEdit m_MoveEdit;
    std::optional<TextResize> m_TextResize;
    UndoRedoService::InteractiveEdit m_TextEdit;
    std::string m_TextEditKey;
    std::string m_TextEditorFocus;
    bool m_ListExpanded = false;
    bool m_Comparing = false;
    bool m_PanToolActive = false;
    std::string m_LastZoomText;
    std::vector<WeakRef<LucAiGraphNode>> m_MountedNodeWidgets;
    std::vector<std::filesystem::path> m_RevisionFiles;
    std::chrono::steady_clock::time_point m_LastMediaTick{};
    std::string m_CompareNodeId;
    std::vector<std::string> m_CompareTakes;
    bool m_Dirty = false;
    bool m_WorkflowReadable = true;
    bool m_FramesDirty = true;
    bool m_ListDirty = true;
    bool m_ResultsDirty = true;
    bool m_SelectionDirty = true;
    bool m_ReferenceOptionsPending = false;
    std::string m_Status;
    std::filesystem::path m_PreviewPath;

    std::unique_ptr<JobSystem::JobChannel> m_Channel;
    JobSystem::TaskHandle m_Job;
    std::shared_ptr<std::atomic<bool>> m_Cancel;
    struct OhMyGameSyncResult
    {
        bool IsPull = false;
        std::string Error;
        Graph::Model Board;
        size_t NodeCount = 0;
        size_t EdgeCount = 0;
    };
    JobSystem::TaskHandle m_OhMyGameSyncJob;
    std::shared_ptr<std::atomic<bool>> m_OhMyGameSyncCancel;
    PendingVideo m_PendingVideo;
    PendingModelGeneration m_PendingModel;
    std::vector<GenerationTask> m_Tasks;
    FlatMap<std::string, TaskStatus> m_TaskStatus;
    FlatMap<std::string, std::filesystem::path> m_RunImages;
    struct FastPanPreviewCacheEntry
    {
        std::string MediaParameter;
        std::string ThumbnailPath;
        bool Requested = false;
    };
    FlatMap<std::string, FastPanPreviewCacheEntry> m_FastPanPreviews;
    uint32_t m_FastPanThumbRequestsThisFrame = 0;
    bool m_OpenComparisonAfterRun = false;
    size_t m_NextTask = 0;
    size_t m_Completed = 0;
    size_t m_Succeeded = 0;
};
} // namespace Editor::LucAi
} // namespace GameEngine
