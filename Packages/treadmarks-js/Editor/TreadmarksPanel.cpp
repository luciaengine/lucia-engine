#include "TreadmarksPanel.h"

#include "TreadmarksComponent.h"
#include "TreadmarksField.h"

#include "Components/Name.h"
#include "Components/Transform.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Editor/Registries/EditorSceneCommands.h"
#include "EditorContext.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/ScrollView.h"
#include "UI/Controls/Slider.h"
#include "UI/Layout/ElementOverrideHelpers.h"
#include "UI/StyleProperties.h"

#include <cstring>
#include <iomanip>
#include <sstream>

namespace GameEngine::TreadmarksEditor
{
namespace
{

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
    icon->Style()
        .Set(Style::Width, StyleLength::Px(14.0f))
        .Set(Style::Height, StyleLength::Px(14.0f))
        .Set(Style::MinWidth, StyleLength::Px(14.0f));
    UI::Layout::SetBackgroundPath(*icon, iconPath);
    row->AddChild(std::move(icon));
    row->AddChild(MakeLabel(title));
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
    label->Style().Set(Style::Width, StyleLength::Px(100.0f)).Set(Style::FlexShrink, 0.0f);
    row->AddChild(std::move(label));
    control->Style().Set(Style::FlexGrow, 1.0f);
    row->AddChild(std::move(control));
    return row;
}

std::unique_ptr<Button> MakeActionButton(const char* text, std::function<void()> cb)
{
    auto btn = std::make_unique<Button>();
    btn->SetText(text);
    btn->AddClass("inspector-action-button");
    btn->Style()
        .Set(Style::PaddingLeft, StyleLength::Px(10.0f))
        .Set(Style::PaddingRight, StyleLength::Px(10.0f))
        .Set(Style::PaddingTop, StyleLength::Px(5.0f))
        .Set(Style::PaddingBottom, StyleLength::Px(5.0f));
    btn->SetOnClick([f = std::move(cb)](UIEvent&) { f(); });
    return btn;
}

} // namespace

TreadmarksPanel::TreadmarksPanel()
    : DockPanel("TreadmarksJS")
    , m_PreviewField(std::make_unique<Treadmarks::TreadmarksField>())
{
    BuildUi();
    RefreshReadout();
}

TreadmarksPanel::~TreadmarksPanel() = default;

