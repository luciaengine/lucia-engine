#include "SceneView/SurfaceAging/SurfaceAgingTool.h"

#include "Components/GeneratedEntity.h"
#include "Components/Hierarchy.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Rendering/SurfaceAging.h"
#include "Components/Terrain/Terrain.h"
#include "Components/Transform.h"
#include "ECS/ECS.h"
#include "ECS/ECSTemplates.h"
#include "EditorChangeNotifications.h"
#include "Engine/Rendering/ExternalProceduralProviders.h"
#include "Input/KeyCodes.h"
#include "Picking/ScenePick.h"
#include "Scene/SceneRaycast.h"
#include "SceneView/SceneViewController.h"
#include "SceneView/SceneViewEvents.h"
#include "SceneView/SceneViewGizmos.h"
#include "SceneView/SceneViewToolStripRegistry.h"
#include "SceneView/SceneViewTools.h"
#include "SurfaceAging/SurfaceAgingApi.h"
#include "SurfaceAging/SurfaceAgingPresets.h"
#include "Types/StringId.h"
#include "UI/ControlLayoutLoader.h"
#include "UI/Controls/Button.h"
#include "UI/Controls/Dropdown.h"
#include "UI/Controls/Label.h"
#include "UI/Controls/Slider.h"
#include "UndoRedo/EntityComponentsEdit.h"
#include "UndoRedo/UndoRedoService.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace GameEngine::Editor
{
namespace
{

using namespace SceneTools;
using Components::SurfaceAging;
using Components::SurfaceAgingBrushMask;
using Components::SurfaceAgingBrushMode;
using Components::SurfaceAgingBrushStroke;
using Components::SurfaceAgingDebugView;
using Components::SurfaceAgingMaskLayer;
using Components::SurfaceAgingPreset;
using Mathematics::Vector3;
using Mathematics::WorldPosition;

constexpr float kMinBrushRadius = 0.05f;
constexpr float kMaxBrushRadius = 6.0f;

enum class ToolMode : uint8
{
    ApplyInspect = 0,
    PaintBoost = 1,
    EraseMask = 2,
    SmoothMask = 3,
    ClearMask = 4,
};

struct SurfaceAgingToolSettings
{
    ToolMode Mode = ToolMode::PaintBoost;
    SurfaceAgingMaskLayer TargetLayer = SurfaceAgingMaskLayer::Global;
    SurfaceAgingPreset Preset = SurfaceAgingPreset::WeatheredPaintedMetal;
    SurfaceAgingDebugView DebugView = SurfaceAgingDebugView::Final;
    float Radius = 0.35f;
    float Strength = 0.75f;
    ECS::EntityHandle LastTarget{};
};

/// Resolves a raycast hit on a generated 3D peel/moss/scatter child back to its host entity.
ECS::EntityHandle ResolveAgingHost(ECS::World& world, ECS::EntityHandle hitEntity)
{
    ECS::EntityHandle current = hitEntity;
    for (int depth = 0; depth < 6 && world.IsValid(current); ++depth)
    {
        if (!world.HasComponent<Components::GeneratedEntity>(current))
            return current;
        const auto* parent = world.GetComponent<Components::Parent>(current);
        if (!parent || !parent->Entity.IsValid())
            return current;
        current = parent->Entity;
    }
    return current;
}

class SurfaceAgingBrushCommand final : public IEditorCommand
{
public:
    SurfaceAgingBrushCommand(ECS::World& world, EditorChangeNotifications* changes, ECS::EntityHandle entity,
                             std::string label,
                             std::optional<SurfaceAging> beforeAging, std::optional<SurfaceAging> afterAging,
                             std::optional<SurfaceAgingBrushMask> beforeMask, std::optional<SurfaceAgingBrushMask> afterMask)
        : m_World(world), m_Changes(changes), m_Entity(entity), m_Label(std::move(label)),
          m_BeforeAging(beforeAging), m_AfterAging(afterAging),
          m_BeforeMask(beforeMask), m_AfterMask(afterMask)
    {
    }

    const char* GetName() const override { return m_Label.c_str(); }
    void Do() override { Apply(m_AfterAging, m_AfterMask); }
    void Undo() override { Apply(m_BeforeAging, m_BeforeMask); }

private:
    void Apply(const std::optional<SurfaceAging>& aging, const std::optional<SurfaceAgingBrushMask>& mask)
    {
        if (!m_World.IsValid(m_Entity))
            return;
        if (aging.has_value())
        {
            if (auto* w = m_World.GetComponentForWrite<SurfaceAging>(m_Entity))
                *w = *aging;
            else
                m_World.AddComponentImmediate(m_Entity, *aging);
        }
        else if (m_World.HasComponent<SurfaceAging>(m_Entity))
        {
            m_World.RemoveComponentImmediate<SurfaceAging>(m_Entity);
        }

        if (mask.has_value())
        {
            if (auto* w = m_World.GetComponentForWrite<SurfaceAgingBrushMask>(m_Entity))
                *w = *mask;
            else
                m_World.AddComponentImmediate(m_Entity, *mask);
        }
        else if (m_World.HasComponent<SurfaceAgingBrushMask>(m_Entity))
        {
            m_World.RemoveComponentImmediate<SurfaceAgingBrushMask>(m_Entity);
        }

        if (m_Changes)
            m_Changes->NotifyComponentCommit<SurfaceAging>(&m_World, m_Entity);
    }

    ECS::World& m_World;
    EditorChangeNotifications* m_Changes = nullptr;
    ECS::EntityHandle m_Entity{};
    std::string m_Label;
    std::optional<SurfaceAging> m_BeforeAging;
    std::optional<SurfaceAging> m_AfterAging;
    std::optional<SurfaceAgingBrushMask> m_BeforeMask;
    std::optional<SurfaceAgingBrushMask> m_AfterMask;
};

class SurfaceAgingSceneTool final : public ISceneTool, public IGizmo
{
public:
    SurfaceAgingSceneTool(SceneViewController& view, std::shared_ptr<SurfaceAgingToolSettings> settings)
        : m_View(view), m_Settings(std::move(settings))
    {
    }

    std::shared_ptr<SurfaceAgingToolSettings> Settings() const { return m_Settings; }
    const char* GetName() const override { return "Surface Aging"; }

    std::string_view StatusText() const override
    {
        switch (m_Settings->Mode)
        {
        case ToolMode::ApplyInspect:
            return "Click a mesh or terrain to apply the selected Surface Aging preset.";
        case ToolMode::PaintBoost:
            return "Drag across a surface to boost aging locally. Press [ or ] to resize brush.";
        case ToolMode::EraseMask:
            return "Drag across a surface to erase aging locally. Press [ or ] to resize brush.";
        case ToolMode::SmoothMask:
            return "Drag across a surface to soften local brush edits.";
        case ToolMode::ClearMask:
            return "Click a surface to clear its local brush mask.";
        }
        return {};
    }

    void BindToolbar(UIElement& toolbar) { m_Toolbar = UIElement::MakeWeakRef(&toolbar); }

    bool OnKeyEvent(const SceneKeyEvent& event) override
    {
        if (!event.pressed || event.primary || event.ctrl || event.alt || event.shift || m_StrokeEntity.IsValid())
            return false;
        switch (event.keyCode)
        {
        case Input::kKeyCode_1: m_Settings->Mode = ToolMode::ApplyInspect; break;
        case Input::kKeyCode_2: m_Settings->Mode = ToolMode::PaintBoost; break;
        case Input::kKeyCode_3: m_Settings->Mode = ToolMode::EraseMask; break;
        case Input::kKeyCode_4: m_Settings->Mode = ToolMode::SmoothMask; break;
        case Input::kKeyCode_5: m_Settings->Mode = ToolMode::ClearMask; break;
        case Input::kKeyCode_LeftBracket:
            m_Settings->Radius = std::max(kMinBrushRadius, m_Settings->Radius / 1.25f);
            break;
        case Input::kKeyCode_RightBracket:
            m_Settings->Radius = std::min(kMaxBrushRadius, m_Settings->Radius * 1.25f);
            break;
        default:
            return false;
        }
        if (auto* toolbar = m_Toolbar.Get())
            UpdateSurfaceAgingPalette(*toolbar, m_View);
        return true;
    }

    void GatherGizmos(GizmoCollector& collector) override { collector.AddGizmo(this); }

    void Render(GizmoRenderContext& context) override
    {
        if (!m_Hover)
            return;
        ColorLinear color{0.35f, 0.78f, 0.98f, 1.0f};
        switch (m_Settings->Mode)
        {
        case ToolMode::ApplyInspect: color = {0.35f, 0.78f, 0.98f, 1.0f}; break;
        case ToolMode::PaintBoost:   color = {0.36f, 0.88f, 0.45f, 1.0f}; break;
        case ToolMode::EraseMask:    color = {0.95f, 0.36f, 0.32f, 1.0f}; break;
        case ToolMode::SmoothMask:   color = {0.96f, 0.76f, 0.28f, 1.0f}; break;
        case ToolMode::ClearMask:    color = {0.82f, 0.56f, 0.96f, 1.0f}; break;
        }
        const GizmoPoint p = context.ToDrawFrame(m_Hover->Point + m_Hover->WorldNormal * 0.008f);
        context.DrawWireCircle(p, m_Hover->WorldNormal, m_Settings->Radius, color, 1.75f);
        context.DrawWireCircle(p, m_Hover->WorldNormal, std::max(0.015f, m_Settings->Radius * 0.25f), color, 1.25f);
    }

    void OnPointerLeave() override
    {
        m_Hover.reset();
        CommitStroke();
    }

    void OnDeactivated() override { OnPointerLeave(); }

    void OnPointerEvent(const ScenePointerEvent& event) override
    {
        if (event.phase == PointerPhase::Up)
            CommitStroke();
        if (event.alt || event.button == PointerButton::Right)
            return;

        auto& world = m_View.GetWorld();
        Scene::PickOptions options;
        options.WaitForMeshBvh = event.phase == PointerPhase::Down;
        const auto result = Editor::Picking::PickScene(event.Ray, world, options);
        if (!result.Hit || result.Best.MeshBvhPending)
        {
            m_Hover.reset();
            return;
        }
        m_Hover = result.Best;
        const ECS::EntityHandle host = ResolveAgingHost(world, m_Hover->Entity);
        Engine::Renderer::ExternalProceduralMeshInfo extInfo{};
        if (!world.IsValid(host) ||
            (!world.HasComponent<Components::MeshRenderer>(host) &&
             !world.HasComponent<Components::Terrain>(host) &&
             !Engine::Renderer::ResolveExternalCpuMesh(world, host, extInfo)))
            return;

        if (event.phase == PointerPhase::Down && event.button == PointerButton::Left)
        {
            m_Settings->LastTarget = host;
            BeginStroke(world, host);
            ApplyAtHit(world, host, *m_Hover);
            if (m_Settings->Mode == ToolMode::ApplyInspect || m_Settings->Mode == ToolMode::ClearMask)
                CommitStroke();
            return;
        }

        if (event.phase == PointerPhase::Move && m_StrokeEntity.IsValid() && host == m_StrokeEntity)
        {
            if (m_LastPoint && (m_Hover->Point - *m_LastPoint).Length() < m_Settings->Radius * 0.35f)
                return;
            ApplyAtHit(world, host, *m_Hover);
        }
    }

    void ApplySelectedPresetToActiveEntity()
    {
        auto& world = m_View.GetWorld();
        const ECS::EntityHandle target = ResolveActiveTarget(world);
        if (!world.IsValid(target))
            return;
        std::optional<SurfaceAging> beforeAging;
        if (const auto* existing = world.GetComponent<SurfaceAging>(target))
            beforeAging = *existing;
        SurfaceAging afterAging = beforeAging.value_or(SurfaceAging{});
        ::GameEngine::SurfaceAging::ApplySurfaceAgingPreset(afterAging, m_Settings->Preset);
        afterAging.DebugView = m_Settings->DebugView;

        std::optional<SurfaceAgingBrushMask> maskCopy;
        if (const auto* existingMask = world.GetComponent<SurfaceAgingBrushMask>(target))
            maskCopy = *existingMask;

        if (auto* undo = m_View.GetUndoRedoService())
        {
            undo->Execute(std::make_unique<SurfaceAgingBrushCommand>(
                world, m_View.GetChangeNotifications(), target, "Apply Surface Aging preset",
                beforeAging, afterAging, maskCopy, maskCopy));
        }
    }

    void ApplySelectedDebugViewToActiveEntity()
    {
        auto& world = m_View.GetWorld();
        const ECS::EntityHandle target = ResolveActiveTarget(world);
        if (!world.IsValid(target))
            return;
        const auto* existing = world.GetComponent<SurfaceAging>(target);
        if (!existing || existing->DebugView == m_Settings->DebugView)
            return;
        SurfaceAging updated = *existing;
        updated.DebugView = m_Settings->DebugView;
        std::optional<SurfaceAgingBrushMask> maskCopy;
        if (const auto* existingMask = world.GetComponent<SurfaceAgingBrushMask>(target))
            maskCopy = *existingMask;
        if (auto* undo = m_View.GetUndoRedoService())
        {
            undo->Execute(std::make_unique<SurfaceAgingBrushCommand>(
                world, m_View.GetChangeNotifications(), target, "Change Surface Aging debug view",
                *existing, updated, maskCopy, maskCopy));
        }
    }

    void ClearMaskOnActiveEntity()
    {
        auto& world = m_View.GetWorld();
        const ECS::EntityHandle target = ResolveActiveTarget(world);
        if (!world.IsValid(target))
            return;
        const auto* existingMask = world.GetComponent<SurfaceAgingBrushMask>(target);
        if (!existingMask || existingMask->StrokeCount == 0u)
            return;
        std::optional<SurfaceAging> agingCopy;
        if (const auto* existingAging = world.GetComponent<SurfaceAging>(target))
            agingCopy = *existingAging;
        SurfaceAgingBrushMask cleared = *existingMask;
        cleared.StrokeCount = 0u;
        ++cleared.Revision;
        if (auto* undo = m_View.GetUndoRedoService())
        {
            undo->Execute(std::make_unique<SurfaceAgingBrushCommand>(
                world, m_View.GetChangeNotifications(), target, "Clear Surface Aging mask",
                agingCopy, agingCopy, *existingMask, cleared));
        }
    }

private:
    ECS::EntityHandle ResolveActiveTarget(ECS::World& world) const
    {
        if (m_Settings->LastTarget.IsValid() && world.IsValid(m_Settings->LastTarget))
            return m_Settings->LastTarget;
        const auto& selection = m_View.GetSelectedEntities();
        if (!selection.empty() && world.IsValid(selection.front()))
            return ResolveAgingHost(world, selection.front());
        return {};
    }

    void BeginStroke(ECS::World& world, ECS::EntityHandle host)
    {
        m_StrokeEntity = host;
        m_StrokeDirty = false;
        m_LastPoint.reset();
        m_BeforeAging.reset();
        m_BeforeMask.reset();
        if (const auto* a = world.GetComponent<SurfaceAging>(host))
            m_BeforeAging = *a;
        if (const auto* m = world.GetComponent<SurfaceAgingBrushMask>(host))
            m_BeforeMask = *m;
    }

    void ApplyAtHit(ECS::World& world, ECS::EntityHandle host, const Scene::PickHit& hit)
    {
        m_LastPoint = hit.Point;

        if (!world.HasComponent<SurfaceAging>(host))
        {
            SurfaceAging fresh{};
            ::GameEngine::SurfaceAging::ApplySurfaceAgingPreset(fresh, m_Settings->Preset);
            fresh.DebugView = m_Settings->DebugView;
            world.AddComponentImmediate(host, fresh);
            m_StrokeDirty = true;
        }
        else if (m_Settings->Mode == ToolMode::ApplyInspect)
        {
            if (auto* aging = world.GetComponentForWrite<SurfaceAging>(host))
            {
                ::GameEngine::SurfaceAging::ApplySurfaceAgingPreset(*aging, m_Settings->Preset);
                aging->DebugView = m_Settings->DebugView;
                m_StrokeDirty = true;
            }
            return;
        }

        if (m_Settings->Mode == ToolMode::ClearMask)
        {
            if (::GameEngine::SurfaceAging::ClearBrushMask(world, host))
                m_StrokeDirty = true;
            return;
        }

        Vector3 localCenter(static_cast<float>(hit.Point.X),
                            static_cast<float>(hit.Point.Y),
                            static_cast<float>(hit.Point.Z));
        float localRadius = m_Settings->Radius;
        if (const auto* wt = world.GetComponent<Components::WorldTransform>(host))
        {
            const glm::vec3 rel(static_cast<float>(hit.Point.X - wt->Position.X),
                                static_cast<float>(hit.Point.Y - wt->Position.Y),
                                static_cast<float>(hit.Point.Z - wt->Position.Z));
            const float det = glm::determinant(wt->Basis.GetGLM());
            if (std::fabs(det) > 1.0e-8f)
            {
                const glm::mat3 inv = glm::inverse(wt->Basis.GetGLM());
                const glm::vec3 loc = inv * rel;
                localCenter = Vector3(loc.x, loc.y, loc.z);
                const float avgScale = std::cbrt(std::fabs(det));
                if (avgScale > 1.0e-4f)
                    localRadius = m_Settings->Radius / avgScale;
            }
        }

        SurfaceAgingBrushStroke stroke{};
        stroke.LocalCenter = localCenter;
        stroke.Radius = localRadius;
        stroke.Strength = m_Settings->Strength;
        stroke.TargetLayer = m_Settings->TargetLayer;
        if (m_Settings->Mode == ToolMode::PaintBoost)
            stroke.Mode = SurfaceAgingBrushMode::Boost;
        else if (m_Settings->Mode == ToolMode::EraseMask)
            stroke.Mode = SurfaceAgingBrushMode::Erase;
        else
            stroke.Mode = SurfaceAgingBrushMode::Smooth;

        if (::GameEngine::SurfaceAging::AppendBrushStroke(world, host, stroke))
            m_StrokeDirty = true;
    }

    void CommitStroke()
    {
        if (!m_StrokeEntity.IsValid())
            return;
        auto& world = m_View.GetWorld();
        if (m_StrokeDirty && world.IsValid(m_StrokeEntity))
        {
            std::optional<SurfaceAging> afterAging;
            std::optional<SurfaceAgingBrushMask> afterMask;
            if (const auto* a = world.GetComponent<SurfaceAging>(m_StrokeEntity))
                afterAging = *a;
            if (const auto* m = world.GetComponent<SurfaceAgingBrushMask>(m_StrokeEntity))
                afterMask = *m;
            if (auto* undo = m_View.GetUndoRedoService())
            {
                const char* label = m_Settings->Mode == ToolMode::ApplyInspect ? "Apply Surface Aging"
                                  : m_Settings->Mode == ToolMode::EraseMask    ? "Erase Surface Aging Mask"
                                  : m_Settings->Mode == ToolMode::ClearMask    ? "Clear Surface Aging Mask"
                                                                               : "Paint Surface Aging Mask";
                undo->Execute(std::make_unique<SurfaceAgingBrushCommand>(
                    world, m_View.GetChangeNotifications(), m_StrokeEntity, label,
                    m_BeforeAging, afterAging, m_BeforeMask, afterMask));
            }
        }
        m_StrokeEntity = {};
        m_StrokeDirty = false;
        m_LastPoint.reset();
        m_BeforeAging.reset();
        m_BeforeMask.reset();
    }

    UIElement::WeakRef<UIElement> m_Toolbar;
    SceneViewController& m_View;
    std::shared_ptr<SurfaceAgingToolSettings> m_Settings;
    std::optional<Scene::PickHit> m_Hover;
    std::optional<WorldPosition> m_LastPoint;
    ECS::EntityHandle m_StrokeEntity{};
    bool m_StrokeDirty = false;
    std::optional<SurfaceAging> m_BeforeAging;
    std::optional<SurfaceAgingBrushMask> m_BeforeMask;
};

} // namespace

void UpdateSurfaceAgingPalette(UIElement& toolbar, SceneViewController& view)
{
    auto* palette = toolbar.FindById("SurfaceAgingPalette"_sid);
    if (view.GetActiveRegisteredToolId() != "surfaceAging")
    {
        if (!toolbar.HasClass("hidden"))
            toolbar.AddClass("hidden");
        return;
    }

    auto* tool = dynamic_cast<SurfaceAgingSceneTool*>(view.GetRegisteredTool("surfaceAging"));
    if (!tool)
        return;
    tool->BindToolbar(toolbar);
    const auto settings = tool->Settings();
    const bool firstMount = !palette;
    if (firstMount)
        palette = ControlLayoutLoader::Mount(toolbar, "UI/controls/SurfaceAging/SurfaceAgingToolbar.uxml");
    if (!palette)
        return;
    toolbar.RemoveClass("hidden");

    auto* modeDrop = dynamic_cast<Dropdown*>(palette->FindById("SurfaceAgingToolMode"_sid));
    auto* layerDrop = dynamic_cast<Dropdown*>(palette->FindById("SurfaceAgingTargetLayer"_sid));
    auto* presetDrop = dynamic_cast<Dropdown*>(palette->FindById("SurfaceAgingPreset"_sid));
    auto* debugDrop = dynamic_cast<Dropdown*>(palette->FindById("SurfaceAgingDebugView"_sid));
    auto* radiusSlider = dynamic_cast<Slider*>(palette->FindById("SurfaceAgingRadius"_sid));
    auto* radiusReadout = dynamic_cast<Label*>(palette->FindById("SurfaceAgingRadiusReadout"_sid));
    auto* strengthSlider = dynamic_cast<Slider*>(palette->FindById("SurfaceAgingStrength"_sid));
    auto* strengthReadout = dynamic_cast<Label*>(palette->FindById("SurfaceAgingStrengthReadout"_sid));
    auto* clearBtn = dynamic_cast<Button*>(palette->FindById("SurfaceAgingClearMaskBtn"_sid));
    if (!modeDrop || !layerDrop || !presetDrop || !debugDrop ||
        !radiusSlider || !radiusReadout || !strengthSlider || !strengthReadout || !clearBtn)
        return;

    if (firstMount)
    {
        modeDrop->SetOptionsFromLabels({
            "Apply Preset (1)",
            "Paint Boost (2)",
            "Erase Mask (3)",
            "Smooth Mask (4)",
            "Clear Mask (5)",
        });
        layerDrop->SetOptionsFromLabels({
            "Global",
            "Edge Wear",
            "Wear & Tear",
            "Cavities",
            "Dirt",
            "Decaying Paint",
            "Moss",
            "Micro-Scatter",
        });
        std::vector<std::string> presetLabels;
        for (const auto& info : ::GameEngine::SurfaceAging::ListSurfaceAgingPresets())
            presetLabels.emplace_back(info.DisplayName);
        presetDrop->SetOptionsFromLabels(presetLabels);

        debugDrop->SetOptionsFromLabels({
            "Final",
            "Edge Wear",
            "Wear & Tear",
            "Cavities",
            "Dirt",
            "Decaying Paint",
            "Paint Peel Edges",
            "Moss",
            "Curvature",
            "Orientation (Top/Side)",
            "Height Mask",
            "Local Brush Mask",
        });

        modeDrop->SetOnValueChanged([modeDrop, settings](const std::string&)
        {
            const int idx = modeDrop->GetSelectedIndex();
            if (idx >= 0 && idx <= 4)
                settings->Mode = static_cast<ToolMode>(idx);
        });
        layerDrop->SetOnValueChanged([layerDrop, settings](const std::string&)
        {
            const int idx = layerDrop->GetSelectedIndex();
            if (idx >= 0 && idx <= 7)
                settings->TargetLayer = static_cast<SurfaceAgingMaskLayer>(idx);
        });
        presetDrop->SetOnValueChanged([presetDrop, settings, tool](const std::string&)
        {
            const int idx = presetDrop->GetSelectedIndex();
            const auto presets = ::GameEngine::SurfaceAging::ListSurfaceAgingPresets();
            if (idx >= 0 && static_cast<size_t>(idx) < presets.size())
            {
                settings->Preset = presets[static_cast<size_t>(idx)].Preset;
                tool->ApplySelectedPresetToActiveEntity();
            }
        });
        debugDrop->SetOnValueChanged([debugDrop, settings, tool](const std::string&)
        {
            const int idx = debugDrop->GetSelectedIndex();
            if (idx >= 0 && idx <= 11)
            {
                settings->DebugView = static_cast<SurfaceAgingDebugView>(idx);
                tool->ApplySelectedDebugViewToActiveEntity();
            }
        });

        radiusSlider->SetMin(kMinBrushRadius);
        radiusSlider->SetMax(kMaxBrushRadius);
        radiusSlider->SetTooltip("Brush radius in meters. Press [ or ] in Scene View.");
        auto updateRadius = [settings, radiusReadout](const float& value)
        {
            settings->Radius = std::clamp(value, kMinBrushRadius, kMaxBrushRadius);
            radiusReadout->SetText(std::to_string(static_cast<int>(std::lround(settings->Radius * 100.0f))) + " cm");
        };
        radiusSlider->SetOnValueChanging(updateRadius);
        radiusSlider->SetOnValueChanged(updateRadius);

        strengthSlider->SetMin(0.05f);
        strengthSlider->SetMax(1.0f);
        strengthSlider->SetTooltip("Brush boost/erase strength.");
        auto updateStrength = [settings, strengthReadout](const float& value)
        {
            settings->Strength = std::clamp(value, 0.05f, 1.0f);
            strengthReadout->SetText(std::to_string(static_cast<int>(std::lround(settings->Strength * 100.0f))) + "%");
        };
        strengthSlider->SetOnValueChanging(updateStrength);
        strengthSlider->SetOnValueChanged(updateStrength);

        clearBtn->SetOnClick([tool](UIEvent&) { tool->ClearMaskOnActiveEntity(); });
    }

    modeDrop->SetSelectedIndexWithoutNotify(static_cast<int>(settings->Mode));
    layerDrop->SetSelectedIndexWithoutNotify(static_cast<int>(settings->TargetLayer));
    const int presetIndex = std::max(0, static_cast<int>(settings->Preset) - 1);
    presetDrop->SetSelectedIndexWithoutNotify(presetIndex);
    debugDrop->SetSelectedIndexWithoutNotify(static_cast<int>(settings->DebugView));
    radiusSlider->SetValueWithoutNotify(settings->Radius);
    radiusReadout->SetText(std::to_string(static_cast<int>(std::lround(settings->Radius * 100.0f))) + " cm");
    strengthSlider->SetValueWithoutNotify(settings->Strength);
    strengthReadout->SetText(std::to_string(static_cast<int>(std::lround(settings->Strength * 100.0f))) + "%");
}

void RegisterSurfaceAgingTool()
{
    SceneViewToolStripEntry entry;
    entry.Id = "surfaceAging";
    entry.PinToToolbar = true;
    entry.Icon = "editor:Icons/surface-aging.svg";
    entry.Tooltip = "Procedural Surface Aging: apply wear, cavities, dirt, decaying 3D paint peels, moss, and micro-scatter.";
    entry.CreateTool = [](SceneViewController& view)
    { return std::make_unique<SurfaceAgingSceneTool>(view, std::make_shared<SurfaceAgingToolSettings>()); };
    SceneViewToolStripRegistry::Get().Register(std::move(entry));
}

} // namespace GameEngine::Editor
