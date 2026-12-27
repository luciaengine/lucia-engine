#pragma once

#include "CutsceneSequencer.h"
#include "DialogueSceneBuilder.h"
#include "DialogueVm.h"
#include "SalientSelector.h"

#include "ECS/ECS.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "UI/AssetBoundDockPanel.h"
#include "UndoRedo/UndoRedoService.h"

#include <cstdint>
#include <memory>
#include <string>

namespace GameEngine
{
class UIElement;
}

namespace GameEngine::DialogueAndCutscenes
{

class DialogueCutscenesPanel final : public Editor::AssetBoundDockPanel, public Editor::IPanelUndoRedo
{
public:
    static constexpr const char* kPanelId = "DialogueCutscenes";
    static constexpr const char* kAssetSourceAlias = "dialogue-and-cutscenes";
    static constexpr const char* kLayoutAssetPath = "UI/DialogueCutscenesPanel.uxml";
    static constexpr const char* kStyleAssetPath = "UI/DialogueCutscenesPanel.css";
    static constexpr const char* kChromeStyleAssetPath = "UI/DialogueCutscenesChrome.css";
    static constexpr const char* kTabIconClass = "dialogue-cutscenes-tab-icon";

    struct DemoControlState
    {
        bool HasPasskey = false;
        std::int32_t Trust = 1;
        bool AlarmActive = false;
        bool SeededTieBreak = false;

        bool operator==(const DemoControlState& other) const = default;
    };

    DialogueCutscenesPanel();
    ~DialogueCutscenesPanel() override;

    void SetUndoRedoService(Editor::UndoRedoService* undo) override { m_Undo = undo; }

    const DialogueVm& GetDialogueVm() const { return m_Vm; }
    const CutsceneSequencer& GetSequencer() const { return m_Sequencer; }
    const SalientSelector& GetSelector() const { return m_Selector; }
    const DialogueStageOverrides& GetStageOverrides() const { return m_StageOverrides; }

private:
    struct ControlSnapshotState;
    struct SpawnDialogueStageCommand;
    struct ClearDialogueStageCommand;

    void OnLayoutBound() override;
    void OnLayoutReconciled() override;
    void LoadDemoContent();
    void ResetAllDemos();
    void ResetCueDemo();
    void SaveDialogueAssets();
    void SpawnStageInScene();
    void ClearStage();
    void SetSceneStatus(const std::string& message);
    void SyncControlStateToVm();
    void SyncControlStateFromVm();
    void ApplyControlEdit(const std::string& label, const DemoControlState& nextState);
    void RefreshSummaryLabels();
    void ScheduleRebuild();
    void RebuildControls();

    void BuildStageSection(UIElement& fields);
    void BuildDialogueSection(UIElement& fields);
    void BuildVariablesSection(UIElement& fields);
    void BuildSequencerSection(UIElement& fields);
    void BuildSalientSection(UIElement& fields);

    std::shared_ptr<DemoControlState> m_ControlState;
    DialogueStageOverrides m_StageOverrides;
    std::shared_ptr<bool> m_Alive;
    DialogueVm m_Vm;
    CutsceneSequencer m_Sequencer;
    SalientSelector m_Selector;
    SelectionResult m_LastSalientResult;
    ECS::EntityHandle m_StageRoot{};
    ECS::EntityHandle m_StageCamera{};
    ECS::EntityHandle m_StageLight{};
    DialogueStageOverrides m_LastSpawnedOverrides{};
    bool m_HasStageSnapshot = false;
    std::string m_LastCueNotice = "Ready. Step time or post message \"cue_go\" to advance cues.";
    Editor::UndoRedoService* m_Undo = nullptr;
};

} // namespace GameEngine::DialogueAndCutscenes
