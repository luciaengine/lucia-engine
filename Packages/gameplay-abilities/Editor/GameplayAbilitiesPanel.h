#pragma once

#include "AbilityGraph.h"
#include "GameplayAbilities.h"

#include "Editor/Registries/EditorPanelRegistry.h"
#include "UI/AssetBoundDockPanel.h"
#include "UndoRedo/UndoRedoService.h"

#include <memory>
#include <string>

namespace GameEngine
{
class UIElement;
}

namespace GameEngine::GameplayAbilities
{

class GameplayAbilitiesPanel final : public Editor::AssetBoundDockPanel, public Editor::IPanelUndoRedo
{
public:
    static constexpr const char* kPanelId = "GameplayAbilities";
    static constexpr const char* kAssetSourceAlias = "gameplay-abilities";
    static constexpr const char* kLayoutAssetPath = "UI/GameplayAbilitiesPanel.uxml";
    static constexpr const char* kStyleAssetPath = "UI/GameplayAbilitiesPanel.css";
    static constexpr const char* kChromeStyleAssetPath = "UI/GameplayAbilitiesChrome.css";
    static constexpr const char* kTabIconClass = "gameplay-abilities-tab-icon";

    GameplayAbilitiesPanel();
    ~GameplayAbilitiesPanel() override;

    void SetUndoRedoService(Editor::UndoRedoService* undo) override { m_Undo = undo; }

    CharacterPreset GetActivePreset() const { return *m_Preset; }
    const AbilitySystemComponent& GetAbilitySystem() const { return m_AbilitySystem; }
    const CompiledAbilityGraph& GetCompiledSampleGraph() const { return m_CompiledGraph; }

private:
    struct PresetSnapshotState;

    void OnLayoutBound() override;
    void OnLayoutReconciled() override;
    void RebuildControls();
    void RefreshHeader();
    void ScheduleRebuild();
    void ApplyPresetWithUndo(CharacterPreset nextPreset, const std::string& label);
    void BuildPresetAndActionsSection(UIElement& fields);
    void BuildAttributesSection(UIElement& fields);
    void BuildEffectsAndTagsSection(UIElement& fields);
    void BuildGraphStatusSection(UIElement& fields);
    void BuildEventLogSection(UIElement& fields);

    std::shared_ptr<CharacterPreset> m_Preset;
    std::shared_ptr<bool> m_Alive;
    AbilitySystemComponent m_AbilitySystem;
    AbilityGraphAsset m_SampleGraph;
    CompiledAbilityGraph m_CompiledGraph;
    AbilityGraphVm m_GraphVm;
    std::string m_LastFeedback = "Ready. Trigger an ability or step simulation time.";
    Editor::UndoRedoService* m_Undo = nullptr;
};

} // namespace GameEngine::GameplayAbilities
