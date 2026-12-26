#include "AssetBakersPanel.h"

#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/ScrollView.h"
#include "UI/Controls/Toggle.h"
#include "UI/InspectorSection.h"
#include "UndoRedo/History/EditChangeKind.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <type_traits>
#include <vector>

namespace GameEngine::AssetBakers
{
namespace
{

static_assert(std::is_trivially_copyable_v<AssetBakersSettings>,
              "AssetBakersSettings snapshots rely on trivial byte-copying for undo/redo.");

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
    label->AddClass("asset-bakers-note");
    label->SetText(text);
    parent.AddChild(std::move(label));
}

} // namespace

struct AssetBakersPanel::SettingsSnapshotState
{
    std::weak_ptr<AssetBakersSettings> Target;
    std::weak_ptr<bool> Alive;
    AssetBakersPanel* Panel = nullptr;

    static bool Capture(const SettingsSnapshotState& state,
                        Editor::UndoRedoService::SnapshotTarget::Snapshot& outBytes)
    {
        const auto settings = state.Target.lock();
        if (!settings)
            return false;
        outBytes.resize(sizeof(AssetBakersSettings));
        std::memcpy(outBytes.data(), settings.get(), sizeof(AssetBakersSettings));
        return true;
    }

    static bool Apply(const SettingsSnapshotState& state,
                      const Editor::UndoRedoService::SnapshotTarget::Snapshot& bytes)
    {
        const auto settings = state.Target.lock();
        if (!settings || bytes.size() != sizeof(AssetBakersSettings))
            return false;
        std::memcpy(settings.get(), bytes.data(), sizeof(AssetBakersSettings));
        settings->Sanitize();
        return true;
    }

    static void Notify(const SettingsSnapshotState& state, Editor::EditChangeKind kind)
    {
        if (!state.Alive.lock() || !state.Panel)
            return;
        state.Panel->RefreshMetrics();
        if (kind == Editor::EditChangeKind::UndoRedo)
            state.Panel->PostSafeAction([alive = state.Alive, panel = state.Panel] {
                if (alive.lock())
                    panel->RebuildControls();
            });
    }
};

AssetBakersPanel::AssetBakersPanel()
    : AssetBoundDockPanel("Asset Bakers", kAssetSourceAlias, kLayoutAssetPath, kStyleAssetPath),
      m_Settings(std::make_shared<AssetBakersSettings>()),
      m_Alive(std::make_shared<bool>(true))
{
    m_Settings->Sanitize();
}

AssetBakersPanel::~AssetBakersPanel()
{
    if (m_ActiveEdit)
        m_ActiveEdit.Commit();
    if (m_Alive)
        *m_Alive = false;
}

void AssetBakersPanel::OnLayoutBound()
{
    MountScrollContent(FindById<ScrollView>("AssetBakersScroll"_sid).Get(),
                       FindById<UIElement>("AssetBakersFields"_sid).Get());

    if (auto* resetButton = FindById<Button>("AssetBakersResetButton"_sid).Get())
    {
        resetButton->SetOnClick([this](UIEvent&) {
            AssetBakersSettings defaults;
            defaults.Sanitize();
            ApplyImmediateEdit("Reset Asset Bakers Defaults", defaults);
            PostSafeAction([alive = m_Alive, this] {
                if (alive && *alive)
                    RebuildControls();
            });
        });
    }

    RebuildControls();
}

void AssetBakersPanel::OnLayoutReconciled()
{
    OnLayoutBound();
}

void AssetBakersPanel::BeginEdit(const std::string& label)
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

void AssetBakersPanel::CommitEdit()
{
    if (m_ActiveEdit)
        m_ActiveEdit.Commit();
}

void AssetBakersPanel::ApplyImmediateEdit(const std::string& label, const AssetBakersSettings& nextSettings)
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
    RefreshMetrics();
}

void AssetBakersPanel::RefreshMetrics()
{
    m_LastDiagnostics = EvaluatePreviewDiagnostics(*m_Settings);

    if (auto* primary = FindById<Label>("AssetBakersMetricsPrimary"_sid).Get())
        primary->SetText(m_LastDiagnostics.PrimaryLine);
    if (auto* secondary = FindById<Label>("AssetBakersMetricsSecondary"_sid).Get())
        secondary->SetText(m_LastDiagnostics.SecondaryLine);
    if (auto* summary = FindById<Label>("AssetBakersMetricsSummary"_sid).Get())
        summary->SetText(m_LastDiagnostics.SummaryLine);
}

