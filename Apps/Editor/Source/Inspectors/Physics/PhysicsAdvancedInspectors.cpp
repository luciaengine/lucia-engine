#include "Inspectors/Physics/PhysicsBodyInspector.h"

#include "EditorChangeNotifications.h"
#include "Editor/Entities/EditorECSHelpers.h"
#include "InspectorRegistry.h"
#include "Inspectors/InspectorComponent/InspectorComponentRowHelpers.h"
#include "Inspectors/InspectorDragHelpers.h"
#include "Mathematics/Interpolation.h"
#include "PhysicsECS/Components/ClothSurface.h"
#include "PhysicsECS/Components/PhysicsConstraint.h"
#include "PhysicsECS/Components/PhysicsRagdoll.h"
#include "PhysicsECS/Components/WheeledVehicle.h"
#include "UI/Controls/EnumField.h"
#include "UndoRedo/UndoRedoService.h"

#include <algorithm>

namespace GameEngine
{
namespace
{

constexpr EnumEntry<Components::ConstraintKind> kConstraintKinds[] = {
    {Components::ConstraintKind::Distance, "Distance"},
    {Components::ConstraintKind::Fixed, "Fixed"},
    {Components::ConstraintKind::Point, "Point"},
    {Components::ConstraintKind::Hinge, "Hinge"},
    {Components::ConstraintKind::Slider, "Slider"},
    {Components::ConstraintKind::Cone, "Cone"},
};

enum class ConstraintMotorModeUi : uint8
{
    Off = 0,
    Velocity = 1,
    Position = 2,
};

constexpr EnumEntry<ConstraintMotorModeUi> kMotorModes[] = {
    {ConstraintMotorModeUi::Off, "Off"},
    {ConstraintMotorModeUi::Velocity, "Velocity"},
    {ConstraintMotorModeUi::Position, "Position"},
};

} // namespace

void RegisterPhysicsAdvancedInspectors()
{
    using namespace InspectorDrag;

    InspectorRegistry::Get().RegisterComponentInspector<Components::PhysicsConstraint>(
        [](const InspectorContext& ctx)
        {
            if (!ctx.Parent || !ctx.World || !ctx.Entity.IsValid())
                return;
            const auto* comp = ctx.World->GetComponent<Components::PhysicsConstraint>(ctx.Entity);
            if (!comp)
                return;

            auto* w = ctx.World;
            const auto e = ctx.Entity;
            auto* n = ctx.ChangeNotifications;
            auto* undo = ctx.Undo;

            auto* kindField = InspectorUI::AddEnumRow(ctx.Parent, "Kind", kConstraintKinds, comp->kind,
                                                      "Joint constraint solver type.");
            kindField->SetOnValueChanged(
                [w, e, n, undo](Components::ConstraintKind v)
                {
                    CommitComponentWithUndo<Components::PhysicsConstraint>(
                        w, e, n, undo, "Change Constraint Kind",
                        [v](Components::PhysicsConstraint& c)
                        {
                            c.kind = v;
                            c.initialized = false;
                        });
                });

            AddToggleRow(
                ctx.Parent, "Enabled", comp->enabled,
                [w, e, n, undo](bool v)
                {
                    CommitComponentWithUndo<Components::PhysicsConstraint>(
                        w, e, n, undo, "Toggle Constraint Enabled",
                        [v](Components::PhysicsConstraint& c) { c.enabled = v; });
                });

            AddToggleRow(
                ctx.Parent, "Enable Collision", comp->enableCollision,
                [w, e, n, undo](bool v)
                {
                    CommitComponentWithUndo<Components::PhysicsConstraint>(
                        w, e, n, undo, "Toggle Constraint Collision",
                        [v](Components::PhysicsConstraint& c)
                        {
                            c.enableCollision = v;
                            c.initialized = false;
                        });
                });

            AddComponentFloatRowWithDrag<Components::PhysicsConstraint>(
                ctx.Parent, "Min Limit", comp->minLimit, w, e, n, undo, "Change Constraint Min Limit",
                [](Components::PhysicsConstraint& c, float v)
                {
                    c.minLimit = v;
                    c.initialized = false;
                },
                -1.0f);
            AddComponentFloatRowWithDrag<Components::PhysicsConstraint>(
                ctx.Parent, "Max Limit", comp->maxLimit, w, e, n, undo, "Change Constraint Max Limit",
                [](Components::PhysicsConstraint& c, float v)
                {
                    c.maxLimit = v;
                    c.initialized = false;
                },
                -1.0f);

            auto* motorField = InspectorUI::AddEnumRow(
                ctx.Parent, "Motor Mode", kMotorModes,
                static_cast<ConstraintMotorModeUi>(std::clamp<uint8>(comp->motorMode, 0u, 2u)),
                "Optional joint angular/linear motor drive.");
            motorField->SetOnValueChanged(
                [w, e, n, undo](ConstraintMotorModeUi v)
                {
                    CommitComponentWithUndo<Components::PhysicsConstraint>(
                        w, e, n, undo, "Change Constraint Motor Mode",
                        [v](Components::PhysicsConstraint& c) { c.motorMode = static_cast<uint8>(v); });
                });

            AddComponentFloatRowWithDrag<Components::PhysicsConstraint>(
                ctx.Parent, "Motor Target", comp->motorTarget, w, e, n, undo,
                "Change Constraint Motor Target",
                [](Components::PhysicsConstraint& c, float v) { c.motorTarget = v; }, 0.0f);
        });

    InspectorRegistry::Get().RegisterComponentInspector<Components::WheeledVehicle>(
        [](const InspectorContext& ctx)
        {
            if (!ctx.Parent || !ctx.World || !ctx.Entity.IsValid())
                return;
            const auto* comp = ctx.World->GetComponent<Components::WheeledVehicle>(ctx.Entity);
            if (!comp)
                return;

            auto* w = ctx.World;
            const auto e = ctx.Entity;
            auto* n = ctx.ChangeNotifications;
            auto* undo = ctx.Undo;

            AddToggleRow(
                ctx.Parent, "Enabled", comp->enabled,
                [w, e, n, undo](bool v)
                {
                    CommitComponentWithUndo<Components::WheeledVehicle>(
                        w, e, n, undo, "Toggle Wheeled Vehicle",
                        [v](Components::WheeledVehicle& u) { u.enabled = v; });
                });
            AddComponentIntRowWithDrag<Components::WheeledVehicle>(
                ctx.Parent, "Wheel Count", static_cast<int>(comp->wheelCount), w, e, n, undo,
                "Change Wheel Count",
                [](Components::WheeledVehicle& u, int v)
                {
                    u.wheelCount = static_cast<uint32>(std::clamp(v, 2, 8));
                    u.initialized = false;
                },
                4)->SetRange(2, 8);
            AddComponentFloatRowWithDrag<Components::WheeledVehicle>(
                ctx.Parent, "Wheel Radius", comp->wheelRadius, w, e, n, undo, "Change Wheel Radius",
                [](Components::WheeledVehicle& u, float v)
                {
                    u.wheelRadius = std::max(0.05f, v);
                    u.initialized = false;
                },
                0.35f, nullptr, {}, 0.05f);
            AddComponentFloatRowWithDrag<Components::WheeledVehicle>(
                ctx.Parent, "Max Torque", comp->maxTorque, w, e, n, undo, "Change Engine Max Torque",
                [](Components::WheeledVehicle& u, float v)
                {
                    u.maxTorque = std::max(0.0f, v);
                    u.initialized = false;
                },
                550.0f, nullptr, {}, 0.0f);
            AddComponentFloatRowWithDrag<Components::WheeledVehicle>(
                ctx.Parent, "Throttle", comp->throttle, w, e, n, undo, "Change Vehicle Throttle",
                [](Components::WheeledVehicle& u, float v) { u.throttle = Math::Clamp01(v); }, 0.0f, "",
                {}, 0.0f, 1.0f);
            AddComponentFloatRowWithDrag<Components::WheeledVehicle>(
                ctx.Parent, "Steer", comp->steer, w, e, n, undo, "Change Vehicle Steer",
                [](Components::WheeledVehicle& u, float v) { u.steer = std::clamp(v, -1.0f, 1.0f); }, 0.0f,
                "", {}, -1.0f, 1.0f);
            AddComponentFloatRowWithDrag<Components::WheeledVehicle>(
                ctx.Parent, "Brake", comp->brake, w, e, n, undo, "Change Vehicle Brake",
                [](Components::WheeledVehicle& u, float v) { u.brake = Math::Clamp01(v); }, 0.0f, "", {},
                0.0f, 1.0f);
        });

    InspectorRegistry::Get().RegisterComponentInspector<Components::ClothSurface>(
        [](const InspectorContext& ctx)
        {
            if (!ctx.Parent || !ctx.World || !ctx.Entity.IsValid())
                return;
            const auto* comp = ctx.World->GetComponent<Components::ClothSurface>(ctx.Entity);
            if (!comp)
                return;

            auto* w = ctx.World;
            const auto e = ctx.Entity;
            auto* n = ctx.ChangeNotifications;
            auto* undo = ctx.Undo;

            AddToggleRow(
                ctx.Parent, "Enabled", comp->enabled,
                [w, e, n, undo](bool v)
                {
                    CommitComponentWithUndo<Components::ClothSurface>(
                        w, e, n, undo, "Toggle Cloth Surface",
                        [v](Components::ClothSurface& u) { u.enabled = v; });
                });
            AddToggleRow(
                ctx.Parent, "Pin Top Corners", comp->pinTopCorners,
                [w, e, n, undo](bool v)
                {
                    CommitComponentWithUndo<Components::ClothSurface>(
                        w, e, n, undo, "Toggle Cloth Top Corners",
                        [v](Components::ClothSurface& u)
                        {
                            u.pinTopCorners = v;
                            u.initialized = false;
                        });
                });
            AddComponentFloatRowWithDrag<Components::ClothSurface>(
                ctx.Parent, "Width (m)", comp->width, w, e, n, undo, "Change Cloth Width",
                [](Components::ClothSurface& u, float v)
                {
                    u.width = std::max(0.1f, v);
                    u.initialized = false;
                },
                2.0f, nullptr, {}, 0.1f);
            AddComponentFloatRowWithDrag<Components::ClothSurface>(
                ctx.Parent, "Height (m)", comp->height, w, e, n, undo, "Change Cloth Height",
                [](Components::ClothSurface& u, float v)
                {
                    u.height = std::max(0.1f, v);
                    u.initialized = false;
                },
                2.0f, nullptr, {}, 0.1f);
            AddComponentFloatRowWithDrag<Components::ClothSurface>(
                ctx.Parent, "Damping", comp->damping, w, e, n, undo, "Change Cloth Damping",
                [](Components::ClothSurface& u, float v) { u.damping = Math::Clamp01(v); }, 0.02f, "", {},
                0.0f, 1.0f);
            AddComponentFloatRowWithDrag<Components::ClothSurface>(
                ctx.Parent, "Wind Z", comp->windZ, w, e, n, undo, "Change Cloth Wind Z",
                [](Components::ClothSurface& u, float v) { u.windZ = v; }, 0.0f);
        });

    InspectorRegistry::Get().RegisterComponentInspector<Components::PhysicsRagdoll>(
        [](const InspectorContext& ctx)
        {
            if (!ctx.Parent || !ctx.World || !ctx.Entity.IsValid())
                return;
            const auto* comp = ctx.World->GetComponent<Components::PhysicsRagdoll>(ctx.Entity);
            if (!comp)
                return;

            auto* w = ctx.World;
            const auto e = ctx.Entity;
            auto* n = ctx.ChangeNotifications;
            auto* undo = ctx.Undo;

            AddToggleRow(
                ctx.Parent, "Active", comp->active,
                [w, e, n, undo](bool v)
                {
                    CommitComponentWithUndo<Components::PhysicsRagdoll>(
                        w, e, n, undo, "Toggle Ragdoll Active",
                        [v](Components::PhysicsRagdoll& u) { u.active = v; });
                });
            AddComponentFloatRowWithDrag<Components::PhysicsRagdoll>(
                ctx.Parent, "Part Mass (kg)", comp->partMass, w, e, n, undo, "Change Ragdoll Part Mass",
                [](Components::PhysicsRagdoll& u, float v)
                {
                    u.partMass = std::max(0.5f, v);
                    u.initialized = false;
                },
                15.0f, nullptr, {}, 0.5f);
            AddComponentFloatRowWithDrag<Components::PhysicsRagdoll>(
                ctx.Parent, "Torso Height (m)", comp->torsoHeight, w, e, n, undo,
                "Change Ragdoll Torso Height",
                [](Components::PhysicsRagdoll& u, float v)
                {
                    u.torsoHeight = std::max(0.2f, v);
                    u.initialized = false;
                },
                0.7f, nullptr, {}, 0.2f);
            AddComponentFloatRowWithDrag<Components::PhysicsRagdoll>(
                ctx.Parent, "Kinematic Drive", comp->kinematicDriveBlend, w, e, n, undo,
                "Change Ragdoll Kinematic Blend",
                [](Components::PhysicsRagdoll& u, float v) { u.kinematicDriveBlend = Math::Clamp01(v); },
                0.0f, "", {}, 0.0f, 1.0f);
        });
}

} // namespace GameEngine
