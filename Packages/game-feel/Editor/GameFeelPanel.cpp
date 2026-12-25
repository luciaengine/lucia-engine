#include "GameFeelPanel.h"

#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "Types/FormatNumber.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/ScrollView.h"
#include "UI/InspectorSection.h"
#include "UndoRedo/History/EditChangeKind.h"

#include <cstring>
#include <memory>
#include <string>
#include <type_traits>
#include <vector>

namespace GameEngine::GameFeel
{
namespace
{

static_assert(std::is_trivially_copyable_v<GameFeelSettings>,
              "GameFeelSettings snapshots rely on trivial byte-copying for undo/redo.");

void MountScrollContent(ScrollView* scroll, UIElement* content)
{
    if (!scroll)
        return;
    scroll->AddClass("inspector-scrollview");
    if (auto* hbar = scroll->GetHorizontalScrollbar())
        hbar->AddClass("inspector-scroll-horizontal-bar");
    if (content && content->GetParent() == scroll)
    {
        if (auto owned = scroll->TakeChild(content))
            scroll->AddContent(std::move(owned));
    }
}

UIElement& AddSection(UIElement& parent, const std::string& title)
{
    auto section = std::make_unique<InspectorSection>(title);
    section->SetShowEnabledToggle(false);
    section->HideOptions();
    UIElement* body = section->GetContentRoot();
    parent.AddChild(std::move(section));
    return *body;
}

void AddHintLine(UIElement& parent, const std::string& text)
{
    auto label = std::make_unique<Label>();
    label->AddClass("game-feel-note");
    label->SetText(text);
    parent.AddChild(std::move(label));
}

} // namespace

struct GameFeelPanel::SettingsSnapshotState
{
    std::weak_ptr<GameFeelSettings> Target;
    std::weak_ptr<bool> Alive;
    GameFeelPanel* Panel = nullptr;

    static bool Capture(const SettingsSnapshotState& state,
                        Editor::UndoRedoService::SnapshotTarget::Snapshot& outBytes)
    {
        const auto settings = state.Target.lock();
        if (!settings)
            return false;
        outBytes.resize(sizeof(GameFeelSettings));
        std::memcpy(outBytes.data(), settings.get(), sizeof(GameFeelSettings));
        return true;
    }

    static bool Apply(const SettingsSnapshotState& state,
                      const Editor::UndoRedoService::SnapshotTarget::Snapshot& bytes)
    {
        const auto settings = state.Target.lock();
        if (!settings || bytes.size() != sizeof(GameFeelSettings))
            return false;
        std::memcpy(settings.get(), bytes.data(), sizeof(GameFeelSettings));
        settings->Sanitize();
        return true;
    }

