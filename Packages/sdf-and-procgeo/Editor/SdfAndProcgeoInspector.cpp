#include "SdfAndProcgeoInspector.h"

#include "BranchingSdf.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "EditorChangeNotifications.h"
#include "InspectorRegistry.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "OrganismGrowth.h"
#include "RoadJunction.h"
#include "RockFormation.h"
#include "SdfAndProcgeoComponent.h"
#include "SdfScene.h"
#include "Types/FormatNumber.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Foldout.h"
#include "UI/Controls/IntField.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/Slider.h"
#include "UI/Controls/Toggle.h"
#include "UndoRedo/History/HistorySnapshotCommand.h"
#include "UndoRedo/UndoRedoService.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::SdfAndProcgeo
{
namespace
{

using Comp = Components::SdfProceduralGeometry;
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

    const std::string fullKey = "SdfProceduralGeometry/" + std::string(key);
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
    UIElement::WeakRef<Label> Primary;
    UIElement::WeakRef<Label> Secondary;
    UIElement::WeakRef<Label> Summary;

    void Refresh(const Comp& comp) const
    {
        Comp s = comp;
        s.Sanitize();

        std::string primaryLine;
        std::string secondaryLine;
        std::string summaryLine;

        switch (s.Mode)
        {
        case SdfAndProcgeoMode::SdfScene:
        {
            const SdfProgram program = BuildShowcaseSdfScene(s.Sdf.SmoothBlendK, s.Sdf.Scale);
            const SdfRayHit hit = SphereTraceSdf(
                program,
                Mathematics::Vector3(0.0f, 0.35f, 4.5f),
                Mathematics::Vector3(0.0f, -0.05f, -1.0f),
                s.Sdf);
            primaryLine = "Records: " + std::to_string(program.Records.size()) +
                          " | Valid: " + (program.IsValid() ? "Yes" : "No");
            secondaryLine = hit.Hit
                ? ("Hit dist: " + FormatFixed(hit.Distance, 3) + " | Mat: " + std::to_string(hit.MaterialId))
                : "Hit: Miss";
            summaryLine = "Raymarch Steps: " + std::to_string(hit.Steps);
            break;
        }
        case SdfAndProcgeoMode::RockFormation:
        {
            RockFormationSettings preview = s.Rock;
            preview.GridResolution = std::min(preview.GridResolution, 24u);
            const RockFormationResult res = GenerateRockFormation(preview);
            primaryLine = "Stone: " + std::string(StoneTypeLabel(preview.Stone)) +
                          " | Verts: " + std::to_string(res.Mesh.Vertices.size()) +
                          " | Tris: " + std::to_string(res.Mesh.TriangleCount());
            secondaryLine = "Volume: " + FormatFixed(res.SignedVolume, 2) +
                            " | Boundary Edges: " + std::to_string(res.Topology.BoundaryEdges);
            summaryLine = res.Topology.IsWatertight()
                ? "Topology: Watertight 2-Manifold"
                : "Topology: Open Edges Detected";
            break;
        }
        case SdfAndProcgeoMode::RoadJunction:
        {
            const RoadJunctionResult res = GenerateRoadJunction(s.Road);
            primaryLine = "Arms: " + std::to_string(s.Road.ArmCount) +
                          " | Polygon Verts: " + std::to_string(res.JunctionPolygon.size()) +
                          " | Area: " + FormatFixed(res.PolygonArea, 1);
            secondaryLine = "Road Tris: " + std::to_string(res.RoadMesh.TriangleCount()) +
                            " | Sidewalk Tris: " + std::to_string(res.SidewalkMesh.TriangleCount());
            summaryLine = "Kerb Curves: " + std::to_string(res.KerbCurves.size()) + " (Quadratic Bezier)";
            break;
        }
        case SdfAndProcgeoMode::BranchingSdf:
        {
            const BranchSkeleton skel = BuildBranchSkeleton(s.Branch);
            BranchEvalStats bruteStats;
            BranchEvalStats culledStats;
            const Mathematics::Vector3 sample(0.9f, 1.3f, 0.25f);
            const BranchEvalResult bRes = EvaluateBranchingSdfBruteForce(skel, sample, &bruteStats);
            const BranchEvalResult cRes = EvaluateBranchingSdfCulled(skel, sample, &culledStats);
            primaryLine = "Segments: " + std::to_string(skel.Segments.size()) +
                          " | Visited: " + std::to_string(culledStats.VisitedSegments) +
                          " / " + std::to_string(bruteStats.VisitedSegments);
            secondaryLine = "Culled Subtrees: " + std::to_string(culledStats.CulledSubtrees) +
                            " | Delta: " + FormatFixed(std::abs(bRes.Distance - cRes.Distance), 5);
            summaryLine = "Nearest Dist: " + FormatFixed(cRes.Distance, 3);
            break;
        }
        case SdfAndProcgeoMode::OrganismGrowth:
        {
            const OrganismResult res = GenerateOrganism(s.Organism);
            primaryLine = "Archetype: " + std::string(OrganismArchetypeLabel(res.Genome.ResolvedArchetype)) +
                          " | Joints: " + std::to_string(res.Diagnostics.JointCount) +
                          " | Limbs: " + std::to_string(res.Diagnostics.LimbCount);
            secondaryLine = "Mesh Tris: " + std::to_string(res.Mesh.TriangleCount()) +
                            " | Ground Verts: " + std::to_string(res.Diagnostics.GroundContactVertices);
            summaryLine = "Height: " + FormatFixed(res.Diagnostics.Bounds.Size().y, 2) +
                          " | Gap: " + FormatFixed(res.Diagnostics.MinGroundGap, 4);
            break;
        }
        }

        if (auto* p = Primary.Get())
            p->SetText(primaryLine);
        if (auto* sec = Secondary.Get())
            sec->SetText(secondaryLine);
        if (auto* sum = Summary.Get())
            sum->SetText(summaryLine);
    }
};

struct SdfEditTarget
{
    ECS::World* World = nullptr;
    std::function<ECS::World*()> GetWorld;
    ECS::EntityHandle Entity{};
    Editor::EditorChangeNotifications* Notifications = nullptr;
    std::weak_ptr<ReadoutState> Readout;

    ECS::World* ResolveWorld() const { return GetWorld ? GetWorld() : World; }

    static bool Capture(const SdfEditTarget& target, Snapshot& outBytes)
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

    static bool Restore(const SdfEditTarget& target, const Snapshot& bytes)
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

    static void Notify(const SdfEditTarget& target, Editor::EditChangeKind kind)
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

void ApplyDiscreteEdit(const SdfEditTarget& target,
                       History* undo,
                       const std::string& label,
                       const std::function<void(Comp&)>& mutate)
{
    Snapshot before;
    if (!SdfEditTarget::Capture(target, before))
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
                                    &SdfEditTarget::Capture,
                                    &SdfEditTarget::Restore,
                                    &SdfEditTarget::Notify),
            std::move(before),
            std::move(after)));
    }
    else
    {
        if (SdfEditTarget::Restore(target, after))
            SdfEditTarget::Notify(target, Editor::EditChangeKind::Commit);
    }
}

