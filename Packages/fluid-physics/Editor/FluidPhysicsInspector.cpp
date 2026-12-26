#include "FluidPhysicsInspector.h"

#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "EditorChangeNotifications.h"
#include "FlipGridSolver.h"
#include "FluidPhysicsComponent.h"
#include "GranularSoilDeposition.h"
#include "InspectorRegistry.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Inspectors/InspectorUIHelpers.h"
#include "SphFluidSolver.h"
#include "StiffRodSolver.h"
#include "Types/FormatNumber.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Foldout.h"
#include "UI/Controls/IntField.h"
#include "UI/Controls/Label.h"
#include "UndoRedo/History/HistorySnapshotCommand.h"
#include "UndoRedo/UndoRedoService.h"

#include <algorithm>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace GameEngine::FluidPhysics
{
namespace
{

using Comp = Components::FluidPhysics;
using History = Editor::UndoRedoService;
using Snapshot = History::SnapshotTarget::Snapshot;

bool& SectionExpandedState(std::string_view key, bool expandedByDefault)
{
    static std::map<std::string, bool, std::less<>> s_Flags;
    if (auto it = s_Flags.find(key); it != s_Flags.end())
        return it->second;
    return s_Flags.emplace(std::string(key), expandedByDefault).first->second;
}

Foldout* AddSection(UIElement* parent, std::string_view key, std::string_view title, bool expandedByDefault)
{
    if (!parent)
        return nullptr;

    const std::string fullKey = "FluidPhysics/" + std::string(key);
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

struct FluidPhysicsEdit
{
    ECS::World* World = nullptr;
    ECS::EntityHandle Entity{};
    Editor::EditorChangeNotifications* Notifications = nullptr;

    static bool Capture(const FluidPhysicsEdit& target, Snapshot& outBytes)
    {
        if (!target.World || !target.Entity.IsValid() || !target.World->IsValid(target.Entity))
            return false;
        const auto* comp = target.World->GetComponent<Comp>(target.Entity);
        if (!comp)
            return false;
        outBytes.resize(sizeof(Comp));
        std::memcpy(outBytes.data(), comp, sizeof(Comp));
        return true;
    }

    static bool Restore(const FluidPhysicsEdit& target, const Snapshot& bytes)
    {
        if (!target.World || !target.Entity.IsValid() || !target.World->IsValid(target.Entity))
            return false;
        if (bytes.size() != sizeof(Comp))
            return false;
        Comp value{};
        std::memcpy(&value, bytes.data(), sizeof(Comp));
        auto* dst = target.World->GetComponentForWrite<Comp>(target.Entity);
        if (!dst)
            return false;
        std::memcpy(dst, &value, sizeof(Comp));
        return true;
    }

    static void Notify(const FluidPhysicsEdit& target, Editor::EditChangeKind kind)
    {
        if (target.Notifications && target.World && target.Entity.IsValid())
            target.Notifications->NotifyComponentChange<Comp>(target.World, target.Entity, kind);
    }
};

ECS::World* ResolveWorld(const InspectorContext& ctx)
{
    return ctx.GetWorld ? ctx.GetWorld() : ctx.World;
}

template <typename MutateFn>
void CommitDiscreteEdit(const InspectorContext& ctx,
                        const std::string& label,
                        MutateFn&& mutate,
                        bool refreshInspector = false)
{
    ECS::World* world = ResolveWorld(ctx);
    if (!world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
        return;
    const auto* existing = world->GetComponent<Comp>(ctx.Entity);
    if (!existing)
        return;

    Comp updated{};
    std::memcpy(&updated, existing, sizeof(Comp));
    mutate(updated);

    FluidPhysicsEdit target{world, ctx.Entity, ctx.ChangeNotifications};
    if (ctx.Undo)
    {
        Snapshot before;
        if (!FluidPhysicsEdit::Capture(target, before))
            return;
        Snapshot after(sizeof(Comp));
        std::memcpy(after.data(), &updated, sizeof(Comp));
        if (before == after)
            return;
        ctx.Undo->Execute(std::make_unique<Editor::HistorySnapshotCommand>(
            label,
            History::SnapshotTarget(target, FluidPhysicsEdit::Capture, FluidPhysicsEdit::Restore, FluidPhysicsEdit::Notify),
            std::move(before),
            std::move(after)));
    }
    else
    {
        auto* dst = world->GetComponentForWrite<Comp>(ctx.Entity);
        if (!dst)
            return;
        std::memcpy(dst, &updated, sizeof(Comp));
        FluidPhysicsEdit::Notify(target, Editor::EditChangeKind::Commit);
    }

    if (refreshInspector && ctx.RequestInspectorRefresh)
        ctx.RequestInspectorRefresh();
}

template <typename SetterFn>
void AddSlider(UIElement* parent,
               const InspectorContext& ctx,
               const std::string& label,
               float initial,
               float minValue,
               float maxValue,
               float defaultValue,
               SetterFn setter,
               const char* tooltip = nullptr,
               const char* unit = nullptr)
{
    auto edit = std::make_shared<History::InteractiveEdit>();
    auto apply = [ctx, edit, label, setter](float value, bool commit)
    {
        ECS::World* world = ResolveWorld(ctx);
        if (!world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
            return;
        FluidPhysicsEdit target{world, ctx.Entity, ctx.ChangeNotifications};

        auto writeValue = [world, entity = ctx.Entity, setter, value]()
        {
            if (auto* comp = world->GetComponentForWrite<Comp>(entity))
                setter(*comp, value);
        };

        if (!ctx.Undo)
        {
            writeValue();
            FluidPhysicsEdit::Notify(target, commit ? Editor::EditChangeKind::Commit : Editor::EditChangeKind::Preview);
            return;
        }
        if (!*edit)
        {
            *edit = ctx.Undo->BeginInteractiveEdit(
                "Change " + label,
                History::SnapshotTarget(target, FluidPhysicsEdit::Capture, FluidPhysicsEdit::Restore, FluidPhysicsEdit::Notify));
        }
        if (!*edit)
        {
            writeValue();
            return;
        }
        if (commit)
        {
            writeValue();
            edit->Commit();
        }
        else
        {
            edit->Preview(writeValue);
        }
    };

    auto row = InspectorDrag::AddFloatSliderRow(
        parent,
        label,
        initial,
        minValue,
        maxValue,
        [apply](float v) { apply(v, false); },
        [apply](float v) { apply(v, true); },
        tooltip,
        unit);
    InspectorDrag::SetupLabelDragSlider(row.Label, row.Slider, nullptr, nullptr, defaultValue);
}

void BuildTelemetryReadout(UIElement* parent, const Comp& comp)
{
    Foldout* section = AddSection(parent, "telemetry", "Solver Preview Telemetry", true);
    if (!section)
        return;
    UIElement* body = section->GetContentContainer();
    if (!body)
        return;

    switch (comp.Mode)
    {
    case Components::FluidPhysicsMode::Sph:
    {
        SphParameters params;
        params.SmoothingRadius = comp.SphSmoothingRadius;
        params.RestDensity = comp.SphRestDensity;
        params.PressureStiffness = comp.SphPressureStiffness;
        params.Viscosity = comp.SphViscosity;
        params.SurfaceTension = comp.SphSurfaceTension;
        params.BoundsMin = Mathematics::Vector3{-0.8f, 0.0f, -0.8f};
        params.BoundsMax = Mathematics::Vector3{0.8f, 1.6f, 0.8f};
        SphFluidSolver solver(params);
        solver.InitializeBlock(Mathematics::Vector3{-0.25f, 0.1f, -0.25f},
                               Mathematics::Vector3{0.25f, 0.6f, 0.25f},
                               0.1f,
                               true);
        const SphDiagnostics d = solver.ComputeDiagnostics();
        InspectorUI::AddReadoutRow(body, "Particles", nullptr,
                                   std::to_string(d.ParticleCount) + " (" + std::to_string(d.OutOfBoundsCount) + " oob)",
                                   nullptr);
        InspectorUI::AddReadoutRow(body, "Density avg/max", nullptr,
                                   FormatFixed(d.AverageDensity, 1) + " / " + FormatFixed(d.MaxDensity, 1) + " kg/m^3",
                                   nullptr);
        InspectorUI::AddReadoutRow(body, "Kinetic E / Speed", nullptr,
                                   FormatFixed(d.KineticEnergy, 3) + " J / " + FormatFixed(d.MaxSpeed, 2) + " m/s",
                                   nullptr);
        break;
    }
    case Components::FluidPhysicsMode::Flip:
    {
        FlipParameters params;
        params.Nx = 12;
        params.Ny = 12;
        params.Nz = 12;
        params.CellSize = 0.1f;
        params.FlipRatio = comp.FlipRatio;
        params.OverRelaxation = comp.FlipOverRelaxation;
        params.Gravity.y = comp.FlipGravityY;
        FlipGridSolver solver(params);
        solver.InitializeBlock(Mathematics::Vector3{0.2f, 0.2f, 0.2f},
                               Mathematics::Vector3{0.6f, 0.7f, 0.6f},
                               2);
        const FlipDiagnostics d = solver.ComputeDiagnostics();
        InspectorUI::AddReadoutRow(body, "Particles / Cells", nullptr,
                                   std::to_string(d.ParticleCount) + " / " + std::to_string(d.FluidCellCount) + " fluid",
                                   nullptr);
        InspectorUI::AddReadoutRow(body, "Divergence max/rms", nullptr,
                                   FormatFixed(d.MaxDivergence, 4) + " / " + FormatFixed(d.RmsDivergence, 4),
                                   nullptr);
        InspectorUI::AddReadoutRow(body, "Total Mass", nullptr,
                                   FormatFixed(d.TotalMass, 1) + " kg",
                                   nullptr);
        break;
    }
    case Components::FluidPhysicsMode::Soil:
    {
        SoilDepositionParameters params;
        params.Nx = 21;
        params.Ny = 18;
        params.Nz = 21;
        params.AngleOfReposeDeg = comp.SoilAngleOfReposeDeg;
        params.VoxelSize = comp.SoilVoxelSize;
        GranularSoilDeposition soil(params);
        soil.FillBedrockFloor(1);
        const int srcX = std::clamp(comp.SoilSourceX, 0, params.Nx - 1);
        const int srcZ = std::clamp(comp.SoilSourceZ, 0, params.Nz - 1);
        soil.DepositFromSource(srcX, srcZ, 120);
        const SoilDiagnostics d = soil.ComputeDiagnostics(srcX, srcZ);
        InspectorUI::AddReadoutRow(body, "Soil Voxels", nullptr,
                                   std::to_string(d.SoilVoxelCount) + " (max H=" + std::to_string(d.MaxHeight) + ")",
                                   nullptr);
        InspectorUI::AddReadoutRow(body, "Spikes / Floating", nullptr,
                                   std::to_string(d.NeedleSpikeCount) + " / " + std::to_string(d.FloatingSoilCount),
                                   nullptr);
        InspectorUI::AddReadoutRow(body, "Slope / Cache", nullptr,
                                   FormatFixed(d.EstimatedSlopeDeg, 1) + " deg / " + (d.ColumnCacheValid ? "Valid" : "Invalid"),
                                   nullptr);
        break;
    }
    case Components::FluidPhysicsMode::Rod:
    {
        RodSolverParameters params;
        params.Gravity.y = comp.RodGravityY;
        params.LinearDamping = comp.RodLinearDamping;
        params.AngularDamping = comp.RodAngularDamping;
        StiffRodSolver rod(params);
        rod.BuildCantileverChain(
            8,
            0.35f,
            Mathematics::Vector3{0.0f, 3.0f, 0.0f},
            Mathematics::Vector3{1.0f, 0.0f, 0.0f},
            0.4f,
            1.0e-6f,
            2.0e-4f,
            2.0e-4f);
        const RodDiagnostics d = rod.ComputeDiagnostics();
        InspectorUI::AddReadoutRow(body, "Segments / Topology", nullptr,
                                   std::to_string(d.SegmentCount) + " / " + (d.TopologyValid ? "Valid" : "Cycle"),
                                   nullptr);
        InspectorUI::AddReadoutRow(body, "Stretch / Bend Err", nullptr,
                                   FormatFixed(d.MaxStretchError, 5) + " m / " + FormatFixed(d.MaxBendTwistError, 4),
                                   nullptr);
        InspectorUI::AddReadoutRow(body, "Residual / Iters", nullptr,
                                   FormatFixed(d.TotalPotentialResidual, 4) + " / " + std::to_string(d.LastNewtonIterations),
                                   nullptr);
        break;
    }
    }
}

} // namespace

void BuildFluidPhysicsInspector(const InspectorContext& ctx)
{
    ECS::World* world = ResolveWorld(ctx);
    if (!ctx.Parent || !world || !ctx.Entity.IsValid() || !world->IsValid(ctx.Entity))
        return;
    const auto* comp = world->GetComponent<Comp>(ctx.Entity);
    if (!comp)
        return;

    const Comp snapshot = *comp;

    const std::vector<Dropdown::Option> modeOptions = {
        {"0", "SPH Liquid"},
        {"1", "FLIP/PIC Grid"},
        {"2", "Granular Soil"},
        {"3", "Stiff Rod"},
    };
    Dropdown* modeDropdown = InspectorUI::AddDropdownRow(
        ctx.Parent,
        "Solver Mode",
        modeOptions,
        static_cast<int>(snapshot.Mode),
        "Select which fluid, granular, or stiff-rod solver drives this entity.");
    if (modeDropdown)
    {
        modeDropdown->SetOnValueChanged([ctx](const std::string& val) {
            Components::FluidPhysicsMode mode = Components::FluidPhysicsMode::Sph;
            if (val == "1")
                mode = Components::FluidPhysicsMode::Flip;
            else if (val == "2")
                mode = Components::FluidPhysicsMode::Soil;
            else if (val == "3")
                mode = Components::FluidPhysicsMode::Rod;
            CommitDiscreteEdit(ctx, "Change Fluid Physics Mode",
                               [mode](Comp& c) { c.Mode = mode; },
                               /*refreshInspector=*/true);
        });
    }

    if (snapshot.Mode == Components::FluidPhysicsMode::Sph)
    {
        if (Foldout* sec = AddSection(ctx.Parent, "sph", "SPH Liquid Parameters", true))
        {
            UIElement* body = sec->GetContentContainer();
            AddSlider(body, ctx, "Smoothing Radius", snapshot.SphSmoothingRadius, 0.08f, 0.5f, 0.2f,
                      [](Comp& c, float v) { c.SphSmoothingRadius = v; },
                      "Kernel support radius h for poly6, spiky, and viscosity kernels.", "m");
            AddSlider(body, ctx, "Rest Density", snapshot.SphRestDensity, 200.0f, 2000.0f, 1000.0f,
                      [](Comp& c, float v) { c.SphRestDensity = v; },
                      "Reference liquid density.", "kg/m^3");
            AddSlider(body, ctx, "Pressure Stiffness", snapshot.SphPressureStiffness, 0.2f, 20.0f, 3.0f,
                      [](Comp& c, float v) { c.SphPressureStiffness = v; },
                      "Gas equation-of-state stiffness constant.");
            AddSlider(body, ctx, "Viscosity", snapshot.SphViscosity, 0.0f, 2.0f, 0.18f,
                      [](Comp& c, float v) { c.SphViscosity = v; },
                      "Velocity diffusion coefficient.");
            AddSlider(body, ctx, "Surface Tension", snapshot.SphSurfaceTension, 0.0f, 1.0f, 0.0728f,
                      [](Comp& c, float v) { c.SphSurfaceTension = v; },
                      "Color-field surface tension strength.");
        }
    }
    else if (snapshot.Mode == Components::FluidPhysicsMode::Flip)
    {
        if (Foldout* sec = AddSection(ctx.Parent, "flip", "FLIP/PIC MAC-Grid Parameters", true))
        {
            UIElement* body = sec->GetContentContainer();
            AddSlider(body, ctx, "FLIP Ratio", snapshot.FlipRatio, 0.0f, 1.0f, 0.9f,
                      [](Comp& c, float v) { c.FlipRatio = v; },
                      "0 = damped PIC, 1 = lively FLIP velocity delta.");
            AddSlider(body, ctx, "Over-Relaxation", snapshot.FlipOverRelaxation, 1.0f, 1.9f, 1.7f,
                      [](Comp& c, float v) { c.FlipOverRelaxation = v; },
                      "SOR relaxation factor for pressure projection.");
            AddSlider(body, ctx, "Gravity Y", snapshot.FlipGravityY, -25.0f, 0.0f, -9.81f,
                      [](Comp& c, float v) { c.FlipGravityY = v; },
                      "Vertical gravitational acceleration.", "m/s^2");
        }
    }
    else if (snapshot.Mode == Components::FluidPhysicsMode::Soil)
    {
        if (Foldout* sec = AddSection(ctx.Parent, "soil", "Granular Soil Deposition Parameters", true))
        {
            UIElement* body = sec->GetContentContainer();
            AddSlider(body, ctx, "Angle of Repose", snapshot.SoilAngleOfReposeDeg, 10.0f, 70.0f, 35.0f,
                      [](Comp& c, float v) { c.SoilAngleOfReposeDeg = v; },
                      "Maximum stable slope angle before grains slump downhill.", "deg");
            AddSlider(body, ctx, "Voxel Size", snapshot.SoilVoxelSize, 0.05f, 1.0f, 0.25f,
                      [](Comp& c, float v) { c.SoilVoxelSize = v; },
                      "Grid cell size in world meters.", "m");

            auto srcX = std::make_unique<IntField>();
            srcX->SetValueWithoutNotify(snapshot.SoilSourceX);
            srcX->SetOnValueChanged([ctx](const int& v) {
                CommitDiscreteEdit(ctx, "Change Soil Source X",
                                   [val = std::clamp(v, 0, 20)](Comp& c) { c.SoilSourceX = val; });
            });
            InspectorUI::AddFieldRow(body, "Source X", std::move(srcX), "Grid X coordinate of the deposition source.");

            auto srcZ = std::make_unique<IntField>();
            srcZ->SetValueWithoutNotify(snapshot.SoilSourceZ);
            srcZ->SetOnValueChanged([ctx](const int& v) {
                CommitDiscreteEdit(ctx, "Change Soil Source Z",
                                   [val = std::clamp(v, 0, 20)](Comp& c) { c.SoilSourceZ = val; });
            });
            InspectorUI::AddFieldRow(body, "Source Z", std::move(srcZ), "Grid Z coordinate of the deposition source.");
        }
    }
    else if (snapshot.Mode == Components::FluidPhysicsMode::Rod)
    {
        if (Foldout* sec = AddSection(ctx.Parent, "rod", "Stiff Rod Chain Parameters", true))
        {
            UIElement* body = sec->GetContentContainer();
            AddSlider(body, ctx, "Gravity Y", snapshot.RodGravityY, -25.0f, 0.0f, -9.81f,
                      [](Comp& c, float v) { c.RodGravityY = v; },
                      "Vertical gravitational acceleration.", "m/s^2");
            AddSlider(body, ctx, "Linear Damping", snapshot.RodLinearDamping, 0.0f, 0.25f, 0.02f,
                      [](Comp& c, float v) { c.RodLinearDamping = v; },
                      "Per-step velocity damping.");
            AddSlider(body, ctx, "Angular Damping", snapshot.RodAngularDamping, 0.0f, 0.25f, 0.04f,
                      [](Comp& c, float v) { c.RodAngularDamping = v; },
                      "Per-step angular velocity damping.");
        }
    }

    InspectorUI::AddActionButton(
        ctx.Parent,
        "fluid-physics-reset-row",
        "Reset Defaults",
        [ctx]
        {
            CommitDiscreteEdit(
                ctx,
                "Reset Fluid Physics Defaults",
                [](Comp& c) { c = Comp{}; },
                /*refreshInspector=*/true);
        },
        "Restore all Fluid Physics parameters on this entity to defaults.");

    BuildTelemetryReadout(ctx.Parent, snapshot);
}

} // namespace GameEngine::FluidPhysics