    static void Notify(const SettingsSnapshotState& state, Editor::EditChangeKind kind)
    {
        if (!state.Alive.lock() || !state.Panel)
            return;
        state.Panel->ApplySettingsToController();
        state.Panel->RefreshMetrics();
        if (kind == Editor::EditChangeKind::UndoRedo)
        {
            state.Panel->PostSafeAction([alive = state.Alive, panel = state.Panel] {
                if (alive.lock())
                    panel->RebuildControls();
            });
        }
    }
};

GameFeelPanel::GameFeelPanel()
    : AssetBoundDockPanel("Game Feel", kAssetSourceAlias, kLayoutAssetPath, kStyleAssetPath),
      m_Settings(std::make_shared<GameFeelSettings>(MakePresetSettings(GameFeelPreset::CrispAction))),
      m_Alive(std::make_shared<bool>(true)),
      m_Controller(*m_Settings),
      m_LastOutput(m_Controller.Evaluate())
{
}

GameFeelPanel::~GameFeelPanel()
{
    if (m_ActiveEdit)
        m_ActiveEdit.Commit();
    if (m_Alive)
        *m_Alive = false;
}

void GameFeelPanel::OnLayoutBound()
{
    MountScrollContent(FindById<ScrollView>("GameFeelScroll"_sid).Get(),
                       FindById<UIElement>("GameFeelFields"_sid).Get());
    BindTriggerButtons();
    RebuildControls();
}

void GameFeelPanel::OnLayoutReconciled()
{
    OnLayoutBound();
}

void GameFeelPanel::BindTriggerButtons()
{
    if (auto* resetButton = FindById<Button>("GameFeelResetButton"_sid).Get())
    {
        resetButton->SetOnClick([this](UIEvent&) {
            const GameFeelSettings defaults = MakePresetSettings(GameFeelPreset::CrispAction);
            ApplyImmediateEdit("Reset Game Feel Defaults", defaults);
            m_Controller.Reset();
            m_Controller.ApplySettings(*m_Settings);
            RefreshMetrics();
            PostSafeAction([alive = m_Alive, this] {
                if (alive && *alive)
                    RebuildControls();
            });
        });
    }

    if (auto* lightHitButton = FindById<Button>("GameFeelLightHitButton"_sid).Get())
    {
        lightHitButton->SetOnClick([this](UIEvent&) {
            m_Controller.TriggerLightHit();
            RefreshMetrics();
        });
    }

    if (auto* heavyCritButton = FindById<Button>("GameFeelHeavyCritButton"_sid).Get())
    {
        heavyCritButton->SetOnClick([this](UIEvent&) {
            m_Controller.TriggerHeavyCrit();
            RefreshMetrics();
        });
    }

    if (auto* jumpButton = FindById<Button>("GameFeelJumpButton"_sid).Get())
    {
        jumpButton->SetOnClick([this](UIEvent&) {
            m_Controller.TriggerJump();
            RefreshMetrics();
        });
    }

    if (auto* landButton = FindById<Button>("GameFeelLandButton"_sid).Get())
    {
        landButton->SetOnClick([this](UIEvent&) {
            m_Controller.TriggerLand(1.0f);
            RefreshMetrics();
        });
    }

    if (auto* stepButton = FindById<Button>("GameFeelStepButton"_sid).Get())
    {
        stepButton->SetOnClick([this](UIEvent&) {
            m_LastOutput = m_Controller.Tick(0.016f);
            RefreshMetrics();
        });
    }
}

void GameFeelPanel::ApplySettingsToController()
{
    m_Settings->Sanitize();
    m_Controller.ApplySettings(*m_Settings);
}

void GameFeelPanel::BeginEdit(const std::string& label)
{
    if (!m_Undo || m_ActiveEdit)
        return;
    SettingsSnapshotState state{m_Settings, m_Alive, this};
    Editor::UndoRedoService::SnapshotTarget target(
        state,
        &SettingsSnapshotState::Capture,
        &SettingsSnapshotState::Apply,
        &SettingsSnapshotState::Notify);
    m_ActiveEdit = m_Undo->BeginInteractiveEdit(label, std::move(target));
}

void GameFeelPanel::CommitEdit()
{
    if (m_ActiveEdit)
        m_ActiveEdit.Commit();
}

void GameFeelPanel::ApplyImmediateEdit(const std::string& label, const GameFeelSettings& nextSettings)
{
    if (*m_Settings == nextSettings)
        return;
    if (m_Undo)
    {
        SettingsSnapshotState state{m_Settings, m_Alive, this};
        Editor::UndoRedoService::SnapshotTarget target(
            state,
            &SettingsSnapshotState::Capture,
            &SettingsSnapshotState::Apply,
            &SettingsSnapshotState::Notify);
        auto edit = m_Undo->BeginInteractiveEdit(label, std::move(target));
        edit.Preview([this, &nextSettings] {
            *m_Settings = nextSettings;
            m_Settings->Sanitize();
        });
        edit.Commit();
    }
    else
    {
        *m_Settings = nextSettings;
        m_Settings->Sanitize();
    }
    ApplySettingsToController();
    RefreshMetrics();
}

void GameFeelPanel::RefreshMetrics()
{
    m_LastOutput = m_Controller.Evaluate();

    if (auto* timingLabel = FindById<Label>("GameFeelMetricTiming"_sid).Get())
    {
        const std::string status = m_LastOutput.HitstopActive ? "Active" : "Idle";
        const std::string text = "Effective Dt: " +
            FormatFixedPlaces(static_cast<double>(m_LastOutput.EffectiveDt * 1000.0f), 2) +
            " ms | Hitstop: " +
            FormatFixedPlaces(static_cast<double>(m_LastOutput.HitstopRemainingSeconds * 1000.0f), 1) +
            " ms (" + status + ")";
        timingLabel->SetText(text);
    }

    if (auto* scaleLabel = FindById<Label>("GameFeelMetricScale"_sid).Get())
    {
        const Mathematics::Vector3& s = m_LastOutput.VisualScale;
        const std::string text = "Scale: (" +
            FormatFixedPlaces(static_cast<double>(s.x), 2) + ", " +
            FormatFixedPlaces(static_cast<double>(s.y), 2) + ", " +
            FormatFixedPlaces(static_cast<double>(s.z), 2) + ") | Vol: " +
            FormatFixedPlaces(static_cast<double>(m_LastOutput.VisualVolume), 3);
        scaleLabel->SetText(text);
    }

    if (auto* flashShakeLabel = FindById<Label>("GameFeelMetricFlashShake"_sid).Get())
    {
        const Mathematics::Vector3& sh = m_LastOutput.ShakeOffset;
        const std::string text = "Flash: " +
            FormatFixedPlaces(static_cast<double>(m_LastOutput.FlashIntensity * 100.0f), 1) +
            "% | Shake: (" +
            FormatFixedPlaces(static_cast<double>(sh.x), 3) + ", " +
            FormatFixedPlaces(static_cast<double>(sh.y), 3) + ", " +
            FormatFixedPlaces(static_cast<double>(sh.z), 3) + ")";
        flashShakeLabel->SetText(text);
    }

    if (auto* coyoteLabel = FindById<Label>("GameFeelMetricCoyote"_sid).Get())
    {
        const std::string status = m_LastOutput.CanCoyoteJump ? "Ready" : "Expired";
        const std::string text = "Coyote Window: " +
            FormatFixedPlaces(static_cast<double>(m_LastOutput.CoyoteRemainingSeconds * 1000.0f), 1) +
            " ms (" + status + ")";
        coyoteLabel->SetText(text);
    }
}

void GameFeelPanel::RebuildControls()
{
    auto* fields = FindById<UIElement>("GameFeelFields"_sid).Get();
    if (!fields)
        return;

    InspectorDrag::FinalizeAndClearLabelDragState();
    fields->RemoveAllChildren();

    BuildPresetSection(*fields);
    BuildTimingSection(*fields);
    BuildSpringSection(*fields);
    BuildFeedbackSection(*fields);
    RefreshMetrics();
}

void GameFeelPanel::BuildPresetSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Preset Profile");
    AddHintLine(body, "Select a curated tuning baseline for combat impacts and movement responsiveness.");

