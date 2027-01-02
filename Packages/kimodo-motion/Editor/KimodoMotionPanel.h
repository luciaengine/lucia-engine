#pragma once

#include "KimodoConstraintSolver.h"
#include "KimodoSkeletonMap.h"

#include "Editor/Registries/EditorPanelRegistry.h"
#include "UI/AssetBoundDockPanel.h"
#include "UndoRedo/UndoRedoService.h"

#include <memory>
#include <string>

namespace GameEngine::KimodoMotion
{

struct KimodoPanelState
{
    KimodoSkeletonKind SkeletonKind = KimodoSkeletonKind::Soma;
    bool Core30Only = true;
    bool FootLockEnabled = true;
    bool UseHandTarget = false;
    bool Playing = true;
    float DurationSeconds = 4.0f;
    float TargetSpeedMps = 1.35f;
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
    void ApplyStateEdit(const char* label, const KimodoPanelState& next);
    void RegenerateClip();
    void RefreshControlsFromState();
    void RefreshDiagnostics();
    void ExportBvh();
    void SetStatus(const std::string& message);

    std::shared_ptr<KimodoPanelState> m_State;
    std::shared_ptr<bool> m_Alive;
    KimodoMotionClip m_CurrentClip;
    Editor::UndoRedoService* m_Undo = nullptr;
};

} // namespace GameEngine::KimodoMotion
