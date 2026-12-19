#pragma once

#include "CanvasImageGenerator.h"
#include "CanvasWorkflow.h"
#include "UI/AssetBoundDockPanel.h"
#include "UI/UIManagerRef.h"
#include "JobSystem/TaskHandle.h"
#include "Types/FlatMap.h"

#include <atomic>
#include <memory>

namespace JobSystem
{
class JobChannel;
}

namespace GameEngine
{
class GraphCanvas;

namespace Editor::LucAi
{
class LucAiCanvasPanel final : public AssetBoundDockPanel
{
public:
    LucAiCanvasPanel();
    ~LucAiCanvasPanel() override;
    std::string_view DeclaredTabIconClass() const override { return "node-icon"; }

private:
    struct TaskStatus
    {
        std::string Label;
        std::string Detail;
    };

    void OnLayoutBound() override;
    void OnLayoutReconciled() override;
    void BindLayout();
    void LoadWorkflow();
    bool SaveWorkflow();
    void AddNode(const char* type);
    void DeleteSelection();
    void SelectView(bool list);
    void ApplyView();
    void OpenComparison();
    void RefreshComparison(const Graph::Node& node, const std::vector<std::string>& takes);
    void RefreshTakePreview(bool left);
    void RefreshList();
    void RefreshResults();
    void SelectTask(const std::string& id);
    void RefreshSelection();
    void RefreshRunControls();
    void OnGraphChanged();
    void SetParameter(const char* key, const std::string& value);
    Graph::Node* SelectedNode();
    void ChooseReference();
    void OpenPreview();
    std::filesystem::path SelectedImage();
    std::filesystem::path TaskImage(const Graph::Node& node) const;
    void SetStatus(const std::string& status);

    void StartRun(bool selectedOnly);
    void StopRun();
    void StartNextTask();
    void Update();
    void FinishTask();
    void FinishRun();

    Graph::Model m_Graph;
    std::filesystem::path m_ProjectRoot;
    std::filesystem::path m_WorkflowPath;
    WeakRef<GraphCanvas> m_Canvas;
    UIManagerRef m_RefreshManager;
    uint64_t m_RefreshToken = 0;
    bool m_ListExpanded = false;
    bool m_Comparing = false;
    std::string m_CompareNodeId;
    std::vector<std::string> m_CompareTakes;
    bool m_Dirty = false;
    bool m_WorkflowReadable = true;
    bool m_ListDirty = true;
    bool m_ResultsDirty = true;
    bool m_SelectionDirty = true;
    std::string m_Status;
    std::filesystem::path m_PreviewPath;

    std::unique_ptr<JobSystem::JobChannel> m_Channel;
    JobSystem::TaskHandle m_Job;
    std::shared_ptr<std::atomic<bool>> m_Cancel;
    std::vector<ImageTask> m_Tasks;
    FlatMap<std::string, TaskStatus> m_TaskStatus;
    FlatMap<std::string, std::filesystem::path> m_RunImages;
    bool m_RerunningSelection = false;
    size_t m_NextTask = 0;
    size_t m_Completed = 0;
    size_t m_Succeeded = 0;
};
} // namespace Editor::LucAi
} // namespace GameEngine
