#pragma once

#include "CrayonCharacterComponent.h"
#include "ECS/ECS.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "UI/AssetBoundDockPanel.h"
#include "UndoRedo/UndoRedoService.h"

#include <functional>
#include <memory>
#include <string>

namespace GameEngine::CrayonHumans
{

class CrayonHumansPanel final : public Editor::AssetBoundDockPanel, public Editor::IPanelUndoRedo
{
  public:
    static constexpr const char* kPanelId = "CrayonHumansPanel";
    static constexpr const char* kAssetSourceAlias = "crayon-humans";
    static constexpr const char* kLayoutAssetPath = "UI/CrayonHumansPanel.uxml";
    static constexpr const char* kStyleAssetPath = "UI/CrayonHumansPanel.css";
    static constexpr const char* kChromeStyleAssetPath = "UI/CrayonHumansChrome.css";
    static constexpr const char* kTabIconClass = "crayon-humans-tab-icon";

    CrayonHumansPanel();
    ~CrayonHumansPanel() override;

    void SetUndoRedoService(Editor::UndoRedoService* undo) override { m_Undo = undo; }

  private:
    struct SpawnCommand;
    struct ClearCommand;

    void OnLayoutBound() override;
    void OnLayoutReconciled() override;
    void SpawnCharacter();
    void ClearCharacter();
    void ToggleRestPose();
    void ExportAttribution();
    void RefreshAttributionPreview();
    void SetStatus(const std::string& message);
    void RebuildControls();
    ECS::EntityHandle ResolveTargetEntity(ECS::World* world);
    void ApplyParamEdit(const std::string& label,
                        const std::function<void(Components::CrayonCharacter&)>& mutate,
                        bool commit);

    std::shared_ptr<bool> m_Alive;
    Components::CrayonCharacter m_Draft{};
    ECS::EntityHandle m_SpawnedRoot{};
    Editor::UndoRedoService* m_Undo = nullptr;
    Editor::UndoRedoService::InteractiveEdit m_ActiveEdit;
};

} // namespace GameEngine::CrayonHumans
