#include "NedoBakerPanel.h"

#include "NedoBakerComponent.h"
#include "NedoBakerService.h"

#include "Components/Hierarchy.h"
#include "Components/Name.h"
#include "Components/Transform.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Editor/Registries/EditorSceneCommands.h"
#include "EditorContext.h"
#include "JobSystem/WorkStealingThreadPool.h"
#include "Logger/Logger.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/ScrollView.h"
#include "UI/Controls/TextField.h"
#include "UI/Controls/Toggle.h"
#include "UI/Layout/ElementOverrideHelpers.h"
#include "UI/StyleProperties.h"
#include "UI/UiPostHandle.h"

#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <thread>

namespace GameEngine::NedoBakerEditor
{
namespace
{

std::filesystem::path ResolveBakeOutputDir(const std::string& tag)
{
    const auto base = std::filesystem::temp_directory_path() / "lucia-nedo-bakes" / tag;
    std::error_code ec;
    std::filesystem::remove_all(base, ec);
    std::filesystem::create_directories(base.parent_path(), ec);
    return base;
}

std::unique_ptr<Label> MakeLabel(const std::string& text)
{
    auto label = std::make_unique<Label>();
    label->SetText(text);
    return label;
}

std::unique_ptr<UIElement> MakeHeaderRow(const char* iconPath, const char* title)
{
    auto row = std::make_unique<UIElement>();
    row->Style()
        .Set(Style::FlexDir, FlexDirection::Row)
        .Set(Style::AlignItems, AlignItems::Center)
        .Set(Style::Gap, StyleLength::Px(6.0f))
        .Set(Style::MarginTop, StyleLength::Px(8.0f))
        .Set(Style::MarginBottom, StyleLength::Px(4.0f));
    auto icon = std::make_unique<UIElement>();
    icon->AddClass("nedo-row-icon");
    icon->Style()
        .Set(Style::Width, StyleLength::Px(14.0f))
        .Set(Style::Height, StyleLength::Px(14.0f))
        .Set(Style::MinWidth, StyleLength::Px(14.0f));
    UI::Layout::SetBackgroundPath(*icon, iconPath);
    row->AddChild(std::move(icon));
    auto label = MakeLabel(title);
    label->AddClass("nedo-section-title");
    row->AddChild(std::move(label));
    return row;
}

std::unique_ptr<UIElement> MakeFieldRow(const char* labelText, std::unique_ptr<UIElement> control)
{
    auto row = std::make_unique<UIElement>();
    row->Style()
        .Set(Style::FlexDir, FlexDirection::Row)
        .Set(Style::AlignItems, AlignItems::Center)
        .Set(Style::Gap, StyleLength::Px(8.0f))
        .Set(Style::MarginBottom, StyleLength::Px(4.0f));
    auto label = MakeLabel(labelText);
    label->Style().Set(Style::Width, StyleLength::Px(110.0f)).Set(Style::FlexShrink, 0.0f);
    row->AddChild(std::move(label));
    control->Style().Set(Style::FlexGrow, 1.0f);
    row->AddChild(std::move(control));
    return row;
}

std::unique_ptr<Button> MakeActionButton(const char* labelText, std::function<void()> onClick)
{
    auto btn = std::make_unique<Button>();
    btn->SetText(labelText);
    btn->AddClass("inspector-action-button");
    btn->Style()
        .Set(Style::PaddingLeft, StyleLength::Px(10.0f))
        .Set(Style::PaddingRight, StyleLength::Px(10.0f))
        .Set(Style::PaddingTop, StyleLength::Px(5.0f))
        .Set(Style::PaddingBottom, StyleLength::Px(5.0f));
    btn->SetOnClick([cb = std::move(onClick)](UIEvent&) { cb(); });
    return btn;
}

} // namespace

NedoBakerPanel::NedoBakerPanel()
    : DockPanel("NeDO Cloth Baker")
{
    BuildUi();
}

void NedoBakerPanel::BuildUi()
{
    Style()
        .Set(Style::Width, StyleLength::Percent(100.0f))
        .Set(Style::Height, StyleLength::Percent(100.0f))
        .Set(Style::FlexDir, FlexDirection::Column);

    auto scroll = std::make_unique<ScrollView>();
    scroll->Style()
        .Set(Style::FlexGrow, 1.0f)
        .Set(Style::PaddingLeft, StyleLength::Px(10.0f))
        .Set(Style::PaddingRight, StyleLength::Px(10.0f))
        .Set(Style::PaddingTop, StyleLength::Px(8.0f))
        .Set(Style::PaddingBottom, StyleLength::Px(12.0f));

    auto content = std::make_unique<UIElement>();
    content->Style().Set(Style::FlexDir, FlexDirection::Column).Set(Style::Gap, StyleLength::Px(4.0f));

    // Info card (no clean-room wording)
    auto infoCard = std::make_unique<UIElement>();
    infoCard->AddClass("inspector-info-card");
    infoCard->Style()
        .Set(Style::FlexDir, FlexDirection::Column)
        .Set(Style::PaddingLeft, StyleLength::Px(10.0f))
        .Set(Style::PaddingRight, StyleLength::Px(10.0f))
        .Set(Style::PaddingTop, StyleLength::Px(8.0f))
        .Set(Style::PaddingBottom, StyleLength::Px(8.0f))
        .Set(Style::MarginBottom, StyleLength::Px(6.0f))
        .Set(Style::BorderRadius, CornerRadiiTLTRBRBL{6.0f, 6.0f, 6.0f, 6.0f});
    auto infoHeader = MakeLabel("NeDO Neural Cloth Baker");
    infoHeader->AddClass("inspector-info-card-title");
    auto infoBody = MakeLabel(
        "WebGPU neural cloth simulation & baking using 44 WGSL compute shaders and Apache-2.0 "
        "checkpoints (05 / 08). Supports Metal FP16 acceleration, deterministic fixed-point "
        "accumulation, quality analysis, bake comparison, and OBJ / PC2 / rollout export.");
    infoBody->AddClass("inspector-info-card-body");
    infoCard->AddChild(std::move(infoHeader));
    infoCard->AddChild(std::move(infoBody));
    content->AddChild(std::move(infoCard));

    content->AddChild(MakeHeaderRow("Icons/settings.svg", "Hardware & Backend"));
    auto gpuRow = std::make_unique<UIElement>();
    gpuRow->Style()
        .Set(Style::FlexDir, FlexDirection::Row)
        .Set(Style::AlignItems, AlignItems::Center)
        .Set(Style::Gap, StyleLength::Px(8.0f));
    auto gpuLabel = MakeLabel("Not probed yet.");
    gpuLabel->Style().Set(Style::FlexGrow, 1.0f);
    m_GpuLabel = gpuLabel.get();
    gpuRow->AddChild(std::move(gpuLabel));
    gpuRow->AddChild(MakeActionButton("Probe GPU", [this]() { RunProbeAsync(); }));
    content->AddChild(std::move(gpuRow));

    content->AddChild(MakeHeaderRow("Icons/3d.svg", "Scene & Solver"));
    auto presetDd = std::make_unique<Dropdown>();
    presetDd->SetOptions({
        {"swatch", "Hanging Swatch (Built-in)"},
        {"sleeve", "Sleeve"},
        {"contacts", "Contacts"},
        {"gust", "Wind Gust"},
        {"custom", "Custom JSON Scene"},
    }, 0);
    m_PresetDropdown = presetDd.get();
    content->AddChild(MakeFieldRow("Scene Preset", std::move(presetDd)));

    auto customField = std::make_unique<TextField>();
    customField->SetPlaceholder("Optional path to nedo.scene/1 JSON");
    m_CustomSceneField = customField.get();
    content->AddChild(MakeFieldRow("Custom Scene", std::move(customField)));

    auto ckptDd = std::make_unique<Dropdown>();
    ckptDd->SetOptions({{"05", "2026-12-05 (Default)"}, {"08", "2026-12-08"}}, 0);
    m_CheckpointDropdown = ckptDd.get();
    content->AddChild(MakeFieldRow("Checkpoint", std::move(ckptDd)));

    auto precDd = std::make_unique<Dropdown>();
    precDd->SetOptions({{"auto", "Auto (Metal/WebGPU FP16)"}, {"fp32", "FP32 Full Precision"}}, 0);
    m_PrecisionDropdown = precDd.get();
    content->AddChild(MakeFieldRow("Precision", std::move(precDd)));

    auto detToggle = std::make_unique<Toggle>();
    detToggle->SetValue(true);
    m_DeterministicToggle = detToggle.get();
    content->AddChild(MakeFieldRow("Deterministic", std::move(detToggle)));

    content->AddChild(MakeHeaderRow("Icons/play.svg", "Bake & Export"));
    auto actionRow1 = std::make_unique<UIElement>();
    actionRow1->Style()
        .Set(Style::FlexDir, FlexDirection::Row)
        .Set(Style::Gap, StyleLength::Px(6.0f))
        .Set(Style::MarginBottom, StyleLength::Px(6.0f));
    auto bakeBtn = MakeActionButton("Bake Cloth", [this]() { RunBakeAsync(); });
    m_BakeButton = bakeBtn.get();
    actionRow1->AddChild(std::move(bakeBtn));
    actionRow1->AddChild(MakeActionButton("Analyze", [this]() { RunAnalyze(); }));
    actionRow1->AddChild(MakeActionButton("Spawn Baker", [this]() { SpawnBakedMesh(); }));
    content->AddChild(std::move(actionRow1));

    auto actionRow2 = std::make_unique<UIElement>();
    actionRow2->Style()
        .Set(Style::FlexDir, FlexDirection::Row)
        .Set(Style::Gap, StyleLength::Px(6.0f))
        .Set(Style::MarginBottom, StyleLength::Px(6.0f));
    actionRow2->AddChild(MakeActionButton("Export OBJ", [this]() { RunExport("obj"); }));
    actionRow2->AddChild(MakeActionButton("Export PC2", [this]() { RunExport("pc2"); }));
    actionRow2->AddChild(MakeActionButton("Export Rollout", [this]() { RunExport("rollout"); }));
    content->AddChild(std::move(actionRow2));

    auto compareField = std::make_unique<TextField>();
    compareField->SetPlaceholder("Reference bake directory to compare");
    m_CompareDirField = compareField.get();
    auto cmpRow = std::make_unique<UIElement>();
    cmpRow->Style()
        .Set(Style::FlexDir, FlexDirection::Row)
        .Set(Style::Gap, StyleLength::Px(6.0f))
        .Set(Style::MarginBottom, StyleLength::Px(6.0f));
    compareField->Style().Set(Style::FlexGrow, 1.0f);
    cmpRow->AddChild(std::move(compareField));
    cmpRow->AddChild(MakeActionButton("Compare", [this]() { RunCompare(); }));
    content->AddChild(std::move(cmpRow));

    content->AddChild(MakeHeaderRow("Icons/info.svg", "Status & Metrics"));
    auto statusLabel = MakeLabel("Ready. Click Probe GPU or Bake Cloth to start.");
    m_StatusLabel = statusLabel.get();
    content->AddChild(std::move(statusLabel));

    auto metricsLabel = MakeLabel("");
    m_MetricsLabel = metricsLabel.get();
    content->AddChild(std::move(metricsLabel));

    scroll->AddChild(std::move(content));
    AddChild(std::move(scroll));
}

void NedoBakerPanel::SetStatus(const std::string& text)
{
    if (m_StatusLabel)
        m_StatusLabel->SetText(text);
}

void NedoBakerPanel::RunProbeAsync()
{
    if (m_Busy.exchange(true))
        return;
    SetStatus("Probing WebGPU adapter...");
    auto post = GetPostHandle();
    std::thread([this, post]() {
        const auto res = NedoBaker::NedoBakerService::ProbeGpu();
        post.Post([this, res]() {
            m_Busy.store(false);
            if (res.Available)
            {
                const std::string msg = res.AdapterName + (res.SupportsFp16 ? " (FP16 enabled)" : " (FP32)");
                if (m_GpuLabel)
                    m_GpuLabel->SetText(msg);
                SetStatus("GPU ready: " + msg);
            }
            else
            {
                if (m_GpuLabel)
                    m_GpuLabel->SetText("Unavailable");
                SetStatus("GPU probe failed: " + res.Error);
            }
        });
    }).detach();
}

void NedoBakerPanel::RunBakeAsync()
{
    if (m_Busy.exchange(true))
        return;

    Components::NedoBaker settings{};
    if (m_PresetDropdown)
        settings.Preset = static_cast<Components::NedoPresetId>(m_PresetDropdown->GetSelectedIndex());
    if (m_CheckpointDropdown)
        settings.Checkpoint = static_cast<Components::NedoCheckpointId>(m_CheckpointDropdown->GetSelectedIndex());
    if (m_PrecisionDropdown)
        settings.Precision = static_cast<Components::NedoPrecisionId>(m_PrecisionDropdown->GetSelectedIndex());
    if (m_DeterministicToggle)
        settings.Deterministic = m_DeterministicToggle->GetValue();
    if (m_CustomSceneField)
    {
        const std::string custom = m_CustomSceneField->GetValue();
        std::strncpy(settings.CustomScenePath, custom.c_str(), sizeof(settings.CustomScenePath) - 1);
    }

    const auto outDir = ResolveBakeOutputDir("latest");
    SetStatus("Baking " + std::string(NedoBaker::NedoBakerService::PresetLabel(settings.Preset)) + "...");
    auto post = GetPostHandle();
    std::thread([this, post, settings, outDir]() {
        const auto summary = NedoBaker::NedoBakerService::BakeToDirectory(settings, outDir);
        post.Post([this, summary]() {
            m_Busy.store(false);
            if (!summary.Success)
            {
                SetStatus("Bake failed: " + summary.Error);
                return;
            }
            m_LastBakeDir = summary.OutputDir;
            std::ostringstream ss;
            ss << std::fixed << std::setprecision(2)
               << "Adapter: " << summary.AdapterName
               << (summary.UsedFp32 ? " [FP32]\n" : " [FP16]\n")
               << "Frames: " << summary.Frames << " | Verts: " << summary.Vertices
               << " | Tris: " << summary.Triangles << "\n"
               << "Setup: " << summary.SetupSeconds << "s | Sim: " << summary.SimSeconds
               << "s | Max Pin Drift: " << summary.MaxPinDriftMm << " mm\n"
               << "Saved: " << summary.OutputDir;
            if (m_MetricsLabel)
                m_MetricsLabel->SetText(ss.str());
            if (m_GpuLabel)
                m_GpuLabel->SetText(summary.AdapterName + (summary.UsedFp32 ? " (FP32)" : " (FP16)"));
            SetStatus("Bake completed successfully.");
        });
    }).detach();
}

void NedoBakerPanel::RunAnalyze()
{
    if (m_LastBakeDir.empty())
    {
        SetStatus("Run a bake before analyzing.");
        return;
    }
    const auto preset = m_PresetDropdown
                            ? static_cast<Components::NedoPresetId>(m_PresetDropdown->GetSelectedIndex())
                            : Components::NedoPresetId::Swatch;
    const std::string custom = m_CustomSceneField ? m_CustomSceneField->GetValue() : std::string{};
    const auto res = NedoBaker::NedoBakerService::AnalyzeBake(preset, custom, m_LastBakeDir);
    if (!res.Success)
    {
        SetStatus("Analyze failed: " + res.Error);
        return;
    }
    if (m_MetricsLabel)
        m_MetricsLabel->SetText(res.ReportJson);
    SetStatus("Analysis complete.");
}

void NedoBakerPanel::RunCompare()
{
    if (m_LastBakeDir.empty() || !m_CompareDirField || m_CompareDirField->GetValue().empty())
    {
        SetStatus("Bake first and specify a reference bake directory.");
        return;
    }
    const auto res = NedoBaker::NedoBakerService::CompareBakes(m_LastBakeDir, m_CompareDirField->GetValue());
    if (!res.Success)
    {
        SetStatus("Compare failed: " + res.Error);
        return;
    }
    if (m_MetricsLabel)
        m_MetricsLabel->SetText(res.ReportJson);
    SetStatus("Comparison complete.");
}

void NedoBakerPanel::RunExport(const char* format)
{
    if (m_LastBakeDir.empty())
    {
        SetStatus("Run a bake before exporting.");
        return;
    }
    const auto preset = m_PresetDropdown
                            ? static_cast<Components::NedoPresetId>(m_PresetDropdown->GetSelectedIndex())
                            : Components::NedoPresetId::Swatch;
    const std::string custom = m_CustomSceneField ? m_CustomSceneField->GetValue() : std::string{};
    const auto exportDir = ResolveBakeOutputDir(std::string("export_") + format);
    const auto res = NedoBaker::NedoBakerService::ExportBake(preset, custom, m_LastBakeDir, exportDir, format);
    if (!res.Success)
        SetStatus("Export failed: " + res.Error);
    else
        SetStatus("Exported " + std::string(format) + " to " + res.OutputDir);
}

void NedoBakerPanel::SpawnBakedMesh()
{
    ECS::World* world = (m_Context && m_Context->World) ? m_Context->World : EngineCore::GetInstance().GetPrimaryWorld();
    if (!world)
    {
        SetStatus("No active scene world.");
        return;
    }
    const ECS::EntityHandle entity = world->CreateEntity();
    Components::Name name{};
    std::strncpy(name.value, "NeDO Cloth Baker", sizeof(name.value) - 1u);
    world->AddComponentImmediate(entity, name);
    world->AddComponentImmediate(entity, Components::Transform{});

    Components::NedoBaker comp{};
    if (m_PresetDropdown)
        comp.Preset = static_cast<Components::NedoPresetId>(m_PresetDropdown->GetSelectedIndex());
    if (m_CheckpointDropdown)
        comp.Checkpoint = static_cast<Components::NedoCheckpointId>(m_CheckpointDropdown->GetSelectedIndex());
    if (m_PrecisionDropdown)
        comp.Precision = static_cast<Components::NedoPrecisionId>(m_PrecisionDropdown->GetSelectedIndex());
    if (m_DeterministicToggle)
        comp.Deterministic = m_DeterministicToggle->GetValue();
    if (!m_LastBakeDir.empty())
        std::strncpy(comp.LastOutputDir, m_LastBakeDir.c_str(), sizeof(comp.LastOutputDir) - 1u);
    world->AddComponentImmediate(entity, comp);

    Editor::EditorSceneCommands::Get().NotifyWorldStructureChanged(world);
    Editor::EditorSceneCommands::Get().SelectEntity(entity);
    SetStatus("Created NeDO Cloth Baker entity in scene.");
}

} // namespace GameEngine::NedoBakerEditor