void AssetBakersPanel::RebuildControls()
{
    auto* fields = FindById<UIElement>("AssetBakersFields"_sid).Get();
    if (!fields)
        return;

    InspectorDrag::FinalizeAndClearLabelDragState();
    fields->RemoveAllChildren();

    BuildModeSection(*fields);
    BuildMeshBakeSection(*fields);
    BuildMultiviewSection(*fields);
    BuildAutoRigSection(*fields);
    BuildCadFitSection(*fields);
    RefreshMetrics();
}

void AssetBakersPanel::BuildModeSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Active Pipeline");

    const std::vector<Dropdown::Option> modeOptions = {
        {"0", std::string(BakerModeLabel(BakerMode::MeshTextureBaking))},
        {"1", std::string(BakerModeLabel(BakerMode::MultiviewTextureBaking))},
        {"2", std::string(BakerModeLabel(BakerMode::LayeredArtAutoRigging))},
        {"3", std::string(BakerModeLabel(BakerMode::CadPrimitiveFitting))},
    };
    Dropdown* modeDropdown = InspectorUI::AddDropdownRow(
        &body,
        "Pipeline",
        modeOptions,
        static_cast<int>(m_Settings->Mode),
        "Select which asset baking or fitting pipeline evaluates on the preview asset.");
    if (modeDropdown)
    {
        modeDropdown->SetOnValueChanged([this](const std::string& value) {
            AssetBakersSettings next = *m_Settings;
            if (value == "0")
                next.Mode = BakerMode::MeshTextureBaking;
            else if (value == "1")
                next.Mode = BakerMode::MultiviewTextureBaking;
            else if (value == "2")
                next.Mode = BakerMode::LayeredArtAutoRigging;
            else if (value == "3")
                next.Mode = BakerMode::CadPrimitiveFitting;
            ApplyImmediateEdit("Change Asset Baker Pipeline", next);
        });
    }
}

void AssetBakersPanel::BuildMeshBakeSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Mesh Texture Baking");
    AddHintLine(body, "Software UV rasterizer with gutter dilation, hemisphere AO rays, mean curvature, and emission/albedo transfer.");

    auto addFloat = [this, &body](const std::string& label,
                                  float current,
                                  float low,
                                  float high,
                                  float* memberPtr,
                                  const char* tooltip) {
        auto onPreview = [this, label, memberPtr](float value) {
            BeginEdit("Mesh Bake: " + label);
            if (m_ActiveEdit)
                m_ActiveEdit.Preview([memberPtr, value] { *memberPtr = value; });
            else
            {
                *memberPtr = value;
                RefreshMetrics();
            }
        };
        auto onCommit = [this, memberPtr](float value) {
            if (m_ActiveEdit)
                m_ActiveEdit.Preview([memberPtr, value] { *memberPtr = value; });
            else
                *memberPtr = value;
            m_Settings->Sanitize();
            CommitEdit();
            RefreshMetrics();
        };
        auto row = InspectorDrag::AddFloatSliderRow(&body, label, current, low, high, onPreview, onCommit, tooltip);
        InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, current);
    };

    auto onSamplesPreview = [this](float value) {
        BeginEdit("Mesh Bake: AO Samples");
        const std::uint32_t samples = static_cast<std::uint32_t>(std::clamp(static_cast<int>(value + 0.5f), 4, 128));
        if (m_ActiveEdit)
            m_ActiveEdit.Preview([this, samples] { m_Settings->MeshBake.AoSamples = samples; });
        else
        {
            m_Settings->MeshBake.AoSamples = samples;
            RefreshMetrics();
        }
    };
    auto onSamplesCommit = [this](float value) {
        const std::uint32_t samples = static_cast<std::uint32_t>(std::clamp(static_cast<int>(value + 0.5f), 4, 128));
        if (m_ActiveEdit)
            m_ActiveEdit.Preview([this, samples] { m_Settings->MeshBake.AoSamples = samples; });
        else
            m_Settings->MeshBake.AoSamples = samples;
        m_Settings->Sanitize();
        CommitEdit();
        RefreshMetrics();
    };
    auto sampleRow = InspectorDrag::AddFloatSliderRow(
        &body, "AO Samples", static_cast<float>(m_Settings->MeshBake.AoSamples), 4.0f, 128.0f,
        onSamplesPreview, onSamplesCommit, "Cosine-weighted hemisphere rays traced per UV texel.");
    InspectorDrag::SetupLabelDragSlider(sampleRow.Label, sampleRow.Slider, nullptr, nullptr,
                                        static_cast<float>(m_Settings->MeshBake.AoSamples));

    addFloat("AO Max Distance", m_Settings->MeshBake.AoMaxDistance, 0.25f, 8.0f,
             &m_Settings->MeshBake.AoMaxDistance, "Maximum ray distance for local ambient occlusion.");
    addFloat("Curvature Scale", m_Settings->MeshBake.CurvatureScale, 0.1f, 4.0f,
             &m_Settings->MeshBake.CurvatureScale, "Sensitivity mapping signed curvature into [0, 1].");

    if (UIElement* row = InspectorUI::AddRow(&body))
    {
        InspectorUI::AddLabel(row, "Conservative Raster", "Expand UV triangle edges to avoid missed thin chart slivers.");
        if (Toggle* toggle = InspectorUI::AddToggle(InspectorUI::AddFieldContainer(row), m_Settings->MeshBake.ConservativeRaster))
        {
            toggle->SetOnValueChanged([this](bool enabled) {
                AssetBakersSettings next = *m_Settings;
                next.MeshBake.ConservativeRaster = enabled;
                ApplyImmediateEdit("Toggle Conservative UV Raster", next);
            });
        }
    }
}

