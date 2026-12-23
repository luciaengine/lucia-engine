#include "SceneView/SemanticMapBrush/SemanticMapBrushTool.h"

#include "Core/Engine.h"
#include "DebugServer/SemanticMap/SemanticMapHandlers.h"
#include "Input/KeyCodes.h"
#include "SceneView/SceneViewController.h"
#include "UI/ContextMenuLabels.h"
#include "UI/EditorIcons.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

namespace GameEngine::Editor::SceneTools
{
namespace
{

constexpr double kSemanticGroundY = 0.55;

SemanticMapBrushState& SharedBrushState()
{
    static SemanticMapBrushState s_State;
    return s_State;
}

const char* KindLabel(LevelDesign::SemanticCellKind kind)
{
    switch (kind)
    {
        case LevelDesign::SemanticCellKind::Grass:    return "Grass";
        case LevelDesign::SemanticCellKind::Road:     return "Road";
        case LevelDesign::SemanticCellKind::Sidewalk: return "Sidewalk";
        case LevelDesign::SemanticCellKind::Building: return "Building";
        case LevelDesign::SemanticCellKind::Trees:    return "Trees";
        case LevelDesign::SemanticCellKind::Water:    return "Water";
        case LevelDesign::SemanticCellKind::Plaza:    return "Plaza";
        case LevelDesign::SemanticCellKind::Props:    return "Props";
        case LevelDesign::SemanticCellKind::Empty:    return "Erase";
    }
    return "Grass";
}

Color BrushColorForKind(LevelDesign::SemanticCellKind kind)
{
    switch (kind)
    {
        case LevelDesign::SemanticCellKind::Grass:    return Color(0.28f, 0.78f, 0.25f, 0.95f);
        case LevelDesign::SemanticCellKind::Road:     return Color(0.45f, 0.48f, 0.55f, 0.95f);
        case LevelDesign::SemanticCellKind::Sidewalk: return Color(0.82f, 0.80f, 0.76f, 0.95f);
        case LevelDesign::SemanticCellKind::Building: return Color(0.95f, 0.62f, 0.25f, 0.95f);
        case LevelDesign::SemanticCellKind::Trees:    return Color(0.15f, 0.65f, 0.30f, 0.95f);
        case LevelDesign::SemanticCellKind::Water:    return Color(0.20f, 0.65f, 0.95f, 0.95f);
        case LevelDesign::SemanticCellKind::Plaza:    return Color(0.90f, 0.80f, 0.55f, 0.95f);
        case LevelDesign::SemanticCellKind::Props:    return Color(0.85f, 0.55f, 0.25f, 0.95f);
        case LevelDesign::SemanticCellKind::Empty:    return Color(0.95f, 0.28f, 0.28f, 0.95f);
    }
    return Color(1.0f, 1.0f, 1.0f, 0.95f);
}

} // namespace

void SemanticMapBrushGizmo::Render(GizmoRenderContext& context)
{
    if (!Active)
        return;

    const Color color = BrushColorForKind(Kind);
    const Mathematics::WorldPosition lift{Center.X, kSemanticGroundY + 0.08, Center.Z};
    context.DrawWireCircle(context.ToDrawFrame(lift), {0.0f, 1.0f, 0.0f}, RadiusMeters, color, 2.0f);
    const float cellSize = GetSharedSemanticWorldMap().Config().CellSizeMeters;
    const float halfCell = cellSize * 0.5f;
    const double snapX = (std::floor(Center.X / cellSize) + 0.5) * cellSize;
    const double snapZ = (std::floor(Center.Z / cellSize) + 0.5) * cellSize;
    context.DrawWireBox(context.ToDrawFrame({snapX, kSemanticGroundY + 0.08, snapZ}),
                        {halfCell, 0.03f, halfCell}, color, 1.5f);
}

SemanticMapBrushTool::SemanticMapBrushTool(SceneViewController& owner)
    : m_Owner(owner)
{
    UpdateStatus();
}

void SemanticMapBrushTool::OnActivated()
{
    m_Painting = false;
    UpdateStatus();
}

void SemanticMapBrushTool::OnDeactivated()
{
    m_Painting = false;
    m_Gizmo.Active = false;
}

void SemanticMapBrushTool::OnPointerLeave()
{
    m_Gizmo.Active = false;
}

void SemanticMapBrushTool::UpdateStatus()
{
    const auto& st = SharedBrushState();
    m_Status = std::string("Semantic Map Brush: ") + KindLabel(st.Kind) +
               " | Radius " + std::to_string(static_cast<int>(std::lround(st.RadiusMeters))) + "m" +
               " | Stories " + std::to_string(st.Stories) +
               " (1-8 kind, [ ] radius, -/= stories, right-click strip for menu)";
}

bool SemanticMapBrushTool::RaycastToGround(const ScenePointerEvent& event,
                                           Mathematics::WorldPosition& outHit) const
{
    const GizmoRay& ray = event.AnchorRay;
    if (std::abs(ray.direction.y) < 1.0e-5f)
        return false;
    const float planeOffsetY = static_cast<float>(kSemanticGroundY - event.Anchor.Y);
    const float t = (planeOffsetY - ray.origin.y) / ray.direction.y;
    if (t < 0.0f)
        return false;
    outHit = event.Anchor + Mathematics::Vector3(ray.origin.x + ray.direction.x * t,
                                                 0.0f,
                                                 ray.origin.z + ray.direction.z * t);
    outHit.Y = kSemanticGroundY;
    return true;
}

void SemanticMapBrushTool::PaintAt(const Mathematics::WorldPosition& worldPos)
{
    const auto& st = SharedBrushState();
    LevelDesign::SemanticCell cell{};
    cell.Kind = st.Kind;
    cell.Stories = st.Stories;
    cell.Variant = st.RoofVariant;
    GetSharedSemanticWorldMap().PaintBrush(
        static_cast<float>(worldPos.X), static_cast<float>(worldPos.Z), st.RadiusMeters, cell);
    SyncSemanticMapDirtyChunks(m_Owner.GetWorld(), nullptr);
}

void SemanticMapBrushTool::OnPointerEvent(const ScenePointerEvent& event)
{
    Mathematics::WorldPosition hit{};
    const bool valid = RaycastToGround(event, hit);
    if (valid)
    {
        const auto& st = SharedBrushState();
        m_Gizmo.Active = true;
        m_Gizmo.Center = hit;
        m_Gizmo.RadiusMeters = st.RadiusMeters;
        m_Gizmo.Kind = st.Kind;
    }
    else
    {
        m_Gizmo.Active = false;
    }

    switch (event.phase)
    {
        case PointerPhase::Down:
            if (event.button == PointerButton::Left && valid)
            {
                m_Painting = true;
                PaintAt(hit);
            }
            break;
        case PointerPhase::Move:
            if (m_Painting && valid)
                PaintAt(hit);
            break;
        case PointerPhase::Up:
            m_Painting = false;
            break;
    }
}

bool SemanticMapBrushTool::OnKeyEvent(const SceneKeyEvent& event)
{
    if (!event.pressed)
        return false;
    auto& st = SharedBrushState();
    switch (static_cast<int>(event.keyCode))
    {
        case Input::kKeyCode_1: st.Kind = LevelDesign::SemanticCellKind::Grass; break;
        case Input::kKeyCode_2: st.Kind = LevelDesign::SemanticCellKind::Road; break;
        case Input::kKeyCode_3: st.Kind = LevelDesign::SemanticCellKind::Sidewalk; break;
        case Input::kKeyCode_4: st.Kind = LevelDesign::SemanticCellKind::Building; break;
        case Input::kKeyCode_5: st.Kind = LevelDesign::SemanticCellKind::Trees; break;
        case Input::kKeyCode_6: st.Kind = LevelDesign::SemanticCellKind::Water; break;
        case Input::kKeyCode_7: st.Kind = LevelDesign::SemanticCellKind::Plaza; break;
        case Input::kKeyCode_8: st.Kind = LevelDesign::SemanticCellKind::Props; break;
        case Input::kKeyCode_LeftBracket:
            st.RadiusMeters = std::max(1.0f, st.RadiusMeters - 1.0f);
            break;
        case Input::kKeyCode_RightBracket:
            st.RadiusMeters = std::min(10.0f, st.RadiusMeters + 1.0f);
            break;
        case Input::kKeyCode_Minus:
            st.Stories = static_cast<uint8_t>(std::max<int>(1, static_cast<int>(st.Stories) - 1));
            break;
        case Input::kKeyCode_Equal:
            st.Stories = static_cast<uint8_t>(std::min<int>(8, static_cast<int>(st.Stories) + 1));
            break;
        default:
            return false;
    }
    m_Gizmo.Kind = st.Kind;
    m_Gizmo.RadiusMeters = st.RadiusMeters;
    UpdateStatus();
    return true;
}

void SemanticMapBrushTool::GatherGizmos(GizmoCollector& collector)
{
    if (m_Gizmo.Active)
        collector.AddGizmo(&m_Gizmo);
}

} // namespace GameEngine::Editor::SceneTools

