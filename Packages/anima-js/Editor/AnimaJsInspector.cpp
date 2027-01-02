#include "AnimaJsInspector.h"

#include "AnimaJsAssetCache.h"
#include "AnimaJsCatalog.h"
#include "AnimaJsComponent.h"
#include "AnimaJsThumbnailCache.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "EditorChangeNotifications.h"
#include "InspectorRegistry.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "Types/ParseNumber.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/IntField.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/Slider.h"
#include "UI/Controls/Toggle.h"
#include "UndoRedo/IEditorCommand.h"
#include "UndoRedo/UndoRedoService.h"

#include <algorithm>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

namespace GameEngine::AnimaJs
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
    ev.componentType = ECS::GetComponentTypeId<Components::AnimaCreature>();
    ev.kind = preview ? Editor::EditorChangeNotifications::ChangeKind::Preview
                      : Editor::EditorChangeNotifications::ChangeKind::Commit;
    notifications->NotifyComponentChanged(ev);
}

class ModifyAnimaCreatureCommand final : public Editor::IEditorCommand
{
public:
    ModifyAnimaCreatureCommand(ECS::World* world,
                               ECS::EntityHandle entity,
                               Components::AnimaCreature before,
                               Components::AnimaCreature after,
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
    void Apply(const Components::AnimaCreature& value)
    {
        if (!m_World || !m_Entity.IsValid() || !m_World->IsValid(m_Entity))
            return;
        m_World->AddComponentImmediate(m_Entity, value);
        NotifyChanged(m_Notifications, m_World, m_Entity, false);
    }

    ECS::World* m_World = nullptr;
    ECS::EntityHandle m_Entity{};
    Components::AnimaCreature m_Before{};
    Components::AnimaCreature m_After{};
    std::string m_Label;
    Editor::EditorChangeNotifications* m_Notifications = nullptr;
};

void CommitComponent(const InspectorContext& ctx,
                     const Components::AnimaCreature& before,
                     Components::AnimaCreature after,
                     const std::string& label,
                     bool refresh = false)
{
    ECS::World* world = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
    if (!world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
        return;
    SanitizeAnimaCreature(after);
    if (after == before)
        return;
    after.Revision = before.Revision + 1u;

    if (ctx.Undo)
    {
        ctx.Undo->Execute(std::make_unique<ModifyAnimaCreatureCommand>(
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

void PreviewComponent(const InspectorContext& ctx, Components::AnimaCreature after)
{
    ECS::World* world = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
    if (!world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
        return;
    SanitizeAnimaCreature(after);
    world->AddComponentImmediate(ctx.Entity, after);
    NotifyChanged(ctx.ChangeNotifications, world, ctx.Entity, true);
}

std::string FormatSpeciesInfoCard(const SpeciesInfo& sp,
                                  const Components::AnimaCreature& comp,
                                  const AnimaSpeciesAssetQuery& assetQuery)
{
    const ArchetypeProportions arch = GetArchetypeProportions(sp);
    const PackInfo& pack = GetPackInfo(sp.Pack);
    char line1[192]{};
    std::snprintf(line1, sizeof(line1), "%s (%s) — %s · %s",
                  sp.Name, sp.Latin, KindToString(sp.Kind),
                  pack.DisplayName && pack.DisplayName[0] ? pack.DisplayName : pack.Key);

    char line2[192]{};
    if (sp.Kind == AnimalKind::Bird)
    {
        std::snprintf(line2, sizeof(line2), "Length %.2f m · Wingspan %.2f m · Wingbeat %.1f Hz",
                      sp.LengthMeters, sp.SpanMeters, sp.WingbeatHz);
    }
    else
    {
        std::snprintf(line2, sizeof(line2), "Motion: %s · Length %.2f m · %u legs",
                      MotionToString(sp.Motion), arch.BodyLength, static_cast<unsigned>(arch.LegCount));
    }

    std::string habitats;
    const HabitatRule& rule = GetHabitatRule(sp.Index);
    for (uint8_t b = 0u; b < static_cast<uint8_t>(AnimalBiome::Count); ++b)
    {
        if ((rule.BiomeMask & static_cast<uint16_t>(1u << b)) != 0u)
        {
            if (!habitats.empty())
                habitats += ", ";
            habitats += BiomeToString(static_cast<AnimalBiome>(b));
        }
    }

    std::string modelLine;
    switch (assetQuery.State)
    {
        case AnimaAssetState::Ready:
            if (assetQuery.Asset && assetQuery.Asset->IsSculpted)
            {
                modelLine = "Model: Upstream Sculpted GLB (textured, " +
                            std::to_string(assetQuery.Asset->TotalVertices) + " verts)";
            }
            else if (assetQuery.Asset)
            {
                modelLine = "Model: Upstream GLB (" +
                            std::to_string(assetQuery.Asset->TotalVertices) + " verts, vertex colors)";
            }
            else
            {
                modelLine = "Model: Upstream GLB (ready)";
            }
            break;
        case AnimaAssetState::Downloading:
            modelLine = "Model: Downloading " + assetQuery.SourceFileName + " from lucia-engine/animaJS...";
            break;
        case AnimaAssetState::Failed:
            modelLine = "Model: Procedural fallback (download failed: " +
                        (assetQuery.ErrorMessage.empty() ? std::string("unknown error") : assetQuery.ErrorMessage) + ")";
            break;
        case AnimaAssetState::NotRequested:
        default:
            modelLine = "Model: Procedural fallback (" + assetQuery.SourceFileName +
                        (comp.PreferSculpted && HasSculptedVariant(sp.Key) ? " sculpt" : "") +
                        " downloads on demand)";
            break;
    }

    std::string out = std::string(line1) + "\n" + line2;
    if (!habitats.empty())
        out += "\nHabitats: " + habitats;
    out += "\n" + modelLine;
    return out;
}

} // namespace

void BuildAnimaCreatureInspector(const InspectorContext& ctx)
{
    ECS::World* world = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
    if (!ctx.Parent || !world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
        return;
    const auto* comp = world->GetComponent<Components::AnimaCreature>(ctx.Entity);
    if (!comp)
        return;

    const Components::AnimaCreature snapshot = *comp;
    const SpeciesInfo& currentSpecies = GetSpeciesByIndex(snapshot.SpeciesIndex);

    // Species dropdown (all 329 species with 144x96 3D preview thumbnails)
    {
        WarmSpeciesThumbnails();
        UIElement* row = InspectorUI::AddRow(ctx.Parent);
        InspectorUI::AddLabel(row, "Species", "Select any of the 329 animaJS wildlife species.");
        UIElement* cell = InspectorUI::AddFieldContainer(row);
        auto dd = std::make_unique<Dropdown>();
        dd->AddClass("inspector-dropdown");
        dd->SetMode(Dropdown::Mode::Ui);

        const auto catalog = GetSpeciesCatalog();
        std::vector<Dropdown::Option> opts;
        opts.reserve(catalog.size());
        for (const SpeciesInfo& sp : catalog)
        {
            Dropdown::Option opt{};
            opt.value = std::to_string(sp.Index);
            opt.label = sp.Name;
            opt.description = std::string(sp.Latin) + " · " + KindToString(sp.Kind);
            opt.picturePath = GetOrRenderSpeciesThumbnailPath(sp.Index);
            opts.push_back(std::move(opt));
        }
        const int selected = std::clamp(static_cast<int>(snapshot.SpeciesIndex),
                                        0,
                                        static_cast<int>(catalog.size()) - 1);
        dd->SetOptions(opts, selected);
        dd->SetOnValueChanged([ctx](const std::string& val) {
            ECS::World* w = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
            if (!w || !w->IsValid(ctx.Entity)) return;
            const auto* cur = w->GetComponent<Components::AnimaCreature>(ctx.Entity);
            if (!cur) return;
            const auto parsed = ParseInt(val);
            if (!parsed.has_value()) return;
            const int idx = std::clamp(static_cast<int>(*parsed), 0, static_cast<int>(GetSpeciesCount()) - 1);
            Components::AnimaCreature next = *cur;
            next.SpeciesIndex = static_cast<uint16_t>(idx);
            CommitComponent(ctx, *cur, next, "Change Anima Species", true);
        });
        cell->AddChild(std::move(dd));
    }

    // Taxonomy, habitat & upstream GLB status as a native Inspector info card
    const AnimaSpeciesAssetQuery assetQuery =
        AnimaJsAssetCache::Get().GetSpeciesAsset(snapshot.SpeciesIndex,
                                                 snapshot.PreferSculpted,
                                                 /*allowNetworkDownload=*/false);
    InspectorUI::AddInfoCard(ctx.Parent, FormatSpeciesInfoCard(currentSpecies, snapshot, assetQuery));

    // Optional download/retry control (neutral styling) when GLB is missing or failed
    if (assetQuery.State == AnimaAssetState::Failed || assetQuery.State == AnimaAssetState::NotRequested)
    {
        UIElement* row = InspectorUI::AddRow(ctx.Parent);
        InspectorUI::AddLabel(row, "Upstream Model", "Download GLB pack from lucia-engine/animaJS into local cache.");
        UIElement* cell = InspectorUI::AddFieldContainer(row);
        auto btn = std::make_unique<Button>();
        btn->SetText(assetQuery.State == AnimaAssetState::Failed ? "Retry Download" : "Download Pack");
        btn->SetOnClick([ctx](UIEvent&) {
            ECS::World* w = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
            if (!w || !w->IsValid(ctx.Entity)) return;
            const auto* cur = w->GetComponent<Components::AnimaCreature>(ctx.Entity);
            if (!cur) return;
            AnimaJsAssetCache::Get().RetrySpeciesDownload(cur->SpeciesIndex, cur->PreferSculpted);
            Components::AnimaCreature next = *cur;
            next.Revision = cur->Revision + 1u;
            CommitComponent(ctx, *cur, next, "Download Anima GLB Pack", true);
        });
        cell->AddChild(std::move(btn));
    }

    // Sculpted textured hero toggle for the 12 supported species
    if (HasSculptedVariant(currentSpecies.Key))
    {
        UIElement* row = InspectorUI::AddRow(ctx.Parent);
        InspectorUI::AddLabel(row, "Sculpted Textured Model",
                              "Use the high-detail textured hero GLB from extras/sculpts/ when available.");
        UIElement* cell = InspectorUI::AddFieldContainer(row);
        auto toggle = std::make_unique<Toggle>();
        toggle->SetChecked(snapshot.PreferSculpted);
        toggle->SetOnValueChanged([ctx](const bool& v) {
            ECS::World* w = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
            if (!w || !w->IsValid(ctx.Entity)) return;
            const auto* cur = w->GetComponent<Components::AnimaCreature>(ctx.Entity);
            if (!cur) return;
            Components::AnimaCreature next = *cur;
            next.PreferSculpted = v;
            CommitComponent(ctx, *cur, next, "Toggle Anima Sculpted Model", true);
        });
        cell->AddChild(std::move(toggle));
    }

    // Activity dropdown
    {
        UIElement* row = InspectorUI::AddRow(ctx.Parent);
        InspectorUI::AddLabel(row, "Activity", "Motion mode (Auto uses species default activity).");
        UIElement* cell = InspectorUI::AddFieldContainer(row);
        auto dd = std::make_unique<Dropdown>();
        dd->AddClass("inspector-dropdown");
        std::vector<Dropdown::Option> opts;
        for (int i = 0; i < static_cast<int>(AnimalActivity::Count); ++i)
            opts.push_back({std::to_string(i), ActivityToString(static_cast<AnimalActivity>(i))});
        dd->SetOptions(opts, std::clamp(static_cast<int>(snapshot.Activity), 0, static_cast<int>(AnimalActivity::Count) - 1));
        dd->SetOnValueChanged([ctx](const std::string& val) {
            ECS::World* w = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
            if (!w || !w->IsValid(ctx.Entity)) return;
            const auto* cur = w->GetComponent<Components::AnimaCreature>(ctx.Entity);
            if (!cur) return;
            const auto parsed = ParseInt(val);
            if (!parsed.has_value()) return;
            const int idx = std::clamp(static_cast<int>(*parsed), 0, static_cast<int>(AnimalActivity::Count) - 1);
            Components::AnimaCreature next = *cur;
            next.Activity = static_cast<uint8_t>(idx);
            CommitComponent(ctx, *cur, next, "Change Anima Activity");
        });
        cell->AddChild(std::move(dd));
    }

    // Detail Level dropdown
    {
        UIElement* row = InspectorUI::AddRow(ctx.Parent);
        InspectorUI::AddLabel(row, "Detail Level", "Procedural mesh tessellation quality.");
        UIElement* cell = InspectorUI::AddFieldContainer(row);
        auto dd = std::make_unique<Dropdown>();
        dd->AddClass("inspector-dropdown");
        std::vector<Dropdown::Option> opts;
        for (int i = 0; i < static_cast<int>(AnimalDetailLevel::Count); ++i)
            opts.push_back({std::to_string(i), DetailLevelToString(static_cast<AnimalDetailLevel>(i))});
        dd->SetOptions(opts, std::clamp(static_cast<int>(snapshot.DetailLevel), 0, static_cast<int>(AnimalDetailLevel::Count) - 1));
        dd->SetOnValueChanged([ctx](const std::string& val) {
            ECS::World* w = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
            if (!w || !w->IsValid(ctx.Entity)) return;
            const auto* cur = w->GetComponent<Components::AnimaCreature>(ctx.Entity);
            if (!cur) return;
            const auto parsed = ParseInt(val);
            if (!parsed.has_value()) return;
            const int idx = std::clamp(static_cast<int>(*parsed), 0, static_cast<int>(AnimalDetailLevel::Count) - 1);
            Components::AnimaCreature next = *cur;
            next.DetailLevel = static_cast<uint8_t>(idx);
            CommitComponent(ctx, *cur, next, "Change Anima Detail Level");
        });
        cell->AddChild(std::move(dd));
    }

    // Seed field
    {
        auto field = std::make_unique<IntField>();
        field->SetValueWithoutNotify(static_cast<int>(snapshot.Seed));
        field->SetOnValueChanged([ctx](const int& v) {
            ECS::World* w = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
            if (!w || !w->IsValid(ctx.Entity)) return;
            const auto* cur = w->GetComponent<Components::AnimaCreature>(ctx.Entity);
            if (!cur) return;
            Components::AnimaCreature next = *cur;
            next.Seed = static_cast<uint32_t>(std::max(0, v));
            CommitComponent(ctx, *cur, next, "Edit Anima Seed");
        });
        InspectorUI::AddFieldRow(ctx.Parent, "Seed", std::move(field),
                                 "Deterministic phase jitter seed for flocks and swarms.");
    }

    // Live-preview float slider with single-undo-step commit and SetOnCancel rollback.
    auto addFloatRow = [&](const char* label, float current, float defaultValue, float low, float high,
                           const char* tooltip, auto setter) {
        auto initial = std::make_shared<Components::AnimaCreature>(snapshot);
        auto dragging = std::make_shared<bool>(false);

        auto onPreview = [ctx, setter, initial, dragging](float value) {
            ECS::World* w = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
            if (!w || !w->IsValid(ctx.Entity)) return;
            const auto* cur = w->GetComponent<Components::AnimaCreature>(ctx.Entity);
            if (!cur) return;
            if (!*dragging)
            {
                *initial = *cur;
                *dragging = true;
            }
            Components::AnimaCreature next = *cur;
            setter(next, value);
            PreviewComponent(ctx, next);
        };

        auto onCommit = [ctx, label, setter, initial, dragging](float value) {
            ECS::World* w = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
            if (!w || !w->IsValid(ctx.Entity)) return;
            const auto* cur = w->GetComponent<Components::AnimaCreature>(ctx.Entity);
            if (!cur) return;
            const Components::AnimaCreature before = *dragging ? *initial : *cur;
            *dragging = false;
            Components::AnimaCreature next = before;
            setter(next, value);
            CommitComponent(ctx, before, next, std::string("Edit Anima ") + label);
        };

        auto row = InspectorDrag::AddFloatSliderRow(
            ctx.Parent, label, current, low, high, onPreview, onCommit, tooltip);
        if (row.Slider)
        {
            row.Slider->SetOnCancel([ctx, initial, dragging]() {
                if (!*dragging)
                    return;
                *dragging = false;
                PreviewComponent(ctx, *initial);
            });
        }
        InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, defaultValue);
    };

    addFloatRow("Scale", snapshot.Scale, 1.0f, 0.1f, 10.0f,
                "Uniform creature scale multiplier.",
                [](Components::AnimaCreature& c, float v) { c.Scale = v; });
    addFloatRow("Animation Speed", snapshot.AnimationSpeed, 1.0f, 0.0f, 4.0f,
                "Playback speed multiplier for gait and wing cycles.",
                [](Components::AnimaCreature& c, float v) { c.AnimationSpeed = v; });
    addFloatRow("Phase (s)", snapshot.Phase, 0.0f, 0.0f, 20.0f,
                "Current animation phase time in seconds.",
                [](Components::AnimaCreature& c, float v) { c.Phase = v; });
    addFloatRow("Wingbeat Scale", snapshot.WingbeatScale, 1.0f, 0.25f, 3.0f,
                "Multiplier applied to species wingbeat or swim frequency.",
                [](Components::AnimaCreature& c, float v) { c.WingbeatScale = v; });
    addFloatRow("Wing Spread", snapshot.WingSpread, 1.0f, 0.0f, 1.6f,
                "Openness of wing panels during flight or display.",
                [](Components::AnimaCreature& c, float v) { c.WingSpread = v; });
    addFloatRow("Stride Amplitude", snapshot.StrideAmplitude, 1.0f, 0.0f, 2.0f,
                "Amplitude of leg swing, hop arc, or spine undulation.",
                [](Components::AnimaCreature& c, float v) { c.StrideAmplitude = v; });
    addFloatRow("Gait Duty", snapshot.GaitDuty, 0.62f, 0.35f, 0.88f,
                "Fraction of each stride cycle each foot remains planted.",
                [](Components::AnimaCreature& c, float v) { c.GaitDuty = v; });
    addFloatRow("Body Tilt (rad)", snapshot.BodyTilt, 0.0f, -0.8f, 0.8f,
                "Base pitch offset of the body axis.",
                [](Components::AnimaCreature& c, float v) { c.BodyTilt = v; });
    addFloatRow("Tail Sway", snapshot.TailSway, 1.0f, 0.0f, 2.0f,
                "Amplitude multiplier for procedural tail motion.",
                [](Components::AnimaCreature& c, float v) { c.TailSway = v; });
    addFloatRow("Tint Red", snapshot.ColorTintR, 1.0f, 0.0f, 1.5f,
                "Red channel tint multiplier.",
                [](Components::AnimaCreature& c, float v) { c.ColorTintR = v; });
    addFloatRow("Tint Green", snapshot.ColorTintG, 1.0f, 0.0f, 1.5f,
                "Green channel tint multiplier.",
                [](Components::AnimaCreature& c, float v) { c.ColorTintG = v; });
    addFloatRow("Tint Blue", snapshot.ColorTintB, 1.0f, 0.0f, 1.5f,
                "Blue channel tint multiplier.",
                [](Components::AnimaCreature& c, float v) { c.ColorTintB = v; });
    addFloatRow("Roughness", snapshot.Roughness, 0.68f, 0.04f, 1.0f,
                "Surface roughness for the procedural creature material.",
                [](Components::AnimaCreature& c, float v) { c.Roughness = v; });
    addFloatRow("Metallic", snapshot.Metallic, 0.0f, 0.0f, 1.0f,
                "Metallic sheen for chitin, plumage, or scales.",
                [](Components::AnimaCreature& c, float v) { c.Metallic = v; });

    auto addToggleRow = [&](const char* label, bool initial, const char* tooltip, auto setter) {
        UIElement* row = InspectorUI::AddRow(ctx.Parent);
        InspectorUI::AddLabel(row, label, tooltip);
        UIElement* cell = InspectorUI::AddFieldContainer(row);
        auto toggle = std::make_unique<Toggle>();
        toggle->SetChecked(initial);
        toggle->SetOnValueChanged([ctx, label, setter](const bool& v) {
            ECS::World* w = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
            if (!w || !w->IsValid(ctx.Entity)) return;
            const auto* cur = w->GetComponent<Components::AnimaCreature>(ctx.Entity);
            if (!cur) return;
            Components::AnimaCreature next = *cur;
            setter(next, v);
            CommitComponent(ctx, *cur, next, std::string("Toggle Anima ") + label);
        });
        cell->AddChild(std::move(toggle));
    };

    addToggleRow("Playing", snapshot.Playing,
                 "Advance animation phase automatically during extraction updates.",
                 [](Components::AnimaCreature& c, bool v) { c.Playing = v; });
    addToggleRow("Casts Shadows", snapshot.CastsShadows,
                 "Include this creature mesh in shadow maps.",
                 [](Components::AnimaCreature& c, bool v) { c.CastsShadows = v; });
}

} // namespace GameEngine::AnimaJs
