#include "NedoBakerInspector.h"
#include "NedoBakerComponent.h"
#include "NedoBakerPanel.h"
#include "NedoBakerService.h"

#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Editor/Registries/EditorPanelRegistry.h"
#include "InspectorRegistry.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Foldout.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/Toggle.h"
#include "UI/Layout/ElementOverrideHelpers.h"
#include "UI/StyleProperties.h"

#include <memory>
#include <string>

namespace GameEngine::NedoBakerEditor
{
namespace
{

ECS::World* ResolveWorld(const InspectorContext& ctx)
{
    return ctx.GetWorld ? ctx.GetWorld() : ctx.World;
}

Foldout* AddHeaderSection(UIElement* parent, const char* title, const char* iconPath)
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

void BuildNedoBakerInspector(const InspectorContext& ctx)
{
    ECS::World* world = ResolveWorld(ctx);
    if (!ctx.Parent || !world || !ctx.Entity.IsValid() || !world->HasComponent<Components::NedoBaker>(ctx.Entity))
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
    auto t = MakeLabel("NeDO Cloth Baker");
    t->AddClass("inspector-info-card-title");
    auto b = MakeLabel("WebGPU neural cloth bake settings with Metal FP16 acceleration.");
    b->AddClass("inspector-info-card-body");
    info->AddChild(std::move(t));
    info->AddChild(std::move(b));
    ctx.Parent->AddChild(std::move(info));

    const auto current = *world->GetComponent<Components::NedoBaker>(ctx.Entity);
    auto* solverSec = AddHeaderSection(ctx.Parent, "Solver Configuration", "Icons/settings.svg");

    auto presetDd = std::make_unique<Dropdown>();
    presetDd->SetOptions({
        {"swatch", "Hanging Swatch"},
        {"sleeve", "Sleeve"},
        {"contacts", "Contacts"},
        {"gust", "Wind Gust"},
        {"custom", "Custom JSON"},
    }, static_cast<int>(current.Preset));
    presetDd->SetOnValueChanged([world, entity = ctx.Entity, dd = presetDd.get()](const std::string&) {
        if (!world->IsValid(entity) || !world->HasComponent<Components::NedoBaker>(entity))
            return;
        auto c = *world->GetComponent<Components::NedoBaker>(entity);
        c.Preset = static_cast<Components::NedoPresetId>(dd->GetSelectedIndex());
        world->AddComponentImmediate(entity, c);
    });
    solverSec->AddChild(MakeRow("Scene Preset", std::move(presetDd)));

    auto ckptDd = std::make_unique<Dropdown>();
    ckptDd->SetOptions({{"05", "2026-12-05"}, {"08", "2026-12-08"}}, static_cast<int>(current.Checkpoint));
    ckptDd->SetOnValueChanged([world, entity = ctx.Entity, dd = ckptDd.get()](const std::string&) {
        if (!world->IsValid(entity) || !world->HasComponent<Components::NedoBaker>(entity))
            return;
        auto c = *world->GetComponent<Components::NedoBaker>(entity);
        c.Checkpoint = static_cast<Components::NedoCheckpointId>(dd->GetSelectedIndex());
        world->AddComponentImmediate(entity, c);
    });
    solverSec->AddChild(MakeRow("Checkpoint", std::move(ckptDd)));

    auto precDd = std::make_unique<Dropdown>();
    precDd->SetOptions({{"auto", "Auto FP16"}, {"fp32", "FP32"}}, static_cast<int>(current.Precision));
    precDd->SetOnValueChanged([world, entity = ctx.Entity, dd = precDd.get()](const std::string&) {
        if (!world->IsValid(entity) || !world->HasComponent<Components::NedoBaker>(entity))
            return;
        auto c = *world->GetComponent<Components::NedoBaker>(entity);
        c.Precision = static_cast<Components::NedoPrecisionId>(dd->GetSelectedIndex());
        world->AddComponentImmediate(entity, c);
    });
    solverSec->AddChild(MakeRow("Precision", std::move(precDd)));

    auto detToggle = std::make_unique<Toggle>();
    detToggle->SetValue(current.Deterministic);
    detToggle->SetOnValueChanged([world, entity = ctx.Entity](bool v) {
        if (!world->IsValid(entity) || !world->HasComponent<Components::NedoBaker>(entity))
            return;
        auto c = *world->GetComponent<Components::NedoBaker>(entity);
        c.Deterministic = v;
        world->AddComponentImmediate(entity, c);
    });
    solverSec->AddChild(MakeRow("Deterministic", std::move(detToggle)));

    auto openBtn = std::make_unique<Button>();
    openBtn->SetText("Open NeDO Baker Studio");
    openBtn->AddClass("inspector-action-button");
    openBtn->SetOnClick([](UIEvent&) {
        Editor::EditorPanelRegistry::Get().OpenPanel(NedoBakerPanel::kPanelId);
    });
    solverSec->AddChild(std::move(openBtn));
}

} // namespace GameEngine::NedoBakerEditor
