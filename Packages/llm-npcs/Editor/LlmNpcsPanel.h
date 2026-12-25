#pragma once

#include "LlmNpc.h"

#include "Editor/Registries/EditorPanelRegistry.h"
#include "Types/FlatMap.h"
#include "UI/AssetBoundDockPanel.h"
#include "UndoRedo/History/EditChangeKind.h"
#include "UndoRedo/UndoRedoService.h"

#include <memory>
#include <string>

namespace GameEngine
{
class UIElement;
}

namespace GameEngine::LlmNpcs
{

class LlmNpcsPanel final : public Editor::AssetBoundDockPanel, public Editor::IPanelUndoRedo
{
public:
    static constexpr const char* kPanelId = "LlmNpcs";
    static constexpr const char* kAssetSourceAlias = "llm-npcs";
    static constexpr const char* kLayoutAssetPath = "UI/LlmNpcsPanel.uxml";
    static constexpr const char* kStyleAssetPath = "UI/LlmNpcsPanel.css";
    static constexpr const char* kChromeStyleAssetPath = "UI/LlmNpcsChrome.css";
    static constexpr const char* kTabIconClass = "llm-npcs-tab-icon";

    LlmNpcsPanel();
    ~LlmNpcsPanel() override;

    void SetUndoRedoService(Editor::UndoRedoService* undo) override { m_Undo = undo; }

    const RetrievalWeights& GetWeights() const { return *m_Weights; }
    const NpcSimulation& GetSimulation() const { return m_Simulation; }
    const std::string& GetActiveNpcId() const { return m_ActiveNpcId; }

private:
    struct WeightsSnapshotState;

    void OnLayoutBound() override;
    void OnLayoutReconciled() override;
    void ResetScenario();
    void RebuildControls();
    void ScheduleRebuild();
    void RefreshSummaryLabels();
    void BeginEdit(const std::string& label);
    void CommitEdit();
    void BuildAgentAndActionsSection(UIElement& fields);
    void BuildWeightsSection(UIElement& fields);
    void BuildMemoriesSection(UIElement& fields);
    void BuildScheduleSection(UIElement& fields);
    void BuildTranscriptSection(UIElement& fields);

    NpcAgent* GetActiveAgent();
    const NpcAgent* GetActiveAgent() const;
    NpcConversationSession& GetActiveSession();

    NpcSimulation m_Simulation;
    LocalRuleLlmBackend m_Backend;
    FlatMap<std::string, NpcConversationSession> m_Sessions;
    std::string m_ActiveNpcId = "elena";
    std::string m_RetrievalQuery = "clock tonic fog harbor";
    std::string m_CustomMessage = "A lantern flicker was spotted near the east gate.";
    std::shared_ptr<RetrievalWeights> m_Weights;
    std::shared_ptr<bool> m_Alive;
    Editor::UndoRedoService* m_Undo = nullptr;
    Editor::UndoRedoService::InteractiveEdit m_ActiveEdit;
};

} // namespace GameEngine::LlmNpcs
