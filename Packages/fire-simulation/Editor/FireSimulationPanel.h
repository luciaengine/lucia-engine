#pragma once

#include "../Native/FireSpreadGrid.h"
#include "../Native/VolumetricFireParams.h"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "UI/AssetBoundDockPanel.h"
#include "UI/UIManagerRef.h"
#include "UndoRedo/History/EditChangeKind.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace GameEngine
{
class Button;
class Dropdown;
class FloatField;
class Label;
class ScrollView;
class Slider;
class UIElement;
} // namespace GameEngine

namespace GameEngine::FireSimulationEditor
{

class FireSimulationPanel final : public Editor::AssetBoundDockPanel, public Editor::IPanelUndoRedo
{
public:
    static constexpr const char* kPanelId = "FireSimulation";
    static constexpr const char* kAssetAlias = "fire-simulation";
    static constexpr const char* kLayoutAssetPath = "UI/FireSimulationPanel.uxml";
    static constexpr const char* kStyleAssetPath = "UI/FireSimulationPanel.css";

    FireSimulationPanel();
    ~FireSimulationPanel() override;

    void SetUndoRedoService(Editor::UndoRedoService* undo) override;
    void UpdateSimulation(float deltaSeconds);
    void ResetToPreset(int presetIndex, bool recordUndo = true);
    void StepOnce();

protected:
    void OnLayoutBound() override;
    void OnLayoutReconciled() override;

private:
    struct EditableState
    {
        FireSimulation::FireSpreadConfig SpreadConfig{};
        FireSimulation::VolumetricFireParams VolumetricParams{};
        int PresetIndex = 0;
    };

    struct SliderBinding
    {
        WeakRef<Slider> ControlSlider;
        WeakRef<FloatField> ControlField;
        std::function<float(const EditableState&)> Getter;
    };

    struct EditTarget
    {
        std::weak_ptr<FireSimulationPanel*> Owner;
        std::weak_ptr<EditableState> State;

        static bool Capture(const EditTarget& target, std::vector<std::uint8_t>& outBytes);
        static bool Restore(const EditTarget& target, const std::vector<std::uint8_t>& bytes);
        static void Notify(const EditTarget& target, Editor::EditChangeKind kind);
    };

    void BindControls();
    void BuildInspectorSections();
    void AddFloatParameterRow(UIElement* parent,
                              const std::string& label,
                              float minValue,
                              float maxValue,
                              float defaultValue,
                              const char* tooltip,
                              const char* unit,
                              std::function<float(const EditableState&)> getter,
                              std::function<void(EditableState&, float)> setter);
    void SyncControlsFromState();
    void RefreshReadouts();
    void ApplyStateToSimulation(bool resetGrid);
    void SetStatus(const std::string& message);

    std::shared_ptr<FireSimulationPanel*> m_SelfToken;
    std::shared_ptr<EditableState> m_State;
    FireSimulation::FireSpreadGrid m_Grid;
    Editor::UndoRedoService* m_Undo = nullptr;
    bool m_Running = true;
    float m_ElapsedTime = 0.0f;
    std::vector<SliderBinding> m_SliderBindings;

    WeakRef<Button> m_PlayToggleButton;
    WeakRef<Button> m_StepButton;
    WeakRef<Button> m_IgniteButton;
    WeakRef<Button> m_WaterButton;
    WeakRef<Button> m_ResetButton;
    WeakRef<Dropdown> m_PresetDropdown;
    WeakRef<Label> m_StatBurning;
    WeakRef<Label> m_StatBurned;
    WeakRef<Label> m_StatFuel;
    WeakRef<Label> m_StatSmoke;
    WeakRef<Label> m_StatEmbers;
    WeakRef<Label> m_StatTick;
    WeakRef<Label> m_VolumetricReadout;
    WeakRef<Label> m_StatusLabel;
    WeakRef<ScrollView> m_ScrollView;
    WeakRef<UIElement> m_InspectorHost;
};

} // namespace GameEngine::FireSimulationEditor
