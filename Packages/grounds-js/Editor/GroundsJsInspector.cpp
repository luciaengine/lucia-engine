#include "GroundsJsInspector.h"

#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "EditorChangeNotifications.h"
#include "GroundsJsCatalog.h"
#include "GroundsJsComponent.h"
#include "InspectorRegistry.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/IntField.h"
#include "UI/Controls/Toggle.h"
#include "UndoRedo/IEditorCommand.h"
#include "UndoRedo/UndoRedoService.h"

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

namespace GameEngine::GroundsJs
{
namespace
{

void NotifyChanged(Editor::EditorChangeNotifications* notifications,
                   ECS::World* world,
                   ECS::EntityHandle entity,
                   bool preview)
{
    if (!notifications || !world)
        return;
    Editor::EditorChangeNotifications::ComponentChangedEvent ev{};
    ev.world = world;
    ev.entity = entity;
    ev.componentType = ECS::GetComponentTypeId<Components::GroundsSurface>();
    ev.kind = preview ? Editor::EditorChangeNotifications::ChangeKind::Preview
                      : Editor::EditorChangeNotifications::ChangeKind::Commit;
    notifications->NotifyComponentChanged(ev);
}

class ModifyGroundsSurfaceCommand final : public Editor::IEditorCommand
{
public:
    ModifyGroundsSurfaceCommand(ECS::World* world,
                                ECS::EntityHandle entity,
                                Components::GroundsSurface before,
                                Components::GroundsSurface after,
                                std::string label,
                                Editor::EditorChangeNotifications* notifications)
        : m_World(world)
        , m_Entity(entity)
        , m_Before(before)
        , m_After(after)
        , m_Label(std::move(label))
        , m_Notifications(notifications)
    {
    }

    const char* GetName() const override { return m_Label.c_str(); }
    std::string GetDescription() const override { return m_Label; }

    void Do() override { Apply(m_After); }
    void Undo() override { Apply(m_Before); }

private:
    void Apply(const Components::GroundsSurface& value)
    {
        if (!m_World || !m_Entity.IsValid() || !m_World->IsValid(m_Entity))
            return;
        m_World->AddComponentImmediate(m_Entity, value);
        NotifyChanged(m_Notifications, m_World, m_Entity, false);
    }

