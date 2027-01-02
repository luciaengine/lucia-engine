#pragma once

#include "KimodoConstraintSolver.h"
#include "KimodoSkeletonMap.h"

#include "ECS/ECS.h"
#include "Editor/Registries/EditorPanelRegistry.h"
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

namespace GameEngine::KimodoMotion
{

struct KimodoPanelState
{
    KimodoSkeletonKind SkeletonKind = KimodoSkeletonKind::Soma;
    bool Enabled = true;
    bool Core30Only = true;
    bool FootLockEnabled = true;
    bool UseHandTarget = false;
    bool Playing = true;
    bool Looping = true;
    bool ApplyRootMotion = true;
    bool DriveChildTransforms = true;
    float DurationSeconds = 4.0f;
    float TargetSpeedMps = 1.35f;
    float PlaybackSpeed = 1.0f;
    float WaypointEndX = 0.0f;
    float WaypointEndZ = 2.4f;
    float HandTargetX = 0.35f;
    float HandTargetY = 1.28f;
    float HandTargetZ = 0.42f;
    float ScrubTime = 0.0f;
    char Prompt[128] = "walk forward smoothly";
    char EndpointUrl[128] = "";
};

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
    void ApplyStateEdit(const char* label, const KimodoPanelState& next, bool commit);
    void SyncToTargetEntity();
    ECS::EntityHandle ResolveTargetEntity(ECS::World* world) const;
    void RegenerateClip();
    void RefreshDiagnostics();
    void ExportBvh();
    void SetStatus(const std::string& message);

    std::shared_ptr<KimodoPanelState> m_State;
    std::shared_ptr<bool> m_Alive;
    ECS::EntityHandle m_SpawnedRoot{};
    KimodoMotionClip m_CurrentClip;
    Editor::UndoRedoService* m_Undo = nullptr;
    Editor::UndoRedoService::InteractiveEdit m_ActiveEdit;

    Label* m_IntentReadout = nullptr;
    Label* m_FramesReadout = nullptr;
    Label* m_RootReadout = nullptr;
    Label* m_ContactReadout = nullptr;
};

} // namespace GameEngine::KimodoMotion
