#pragma once

#include "KimodoConstraintSolver.h"
#include "KimodoMotionComponent.h"
#include "KimodoMotionSections.h"
#include "KimodoSkeletonMap.h"

#include "ECS/ECS.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "UI/AssetBoundDockPanel.h"
#include "UndoRedo/UndoRedoService.h"

#include <memory>
#include <string>

namespace GameEngine
{
namespace ECS
{
class World;
}
}

namespace GameEngine::KimodoMotion
{

class KimodoMotionPanel final : public Editor::AssetBoundDockPanel, public Editor::IPanelUndoRedo
{
  public:
    static constexpr const char* kPanelId = "KimodoMotionPanel";
    static constexpr const char* kAssetSourceAlias = "kimodo-motion";
    static constexpr const char* kLayoutAssetPath = "UI/KimodoMotionPanel.uxml";
    static constexpr const char* kStyleAssetPath = "UI/KimodoMotionPanel.css";
    static constexpr const char* kChromeStyleAssetPath = "UI/KimodoMotionChrome.css";
    static constexpr const char* kTabIconClass = "kimodo-motion-tab-icon";

    KimodoMotionPanel();
    ~KimodoMotionPanel() override;

    void SetUndoRedoService(Editor::UndoRedoService* undo) override { m_Undo = undo; }

  private:
    struct StateSnapshotTarget;
    struct SpawnDemoCommand;

    void OnLayoutBound() override;
    void OnLayoutReconciled() override;
    void RebuildControls();
    void ApplyStateEdit(const std::string& label, const Components::KimodoMotion& next, bool commit);
    void PullFromTargetEntity();
    void SyncToTargetEntity(bool forceRegenerate = false);
    ECS::EntityHandle ResolveTargetEntity(ECS::World* world) const;
    void RegenerateClip();
    void RefreshDiagnostics();
    void StepTimelineFrame(int deltaFrames);
    void HandleMotionIo(bool isLoad);
    void HandleConstraintsIo(bool isLoad);
    void ExportBvh();
    void SetStatus(const std::string& message);

    std::shared_ptr<Components::KimodoMotion> m_State;
    std::shared_ptr<bool> m_Alive;
    ECS::EntityHandle m_SpawnedRoot{};
    KimodoMotionClip m_CurrentClip;
    std::string m_LastStatus = "Ready";
    Editor::UndoRedoService* m_Undo = nullptr;
    Editor::UndoRedoService::InteractiveEdit m_ActiveEdit;
    KimodoMotionDiagnosticsRefs m_Diagnostics{};
};

} // namespace GameEngine::KimodoMotion