void AssetBakersPanel::BuildMultiviewSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Multiview Texture Baking");
    AddHintLine(body, "Projects multi-camera RGB/depth views with depth visibility tests, angle weighting, and hole inpainting.");

    auto addFloat = [this, &body](const std::string& label,
                                  float current,
                                  float low,
                                  float high,
                                  float* memberPtr,
                                  const char* tooltip) {
        auto onPreview = [this, label, memberPtr](float value) {
            BeginEdit("Multiview: " + label);
            if (m_ActiveEdit)
                m_ActiveEdit.Preview([memberPtr, value] { *memberPtr = value; });
            else
            {
                *memberPtr = value;
                RefreshMetrics();
            }
        };
        auto onCommit = [this, memberPtr](float value) {
            if (m_ActiveEdit)
                m_ActiveEdit.Preview([memberPtr, value] { *memberPtr = value; });
            else
                *memberPtr = value;
            m_Settings->Sanitize();
            CommitEdit();
            RefreshMetrics();
        };
        auto row = InspectorDrag::AddFloatSliderRow(&body, label, current, low, high, onPreview, onCommit, tooltip);
        InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, current);
    };

    addFloat("Angle Power", m_Settings->MultiviewBake.AngleWeightPower, 0.5f, 8.0f,
             &m_Settings->MultiviewBake.AngleWeightPower, "Exponent p in dot(N, V)^p camera blend weighting.");
    addFloat("Depth Bias", m_Settings->MultiviewBake.DepthBias, 0.001f, 0.25f,
             &m_Settings->MultiviewBake.DepthBias, "Tolerance for depth-buffer occlusion testing.");

    if (UIElement* row = InspectorUI::AddRow(&body))
    {
        InspectorUI::AddLabel(row, "Inpaint Holes", "Fill unobserved UV chart texels after projection.");
        if (Toggle* toggle = InspectorUI::AddToggle(InspectorUI::AddFieldContainer(row), m_Settings->MultiviewBake.EnableHoleInpainting))
        {
            toggle->SetOnValueChanged([this](bool enabled) {
                AssetBakersSettings next = *m_Settings;
                next.MultiviewBake.EnableHoleInpainting = enabled;
                ApplyImmediateEdit("Toggle Multiview Hole Inpainting", next);
            });
        }
    }

    if (UIElement* row = InspectorUI::AddRow(&body))
    {
        InspectorUI::AddLabel(row, "Pull-Push Pyramid", "Use hierarchical pull-push mip inpainting instead of nearest dilation.");
        if (Toggle* toggle = InspectorUI::AddToggle(InspectorUI::AddFieldContainer(row), m_Settings->MultiviewBake.UsePullPushInpainting))
        {
            toggle->SetOnValueChanged([this](bool enabled) {
                AssetBakersSettings next = *m_Settings;
                next.MultiviewBake.UsePullPushInpainting = enabled;
                ApplyImmediateEdit("Toggle Pull-Push Inpainting", next);
            });
        }
    }
}

