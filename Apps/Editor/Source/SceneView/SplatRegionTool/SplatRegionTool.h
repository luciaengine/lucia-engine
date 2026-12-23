#pragma once

#include "ECS/Entity.h"
#include "Mathematics/Geometry.h"
#include "Mathematics/Vector3.h"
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

inline constexpr const char* kSplatRegionToolId = "splat-region";

class SplatRegionGizmo final : public IGizmo
{
public:
    bool Active = false;
    Mathematics::WorldPosition BoundsCenter{};
    Mathematics::Vector3 BoundsHalfExtents{0.5f, 0.5f, 0.5f};
    Mathematics::WorldPosition Pivot{};

    void Render(GizmoRenderContext& context) override;
};

class SplatRegionTool final : public ISceneTool
{
public:
    explicit SplatRegionTool(SceneViewController& owner);

    const char* GetName() const override { return "SplatRegionTool"; }

    void OnActivated() override;
    void OnDeactivated() override;
    void OnPointerEvent(const ScenePointerEvent& event) override;
    bool OnKeyEvent(const SceneKeyEvent& event) override;
    bool DeleteSelection() override;
    void GatherGizmos(GizmoCollector& collector) override;
    std::string_view StatusText() const override { return m_Status; }

private:
    ECS::EntityHandle ResolveTargetEntity() const;
    bool IntersectDragPlane(const ScenePointerEvent& event, Mathematics::WorldPosition& outHit) const;
    void UpdateGizmoAndStatus();
    void RefreshShadowProxiesIfPresent(ECS::EntityHandle entity) const;

    SceneViewController& m_Owner;
    SplatRegionGizmo m_Gizmo;
    ECS::EntityHandle m_ActiveEntity{};
    uint32_t m_SelectedRegionId = 0u;
    bool m_Dragging = false;
    Mathematics::WorldPosition m_DragStartHit{};
    Mathematics::Vector3 m_DragStartTranslation{};
    double m_DragPlaneY = 0.0;
    std::string m_Status = "Click a splat object to segment & select (Q/E rotate, D duplicate, H hide)";
};

} // namespace GameEngine::Editor::SceneTools

namespace GameEngine::Editor
{
SceneViewToolStripEntry MakeSplatRegionToolStripEntry();
}
