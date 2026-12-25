#pragma once

#include "BotanicalGrowth.h"

#include "Editor/Registries/EditorPanelRegistry.h"
#include "UI/AssetBoundDockPanel.h"
#include "UndoRedo/UndoRedoService.h"

#include <memory>
#include <string>

namespace GameEngine
{
class UIElement;
}

namespace GameEngine::BotanicalGrowth
{

class BotanicalGrowthPanel final : public Editor::AssetBoundDockPanel, public Editor::IPanelUndoRedo
{
public:
    static constexpr const char* kPanelId = "BotanicalGrowth";
    static constexpr const char* kAssetSourceAlias = "botanical-growth";
    static constexpr const char* kLayoutAssetPath = "UI/BotanicalGrowthPanel.uxml";
    static constexpr const char* kStyleAssetPath = "UI/BotanicalGrowthPanel.css";
    static constexpr const char* kChromeStyleAssetPath = "UI/BotanicalGrowthChrome.css";
    static constexpr const char* kTabIconClass = "botanical-growth-tab-icon";

    BotanicalGrowthPanel();
    ~BotanicalGrowthPanel() override;

    void SetUndoRedoService(Editor::UndoRedoService* undo) override { m_Undo = undo; }

    const BotanicalSettings& GetSettings() const { return *m_Settings; }
    const BotanicalMetrics& GetLastMetrics() const { return m_LastMetrics; }

private:
    struct SettingsSnapshotState;

    void OnLayoutBound() override;
    void OnLayoutReconciled() override;
    void RebuildControls();
    void RefreshMetrics();
    void BeginEdit(const std::string& label);
    void CommitEdit();
    void ApplyImmediateEdit(const std::string& label, const BotanicalSettings& nextSettings);
    void AddFloatSlider(UIElement& body,
                        const std::string& label,
                        float current,
                        float low,
                        float high,
                        float* memberPtr,
                        const char* tooltip);
    void BuildStageSection(UIElement& fields);
    void BuildGrowthAnimationSection(UIElement& fields);
    void BuildMorphRigSection(UIElement& fields);
    void BuildTrellisSection(UIElement& fields);
    void BuildBranchCollarSection(UIElement& fields);
    void BuildBarkSculptSection(UIElement& fields);
    void BuildDifferentialGrowthSection(UIElement& fields);

    std::shared_ptr<BotanicalSettings> m_Settings;
    std::shared_ptr<bool> m_Alive;
    BotanicalMetrics m_LastMetrics;
    Editor::UndoRedoService* m_Undo = nullptr;
    Editor::UndoRedoService::InteractiveEdit m_ActiveEdit;
};

} // namespace GameEngine::BotanicalGrowth
