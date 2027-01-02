#pragma once

#include "ECS/ECS.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "NekoAnimatorComponent.h"
#include "UI/AssetBoundDockPanel.h"
#include "UndoRedo/UndoRedoService.h"

#include <functional>
#include <memory>
#include <string>

namespace GameEngine::NekoAnimator
{

class NekoAnimatorPanel final : public Editor::AssetBoundDockPanel, public Editor::IPanelUndoRedo
{
  public:
    static constexpr const char* kPanelId = "NekoAnimatorPanel";
    static constexpr const char* kAssetSourceAlias = "neko-animator";
    static constexpr const char* kLayoutAssetPath = "UI/NekoAnimatorPanel.uxml";
    static constexpr const char* kStyleAssetPath = "UI/NekoAnimatorPanel.css";
    static constexpr const char* kChromeStyleAssetPath = "UI/NekoAnimatorChrome.css";
    static constexpr const char* kTabIconClass = "neko-animator-tab-icon";

    enum class CameraPreset : std::uint8_t
    {
        Front = 0,
        Side = 1,
        Back = 2,
        Top = 3,
        Fit = 4,
    };

    NekoAnimatorPanel();
    ~NekoAnimatorPanel() override;

    void SetUndoRedoService(Editor::UndoRedoService* undo) override { m_Undo = undo; }

  private:
    struct SpawnCommand;
    struct ClearCommand;

    void OnLayoutBound() override;
    void OnLayoutReconciled() override;
    void SpawnDemoRig();
    void ClearDemoRig();
    void TogglePlayPause();
    void StepFrames(int delta);
    void JumpFirstFrame();
    void JumpLastFrame();
    void JumpPrevKey();
    void JumpNextKey();
    void AddKeyframe();
    void DeleteKeyframe();
    void FocusCameraPreset(CameraPreset preset);
    void ToggleDisplayFlag(std::uint8_t flag, const char* label);
    void RefreshDisplayButtons();
    void SetStatus(const std::string& message);
    void RebuildControls();
    ECS::EntityHandle ResolveTargetEntity(ECS::World* world);
    Components::NekoAnimator ReadEffectiveComponent();
    void ApplyParamEdit(const std::string& label,
                        const std::function<void(Components::NekoAnimator&)>& mutate,
                        bool commit);

    std::shared_ptr<bool> m_Alive;
    Components::NekoAnimator m_Draft{};
    ECS::EntityHandle m_SpawnedRoot{};
    Editor::UndoRedoService* m_Undo = nullptr;
    Editor::UndoRedoService::InteractiveEdit m_ActiveEdit;
    UIElement* m_TimelineHost = nullptr;
    std::uint64_t m_TimelineRefreshToken = 0u;
};

void FocusNekoRigInSceneView(const ECS::World& world,
                             ECS::EntityHandle entity,
                             NekoAnimatorPanel::CameraPreset preset);

} // namespace GameEngine::NekoAnimator