    ECS::World* m_World = nullptr;
    ECS::EntityHandle m_Entity{};
    Components::GroundsSurface m_Before{};
    Components::GroundsSurface m_After{};
    std::string m_Label;
    Editor::EditorChangeNotifications* m_Notifications = nullptr;
};

void CommitComponent(const InspectorContext& ctx,
                     const Components::GroundsSurface& before,
                     Components::GroundsSurface after,
                     const std::string& label,
                     bool refresh = false)
{
    ECS::World* world = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
    if (!world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
        return;
    SanitizeGroundsSurfaceComponent(after);
    if (after == before)
        return;
    after.Revision = before.Revision + 1u;

    if (ctx.Undo)
    {
        ctx.Undo->Execute(std::make_unique<ModifyGroundsSurfaceCommand>(
            world, ctx.Entity, before, after, label, ctx.ChangeNotifications));
    }
    else
    {
        world->AddComponentImmediate(ctx.Entity, after);
        NotifyChanged(ctx.ChangeNotifications, world, ctx.Entity, false);
    }
    if (refresh && ctx.RequestInspectorRefresh)
        ctx.RequestInspectorRefresh();
}

void PreviewComponent(const InspectorContext& ctx, Components::GroundsSurface after)
{
    ECS::World* world = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
    if (!world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
        return;
    SanitizeGroundsSurfaceComponent(after);
    after.Revision = after.Revision + 1u;
    world->AddComponentImmediate(ctx.Entity, after);
    NotifyChanged(ctx.ChangeNotifications, world, ctx.Entity, true);
}

void RestorePreview(const InspectorContext& ctx, const Components::GroundsSurface& original)
{
    ECS::World* world = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
    if (!world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
        return;
    world->AddComponentImmediate(ctx.Entity, original);
    NotifyChanged(ctx.ChangeNotifications, world, ctx.Entity, false);
}

} // namespace

void BuildGroundsJsInspector(const InspectorContext& ctx)
{
    ECS::World* world = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
    if (!ctx.Parent || !world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
        return;
    const auto* comp = world->GetComponent<Components::GroundsSurface>(ctx.Entity);
    if (!comp)
        return;

    const Components::GroundsSurface snapshot = *comp;

    // Surface catalog dropdown (all 58 GroundsJS surfaces)
    {
        UIElement* row = InspectorUI::AddRow(ctx.Parent);
        InspectorUI::AddLabel(row, "Surface", "Choose from all 58 GroundsJS procedural surface presets.");
        UIElement* cell = InspectorUI::AddFieldContainer(row);
        auto dd = std::make_unique<Dropdown>();
        dd->AddClass("inspector-dropdown");
        std::vector<Dropdown::Option> opts;
        const std::size_t count = GetGroundSurfaceCount();
        opts.reserve(count);
        for (std::size_t i = 0; i < count; ++i)
        {
            const GroundSurfaceDescriptor& desc = GetGroundSurface(i);
            opts.push_back({std::to_string(i), std::string(desc.Title)});
        }
        const int selected = std::clamp(static_cast<int>(snapshot.Surface), 0, static_cast<int>(count) - 1);
        dd->SetOptions(opts, selected);
        dd->SetOnValueChanged([ctx, snapshot](const std::string& val) {
            try
            {
                const int idx = std::clamp(std::stoi(val), 0, static_cast<int>(kGroundSurfaceCount) - 1);
                const GroundSurfaceDescriptor& desc = GetGroundSurface(static_cast<std::size_t>(idx));
                Components::GroundsSurface next = snapshot;
                next.Surface = static_cast<uint8_t>(desc.Id);
                next.Reactive = static_cast<uint8_t>(desc.RecommendedReactive);
                next.Depth = GetSoilParameters(desc.RecommendedReactive).Depth;
                CommitComponent(ctx, snapshot, next, "Change Ground Surface", true);
            }
            catch (...)
            {
            }
        });
        cell->AddChild(std::move(dd));
    }

    // Reactive material dropdown
    {
        UIElement* row = InspectorUI::AddRow(ctx.Parent);
        InspectorUI::AddLabel(row, "Reactive Soil", "Deformable material response for footprints and wheel ruts.");
        UIElement* cell = InspectorUI::AddFieldContainer(row);
        auto dd = std::make_unique<Dropdown>();
        dd->AddClass("inspector-dropdown");
        std::vector<Dropdown::Option> opts;
        opts.reserve(static_cast<std::size_t>(ReactiveMaterial::Count));
        for (uint8_t i = 0; i < static_cast<uint8_t>(ReactiveMaterial::Count); ++i)
        {
            opts.push_back({std::to_string(i), GetReactiveMaterialLabel(static_cast<ReactiveMaterial>(i))});
        }
        const int selected = std::clamp(static_cast<int>(snapshot.Reactive), 0,
                                        static_cast<int>(ReactiveMaterial::Count) - 1);
        dd->SetOptions(opts, selected);
        dd->SetOnValueChanged([ctx, snapshot](const std::string& val) {
            try
            {
                const int idx = std::clamp(std::stoi(val), 0, static_cast<int>(ReactiveMaterial::Count) - 1);
                Components::GroundsSurface next = snapshot;
                next.Reactive = static_cast<uint8_t>(idx);
                next.Depth = GetSoilParameters(static_cast<ReactiveMaterial>(idx)).Depth;
                CommitComponent(ctx, snapshot, next, "Change Reactive Soil", true);
            }
            catch (...)
            {
            }
        });
        cell->AddChild(std::move(dd));
    }

    // Quality tier dropdown
    {
        UIElement* row = InspectorUI::AddRow(ctx.Parent);
        InspectorUI::AddLabel(row, "Quality", "Mesh subdivision and deformation grid quality.");
        UIElement* cell = InspectorUI::AddFieldContainer(row);
        auto dd = std::make_unique<Dropdown>();
        dd->AddClass("inspector-dropdown");
        std::vector<Dropdown::Option> opts;
        opts.reserve(static_cast<std::size_t>(QualityTier::Count));
        for (uint8_t i = 0; i < static_cast<uint8_t>(QualityTier::Count); ++i)
        {
            opts.push_back({std::to_string(i), GetQualityTierLabel(static_cast<QualityTier>(i))});
        }
        const int selected = std::clamp(static_cast<int>(snapshot.Quality), 0,
                                        static_cast<int>(QualityTier::Count) - 1);
        dd->SetOptions(opts, selected);
        dd->SetOnValueChanged([ctx, snapshot](const std::string& val) {
            try
            {
                const int idx = std::clamp(std::stoi(val), 0, static_cast<int>(QualityTier::Count) - 1);
                Components::GroundsSurface next = snapshot;
                next.Quality = static_cast<uint8_t>(idx);
                CommitComponent(ctx, snapshot, next, "Change Ground Quality", false);
            }
            catch (...)
            {
            }
        });
        cell->AddChild(std::move(dd));
    }

    // Seed field
    {
        auto field = std::make_unique<IntField>();
        field->SetValueWithoutNotify(static_cast<int>(snapshot.Seed));
        field->SetOnValueChanged([ctx, snapshot](const int& v) {
            Components::GroundsSurface next = snapshot;
            next.Seed = static_cast<uint32_t>(std::max(0, v));
            CommitComponent(ctx, snapshot, next, "Edit Ground Seed");
        });
        InspectorUI::AddFieldRow(ctx.Parent, "Seed", std::move(field),
                                 "Deterministic seed for terrain relief and fracture noise.");
    }

    // Live-preview float slider helper with single-undo-step commit and cancel restoration.
    auto addFloatRow = [&](const char* label, float current, float low, float high,
                           const char* tooltip, const char* unit, auto setter) {
        auto initial = std::make_shared<Components::GroundsSurface>(snapshot);
        auto dragging = std::make_shared<bool>(false);
        auto onPreview = [ctx, setter, initial, dragging](float value) {
            ECS::World* w = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
            if (!w || !w->IsValid(ctx.Entity))
                return;
            const auto* cur = w->GetComponent<Components::GroundsSurface>(ctx.Entity);
            if (!cur)
                return;
            if (!*dragging)
            {
                *initial = *cur;
                *dragging = true;
            }
            Components::GroundsSurface next = *initial;
            setter(next, value);
            PreviewComponent(ctx, next);
        };
        auto onCommit = [ctx, label, setter, initial, dragging](float value) {
            ECS::World* w = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
            if (!w || !w->IsValid(ctx.Entity))
                return;
            const auto* cur = w->GetComponent<Components::GroundsSurface>(ctx.Entity);
            if (!cur)
                return;
            const Components::GroundsSurface before = *dragging ? *initial : *cur;
            *dragging = false;
            Components::GroundsSurface next = before;
            setter(next, value);
            CommitComponent(ctx, before, next, std::string("Edit Ground ") + label);
        };
        auto row = InspectorDrag::AddFloatSliderRow(
            ctx.Parent, label, current, low, high, onPreview, onCommit, tooltip, unit);
        Slider* sliderPtr = row.Slider;
        FloatField* fieldPtr = row.ValueField;
        sliderPtr->SetOnCancel([ctx, initial, dragging, sliderPtr, fieldPtr]() {
            if (!*dragging)
                return;
            *dragging = false;
            fieldPtr->SetValueWithoutNotify(sliderPtr->GetValue());
            RestorePreview(ctx, *initial);
        });
        InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, current);
    };

    addFloatRow("Size X", snapshot.SizeX, 2.0f, 32.0f, "Patch width along X.", "m",
                [](Components::GroundsSurface& c, float v) { c.SizeX = v; });
    addFloatRow("Size Z", snapshot.SizeZ, 2.0f, 32.0f, "Patch length along Z.", "m",
                [](Components::GroundsSurface& c, float v) { c.SizeZ = v; });
    addFloatRow("Depth", snapshot.Depth, 0.04f, 1.0f, "Maximum deformable bed depth.", "m",
                [](Components::GroundsSurface& c, float v) { c.Depth = v; });
    addFloatRow("Relief", snapshot.Relief, 0.0f, 2.0f, "Procedural drift and surface undulation amplitude.", nullptr,
                [](Components::GroundsSurface& c, float v) { c.Relief = v; });
    addFloatRow("Wetness", snapshot.Wetness, 0.0f, 1.0f, "Surface moisture darkening and roughness drop.", nullptr,
                [](Components::GroundsSurface& c, float v) { c.Wetness = v; });
    addFloatRow("Wear", snapshot.Wear, 0.0f, 1.0f, "Traffic polish and surface wear modulation.", nullptr,
                [](Components::GroundsSurface& c, float v) { c.Wear = v; });
    addFloatRow("Snowfall", snapshot.Snowfall, 0.0f, 0.1f, "Refill accumulation rate for snow depressions.", "m/s",
                [](Components::GroundsSurface& c, float v) { c.Snowfall = v; });
    addFloatRow("Wind", snapshot.Wind, 0.0f, 1.0f, "Wind transport refill strength for snow and sand.", nullptr,
                [](Components::GroundsSurface& c, float v) { c.Wind = v; });

    auto addToggleRow = [&](const char* label, bool initial, const char* tooltip, auto setter) {
        UIElement* row = InspectorUI::AddRow(ctx.Parent);
        InspectorUI::AddLabel(row, label, tooltip);
        UIElement* cell = InspectorUI::AddFieldContainer(row);
        auto toggle = std::make_unique<Toggle>();
        toggle->SetChecked(initial);
        toggle->SetOnValueChanged([ctx, label, setter](const bool& v) {
            ECS::World* w = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
            if (!w || !w->IsValid(ctx.Entity))
                return;
            const auto* cur = w->GetComponent<Components::GroundsSurface>(ctx.Entity);
            if (!cur)
                return;
            Components::GroundsSurface next = *cur;
            setter(next, v);
            CommitComponent(ctx, *cur, next, std::string("Toggle Ground ") + label);
        });
        cell->AddChild(std::move(toggle));
    };

    addToggleRow("Reactive Deformation", snapshot.ReactiveEnabled,
                 "Enable heightfield deformation solver.",
                 [](Components::GroundsSurface& c, bool v) { c.ReactiveEnabled = v; });
    addToggleRow("Preview Footprints", snapshot.PreviewFootprints,
                 "Stamp a sample walking trail onto the reactive bed.",
                 [](Components::GroundsSurface& c, bool v) { c.PreviewFootprints = v; });
    addToggleRow("Preview Wheel Ruts", snapshot.PreviewRuts,
                 "Stamp paired tyre ruts across the reactive bed.",
                 [](Components::GroundsSurface& c, bool v) { c.PreviewRuts = v; });
    addToggleRow("Casts Shadows", snapshot.CastsShadows,
                 "Allow this ground patch to cast shadows.",
                 [](Components::GroundsSurface& c, bool v) { c.CastsShadows = v; });
}

} // namespace GameEngine::GroundsJs
