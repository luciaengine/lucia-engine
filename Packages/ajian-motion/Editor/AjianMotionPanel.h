#pragma once

#include "AjianMotionComponent.h"

#include "ECS/ECS.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "UI/AssetBoundDockPanel.h"
#include "UndoRedo/UndoRedoService.h"

#include <functional>
#include <map>
#include <memory>
#include <string>

namespace GameEngine
{
class Label;
class UIElement;
namespace EditorUI
{
class CollapsibleInfoCard;
}
} // namespace GameEngine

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
    struct PanelEditTarget;
    struct SpawnCommand;
    struct ClearCommand;

    void OnLayoutBound() override;
    void OnLayoutReconciled() override;
    void SpawnDemoRig();
    void ClearDemoRig();
    void RestartPlayback();
    void StepFrame(int deltaFrames);
    void TogglePlayPause();
    void ToggleLooping();
    void SelectSkillPreset(std::int32_t skillIndex);
    void SetFreeformGaitMode();
    void LoadMotionFromPath(const std::string& rawPath);
    void SelectCatalogMotion(const std::string& motionId);
    void ClearLoadedMotion();
    void ExportClip(bool asJson);
    void CopyPromptSummary();
    void SetStatus(const std::string& message);
    void SyncDraftFromEntity();
    void RefreshTransportChrome();
    void PopulateMotionList();
    void PopulateCatalogList();
    void RebuildControls();
    void ScheduleRebuild();
    ECS::EntityHandle ResolveTargetEntity(ECS::World* world);
    void ApplyParamEdit(const std::string& label,
                        const std::function<void(Components::AjianMotion&)>& mutate,
                        bool commit);

    std::shared_ptr<bool> m_Alive;
    Components::AjianMotion m_Draft{};
    ECS::EntityHandle m_SpawnedRoot{};
    Editor::UndoRedoService* m_Undo = nullptr;
    Editor::UndoRedoService::InteractiveEdit m_ActiveEdit;

    std::string m_SearchQuery;
    std::string m_CategoryFilter = "all";
    std::string m_CatalogSearchQuery;
    std::string m_CatalogCategoryFilter = "all";
    std::string m_OpenPathDraft;
    std::map<std::string, bool, std::less<>> m_SectionExpanded;

    UIElement* m_MotionListHost = nullptr;
    UIElement* m_CatalogListHost = nullptr;
    Label* m_CatalogCountReadout = nullptr;
    EditorUI::CollapsibleInfoCard* m_MotionNoteCard = nullptr;
    Label* m_ElapsedReadout = nullptr;
    Label* m_MappedBonesReadout = nullptr;
    Label* m_SolverReadout = nullptr;
    Label* m_PromptReadout = nullptr;
    Label* m_ExportStatusReadout = nullptr;
};

} // namespace GameEngine::AjianMotion