void AssetBakersPanel::BuildAutoRigSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "Layered Art Auto-Rigging");
    AddHintLine(body, "Non-destructive semantic classification and joint pivot/hierarchy planning from 2D RGBA layers.");

    auto onAlphaPreview = [this](float value) {
        BeginEdit("Auto-Rig: Alpha Threshold");
        const std::uint8_t threshold = static_cast<std::uint8_t>(std::clamp(static_cast<int>(value + 0.5f), 1, 250));
        if (m_ActiveEdit)
            m_ActiveEdit.Preview([this, threshold] { m_Settings->AutoRig.AlphaThreshold = threshold; });
        else
        {
            m_Settings->AutoRig.AlphaThreshold = threshold;
            RefreshMetrics();
        }
    };
    auto onAlphaCommit = [this](float value) {
        const std::uint8_t threshold = static_cast<std::uint8_t>(std::clamp(static_cast<int>(value + 0.5f), 1, 250));
        if (m_ActiveEdit)
            m_ActiveEdit.Preview([this, threshold] { m_Settings->AutoRig.AlphaThreshold = threshold; });
        else
            m_Settings->AutoRig.AlphaThreshold = threshold;
        m_Settings->Sanitize();
        CommitEdit();
        RefreshMetrics();
    };
    auto alphaRow = InspectorDrag::AddFloatSliderRow(
        &body, "Alpha Threshold", static_cast<float>(m_Settings->AutoRig.AlphaThreshold), 1.0f, 250.0f,
        onAlphaPreview, onAlphaCommit, "Minimum alpha byte treated as opaque when computing layer bounds.");
    InspectorDrag::SetupLabelDragSlider(alphaRow.Label, alphaRow.Slider, nullptr, nullptr,
                                        static_cast<float>(m_Settings->AutoRig.AlphaThreshold));

    if (UIElement* row = InspectorUI::AddRow(&body))
    {
        InspectorUI::AddLabel(row, "Canvas Y-Up", "Interpret canvas coordinates with positive Y pointing upward.");
        if (Toggle* toggle = InspectorUI::AddToggle(InspectorUI::AddFieldContainer(row), m_Settings->AutoRig.CanvasYUp))
        {
            toggle->SetOnValueChanged([this](bool enabled) {
                AssetBakersSettings next = *m_Settings;
                next.AutoRig.CanvasYUp = enabled;
                ApplyImmediateEdit("Toggle Auto-Rig Canvas Orientation", next);
            });
        }
    }
}

void AssetBakersPanel::BuildCadFitSection(UIElement& fields)
{
    UIElement& body = AddSection(fields, "CAD-to-Primitive Fitting");
    AddHintLine(body, "Recovers analytic Plane, Sphere, Cylinder, Cone, and Torus primitives with RMS error and coverage metrics.");

    auto addFloat = [this, &body](const std::string& label,
                                  float current,
                                  float low,
                                  float high,
                                  float* memberPtr,
                                  const char* tooltip) {
        auto onPreview = [this, label, memberPtr](float value) {
            BeginEdit("CAD Fit: " + label);
            if (m_ActiveEdit)
                m_ActiveEdit.Preview([memberPtr, value] { *memberPtr = value; });
            else
            {
                *memberPtr = value;
                RefreshMetrics();
            }
        };
        auto onCommit = [this, memberPtr](float value) {
            if (m_ActiveEdit)
                m_ActiveEdit.Preview([memberPtr, value] { *memberPtr = value; });
            else
                *memberPtr = value;
            m_Settings->Sanitize();
            CommitEdit();
            RefreshMetrics();
        };
        auto row = InspectorDrag::AddFloatSliderRow(&body, label, current, low, high, onPreview, onCommit, tooltip);
        InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, current);
    };

    addFloat("Distance Tol", m_Settings->CadFit.DistanceTolerance, 0.002f, 0.1f,
             &m_Settings->CadFit.DistanceTolerance, "Inlier distance tolerance relative to mesh bounding diagonal.");
    addFloat("Normal Tol (deg)", m_Settings->CadFit.NormalToleranceDegrees, 2.0f, 45.0f,
             &m_Settings->CadFit.NormalToleranceDegrees, "Angular tolerance for normal-cluster RANSAC grouping.");

    if (UIElement* row = InspectorUI::AddRow(&body))
    {
        InspectorUI::AddLabel(row, "Segment Compound", "Iteratively extract multiple primitives for compound CAD solids.");
        if (Toggle* toggle = InspectorUI::AddToggle(InspectorUI::AddFieldContainer(row), m_Settings->CadFit.SegmentMultiplePrimitives))
        {
            toggle->SetOnValueChanged([this](bool enabled) {
                AssetBakersSettings next = *m_Settings;
                next.CadFit.SegmentMultiplePrimitives = enabled;
                ApplyImmediateEdit("Toggle CAD Multi-Primitive Segmentation", next);
            });
        }
    }
}

} // namespace GameEngine::AssetBakers