namespace GameEngine::Editor
{

SceneViewToolStripEntry MakeSemanticMapBrushToolStripEntry()
{
    SceneViewToolStripEntry entry;
    entry.Id = SceneTools::kSemanticMapBrushToolId;
    entry.Tooltip = "Semantic Map Brush (paint roads, buildings, water, trees; right-click for options)";
    entry.Icon = EditorIcons::kBrush;
    entry.CreateTool = [](SceneViewController& owner) -> std::unique_ptr<SceneTools::ISceneTool>
    {
        return std::make_unique<SceneTools::SemanticMapBrushTool>(owner);
    };
    entry.ContextMenuItems = [](const OpenColorPickerWindowFn&)
    {
        using Item = ContextMenuManipulator::Item;
        using Kind = LevelDesign::SemanticCellKind;
        std::vector<Item> items;
        auto& st = SceneTools::SharedBrushState();

        const struct
        {
            const char* Path;
            Kind Value;
        } kKinds[] = {
            {"Brush Kind/Grass", Kind::Grass},
            {"Brush Kind/Road", Kind::Road},
            {"Brush Kind/Sidewalk", Kind::Sidewalk},
            {"Brush Kind/Building", Kind::Building},
            {"Brush Kind/Trees", Kind::Trees},
            {"Brush Kind/Water", Kind::Water},
            {"Brush Kind/Plaza", Kind::Plaza},
            {"Brush Kind/Props", Kind::Props},
            {"Brush Kind/Erase (Empty)", Kind::Empty},
        };
        for (const auto& k : kKinds)
        {
            items.push_back({.Path = k.Path,
                             .Flags = ContextMenuLabels::CheckedFlag(st.Kind == k.Value),
                             .OnActivate = [v = k.Value] { SceneTools::SharedBrushState().Kind = v; }});
        }
        for (float r : {1.0f, 2.0f, 4.0f, 6.0f})
        {
            items.push_back({.Path = "Radius/" + std::to_string(static_cast<int>(r)) + "m",
                             .Flags = ContextMenuLabels::CheckedFlag(std::fabs(st.RadiusMeters - r) < 0.1f),
                             .OnActivate = [r] { SceneTools::SharedBrushState().RadiusMeters = r; }});
        }
        for (uint8_t s = 1u; s <= 5u; ++s)
        {
            items.push_back({.Path = "Building Stories/" + std::to_string(s),
                             .Flags = ContextMenuLabels::CheckedFlag(st.Stories == s),
                             .OnActivate = [s] { SceneTools::SharedBrushState().Stories = s; }});
        }
        const struct
        {
            const char* Path;
            uint8_t Variant;
        } kRoofs[] = {
            {"Roof Style/Flat (Parapet)", 0u},
            {"Roof Style/Gable", 1u},
            {"Roof Style/Hip / Pyramid", 2u},
        };
        for (const auto& rf : kRoofs)
        {
            items.push_back({.Path = rf.Path,
                             .Flags = ContextMenuLabels::CheckedFlag(st.RoofVariant == rf.Variant),
                             .OnActivate = [v = rf.Variant] { SceneTools::SharedBrushState().RoofVariant = v; }});
        }
        items.push_back({.Path = "Load Demo Town",
                         .OnActivate = []
                         {
                             if (auto* world = EngineCore::GetInstance().GetPrimaryWorld())
                                 LoadSemanticMapDemoTown(*world, nullptr);
                         }});
        items.push_back({.Path = "Clear Semantic Map",
                         .OnActivate = []
                         {
                             if (auto* world = EngineCore::GetInstance().GetPrimaryWorld())
                                 ResetSemanticMapWorld(*world, nullptr);
                         }});
        return items;
    };
    return entry;
}

} // namespace GameEngine::Editor