void AddFloatSlider(UIElement* body,
                    const SdfEditTarget& target,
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
                SdfEditTarget::Notify(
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
                                        &SdfEditTarget::Capture,
                                        &SdfEditTarget::Restore,
                                        &SdfEditTarget::Notify));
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

void AddIntSlider(UIElement* body,
                  const SdfEditTarget& target,
                  History* undo,
                  const std::string& label,
                  int current,
                  int minV,
                  int maxV,
                  int defaultV,
                  const char* tooltip,
                  std::function<void(Comp&, int)> setter)
{
    auto edit = std::make_shared<History::InteractiveEdit>();
    auto apply = [target, edit, undo, label, minV, maxV, setter](int rawValue, bool commit) {
        const int value = std::clamp(rawValue, minV, maxV);
        if (!undo)
        {
            if (target.Write([&setter, value](Comp& c) { setter(c, value); }))
            {
                SdfEditTarget::Notify(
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
                                        &SdfEditTarget::Capture,
                                        &SdfEditTarget::Restore,
                                        &SdfEditTarget::Notify));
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

    auto row = InspectorDrag::AddSliderWithIntValueRow(body, label, current, minV, maxV, tooltip);
    if (row.Slider && row.ValueField)
    {
        row.Slider->SetOnValueChanging([field = row.ValueField, minV, maxV, apply](const float& value) {
            const int v = std::clamp(static_cast<int>(value + 0.5f), minV, maxV);
            field->SetValueWithoutNotify(v);
            apply(v, false);
        });
        row.Slider->SetOnValueChanged([slider = row.Slider, field = row.ValueField, minV, maxV, apply](const float& value) {
            const int v = std::clamp(static_cast<int>(value + 0.5f), minV, maxV);
            slider->SetValueWithoutNotify(static_cast<float>(v));
            field->SetValueWithoutNotify(v);
            apply(v, true);
        });
        row.Slider->SetOnCancel([edit]() {
            if (*edit)
                edit->Cancel();
        });
        row.ValueField->SetOnValueChanged([slider = row.Slider, field = row.ValueField, minV, maxV, apply](const int& value) {
            const int v = std::clamp(value, minV, maxV);
            slider->SetValueWithoutNotify(static_cast<float>(v));
            field->SetValueWithoutNotify(v);
            apply(v, true);
        });
        InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, static_cast<float>(defaultV));
    }
}

} // namespace