void TreadmarksPanel::BuildUi()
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
    auto infoTitle = MakeLabel("TreadmarksJS Surface Tracks");
    infoTitle->AddClass("inspector-info-card-title");
    auto infoBody = MakeLabel(
        "Deformable footprints, tyre ruts, rubber skid marks, clay pickup & carry-out, fallen leaves, "
        "puddle ripples, ejecta plumes, and synthesized footstep audio. Dual-target native C++20 "
        "and Three.js web export.");
    infoBody->AddClass("inspector-info-card-body");
    infoCard->AddChild(std::move(infoTitle));
    infoCard->AddChild(std::move(infoBody));
    content->AddChild(std::move(infoCard));

    content->AddChild(MakeHeaderRow("Icons/settings.svg", "Surface & Contact"));
    auto presetDd = std::make_unique<Dropdown>();
    std::vector<Dropdown::Option> presetOpts;
    std::size_t count = 0;
    const auto* presets = Treadmarks::GetSurfacePresets(count);
    for (std::size_t i = 0; i < count; ++i)
        presetOpts.push_back({presets[i].Id, presets[i].Label});
    presetDd->SetOptions(presetOpts, 1);
    presetDd->SetOnValueChanged([this](const std::string&) { ApplySelectedPreset(); });
    m_PresetDropdown = presetDd.get();
    content->AddChild(MakeFieldRow("Surface Preset", std::move(presetDd)));

    auto contactDd = std::make_unique<Dropdown>();
    contactDd->SetOptions({{"foot", "Footprint"}, {"tyre", "Tyre"}, {"sphere", "Rolling Sphere"}, {"blade", "Blade"}}, 1);
    m_ContactDropdown = contactDd.get();
    content->AddChild(MakeFieldRow("Contact Kind", std::move(contactDd)));

    auto treadDd = std::make_unique<Dropdown>();
    treadDd->SetOptions({{"truck", "Truck"}, {"van", "Van"}, {"bike", "Bicycle"}, {"smooth", "Smooth"}}, 0);
    m_TreadDropdown = treadDd.get();
    content->AddChild(MakeFieldRow("Tyre Tread", std::move(treadDd)));

    auto soleDd = std::make_unique<Dropdown>();
    soleDd->SetOptions({{"boot", "Boot"}, {"barefoot", "Barefoot"}, {"paw", "Paw"}, {"hoof", "Hoof"}, {"sledge", "Sledge"}}, 0);
    m_SoleDropdown = soleDd.get();
    content->AddChild(MakeFieldRow("Sole Profile", std::move(soleDd)));

    auto sinkSlider = std::make_unique<Slider>();
    sinkSlider->SetMin(0.002f);
    sinkSlider->SetMax(0.25f);
    sinkSlider->SetValueWithoutNotify(0.095f);
    m_SinkSlider = sinkSlider.get();
    content->AddChild(MakeFieldRow("Max Sink (m)", std::move(sinkSlider)));

    auto wetSlider = std::make_unique<Slider>();
    wetSlider->SetMin(0.0f);
    wetSlider->SetMax(1.0f);
    wetSlider->SetValueWithoutNotify(0.0f);
    m_WetnessSlider = wetSlider.get();
    content->AddChild(MakeFieldRow("Wetness", std::move(wetSlider)));

    content->AddChild(MakeHeaderRow("Icons/play.svg", "Interactive Actions"));
    auto row1 = std::make_unique<UIElement>();
    row1->Style().Set(Style::FlexDir, FlexDirection::Row).Set(Style::Gap, StyleLength::Px(6.0f));
    row1->AddChild(MakeActionButton("Stamp Demo", [this]() { RunStampDemo(); }));
    row1->AddChild(MakeActionButton("Drive Test", [this]() { RunDriveTest(); }));
    row1->AddChild(MakeActionButton("Clear", [this]() { ClearSurface(); }));
    content->AddChild(std::move(row1));

    auto row2 = std::make_unique<UIElement>();
    row2->Style()
        .Set(Style::FlexDir, FlexDirection::Row)
        .Set(Style::Gap, StyleLength::Px(6.0f))
        .Set(Style::MarginTop, StyleLength::Px(6.0f));
    row2->AddChild(MakeActionButton("Spawn Track Surface", [this]() { SpawnInScene(); }));
    content->AddChild(std::move(row2));

    content->AddChild(MakeHeaderRow("Icons/info.svg", "Surface Readout"));
    auto status = MakeLabel("Ready.");
    m_StatusLabel = status.get();
    content->AddChild(std::move(status));

    auto metrics = MakeLabel("");
    m_MetricsLabel = metrics.get();
    content->AddChild(std::move(metrics));

    scroll->AddChild(std::move(content));
    AddChild(std::move(scroll));
}

void TreadmarksPanel::ApplySelectedPreset()
{
    if (!m_PresetDropdown || !m_PreviewField)
        return;
    std::size_t count = 0;
    const auto* presets = Treadmarks::GetSurfacePresets(count);
    const int idx = m_PresetDropdown->GetSelectedIndex();
    if (idx < 0 || static_cast<std::size_t>(idx) >= count)
        return;
    const auto& p = presets[idx];
    Treadmarks::TreadmarksConfig cfg{};
    cfg.Kind = p.Kind;
    cfg.MaxSink = p.DefaultSink;
    cfg.CellSize = p.DefaultCell;
    cfg.Wetness = p.DefaultWetness;
    m_PreviewField->Reset(cfg);
    if (m_SinkSlider)
        m_SinkSlider->SetValueWithoutNotify(p.DefaultSink);
    if (m_WetnessSlider)
        m_WetnessSlider->SetValueWithoutNotify(p.DefaultWetness);
    if (m_StatusLabel)
        m_StatusLabel->SetText(std::string("Preset: ") + p.Label);
    RefreshReadout();
}

void TreadmarksPanel::RunStampDemo()
{
    if (!m_PreviewField)
        return;
    Treadmarks::ContactSample s{};
    s.Kind = m_ContactDropdown ? static_cast<Treadmarks::ContactKind>(m_ContactDropdown->GetSelectedIndex())
                               : Treadmarks::ContactKind::Foot;
    s.Tread = m_TreadDropdown ? static_cast<Treadmarks::TyreTread>(m_TreadDropdown->GetSelectedIndex())
                              : Treadmarks::TyreTread::Truck;
    s.Sole = m_SoleDropdown ? static_cast<Treadmarks::SoleProfile>(m_SoleDropdown->GetSelectedIndex())
                            : Treadmarks::SoleProfile::Boot;
    s.X = 0.0f;
    s.Z = 0.0f;
    s.Impact = 0.65f;
    m_PreviewField->Stamp(s, 0u);
    if (m_StatusLabel)
        m_StatusLabel->SetText("Stamped center contact sample.");
    RefreshReadout();
}