    const std::vector<Dropdown::Option> presetOptions = {
        {"0", std::string(PresetLabel(GameFeelPreset::CrispAction))},
        {"1", std::string(PresetLabel(GameFeelPreset::HeavyBrawler))},
        {"2", std::string(PresetLabel(GameFeelPreset::SnappyPlatformer))},
    };
    Dropdown* presetDropdown = InspectorUI::AddDropdownRow(
        &body,
        "Preset",
        presetOptions,
        static_cast<int>(m_Settings->Preset),
        "Apply a preset tuning configuration to hitstop, grace windows, spring feel, and shake.");
    if (presetDropdown)
    {
        presetDropdown->SetOnValueChanged([this](const std::string& value) {
            GameFeelPreset preset = GameFeelPreset::CrispAction;
            if (value == "1")
                preset = GameFeelPreset::HeavyBrawler;
            else if (value == "2")
                preset = GameFeelPreset::SnappyPlatformer;
            ApplyImmediateEdit("Change Game Feel Preset", MakePresetSettings(preset));
            PostSafeAction([alive = m_Alive, this] {
                if (alive && *alive)
                    RebuildControls();
            });
        });
    }
}

void GameFeelPanel::BuildTimingSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Timing & Grace Windows");
    AddHintLine(body, "Unscaled freeze-frame timing, ledge jump grace, and buffered action retention.");

    auto addSlider = [this, &body](const std::string& label,
                                   float current,
                                   float low,
                                   float high,
                                   float* memberPtr,
                                   const char* tooltip) {
        auto onPreview = [this, label, memberPtr](float value) {
            BeginEdit("Game Feel: " + label);
            if (m_ActiveEdit)
                m_ActiveEdit.Preview([memberPtr, value] { *memberPtr = value; });
            else
            {
                *memberPtr = value;
                ApplySettingsToController();
                RefreshMetrics();
            }
        };
        auto onCommit = [this, memberPtr](float value) {
            if (m_ActiveEdit)
                m_ActiveEdit.Preview([memberPtr, value] { *memberPtr = value; });
            else
                *memberPtr = value;
            ApplySettingsToController();
            CommitEdit();
            RefreshMetrics();
        };
        auto row = InspectorDrag::AddFloatSliderRow(&body, label, current, low, high, onPreview, onCommit, tooltip);
        InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, current);
    };

    addSlider("Hitstop ms", m_Settings->HitstopMs, 0.0f, 300.0f,
              &m_Settings->HitstopMs, "Freeze-frame duration in milliseconds on a unit-strength impact.");
    addSlider("Coyote ms", m_Settings->CoyoteMs, 0.0f, 300.0f,
              &m_Settings->CoyoteMs, "Grace duration allowing jump execution after leaving a ledge.");
    addSlider("Buffer ms", m_Settings->BufferMs, 0.0f, 300.0f,
              &m_Settings->BufferMs, "Window during which early action presses remain queued.");

    const std::vector<Dropdown::Option> policyOptions = {
        {"0", std::string(HitstopStackPolicyLabel(HitstopStackPolicy::Extend))},
        {"1", std::string(HitstopStackPolicyLabel(HitstopStackPolicy::Max))},
        {"2", std::string(HitstopStackPolicyLabel(HitstopStackPolicy::Replace))},
    };
    Dropdown* policyDropdown = InspectorUI::AddDropdownRow(
        &body,
        "Stack Policy",
        policyOptions,
        static_cast<int>(m_Settings->HitstopPolicy),
        "Controls how overlapping hitstop triggers combine.");
    if (policyDropdown)
    {
        policyDropdown->SetOnValueChanged([this](const std::string& value) {
            GameFeelSettings next = *m_Settings;
            if (value == "0")
                next.HitstopPolicy = HitstopStackPolicy::Extend;
            else if (value == "1")
                next.HitstopPolicy = HitstopStackPolicy::Max;
            else if (value == "2")
                next.HitstopPolicy = HitstopStackPolicy::Replace;
            ApplyImmediateEdit("Change Hitstop Stack Policy", next);
        });
    }
}

