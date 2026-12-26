#include "GarmentClothInspector.h"

#include "GarmentCloth.h"
#include "GarmentClothComponent.h"

#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "EditorChangeNotifications.h"
#include "InspectorRegistry.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "Types/FormatNumber.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Foldout.h"
#include "UI/Controls/Label.h"
#include "UndoRedo/UndoRedoService.h"

#include <algorithm>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::GarmentCloth
{
namespace
{

using Comp = Components::GarmentCloth;
using History = Editor::UndoRedoService;
using Snapshot = History::SnapshotTarget::Snapshot;

bool& SectionExpandedState(std::string_view key, bool expandedByDefault)
{
    static std::map<std::string, bool, std::less<>> s_Flags;
    if (auto it = s_Flags.find(key); it != s_Flags.end())
        return it->second;
    return s_Flags.emplace(std::string(key), expandedByDefault).first->second;
}

Foldout* AddNativeSection(UIElement* parent, std::string_view key, std::string_view title,
                          bool expandedByDefault)
{
    if (!parent)
        return nullptr;

    const std::string fullKey = "GarmentCloth/" + std::string(key);
    bool& expanded = SectionExpandedState(fullKey, expandedByDefault);

    auto section = std::make_unique<Foldout>();
    Foldout* raw = section.get();
    raw->SetTitle(std::string(title));
    raw->AddClass("rp-foldout");
    raw->AddClass("inspector-component-section");
    if (UIElement* titleEl = InspectorDrag::FindChildByClass(raw->GetHeader(), "foldout-title"))
        titleEl->AddClass("inspector-component-section-title");
    raw->SetExpanded(expanded);
    raw->SetOnExpandedChanged([&expanded](Foldout&, bool nowExpanded) { expanded = nowExpanded; });
    parent->AddChild(std::move(section));
    return raw;
}

ECS::World* ResolveWorld(const InspectorContext& ctx)
{
    return ctx.GetWorld ? ctx.GetWorld() : ctx.World;
}

GarmentClothSettings ToSettings(const Comp& comp)
{
    GarmentClothSettings settings{};
    settings.Preset = static_cast<GarmentPreset>(std::clamp(static_cast<int>(comp.Preset), 0, 3));
    settings.HandleCount = comp.HandleCount;
    settings.VbdIterations = comp.VbdIterations;
    settings.StretchStiffness = comp.StretchStiffness;
    settings.ContactRadius = comp.ContactRadius;
    settings.PatternMinAngleDegrees = comp.PatternMinAngleDegrees;
    settings.PatternMaxArea = comp.PatternMaxArea;
    settings.IncludeDartSeams = comp.IncludeDartSeams;
    settings.EnableHandProbe = comp.EnableHandProbe;
    settings.HandProbeStrength = comp.HandProbeStrength;
    settings.Sanitize();
    return settings;
}

GarmentClothTelemetry ComputePreviewTelemetry(const Comp& comp)
{
    GarmentClothSession session;
    session.Rebuild(ToSettings(comp));
    session.StepSimulation(1.0f / 60.0f);
    return session.GetTelemetry();
}

struct ComponentEditTarget
{
    ECS::World* World = nullptr;
    ECS::EntityHandle Entity{};
    Editor::EditorChangeNotifications* Notifications = nullptr;
    std::function<void()> OnAfterChange;

    bool IsValid() const
    {
        return World && Entity.IsValid() && World->IsValid(Entity) && World->HasComponent<Comp>(Entity);
    }

    static bool Capture(const ComponentEditTarget& target, Snapshot& bytes)
    {
        if (!target.IsValid())
            return false;
        const Comp* comp = target.World->GetComponent<Comp>(target.Entity);
        if (!comp)
            return false;
        bytes.resize(sizeof(Comp));
        std::memcpy(bytes.data(), comp, sizeof(Comp));
        return true;
    }

    static bool Restore(const ComponentEditTarget& target, const Snapshot& bytes)
    {
        if (!target.IsValid() || bytes.size() != sizeof(Comp))
            return false;
        Comp restored{};
        std::memcpy(&restored, bytes.data(), sizeof(Comp));
        target.World->AddComponentImmediate(target.Entity, restored);
        return true;
    }

    static void Notify(const ComponentEditTarget& target, Editor::EditChangeKind kind)
    {
        if (target.Notifications)
            target.Notifications->NotifyComponentChange<Comp>(target.World, target.Entity, kind);
        if (target.OnAfterChange)
            target.OnAfterChange();
    }
};

void ApplyImmediateChange(const InspectorContext& ctx,
                          const std::string& label,
                          const std::function<void(Comp&)>& mutate,
                          const std::function<void()>& refreshReadout)
{
    ECS::World* world = ResolveWorld(ctx);
    if (!world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
        return;
    const Comp* existing = world->GetComponent<Comp>(ctx.Entity);
    if (!existing)
        return;

    auto write = [&]() {
        Comp next = *existing;
        mutate(next);
        world->AddComponentImmediate(ctx.Entity, next);
    };

    if (!ctx.Undo)
    {
        write();
        if (ctx.ChangeNotifications)
            ctx.ChangeNotifications->NotifyComponentCommit<Comp>(world, ctx.Entity);
        if (refreshReadout)
            refreshReadout();
        return;
    }

    ComponentEditTarget target{world, ctx.Entity, ctx.ChangeNotifications, refreshReadout};
    auto edit = ctx.Undo->BeginInteractiveEdit(
        label,
        History::SnapshotTarget(target, ComponentEditTarget::Capture,
                                ComponentEditTarget::Restore, ComponentEditTarget::Notify));
    if (!edit)
    {
        write();
        ComponentEditTarget::Notify(target, Editor::EditChangeKind::Commit);
        return;
    }
    write();
    edit.Commit();
}

void AddFloatSlider(UIElement* parent,
                    const InspectorContext& ctx,
                    const std::string& label,
                    float initial,
                    float minValue,
                    float maxValue,
                    float defaultValue,
                    const char* tooltip,
                    const char* unit,
                    std::function<void(Comp&, float)> setter,
                    std::function<void()> refreshReadout,
                    bool rebuildOnCommitOnly = false)
{
    auto edit = std::make_shared<History::InteractiveEdit>();
    auto apply = [ctx, edit, label, setter, refreshReadout, rebuildOnCommitOnly](float value, bool commit) {
        ECS::World* world = ResolveWorld(ctx);
        if (!world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
            return;
        if (!world->HasComponent<Comp>(ctx.Entity))
            return;

        auto writeValue = [world, entity = ctx.Entity, setter, value]() {
            if (const Comp* current = world->GetComponent<Comp>(entity))
            {
                Comp next = *current;
                setter(next, value);
                world->AddComponentImmediate(entity, next);
            }
        };

        const std::function<void()> onNotify = (commit || !rebuildOnCommitOnly) ? refreshReadout : std::function<void()>{};

        if (!ctx.Undo)
        {
            writeValue();
            if (ctx.ChangeNotifications)
            {
                ctx.ChangeNotifications->NotifyComponentChange<Comp>(
                    world, ctx.Entity, commit ? Editor::EditChangeKind::Commit : Editor::EditChangeKind::Preview);
            }
            if (onNotify)
                onNotify();
            return;
        }

        ComponentEditTarget target{world, ctx.Entity, ctx.ChangeNotifications, onNotify};
        if (!*edit)
        {
            *edit = ctx.Undo->BeginInteractiveEdit(
                "Change " + label,
                History::SnapshotTarget(target, ComponentEditTarget::Capture,
                                        ComponentEditTarget::Restore, ComponentEditTarget::Notify));
        }
        if (!*edit)
        {
            writeValue();
            ComponentEditTarget::Notify(target,
                                        commit ? Editor::EditChangeKind::Commit : Editor::EditChangeKind::Preview);
            return;
        }
        if (commit)
        {
            writeValue();
            edit->Commit();
            *edit = History::InteractiveEdit{};
        }
        else
        {
            edit->Preview([writeValue] { writeValue(); });
        }
    };

    const auto row = InspectorDrag::AddFloatSliderRow(
        parent, label, initial, minValue, maxValue,
        [apply](float v) { apply(v, false); },
        [apply](float v) { apply(v, true); },
        tooltip, unit);
    InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, defaultValue);
}

} // namespace

void BuildGarmentClothInspector(const InspectorContext& ctx)
{
    ECS::World* world = ResolveWorld(ctx);
    if (!ctx.Parent || !world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
        return;
    const Comp* compPtr = world->GetComponent<Comp>(ctx.Entity);
    if (!compPtr)
        return;
    const Comp comp = *compPtr;

    struct ReadoutLabels
    {
        Label* Mesh = nullptr;
        Label* Pattern = nullptr;
        Label* Solver = nullptr;
        Label* Contacts = nullptr;
    };
    auto labels = std::make_shared<ReadoutLabels>();

    auto refreshReadout = [ctx, labels]() {
        ECS::World* w = ResolveWorld(ctx);
        if (!w || !ctx.Entity.IsValid() || !w->IsValid(ctx.Entity))
            return;
        const Comp* current = w->GetComponent<Comp>(ctx.Entity);
        if (!current)
            return;
        const GarmentClothTelemetry t = ComputePreviewTelemetry(*current);
        if (labels->Mesh)
        {
            labels->Mesh->SetText(std::to_string(t.RenderVertexCount) + " verts / " +
                                  std::to_string(t.RenderTriangleCount) + " tris | " +
                                  std::to_string(t.HandleCount) + " handles (" +
                                  std::to_string(t.ProxyTriangleCount) + " proxy)");
        }
        if (labels->Pattern)
        {
            labels->Pattern->SetText(std::to_string(t.PatternTriangleCount) + " tris | Steiner " +
                                     std::to_string(t.PatternSteinerPoints) + " | Min " +
                                     FormatFixed(t.PatternMinAngleDegrees, 1) + " deg | Inv " +
                                     std::to_string(t.PatternInvertedTriangles));
        }
        if (labels->Solver)
        {
            labels->Solver->SetText(std::to_string(t.VbdColorBatches) + " batches | " +
                                    std::to_string(t.VbdIterations) + " iters | E=" +
                                    FormatFixed(t.TotalEnergy, 3));
        }
        if (labels->Contacts)
        {
            labels->Contacts->SetText(std::to_string(t.ActiveBarrierContacts) + " barriers | " +
                                      std::to_string(t.HandProbeAffectedHandles) + " pushed");
        }
    };

    InspectorDrag::AddToggleRow(
        ctx.Parent, "Enabled", comp.Enabled,
        [ctx, refreshReadout](bool v) {
            ApplyImmediateChange(ctx, "Toggle Garment Cloth",
                                 [v](Comp& c) { c.Enabled = v; }, refreshReadout);
        },
        "Enable or disable garment cloth simulation on this entity.");

    // Garment Rig
    if (Foldout* sec = AddNativeSection(ctx.Parent, "rig", "Garment Rig", true))
    {
        UIElement* body = sec->GetContentContainer();
        const std::vector<Dropdown::Option> presetOptions = {
            {"0", std::string(GarmentPresetLabel(GarmentPreset::PanelSkirt))},
            {"1", std::string(GarmentPresetLabel(GarmentPreset::TunicCape))},
            {"2", std::string(GarmentPresetLabel(GarmentPreset::FlowingBanner))},
            {"3", std::string(GarmentPresetLabel(GarmentPreset::TailoredSleeve))},
        };
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body, "Garment Preset", presetOptions, static_cast<int>(comp.Preset),
                "Select the garment geometry and sewing pattern preset."))
        {
            dd->SetOnValueChanged([ctx, refreshReadout](const std::string& val) {
                int idx = 0;
                if (val == "1") idx = 1;
                else if (val == "2") idx = 2;
                else if (val == "3") idx = 3;
                const auto preset = static_cast<Components::GarmentClothPreset>(idx);
                ApplyImmediateChange(ctx, "Change Garment Preset",
                                     [preset](Comp& c) { c.Preset = preset; }, refreshReadout);
            });
        }

        AddFloatSlider(body, ctx, "Handle Count", static_cast<float>(comp.HandleCount), 6.0f, 64.0f, 24.0f,
                       "Target number of simulated proxy handles sampled over the garment mesh.", nullptr,
                       [](Comp& c, float v) {
                           c.HandleCount = static_cast<std::uint32_t>(std::clamp(v + 0.5f, 6.0f, 96.0f));
                       },
                       refreshReadout, /*rebuildOnCommitOnly=*/true);
    }

    // Sewing Pattern Triangulation
    if (Foldout* sec = AddNativeSection(ctx.Parent, "pattern", "Sewing Pattern Triangulation", true))
    {
        UIElement* body = sec->GetContentContainer();
        AddFloatSlider(body, ctx, "Min Angle", comp.PatternMinAngleDegrees, 5.0f, 32.0f, 20.0f,
                       "Minimum interior triangle angle target for Ruppert refinement.", "deg",
                       [](Comp& c, float v) { c.PatternMinAngleDegrees = v; },
                       refreshReadout, /*rebuildOnCommitOnly=*/true);
        AddFloatSlider(body, ctx, "Max Area", comp.PatternMaxArea, 0.01f, 0.35f, 0.08f,
                       "Maximum interior triangle area threshold for pattern subdivision.", nullptr,
                       [](Comp& c, float v) { c.PatternMaxArea = v; },
                       refreshReadout, /*rebuildOnCommitOnly=*/true);
        InspectorDrag::AddToggleRow(
            body, "Include Dart Seams", comp.IncludeDartSeams,
            [ctx, refreshReadout](bool v) {
                ApplyImmediateChange(ctx, "Toggle Pattern Dart Seams",
                                     [v](Comp& c) { c.IncludeDartSeams = v; }, refreshReadout);
            },
            "Insert intersecting internal seam segments into the sewing pattern.");
    }

    // VBD Solver & Offset Contact
    if (Foldout* sec = AddNativeSection(ctx.Parent, "solver", "VBD Solver & Offset Contact", true))
    {
        UIElement* body = sec->GetContentContainer();
        AddFloatSlider(body, ctx, "VBD Iterations", static_cast<float>(comp.VbdIterations), 1.0f, 24.0f, 8.0f,
                       "Number of conflict-free graph-colored block descent sweeps per substep.", nullptr,
                       [](Comp& c, float v) {
                           c.VbdIterations = static_cast<std::uint32_t>(std::clamp(v + 0.5f, 1.0f, 32.0f));
                       },
                       refreshReadout, /*rebuildOnCommitOnly=*/true);
        AddFloatSlider(body, ctx, "Stiffness", comp.StretchStiffness, 50.0f, 2500.0f, 750.0f,
                       "Primary membrane stretch stiffness for the proxy handle net.", nullptr,
                       [](Comp& c, float v) { c.StretchStiffness = v; },
                       refreshReadout, /*rebuildOnCommitOnly=*/true);
        AddFloatSlider(body, ctx, "Contact Radius", comp.ContactRadius, 0.005f, 0.12f, 0.025f,
                       "Offset geometric contact barrier activation radius r.", "m",
                       [](Comp& c, float v) { c.ContactRadius = v; },
                       refreshReadout, /*rebuildOnCommitOnly=*/true);
    }

    // Hand-Cloth Interaction Probes
    if (Foldout* sec = AddNativeSection(ctx.Parent, "interaction", "Hand-Cloth Interaction Probes", false))
    {
        UIElement* body = sec->GetContentContainer();
        InspectorDrag::AddToggleRow(
            body, "Enable Hand Probe", comp.EnableHandProbe,
            [ctx, refreshReadout](bool v) {
                ApplyImmediateChange(ctx, "Toggle Hand Cloth Probe",
                                     [v](Comp& c) { c.EnableHandProbe = v; }, refreshReadout);
            },
            "Toggle skeleton-driven hand-cloth probe deflection.");
        AddFloatSlider(body, ctx, "Probe Strength", comp.HandProbeStrength, 0.0f, 1.5f, 0.85f,
                       "Strength of inward-only push applied by active hand probes.", nullptr,
                       [](Comp& c, float v) { c.HandProbeStrength = v; },
                       refreshReadout, /*rebuildOnCommitOnly=*/true);
    }

    // Read-only solver telemetry
    if (Foldout* sec = AddNativeSection(ctx.Parent, "telemetry", "Solver Preview", true))
    {
        UIElement* body = sec->GetContentContainer();
        labels->Mesh = InspectorUI::AddReadoutRow(body, "Mesh", nullptr, "-", nullptr);
        labels->Pattern = InspectorUI::AddReadoutRow(body, "Pattern", nullptr, "-", nullptr);
        labels->Solver = InspectorUI::AddReadoutRow(body, "VBD", nullptr, "-", nullptr);
        labels->Contacts = InspectorUI::AddReadoutRow(body, "Contacts", nullptr, "-", nullptr);
        refreshReadout();
    }

    InspectorUI::AddActionButton(
        ctx.Parent, "garment-cloth-reset-row", "Reset Defaults",
        [ctx, refreshReadout] {
            ApplyImmediateChange(ctx, "Reset Garment Cloth Defaults",
                                 [](Comp& c) { c = Comp{}; }, refreshReadout);
            if (ctx.RequestInspectorRefresh)
                ctx.RequestInspectorRefresh();
        },
        "Restore default garment cloth settings.");
}

} // namespace GameEngine::GarmentCloth
