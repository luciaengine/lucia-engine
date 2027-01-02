#pragma once

#include "Audio2FaceComponent.h"
#include "Audio2FaceFormantSolver.h"

#include "ECS/ECS.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "Types/FlatMap.h"
#include "UI/AssetBoundDockPanel.h"
#include "UndoRedo/UndoRedoService.h"

#include <memory>
#include <string>

namespace GameEngine
{
class Label;
namespace ECS
{
class World;
}
}

namespace GameEngine::Audio2Face
{

using Audio2FacePanelState = Components::Audio2Face;

class Audio2FacePanel final : public Editor::AssetBoundDockPanel, public Editor::IPanelUndoRedo
{
  public:
    static constexpr const char* kPanelId = "Audio2FacePanel";
    static constexpr const char* kAssetSourceAlias = "audio2face";
    static constexpr const char* kLayoutAssetPath = "UI/Audio2FacePanel.uxml";
    static constexpr const char* kStyleAssetPath = "UI/Audio2FacePanel.css";
    static constexpr const char* kChromeStyleAssetPath = "UI/Audio2FaceChrome.css";
    static constexpr const char* kTabIconClass = "audio2face-tab-icon";

    Audio2FacePanel();
    ~Audio2FacePanel() override;

    void SetUndoRedoService(Editor::UndoRedoService* undo) override { m_Undo = undo; }

  private:
    struct StateSnapshotTarget;
    struct SpawnFaceCommand;

    void OnLayoutBound() override;
    void OnLayoutReconciled() override;
    void RebuildControls();
    void ApplyStateEdit(const char* label, const Audio2FacePanelState& next, bool commit);
    void SyncToTargetEntity();
    ECS::EntityHandle ResolveTargetEntity(ECS::World* world) const;
    void EvaluatePreviewFrame();
    void ExportCurveToProject(bool asCsv);
    void SetStatus(const std::string& message);

    std::shared_ptr<Audio2FacePanelState> m_State;
    std::shared_ptr<bool> m_Alive;
    FlatMap<std::string, bool> m_SectionExpanded;
    ECS::EntityHandle m_SpawnedRoot{};
    FormantAudio2FaceProvider m_PreviewSolver;
    Editor::UndoRedoService* m_Undo = nullptr;
    Editor::UndoRedoService::InteractiveEdit m_ActiveEdit;

    Label* m_OutMouthJaw = nullptr;
    Label* m_OutEyesBlink = nullptr;
    Label* m_OutBrows = nullptr;
    Label* m_OutCheeksTongue = nullptr;
    Label* m_OutEnergy = nullptr;
    Label* m_OutExportStatus = nullptr;
};

} // namespace GameEngine::Audio2Face