void BuildSdfAndProcgeoInspector(const InspectorContext& ctx)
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
    const SdfEditTarget target{ctx.World, ctx.GetWorld, ctx.Entity, ctx.ChangeNotifications, readout};

    // Active Diagnostics Mode
    if (Foldout* section = AddNativeSection(ctx.Parent, "mode", "Active Diagnostics", true))
    {
        UIElement* body = section->GetContentContainer();
        const std::vector<Dropdown::Option> options = {
            {"0", std::string(SdfAndProcgeoModeLabel(SdfAndProcgeoMode::SdfScene))},
            {"1", std::string(SdfAndProcgeoModeLabel(SdfAndProcgeoMode::RockFormation))},
            {"2", std::string(SdfAndProcgeoModeLabel(SdfAndProcgeoMode::RoadJunction))},
            {"3", std::string(SdfAndProcgeoModeLabel(SdfAndProcgeoMode::BranchingSdf))},
            {"4", std::string(SdfAndProcgeoModeLabel(SdfAndProcgeoMode::OrganismGrowth))},
        };
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body,
                "Subsystem",
                options,
                static_cast<int>(comp.Mode),
                "Select which procedural geometry subsystem reports live metrics."))
        {
            dd->SetOnValueChanged([target, undo = ctx.Undo](const std::string& value) {
                ApplyDiscreteEdit(target, undo, "Switch SDF & ProcGeo Mode", [value](Comp& c) {
                    if (value == "0") c.Mode = SdfAndProcgeoMode::SdfScene;
                    else if (value == "1") c.Mode = SdfAndProcgeoMode::RockFormation;
                    else if (value == "2") c.Mode = SdfAndProcgeoMode::RoadJunction;
                    else if (value == "3") c.Mode = SdfAndProcgeoMode::BranchingSdf;
                    else if (value == "4") c.Mode = SdfAndProcgeoMode::OrganismGrowth;
                });
            });
        }
    }

    // Live Data-Driven SDF Scenes
    if (Foldout* section = AddNativeSection(ctx.Parent, "sdf", "Live Data-Driven SDF Scenes", true))
    {
        UIElement* body = section->GetContentContainer();
        AddFloatSlider(body, target, ctx.Undo, "Smooth Blend", comp.Sdf.SmoothBlendK, 0.0f, 1.0f,
                       defaults.Sdf.SmoothBlendK, "Smooth union blend radius k.",
                       [](Comp& c, float v) { c.Sdf.SmoothBlendK = v; });
        AddFloatSlider(body, target, ctx.Undo, "Scene Scale", comp.Sdf.Scale, 0.5f, 2.5f,
                       defaults.Sdf.Scale, "Uniform transform scale around the showcase CSG tree.",
                       [](Comp& c, float v) { c.Sdf.Scale = v; });
        AddFloatSlider(body, target, ctx.Undo, "Hit Epsilon", comp.Sdf.HitEpsilon, 0.0001f, 0.02f,
                       defaults.Sdf.HitEpsilon, "Sphere-tracing surface hit threshold.",
                       [](Comp& c, float v) { c.Sdf.HitEpsilon = v; });
    }

    // Procedural Rock Formations
    if (Foldout* section = AddNativeSection(ctx.Parent, "rock", "Procedural Rock Formations", false))
    {
        UIElement* body = section->GetContentContainer();
        const std::vector<Dropdown::Option> stoneOptions = {
            {"0", std::string(StoneTypeLabel(StoneType::Granite))},
            {"1", std::string(StoneTypeLabel(StoneType::Sandstone))},
            {"2", std::string(StoneTypeLabel(StoneType::Limestone))},
        };
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body,
                "Stone Type",
                stoneOptions,
                static_cast<int>(comp.Rock.Stone),
                "Geological stratification profile."))
        {
            dd->SetOnValueChanged([target, undo = ctx.Undo](const std::string& value) {
                ApplyDiscreteEdit(target, undo, "Change Rock Stone Type", [value](Comp& c) {
                    if (value == "0") c.Rock.Stone = StoneType::Granite;
                    else if (value == "1") c.Rock.Stone = StoneType::Sandstone;
                    else if (value == "2") c.Rock.Stone = StoneType::Limestone;
                });
            });
        }
        AddFloatSlider(body, target, ctx.Undo, "Base Radius", comp.Rock.BaseRadius, 0.5f, 3.5f,
                       defaults.Rock.BaseRadius, "Base boulder formation radius.",
                       [](Comp& c, float v) { c.Rock.BaseRadius = v; });
        AddFloatSlider(body, target, ctx.Undo, "Displacement", comp.Rock.DisplacementScale, 0.0f, 0.4f,
                       defaults.Rock.DisplacementScale, "World-space rock stratification displacement.",
                       [](Comp& c, float v) { c.Rock.DisplacementScale = v; });
        AddFloatSlider(body, target, ctx.Undo, "Smooth Blend", comp.Rock.SmoothBlend, 0.05f, 0.9f,
                       defaults.Rock.SmoothBlend, "Smooth union blend between rock ellipsoid lobes.",
                       [](Comp& c, float v) { c.Rock.SmoothBlend = v; });
    }

    // Road Junction Meshing
    if (Foldout* section = AddNativeSection(ctx.Parent, "road", "Road Junction Meshing", false))
    {
        UIElement* body = section->GetContentContainer();
        AddIntSlider(body, target, ctx.Undo, "Arm Count", static_cast<int>(comp.Road.ArmCount), 3, 6,
                     static_cast<int>(defaults.Road.ArmCount),
                     "Number of incident road ribbons entering the junction.",
                     [](Comp& c, int v) { c.Road.ArmCount = static_cast<std::uint32_t>(v); });
        AddFloatSlider(body, target, ctx.Undo, "Road Half Width", comp.Road.RoadHalfWidth, 0.8f, 5.0f,
                       defaults.Road.RoadHalfWidth, "Half width of each incident road ribbon.",
                       [](Comp& c, float v) { c.Road.RoadHalfWidth = v; });
        AddFloatSlider(body, target, ctx.Undo, "Kerb Radius", comp.Road.KerbRadius, 0.4f, 4.0f,
                       defaults.Road.KerbRadius, "Minimum setback radius for Bezier kerb corners.",
                       [](Comp& c, float v) { c.Road.KerbRadius = v; });
        AddFloatSlider(body, target, ctx.Undo, "Sidewalk Width", comp.Road.SidewalkWidth, 0.4f, 3.5f,
                       defaults.Road.SidewalkWidth, "Swept sidewalk ribbon width.",
                       [](Comp& c, float v) { c.Road.SidewalkWidth = v; });
        InspectorDrag::AddToggleRow(
            body,
            "Asymmetric",
            comp.Road.Asymmetric,
            [target, undo = ctx.Undo](bool enabled) {
                ApplyDiscreteEdit(target, undo, "Toggle Asymmetric Junction", [enabled](Comp& c) {
                    c.Road.Asymmetric = enabled;
                });
            },
            "Vary incident arm angle and road width.");
    }

    // Branching SDF Growth
    if (Foldout* section = AddNativeSection(ctx.Parent, "branch", "Branching SDF Growth", false))
    {
        UIElement* body = section->GetContentContainer();
        AddFloatSlider(body, target, ctx.Undo, "Trunk Length", comp.Branch.TrunkLength, 0.6f, 3.5f,
                       defaults.Branch.TrunkLength, "Length of primary stem segment.",
                       [](Comp& c, float v) { c.Branch.TrunkLength = v; });
        AddFloatSlider(body, target, ctx.Undo, "Branch Angle", comp.Branch.BranchAngleDeg, 15.0f, 75.0f,
                       defaults.Branch.BranchAngleDeg, "Lateral branch divergence angle in degrees.",
                       [](Comp& c, float v) { c.Branch.BranchAngleDeg = v; });
        AddFloatSlider(body, target, ctx.Undo, "Smooth Blend", comp.Branch.SmoothBlend, 0.0f, 0.25f,
                       defaults.Branch.SmoothBlend, "Log-sum-exp smooth blend radius between branches.",
                       [](Comp& c, float v) { c.Branch.SmoothBlend = v; });
        AddFloatSlider(body, target, ctx.Undo, "Cup Depth", comp.Branch.CupDepth, 0.0f, 1.0f,
                       defaults.Branch.CupDepth, "Terminal bud cup recess depth.",
                       [](Comp& c, float v) { c.Branch.CupDepth = v; });
    }

    // Genome-Driven Organism Growth
    if (Foldout* section = AddNativeSection(ctx.Parent, "organism", "Genome-Driven Organism Growth", false))
    {
        UIElement* body = section->GetContentContainer();
        const std::vector<Dropdown::Option> archetypeOptions = {
            {"0", std::string(OrganismArchetypeLabel(OrganismArchetype::Auto))},
            {"1", std::string(OrganismArchetypeLabel(OrganismArchetype::Biped))},
            {"2", std::string(OrganismArchetypeLabel(OrganismArchetype::Quadruped))},
            {"3", std::string(OrganismArchetypeLabel(OrganismArchetype::Hexapod))},
            {"4", std::string(OrganismArchetypeLabel(OrganismArchetype::Radial))},
        };
        if (Dropdown* dd = InspectorUI::AddDropdownRow(
                body,
                "Archetype",
                archetypeOptions,
                static_cast<int>(comp.Organism.Archetype),
                "Override or auto-select species body plan from seed."))
        {
            dd->SetOnValueChanged([target, undo = ctx.Undo](const std::string& value) {
                ApplyDiscreteEdit(target, undo, "Change Organism Archetype", [value](Comp& c) {
                    if (value == "0") c.Organism.Archetype = OrganismArchetype::Auto;
                    else if (value == "1") c.Organism.Archetype = OrganismArchetype::Biped;
                    else if (value == "2") c.Organism.Archetype = OrganismArchetype::Quadruped;
                    else if (value == "3") c.Organism.Archetype = OrganismArchetype::Hexapod;
                    else if (value == "4") c.Organism.Archetype = OrganismArchetype::Radial;
                });
            });
        }
        AddFloatSlider(body, target, ctx.Undo, "Global Scale", comp.Organism.GlobalScale, 0.4f, 2.5f,
                       defaults.Organism.GlobalScale, "Uniform organism scale.",
                       [](Comp& c, float v) { c.Organism.GlobalScale = v; });
        AddFloatSlider(body, target, ctx.Undo, "Limb Flex", comp.Organism.LimbFlexBias, 0.0f, 1.0f,
                       defaults.Organism.LimbFlexBias, "Articulated joint flexion bias.",
                       [](Comp& c, float v) { c.Organism.LimbFlexBias = v; });
    }

    // Actions
    InspectorUI::AddActionButton(
        ctx.Parent,
        "sdf-and-procgeo-actions-row",
        "Reset Defaults",
        [target, undo = ctx.Undo, refresh = ctx.RequestInspectorRefresh]() {
            ApplyDiscreteEdit(target, undo, "Reset SDF & ProcGeo Defaults", [](Comp& c) {
                c = Comp{};
            });
            if (refresh)
                refresh();
        },
        "Restore default SDF and procedural geometry parameters.");

    // Solver Readout (read-only preview)
    if (Foldout* section = AddNativeSection(ctx.Parent, "readout", "Solver Readout", true))
    {
        UIElement* body = section->GetContentContainer();
        Label* primaryLabel = InspectorUI::AddReadoutRow(body, "Primary", nullptr, "-", nullptr);
        Label* secondaryLabel = InspectorUI::AddReadoutRow(body, "Secondary", nullptr, "-", nullptr);
        Label* summaryLabel = InspectorUI::AddReadoutRow(body, "Summary", nullptr, "-", nullptr);
        readout->Primary = UIElement::MakeWeakRef(primaryLabel);
        readout->Secondary = UIElement::MakeWeakRef(secondaryLabel);
        readout->Summary = UIElement::MakeWeakRef(summaryLabel);
        readout->Refresh(comp);
    }
}

} // namespace GameEngine::SdfAndProcgeo
