#pragma once

#include "CrayonCharacterComponent.h"
#include "CrayonCharacterPreset.h"
#include "ECS/ECS.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "UI/AssetBoundDockPanel.h"
#include "UndoRedo/UndoRedoService.h"

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>

namespace GameEngine
{
class Foldout;
class UIElement;
}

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

    enum class Tab : std::uint8_t
    {
        Body = 0,
        Face = 1,
        Skin = 2,
        Hair = 3,
        Clothes = 4,
        Animate = 5,
        Export = 6,
    };

    CrayonHumansPanel();
    ~CrayonHumansPanel() override;

    void SetUndoRedoService(Editor::UndoRedoService* undo) override { m_Undo = undo; }

  private:
    struct SpawnCommand;
    struct ClearCommand;

    void OnLayoutBound() override;
    void OnLayoutReconciled() override;

    void SelectTab(Tab tab);
    void UpdateTabButtonStates();
    void UpdateFramingButtonStates();

    void SpawnCharacter();
    void ClearCharacter();
    void ApplyCameraFocus(CrayonCameraFocus focus);
    void ToggleLookDisplayMode();
    void ToggleSkeletonOverlay();
    void ExportAttributionSidecar();
    void ExportSelectedAsset();
    void SetStatus(const std::string& message);

    void SyncDraftFromWorld();
    void RebuildControls();
    void ScheduleRebuildControls();
    Foldout* AddSectionFoldout(UIElement* parent,
                               std::string_view key,
                               std::string_view title,
                               bool expandedByDefault);
    void AddFloatSlider(UIElement* parent,
                        const char* label,
                        float initial,
                        float minVal,
                        float maxVal,
                        float defaultVal,
                        const char* unit,
                        const char* tooltip,
                        std::function<void(Components::CrayonCharacter&, float)> setter);

    void BuildSearchResultsSection(UIElement* host);
    void BuildBodyTab(UIElement* host);
    void BuildFaceTab(UIElement* host);
    void BuildSkinTab(UIElement* host);
    void BuildHairTab(UIElement* host);
    void BuildClothesTab(UIElement* host);
    void BuildAnimateTab(UIElement* host);
    void BuildExportTab(UIElement* host);

    ECS::EntityHandle ResolveTargetEntity(ECS::World* world);
    void ApplyParamEdit(const std::string& label,
                        const std::function<void(Components::CrayonCharacter&)>& mutate,
                        bool commit);

    std::shared_ptr<bool> m_Alive;
    Components::CrayonCharacter m_Draft{};
    CrayonAttributionInfo m_Attribution{};
    Tab m_ActiveTab = Tab::Body;
    std::string m_SearchQuery;
    int m_MotionCategoryFilter = -1;
    std::map<std::string, bool, std::less<>> m_SectionExpanded;

    ECS::EntityHandle m_SpawnedRoot{};
    Editor::UndoRedoService* m_Undo = nullptr;
    Editor::UndoRedoService::InteractiveEdit m_ActiveEdit;
};

} // namespace GameEngine::CrayonHumans