void GameFeelPanel::BuildSpringSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Squash & Stretch Spring");
    AddHintLine(body, "Volume-preserving logarithmic spring maintaining scaleX * scaleY * scaleZ = 1.0.");

    auto addSlider = [this, &body](const std::string& label,
                                   float current,
                                   float low,
                                   float high,
                                   float* memberPtr,
                                   const char* tooltip) {
        auto onPreview = [this, label, memberPtr](float value) {
            BeginEdit("Game Feel: " + label);
            if (m_ActiveEdit)
                m_ActiveEdit.Preview([memberPtr, value] { *memberPtr = value; });
            else
            {
                *memberPtr = value;
                ApplySettingsToController();
                RefreshMetrics();
            }
        };
        auto onCommit = [this, memberPtr](float value) {
            if (m_ActiveEdit)
                m_ActiveEdit.Preview([memberPtr, value] { *memberPtr = value; });
            else
                *memberPtr = value;
            ApplySettingsToController();
            CommitEdit();
            RefreshMetrics();
        };
        auto row = InspectorDrag::AddFloatSliderRow(&body, label, current, low, high, onPreview, onCommit, tooltip);
        InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, current);
    };

    addSlider("Spring Stiffness", m_Settings->SpringStiffness, 40.0f, 800.0f,
              &m_Settings->SpringStiffness, "Restoring spring stiffness returning visual scale toward rest.");
    addSlider("Damping", m_Settings->SpringDamping, 2.0f, 80.0f,
              &m_Settings->SpringDamping, "Viscous damping coefficient controlling overshoot and settle time.");
}

void GameFeelPanel::BuildFeedbackSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Impact Shake & Flash");
    AddHintLine(body, "Quadratic trauma-squared harmonic shake paired with a smooth impact flash envelope.");

    auto addSlider = [this, &body](const std::string& label,
                                   float current,
                                   float low,
                                   float high,
                                   float* memberPtr,
                                   const char* tooltip) {
        auto onPreview = [this, label, memberPtr](float value) {
            BeginEdit("Game Feel: " + label);
            if (m_ActiveEdit)
                m_ActiveEdit.Preview([memberPtr, value] { *memberPtr = value; });
            else
            {
                *memberPtr = value;
                ApplySettingsToController();
                RefreshMetrics();
            }
        };
        auto onCommit = [this, memberPtr](float value) {
            if (m_ActiveEdit)
                m_ActiveEdit.Preview([memberPtr, value] { *memberPtr = value; });
            else
                *memberPtr = value;
            ApplySettingsToController();
            CommitEdit();
            RefreshMetrics();
        };
        auto row = InspectorDrag::AddFloatSliderRow(&body, label, current, low, high, onPreview, onCommit, tooltip);
        InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, current);
    };

    addSlider("Shake Trauma", m_Settings->ShakeTrauma, 0.0f, 1.0f,
              &m_Settings->ShakeTrauma, "Normalized trauma impulse added on impact (squared for shake amplitude).");
    addSlider("Shake Amplitude", m_Settings->ShakeAmplitude, 0.0f, 1.0f,
              &m_Settings->ShakeAmplitude, "Maximum shake offset magnitude at full trauma.");
    addSlider("Flash ms", m_Settings->FlashDurationMs, 0.0f, 300.0f,
              &m_Settings->FlashDurationMs, "Duration of the impact flash intensity decay envelope.");
}

} // namespace GameEngine::GameFeel
