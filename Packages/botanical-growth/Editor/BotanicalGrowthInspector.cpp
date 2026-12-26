#include "BotanicalGrowthInspector.h"

#include "BotanicalGrowth.h"
#include "BotanicalGrowthComponent.h"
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
#include "UI/Controls/Slider.h"
#include "UI/Controls/Toggle.h"
#include "UndoRedo/History/HistorySnapshotCommand.h"
#include "UndoRedo/UndoRedoService.h"

#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::BotanicalGrowth
{
namespace
{

using Comp = Components::BotanicalGrowth;
using History = Editor::UndoRedoService;
using Snapshot = History::SnapshotTarget::Snapshot;

bool& SectionExpandedState(std::string_view key, bool expandedByDefault)
{
    static std::map<std::string, bool, std::less<>> s_Flags;
    if (auto it = s_Flags.find(key); it != s_Flags.end())
        return it->second;
    return s_Flags.emplace(std::string(key), expandedByDefault).first->second;
}

Foldout* AddNativeSection(UIElement* parent, std::string_view key, std::string_view title, bool expandedByDefault)
{
    if (!parent)
        return nullptr;

    const std::string fullKey = "BotanicalGrowth/" + std::string(key);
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

struct ReadoutState
{
    UIElement::WeakRef<Label> Stage;
    UIElement::WeakRef<Label> Elements;
    UIElement::WeakRef<Label> Summary;

    void Refresh(const Comp& comp) const
    {
        const BotanicalMetrics metrics = EvaluateStageMetrics(comp.ToSettings());
        if (auto* stage = Stage.Get())
            stage->SetText(std::string(BotanicalStageLabel(metrics.Stage)));
        if (auto* elems = Elements.Get())
        {
            elems->SetText(std::to_string(metrics.VertexCount) + " verts | " +
                           std::to_string(metrics.TriangleCount) + " tris/segs");
        }
        if (auto* summary = Summary.Get())
        {
            std::string text;
            switch (metrics.Stage)
            {
            case BotanicalStage::GrowthAnimation:
                text = "Max Geodesic: " + FormatFixed(metrics.PrimaryValue, 3) +
                       " | Mean Reveal: " + FormatFixed(metrics.SecondaryValue, 3);
                break;
            case BotanicalStage::MorphRig:
                text = "Max Detach: " + FormatFixed(metrics.PrimaryValue, 4) +
                       (metrics.Valid ? " (Causal OK)" : " (Invalid)");
                break;
            case BotanicalStage::TrellisGrowth:
                text = "Distance: " + FormatFixed(metrics.PrimaryValue, 3) +
                       " -> " + FormatFixed(metrics.SecondaryValue, 3);
                break;
            case BotanicalStage::BranchCollar:
                text = "Topology Issues: " + FormatFixed(metrics.PrimaryValue, 0) +
                       " | Min Align: " + FormatFixed(metrics.SecondaryValue, 3);
                break;
            case BotanicalStage::BarkSculpt:
                text = "Radius: " + FormatFixed(metrics.PrimaryValue, 3) +
                       " -> Max " + FormatFixed(metrics.SecondaryValue, 3);
                break;
            case BotanicalStage::DifferentialGrowth:
                text = "Area: " + FormatFixed(metrics.PrimaryValue, 3) +
                       " -> " + FormatFixed(metrics.SecondaryValue, 3);
                break;
            }
            summary->SetText(text);
        }
    }
};

struct BotanicalEditTarget
{
    ECS::World* World = nullptr;
    std::function<ECS::World*()> GetWorld;
    ECS::EntityHandle Entity{};
    Editor::EditorChangeNotifications* Notifications = nullptr;
    std::weak_ptr<ReadoutState> Readout;

    ECS::World* ResolveWorld() const { return GetWorld ? GetWorld() : World; }

    static bool Capture(const BotanicalEditTarget& target, Snapshot& outBytes)
    {
        ECS::World* world = target.ResolveWorld();
        if (!world || !target.Entity.IsValid() || !world->IsValid(target.Entity))
            return false;
        const auto* comp = world->GetComponent<Comp>(target.Entity);
        if (!comp)
            return false;
        outBytes.resize(sizeof(Comp));
        std::memcpy(outBytes.data(), comp, sizeof(Comp));
        return true;
    }

    static bool Restore(const BotanicalEditTarget& target, const Snapshot& bytes)
    {
        ECS::World* world = target.ResolveWorld();
        if (!world || !target.Entity.IsValid() || !world->IsValid(target.Entity) || bytes.size() != sizeof(Comp))
            return false;
        Comp restored{};
        std::memcpy(&restored, bytes.data(), sizeof(Comp));
        restored.Sanitize();
        world->AddComponentImmediate(target.Entity, restored);
        return true;
    }

    static void Notify(const BotanicalEditTarget& target, Editor::EditChangeKind kind)
    {
        ECS::World* world = target.ResolveWorld();
        if (!world || !target.Entity.IsValid() || !world->IsValid(target.Entity))
            return;
        if (target.Notifications)
            target.Notifications->NotifyComponentChange<Comp>(world, target.Entity, kind);
        if (auto readout = target.Readout.lock())
        {
            if (const auto* comp = world->GetComponent<Comp>(target.Entity))
                readout->Refresh(*comp);
        }
    }

    bool Write(const std::function<void(Comp&)>& mutate) const
    {
        ECS::World* world = ResolveWorld();
        if (!world || !Entity.IsValid() || !world->IsValid(Entity))
            return false;
        const auto* existing = world->GetComponent<Comp>(Entity);
        if (!existing)
            return false;
        Comp updated{};
        std::memcpy(&updated, existing, sizeof(Comp));
        mutate(updated);
        updated.Sanitize();
        if (updated == *existing)
            return false;
        world->AddComponentImmediate(Entity, updated);
        return true;
    }
};

void ApplyDiscreteEdit(const BotanicalEditTarget& target,
                       History* undo,
                       const std::string& label,
                       const std::function<void(Comp&)>& mutate)
{
    Snapshot before;
    if (!BotanicalEditTarget::Capture(target, before))
        return;

    Comp afterComp{};
    std::memcpy(&afterComp, before.data(), sizeof(Comp));
    mutate(afterComp);
    afterComp.Sanitize();

    Snapshot after(sizeof(Comp));
    std::memcpy(after.data(), &afterComp, sizeof(Comp));
    if (before == after)
        return;

    if (undo)
    {
        undo->Execute(std::make_unique<Editor::HistorySnapshotCommand>(
            label,
            History::SnapshotTarget(target,
                                    &BotanicalEditTarget::Capture,
                                    &BotanicalEditTarget::Restore,
                                    &BotanicalEditTarget::Notify),
            std::move(before),
            std::move(after)));
    }
    else
    {
        if (BotanicalEditTarget::Restore(target, after))
            BotanicalEditTarget::Notify(target, Editor::EditChangeKind::Commit);
    }
}

void AddFloatSlider(UIElement* body,
                    const BotanicalEditTarget& target,
                    History* undo,
                    const std::string& label,
                    float current,
                    float minV,
                    float maxV,
                    float defaultV,
                    const char* tooltip,
                    std::function<void(Comp&, float)> setter)
{
    auto edit = std::make_shared<History::InteractiveEdit>();
    auto apply = [target, edit, undo, label, setter](float value, bool commit) {
        if (!undo)
        {
            if (target.Write([&setter, value](Comp& c) { setter(c, value); }))
            {
                BotanicalEditTarget::Notify(
                    target,
                    commit ? Editor::EditChangeKind::Commit : Editor::EditChangeKind::Preview);
            }
            return;
        }
        if (!*edit)
        {
            *edit = undo->BeginInteractiveEdit(
                label,
                History::SnapshotTarget(target,
                                        &BotanicalEditTarget::Capture,
                                        &BotanicalEditTarget::Restore,
                                        &BotanicalEditTarget::Notify));
        }
        if (!*edit)
            return;
        if (commit)
        {
            target.Write([&setter, value](Comp& c) { setter(c, value); });
            edit->Commit();
        }
        else
        {
            edit->Preview([target, setter, value] {
                target.Write([&setter, value](Comp& c) { setter(c, value); });
            });
        }
    };

    auto row = InspectorDrag::AddFloatSliderRow(
        body,
        label,
        current,
        minV,
        maxV,
        [apply](float v) { apply(v, false); },
        [apply](float v) { apply(v, true); },
        tooltip);
    if (row.Slider)
    {
        row.Slider->SetOnCancel([edit]() {
            if (*edit)
                edit->Cancel();
        });
    }
    InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, defaultV);
}

} // namespace

void BuildBotanicalGrowthInspector(const InspectorContext& ctx)
{
    ECS::World* world = ctx.GetWorld ? ctx.GetWorld() : ctx.World;
    if (!ctx.Parent || !world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
        return;

    const auto* compPtr = world->GetComponent<Comp>(ctx.Entity);
    if (!compPtr)
        return;
    const Comp comp = *compPtr;
    const Comp defaults{};

    auto readout = std::make_shared<ReadoutState>();
    const BotanicalEditTarget target{ctx.World, ctx.GetWorld, ctx.Entity, ctx.ChangeNotifications, readout};

    // Active Stage
    if (Foldout* section = AddNativeSection(ctx.Parent, "stage", "Active Stage", true))
    {
        UIElement* body = section->GetContentContainer();
        const std::vector<Dropdown::Option> stageOptions = {
            {"0", std::string(BotanicalStageLabel(BotanicalStage::GrowthAnimation))},
            {"1", std::string(BotanicalStageLabel(BotanicalStage::MorphRig))},
            {"2", std::string(BotanicalStageLabel(BotanicalStage::TrellisGrowth))},
            {"3", std::string(BotanicalStageLabel(BotanicalStage::BranchCollar))},
            {"4", std::string(BotanicalStageLabel(BotanicalStage::BarkSculpt))},
            {"5", std::string(BotanicalStageLabel(BotanicalStage::DifferentialGrowth))},
        };
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body,
                "Stage",
                stageOptions,
                static_cast<int>(comp.Stage),
                "Select which botanical growth generator drives the live summary metrics."))
        {
            dd->SetOnValueChanged([target, undo = ctx.Undo](const std::string& value) {
                ApplyDiscreteEdit(target, undo, "Change Botanical Stage", [value](Comp& c) {
                    if (value == "0")
                        c.Stage = BotanicalStage::GrowthAnimation;
                    else if (value == "1")
                        c.Stage = BotanicalStage::MorphRig;
                    else if (value == "2")
                        c.Stage = BotanicalStage::TrellisGrowth;
                    else if (value == "3")
                        c.Stage = BotanicalStage::BranchCollar;
                    else if (value == "4")
                        c.Stage = BotanicalStage::BarkSculpt;
                    else if (value == "5")
                        c.Stage = BotanicalStage::DifferentialGrowth;
                });
            });
        }
    }

    // Plant Growth Animation
    if (Foldout* section = AddNativeSection(ctx.Parent, "growth", "Plant Growth Animation", true))
    {
        UIElement* body = section->GetContentContainer();
        AddFloatSlider(body, target, ctx.Undo, "Preview Age", comp.Growth.PreviewAge, 0.0f, 1.0f,
                       defaults.Growth.PreviewAge, "Growth timeline age for reveal evaluation.",
                       [](Comp& c, float v) { c.Growth.PreviewAge = v; });
        AddFloatSlider(body, target, ctx.Undo, "Reveal Window", comp.Growth.RevealWindow, 0.05f, 0.85f,
                       defaults.Growth.RevealWindow, "Normalized duration for each vertex reveal ramp.",
                       [](Comp& c, float v) { c.Growth.RevealWindow = v; });
        AddFloatSlider(body, target, ctx.Undo, "Hierarchy Weight", comp.Growth.HierarchyWeight, 0.0f, 2.0f,
                       defaults.Growth.HierarchyWeight, "Weight assigned to support-depth order.",
                       [](Comp& c, float v) { c.Growth.HierarchyWeight = v; });
        AddFloatSlider(body, target, ctx.Undo, "Distance Weight", comp.Growth.DistanceWeight, 0.0f, 2.0f,
                       defaults.Growth.DistanceWeight, "Weight assigned to geodesic surface distance.",
                       [](Comp& c, float v) { c.Growth.DistanceWeight = v; });
        AddFloatSlider(body, target, ctx.Undo, "Curve Power", comp.Growth.CurvePower, 0.35f, 3.0f,
                       defaults.Growth.CurvePower, "Exponent applied to normalized birth times.",
                       [](Comp& c, float v) { c.Growth.CurvePower = v; });
        InspectorDrag::AddToggleRow(
            body,
            "Smooth Reveal",
            comp.Growth.SmoothStep,
            [target, undo = ctx.Undo](bool enabled) {
                ApplyDiscreteEdit(target, undo, "Toggle Smooth Reveal", [enabled](Comp& c) {
                    c.Growth.SmoothStep = enabled;
                });
            },
            "Use cubic smoothstep interpolation for reveal factors.");
    }

    // Plant Growth Morph Rig
    if (Foldout* section = AddNativeSection(ctx.Parent, "morph", "Plant Growth Morph Rig", false))
    {
        UIElement* body = section->GetContentContainer();
        AddFloatSlider(body, target, ctx.Undo, "Preview Age", comp.Morph.PreviewAge, 0.0f, 1.0f,
                       defaults.Morph.PreviewAge, "Timeline age for morph-rig validation.",
                       [](Comp& c, float v) { c.Morph.PreviewAge = v; });
        AddFloatSlider(body, target, ctx.Undo, "Wood Duration", comp.Morph.WoodDuration, 0.05f, 1.0f,
                       defaults.Morph.WoodDuration, "Relative growth duration for primary wood stems.",
                       [](Comp& c, float v) { c.Morph.WoodDuration = v; });
        AddFloatSlider(body, target, ctx.Undo, "Twig Duration", comp.Morph.TwigDuration, 0.05f, 1.0f,
                       defaults.Morph.TwigDuration, "Relative growth duration for side twigs.",
                       [](Comp& c, float v) { c.Morph.TwigDuration = v; });
        AddFloatSlider(body, target, ctx.Undo, "Tube Duration", comp.Morph.TubeDuration, 0.05f, 1.0f,
                       defaults.Morph.TubeDuration, "Relative growth duration for petiole tubes.",
                       [](Comp& c, float v) { c.Morph.TubeDuration = v; });
        AddFloatSlider(body, target, ctx.Undo, "Pop Duration", comp.Morph.PopDuration, 0.05f, 1.0f,
                       defaults.Morph.PopDuration, "Relative unfurl duration for leaf buds.",
                       [](Comp& c, float v) { c.Morph.PopDuration = v; });
    }

    // Trellis-Guided Growth
    if (Foldout* section = AddNativeSection(ctx.Parent, "trellis", "Trellis-Guided Growth", false))
    {
        UIElement* body = section->GetContentContainer();
        AddFloatSlider(body, target, ctx.Undo, "Segment Length", comp.Trellis.SegmentLength, 0.05f, 0.5f,
                       defaults.Trellis.SegmentLength, "Step length for each climbing branch segment.",
                       [](Comp& c, float v) { c.Trellis.SegmentLength = v; });
        AddFloatSlider(body, target, ctx.Undo, "Attraction", comp.Trellis.AttractionWeight, 0.0f, 2.0f,
                       defaults.Trellis.AttractionWeight, "Nearest-point pull toward the trellis surface.",
                       [](Comp& c, float v) { c.Trellis.AttractionWeight = v; });
        AddFloatSlider(body, target, ctx.Undo, "Tangent Align", comp.Trellis.TangentAlignWeight, 0.0f, 2.0f,
                       defaults.Trellis.TangentAlignWeight, "Alignment along the trellis upward climb axis.",
                       [](Comp& c, float v) { c.Trellis.TangentAlignWeight = v; });
        AddFloatSlider(body, target, ctx.Undo, "Climb Stiffness", comp.Trellis.ClimbStiffness, 0.0f, 0.95f,
                       defaults.Trellis.ClimbStiffness, "Resistance against sudden turning per growth step.",
                       [](Comp& c, float v) { c.Trellis.ClimbStiffness = v; });
        AddFloatSlider(body, target, ctx.Undo, "Surface Offset", comp.Trellis.TrellisOffset, 0.0f, 0.35f,
                       defaults.Trellis.TrellisOffset, "Target clearance off the trellis plane.",
                       [](Comp& c, float v) { c.Trellis.TrellisOffset = v; });
    }

    // Branch Collar Welding
    if (Foldout* section = AddNativeSection(ctx.Parent, "collar", "Branch Collar Welding", false))
    {
        UIElement* body = section->GetContentContainer();
        AddFloatSlider(body, target, ctx.Undo, "Trunk Radius", comp.Collar.TrunkRadius, 0.25f, 1.5f,
                       defaults.Collar.TrunkRadius, "Base radius of the cylindrical trunk grid.",
                       [](Comp& c, float v) { c.Collar.TrunkRadius = v; });
        AddFloatSlider(body, target, ctx.Undo, "Branch Radius", comp.Collar.BranchRadius, 0.08f, 0.6f,
                       defaults.Collar.BranchRadius, "Radius of the welded child branch ring.",
                       [](Comp& c, float v) { c.Collar.BranchRadius = v; });
        AddFloatSlider(body, target, ctx.Undo, "Branch Pitch", comp.Collar.BranchPitchRadians, -0.8f, 0.8f,
                       defaults.Collar.BranchPitchRadians, "Upward exit pitch angle in radians.",
                       [](Comp& c, float v) { c.Collar.BranchPitchRadians = v; });
        AddFloatSlider(body, target, ctx.Undo, "Collar Flare", comp.Collar.CollarFlare, 0.0f, 0.45f,
                       defaults.Collar.CollarFlare, "Outward swelling across the Hermite collar.",
                       [](Comp& c, float v) { c.Collar.CollarFlare = v; });
        AddFloatSlider(body, target, ctx.Undo, "Tangent Scale", comp.Collar.HermiteTangentScale, 0.15f, 1.25f,
                       defaults.Collar.HermiteTangentScale, "Hermite endpoint tangent strength.",
                       [](Comp& c, float v) { c.Collar.HermiteTangentScale = v; });
    }

    // Procedural Bark Sculpting
    if (Foldout* section = AddNativeSection(ctx.Parent, "bark", "Procedural Bark Sculpting", false))
    {
        UIElement* body = section->GetContentContainer();
        AddFloatSlider(body, target, ctx.Undo, "Base Radius", comp.Bark.BaseRadius, 0.2f, 1.2f,
                       defaults.Bark.BaseRadius, "Unperturbed trunk base radius.",
                       [](Comp& c, float v) { c.Bark.BaseRadius = v; });
        AddFloatSlider(body, target, ctx.Undo, "Buttress Amp", comp.Bark.ButtressAmplitude, 0.0f, 0.8f,
                       defaults.Bark.ButtressAmplitude, "Radial flare height of root buttress lobes.",
                       [](Comp& c, float v) { c.Bark.ButtressAmplitude = v; });
        AddFloatSlider(body, target, ctx.Undo, "Buttress Height", comp.Bark.ButtressHeight, 0.25f, 3.0f,
                       defaults.Bark.ButtressHeight, "Exponential decay height of root buttresses.",
                       [](Comp& c, float v) { c.Bark.ButtressHeight = v; });
        AddFloatSlider(body, target, ctx.Undo, "Rib Amplitude", comp.Bark.RibAmplitude, 0.0f, 0.15f,
                       defaults.Bark.RibAmplitude, "Height of smooth vertical bark ridges.",
                       [](Comp& c, float v) { c.Bark.RibAmplitude = v; });
        AddFloatSlider(body, target, ctx.Undo, "Rib Twist", comp.Bark.RibTwist, -1.5f, 1.5f,
                       defaults.Bark.RibTwist, "Helical twist rate along trunk height.",
                       [](Comp& c, float v) { c.Bark.RibTwist = v; });
        AddFloatSlider(body, target, ctx.Undo, "Furrow Depth", comp.Bark.FurrowDepth, 0.0f, 0.12f,
                       defaults.Bark.FurrowDepth, "Sharp valley indentation between ridges.",
                       [](Comp& c, float v) { c.Bark.FurrowDepth = v; });
    }

    // Differential Growth Meshes
    if (Foldout* section = AddNativeSection(ctx.Parent, "differential", "Differential Growth Meshes", false))
    {
        UIElement* body = section->GetContentContainer();
        AddFloatSlider(body, target, ctx.Undo, "Growth Rate", comp.Differential.GrowthRate, 0.0f, 0.15f,
                       defaults.Differential.GrowthRate, "Per-step edge rest-length expansion ratio.",
                       [](Comp& c, float v) { c.Differential.GrowthRate = v; });
        AddFloatSlider(body, target, ctx.Undo, "Edge Bias", comp.Differential.EdgeBias, 0.4f, 4.0f,
                       defaults.Differential.EdgeBias, "Exponent concentrating growth near the outer rim.",
                       [](Comp& c, float v) { c.Differential.EdgeBias = v; });
        AddFloatSlider(body, target, ctx.Undo, "Spring Stiff", comp.Differential.SpringStiffness, 0.1f, 2.0f,
                       defaults.Differential.SpringStiffness, "Rest-length restoration stiffness.",
                       [](Comp& c, float v) { c.Differential.SpringStiffness = v; });
        AddFloatSlider(body, target, ctx.Undo, "Repulsion", comp.Differential.RepulsionStrength, 0.0f, 0.8f,
                       defaults.Differential.RepulsionStrength, "Short-range pairwise vertex repulsion strength.",
                       [](Comp& c, float v) { c.Differential.RepulsionStrength = v; });
        AddFloatSlider(body, target, ctx.Undo, "Smoothing", comp.Differential.SmoothingStrength, 0.0f, 0.5f,
                       defaults.Differential.SmoothingStrength, "Umbrella Laplacian smoothing weight.",
                       [](Comp& c, float v) { c.Differential.SmoothingStrength = v; });
    }

    // Actions
    InspectorUI::AddActionButton(
        ctx.Parent,
        "botanical-growth-actions-row",
        "Reset Defaults",
        [target, undo = ctx.Undo, refresh = ctx.RequestInspectorRefresh]() {
            ApplyDiscreteEdit(target, undo, "Reset Botanical Growth Defaults", [](Comp& c) {
                c = Comp{};
            });
            if (refresh)
                refresh();
        },
        "Restore default botanical growth parameters.");

    // Solver Readout (read-only preview)
    if (Foldout* section = AddNativeSection(ctx.Parent, "readout", "Solver Readout", true))
    {
        UIElement* body = section->GetContentContainer();
        Label* stageLabel = InspectorUI::AddReadoutRow(body, "Stage", nullptr, "-", nullptr);
        Label* elemsLabel = InspectorUI::AddReadoutRow(body, "Elements", nullptr, "-", nullptr);
        Label* summaryLabel = InspectorUI::AddReadoutRow(body, "Summary", nullptr, "-", nullptr);
        readout->Stage = UIElement::MakeWeakRef(stageLabel);
        readout->Elements = UIElement::MakeWeakRef(elemsLabel);
        readout->Summary = UIElement::MakeWeakRef(summaryLabel);
        readout->Refresh(comp);
    }
}

} // namespace GameEngine::BotanicalGrowth
