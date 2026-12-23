#pragma once

#include "LevelDesign/SemanticWorldMap.h"
#include "Mathematics/WorldPosition.h"
#include "SceneView/SceneViewToolStripRegistry.h"
#include "SceneView/SceneViewTools.h"

#include <string>

namespace GameEngine
{
class SceneViewController;
}

namespace GameEngine::Editor::SceneTools
{

inline constexpr const char* kSemanticMapBrushToolId = "semantic-map-brush";

struct SemanticMapBrushState
{
    LevelDesign::SemanticCellKind Kind = LevelDesign::SemanticCellKind::Building;
    float RadiusMeters = 2.0f;
    uint8_t Stories = 2u;
    uint8_t RoofVariant = 1u; // 0=flat, 1=gable, 2=hip/pyramid
};

class SemanticMapBrushGizmo final : public IGizmo
{
public:
    bool Active = false;
    Mathematics::WorldPosition Center{};
    float RadiusMeters = 2.0f;
    LevelDesign::SemanticCellKind Kind = LevelDesign::SemanticCellKind::Building;

    void Render(GizmoRenderContext& context) override;
};

class SemanticMapBrushTool final : public ISceneTool
{
public:
    explicit SemanticMapBrushTool(SceneViewController& owner);

    const char* GetName() const override { return "SemanticMapBrushTool"; }

    void OnActivated() override;
    void OnDeactivated() override;
    void OnPointerEvent(const ScenePointerEvent& event) override;
    void OnPointerLeave() override;
    bool OnKeyEvent(const SceneKeyEvent& event) override;
    void GatherGizmos(GizmoCollector& collector) override;
    std::string_view StatusText() const override { return m_Status; }

private:
    bool RaycastToGround(const ScenePointerEvent& event, Mathematics::WorldPosition& outHit) const;
    void PaintAt(const Mathematics::WorldPosition& worldPos);
    void UpdateStatus();

    SceneViewController& m_Owner;
    SemanticMapBrushGizmo m_Gizmo;
    bool m_Painting = false;
    std::string m_Status;
};

} // namespace GameEngine::Editor::SceneTools

namespace GameEngine::Editor
{
SceneViewToolStripEntry MakeSemanticMapBrushToolStripEntry();
}