void TreadmarksPanel::RunDriveTest()
{
    if (!m_PreviewField)
        return;
    Treadmarks::ContactSample w{};
    w.Kind = Treadmarks::ContactKind::Tyre;
    w.Tread = m_TreadDropdown ? static_cast<Treadmarks::TyreTread>(m_TreadDropdown->GetSelectedIndex())
                              : Treadmarks::TyreTread::Truck;
    w.Speed = 2.0f;
    w.X = 0.0f;
    for (int i = 0; i <= 12; ++i)
    {
        w.Z = 0.48f - static_cast<float>(i) * 0.08f;
        m_PreviewField->Track(0u, w, i == 12);
    }
    m_PreviewField->Update(1.0f / 60.0f);
    if (m_StatusLabel)
        m_StatusLabel->SetText("Executed 12-sample rolling tyre track pass.");
    RefreshReadout();
}

void TreadmarksPanel::ClearSurface()
{
    if (!m_PreviewField)
        return;
    m_PreviewField->Clear();
    if (m_StatusLabel)
        m_StatusLabel->SetText("Cleared tracks.");
    RefreshReadout();
}

void TreadmarksPanel::SpawnInScene()
{
    ECS::World* world = (m_Context && m_Context->World) ? m_Context->World : EngineCore::GetInstance().GetPrimaryWorld();
    if (!world)
    {
        if (m_StatusLabel)
            m_StatusLabel->SetText("No active scene world.");
        return;
    }
    const ECS::EntityHandle entity = world->CreateEntity();
    Components::Name name{};
    std::strncpy(name.value, "Treadmarks Surface", sizeof(name.value) - 1u);
    world->AddComponentImmediate(entity, name);
    world->AddComponentImmediate(entity, Components::Transform{});

    Components::TreadmarksSurface comp{};
    if (m_PresetDropdown)
        comp.Kind = static_cast<Treadmarks::SurfaceKind>(m_PresetDropdown->GetSelectedIndex());
    if (m_ContactDropdown)
        comp.DemoContact = static_cast<Treadmarks::ContactKind>(m_ContactDropdown->GetSelectedIndex());
    if (m_TreadDropdown)
        comp.DefaultTread = static_cast<Treadmarks::TyreTread>(m_TreadDropdown->GetSelectedIndex());
    if (m_SoleDropdown)
        comp.DefaultSole = static_cast<Treadmarks::SoleProfile>(m_SoleDropdown->GetSelectedIndex());
    if (m_SinkSlider)
        comp.MaxSink = m_SinkSlider->GetValue();
    if (m_WetnessSlider)
        comp.Wetness = m_WetnessSlider->GetValue();
    world->AddComponentImmediate(entity, comp);

    Editor::EditorSceneCommands::Get().NotifyWorldStructureChanged(world);
    Editor::EditorSceneCommands::Get().SelectEntity(entity);
    if (m_StatusLabel)
        m_StatusLabel->SetText("Spawned Treadmarks Surface in scene.");
}

void TreadmarksPanel::RefreshReadout()
{
    if (!m_MetricsLabel || !m_PreviewField)
        return;
    const auto center = m_PreviewField->SurfaceAt(0.0f, 0.0f);
    std::ostringstream ss;
    ss << std::fixed << std::setprecision(4)
       << "Surface: " << Treadmarks::SurfaceKindToString(m_PreviewField->GetConfig().Kind)
       << " | Stamps: " << m_PreviewField->GetStampCount() << "\n"
       << "Center Sink: " << center.SinkDepth << " m | Max Sink: " << m_PreviewField->GetMaxSinkDepth() << " m\n"
       << "Rim Height: " << center.RimHeight << " m | Marks: " << center.MarkIntensity << "\n"
       << "Leaf Cover: " << center.LeafCover << " | Active: " << (m_PreviewField->IsActive() ? "yes" : "no");
    m_MetricsLabel->SetText(ss.str());
}

} // namespace GameEngine::TreadmarksEditor
