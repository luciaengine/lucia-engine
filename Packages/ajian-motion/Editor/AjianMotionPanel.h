#pragma once

#include "AjianMotionComponent.h"

#include "ECS/ECS.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "UI/AssetBoundDockPanel.h"
#include "UndoRedo/UndoRedoService.h"

#include <functional>
#include <memory>
#include <string>

namespace GameEngine::AjianMotion
{

class AjianMotionPanel final : public Editor::AssetBoundDockPanel, public Editor::IPanelUndoRedo
{
  public:
    static constexpr const char* kPanelId = "AjianMotionPanel";
    static constexpr const char* kAssetSourceAlias = "ajian-motion";
    static constexpr const char* kLayoutAssetPath = "UI/AjianMotionPanel.uxml";
    static constexpr const char* kStyleAssetPath = "UI/AjianMotionPanel.css";
    static constexpr const char* kChromeStyleAssetPath = "UI/AjianMotionChrome.css";
    static constexpr const char* kTabIconClass = "ajian-motion-tab-icon";

    AjianMotionPanel();
    ~AjianMotionPanel() override;

    void SetUndoRedoService(Editor::UndoRedoService* undo) override { m_Undo = undo; }

  private:
    struct SpawnCommand;
    struct ClearCommand;

    void OnLayoutBound() override;
    void OnLayoutReconciled() override;
    void SpawnDemoRig();
    void ClearDemoRig();
    void TogglePlayPause();
    void ExportClip(bool asJson);
    void SetStatus(const std::string& message);
    void RebuildControls();
    ECS::EntityHandle ResolveTargetEntity(ECS::World* world);
    void ApplyParamEdit(const std::string& label,
                        const std::function<void(Components::AjianMotion&)>& mutate,
                        bool commit);

    std::shared_ptr<bool> m_Alive;
    Components::AjianMotion m_Draft{};
    ECS::EntityHandle m_SpawnedRoot{};
    Editor::UndoRedoService* m_Undo = nullptr;
    Editor::UndoRedoService::InteractiveEdit m_ActiveEdit;
};

} // namespace GameEngine::AjianMotion
