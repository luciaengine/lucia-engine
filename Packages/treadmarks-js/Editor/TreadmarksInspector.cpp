#include "TreadmarksInspector.h"
#include "TreadmarksComponent.h"
#include "TreadmarksPanel.h"

#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "InspectorRegistry.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Foldout.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/Slider.h"
#include "UI/Controls/Toggle.h"
#include "UI/Layout/ElementOverrideHelpers.h"
#include "UI/StyleProperties.h"

#include <memory>

namespace GameEngine::TreadmarksEditor
{
namespace
{

ECS::World* ResolveWorld(const InspectorContext& ctx)
{
    return ctx.GetWorld ? ctx.GetWorld() : ctx.World;
}

Foldout* AddSectionWithIcon(UIElement* parent, const char* title, const char* iconPath)
{
    auto foldout = std::make_unique<Foldout>();
    Foldout* raw = foldout.get();
    raw->SetTitle(title);
    raw->AddClass("rp-foldout");
    raw->AddClass("inspector-component-section");
    raw->SetExpanded(true);
    if (UIElement* header = raw->GetHeader())
    {
        auto icon = std::make_unique<UIElement>();
        icon->Style()
            .Set(Style::Width, StyleLength::Px(14.0f))
            .Set(Style::Height, StyleLength::Px(14.0f))
            .Set(Style::MinWidth, StyleLength::Px(14.0f))
            .Set(Style::MarginRight, StyleLength::Px(6.0f));
        UI::Layout::SetBackgroundPath(*icon, iconPath);
        header->AddChild(std::move(icon));
    }
    if (UIElement* titleEl = InspectorDrag::FindChildByClass(raw->GetHeader(), "foldout-title"))
        titleEl->AddClass("inspector-component-section-title");
    parent->AddChild(std::move(foldout));
    return raw;
}

std::unique_ptr<Label> MakeLabel(const std::string& text)
{
    auto label = std::make_unique<Label>();
    label->SetText(text);
    return label;
}

std::unique_ptr<UIElement> MakeRow(const char* labelText, std::unique_ptr<UIElement> control)
{
    auto row = std::make_unique<UIElement>();
    row->Style()
        .Set(Style::FlexDir, FlexDirection::Row)
        .Set(Style::AlignItems, AlignItems::Center)
        .Set(Style::Gap, StyleLength::Px(8.0f))
        .Set(Style::MarginBottom, StyleLength::Px(4.0f));
    auto label = MakeLabel(labelText);
    label->Style().Set(Style::Width, StyleLength::Px(105.0f)).Set(Style::FlexShrink, 0.0f);
    row->AddChild(std::move(label));
    control->Style().Set(Style::FlexGrow, 1.0f);
    row->AddChild(std::move(control));
    return row;
}

} // namespace

void BuildTreadmarksInspector(const InspectorContext& ctx)
{
    ECS::World* world = ResolveWorld(ctx);
    if (!ctx.Parent || !world || !ctx.Entity.IsValid() || !world->HasComponent<Components::TreadmarksSurface>(ctx.Entity))
        return;

    // Info card (no clean-room wording)
    auto info = std::make_unique<UIElement>();
    info->AddClass("inspector-info-card");
    info->Style()
        .Set(Style::FlexDir, FlexDirection::Column)
        .Set(Style::PaddingLeft, StyleLength::Px(8.0f))
        .Set(Style::PaddingRight, StyleLength::Px(8.0f))
        .Set(Style::PaddingTop, StyleLength::Px(6.0f))
        .Set(Style::PaddingBottom, StyleLength::Px(6.0f))
        .Set(Style::MarginBottom, StyleLength::Px(6.0f));
    auto title = MakeLabel("TreadmarksJS Surface");
    title->AddClass("inspector-info-card-title");
    auto body = MakeLabel("Persistent footprints, tyre ruts, skid marks, leaf clearing, and puddle ripples.");
    body->AddClass("inspector-info-card-body");
    info->AddChild(std::move(title));
    info->AddChild(std::move(body));
    ctx.Parent->AddChild(std::move(info));

    const auto current = *world->GetComponent<Components::TreadmarksSurface>(ctx.Entity);
    auto* sec = AddSectionWithIcon(ctx.Parent, "Surface Properties", "Icons/settings.svg");

    auto kindDd = std::make_unique<Dropdown>();
    kindDd->SetOptions({
        {"asphalt", "Asphalt"}, {"snow", "Snow"}, {"clay", "Clay"},
        {"dust", "Dust / Sand"}, {"leaves", "Leaves"}, {"puddle", "Puddle"},
    }, static_cast<int>(current.Kind));
    kindDd->SetOnValueChanged([world, entity = ctx.Entity, dd = kindDd.get()](const std::string&) {
        if (!world->IsValid(entity) || !world->HasComponent<Components::TreadmarksSurface>(entity))
            return;
        auto c = *world->GetComponent<Components::TreadmarksSurface>(entity);
        c.Kind = static_cast<Treadmarks::SurfaceKind>(dd->GetSelectedIndex());
        world->AddComponentImmediate(entity, c);
    });
    sec->AddChild(MakeRow("Surface Kind", std::move(kindDd)));

    auto sinkSlider = std::make_unique<Slider>();
    sinkSlider->SetMin(0.002f);
    sinkSlider->SetMax(0.25f);
    sinkSlider->SetValueWithoutNotify(current.MaxSink);
    sinkSlider->SetOnValueChanged([world, entity = ctx.Entity](float v) {
        if (!world->IsValid(entity) || !world->HasComponent<Components::TreadmarksSurface>(entity))
            return;
        auto c = *world->GetComponent<Components::TreadmarksSurface>(entity);
        c.MaxSink = v;
        world->AddComponentImmediate(entity, c);
    });
    sec->AddChild(MakeRow("Max Sink (m)", std::move(sinkSlider)));

    auto wetSlider = std::make_unique<Slider>();
    wetSlider->SetMin(0.0f);
    wetSlider->SetMax(1.0f);
    wetSlider->SetValueWithoutNotify(current.Wetness);
    wetSlider->SetOnValueChanged([world, entity = ctx.Entity](float v) {
        if (!world->IsValid(entity) || !world->HasComponent<Components::TreadmarksSurface>(entity))
            return;
        auto c = *world->GetComponent<Components::TreadmarksSurface>(entity);
        c.Wetness = v;
        world->AddComponentImmediate(entity, c);
    });
    sec->AddChild(MakeRow("Wetness", std::move(wetSlider)));

    auto audioToggle = std::make_unique<Toggle>();
    audioToggle->SetValue(current.EmitAudioEvents);
    audioToggle->SetOnValueChanged([world, entity = ctx.Entity](bool v) {
        if (!world->IsValid(entity) || !world->HasComponent<Components::TreadmarksSurface>(entity))
            return;
        auto c = *world->GetComponent<Components::TreadmarksSurface>(entity);
        c.EmitAudioEvents = v;
        world->AddComponentImmediate(entity, c);
    });
    sec->AddChild(MakeRow("Audio Events", std::move(audioToggle)));

    auto openBtn = std::make_unique<Button>();
    openBtn->SetText("Open Treadmarks Studio");
    openBtn->AddClass("inspector-action-button");
    openBtn->SetOnClick([](UIEvent&) {
        Editor::EditorPanelRegistry::Get().OpenPanel(TreadmarksPanel::kPanelId);
    });
    sec->AddChild(std::move(openBtn));
}

} // namespace GameEngine::TreadmarksEditor
