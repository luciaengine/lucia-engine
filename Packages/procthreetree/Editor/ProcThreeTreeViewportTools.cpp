#include "ProcThreeTreeViewportTools.h"

#include "Components/Rendering/LocalBounds.h"
#include "Components/Transform.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "ECS/WorldTemplateImplementations.inl"
#include "Input/KeyCodes.h"
#include "Mathematics/Vector3.h"
#include "Mathematics/WorldPosition.h"
#include "ProcThreeTreeCommands.h"
#include "ProcThreeTreeComponent.h"
#include "ProcThreeTreeEditorPlugin.h"
#include "SceneView/ComponentGizmoRegistry.h"
#include "SceneView/GizmoPoint.h"
#include "SceneView/SceneViewController.h"
#include "SceneView/SceneViewGizmos.h"
#include "SceneView/SceneViewToolStripRegistry.h"
#include "SceneView/SceneViewTools.h"
#include "Types/Color.h"
#include "UndoRedo/UndoRedoService.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace GameEngine::ProcThreeTreeEditor
{
namespace
{

constexpr const char* kSculptToolId = "procthreetree-sculpt";
constexpr const char* kSculptIcon = "editor:Icons/leaf.svg";
constexpr std::size_t kMaxBranchSketchPoints = 24u;
constexpr std::size_t kMaxBranchSketchCount = 96u;
constexpr std::size_t kMaxRootProps = 12u;

enum class SculptMode : uint8_t
{
    BranchSketch = 0,
    RootObstacle = 1,
    SawCut = 2,
};

struct SculptState
{
    SculptMode Mode = SculptMode::BranchSketch;
    std::string ObstacleKind = "rock";
    bool Dragging = false;
    ECS::EntityHandle ActiveEntity{};
    std::vector<Mathematics::WorldPosition> StrokePoints;
    bool HasPreviewCutHeight = false;
    float PreviewCutHeight = 0.0f;
};

SculptState& SharedSculptState()
{
    static SculptState state;
    return state;
}

Mathematics::WorldPosition LocalToWorld(const Components::WorldTransform& xf, const Mathematics::Vector3& local)
{
    return xf.Position + Mathematics::Vector3(xf.Basis.GetGLM() * static_cast<glm::vec3>(local));
}

Mathematics::Vector3 WorldToLocal(const Components::WorldTransform& xf, const Mathematics::WorldPosition& worldPos)
{
    const Mathematics::Vector3 delta(
        static_cast<float>(worldPos.X - xf.Position.X),
        static_cast<float>(worldPos.Y - xf.Position.Y),
        static_cast<float>(worldPos.Z - xf.Position.Z));
    const glm::mat3 invBasis = glm::inverse(xf.Basis.GetGLM());
    return Mathematics::Vector3(invBasis * static_cast<glm::vec3>(delta));
}

bool IntersectRayPlane(const Mathematics::WorldRay& ray,
                       const Mathematics::WorldPosition& planePoint,
                       const Mathematics::Vector3& planeNormal,
                       Mathematics::WorldPosition& outHit)
{
    const float denom = glm::dot(
        glm::vec3(ray.Direction.x, ray.Direction.y, ray.Direction.z),
        glm::vec3(planeNormal.x, planeNormal.y, planeNormal.z));
    if (std::abs(denom) < 1e-5f)
        return false;
    const double dx = planePoint.X - ray.Origin.X;
    const double dy = planePoint.Y - ray.Origin.Y;
    const double dz = planePoint.Z - ray.Origin.Z;
    const double t = (dx * planeNormal.x + dy * planeNormal.y + dz * planeNormal.z) / static_cast<double>(denom);
    if (t < 0.0)
        return false;
    outHit = Mathematics::WorldPosition(
        ray.Origin.X + static_cast<double>(ray.Direction.x) * t,
        ray.Origin.Y + static_cast<double>(ray.Direction.y) * t,
        ray.Origin.Z + static_cast<double>(ray.Direction.z) * t);
    return true;
}

float ResolveTreeHeight(const ECS::World& world, ECS::EntityHandle entity, const nlohmann::json& recipe)
{
    if (recipe.is_object() && recipe.contains("height") && recipe["height"].is_number())
        return std::max(0.5f, recipe["height"].get<float>());
    if (const auto* lb = world.GetComponent<Components::LocalBounds>(entity))
        return std::max(0.5f, lb->Box.halfExtents.y * 2.0f);
    return 10.0f;
}

bool HasAnyProcThreeTreeEntity(ECS::World* world)
{
    if (!world)
        return false;
    bool found = false;
    world->Query<ECS::Read<Components::ProcThreeTree>>().Each(
        [&found](ECS::EntityHandle, const Components::ProcThreeTree&) { found = true; });
    return found;
}

void DrawBranchPolyline(Editor::SceneTools::GizmoRenderContext& context,
                        const Components::WorldTransform& xf,
                        const nlohmann::json& branchObj,
                        float height,
                        const Color& color)
{
    if (!branchObj.is_object() || !branchObj.contains("points") || !branchObj["points"].is_array())
        return;
    const float attachT = std::clamp(branchObj.value("t", 0.5f), 0.0f, 1.0f);
    const Mathematics::Vector3 attachLocal(0.0f, attachT * height, 0.0f);
    Editor::SceneTools::GizmoPoint prev = context.ToDrawFrame(LocalToWorld(xf, attachLocal));
    for (const auto& pt : branchObj["points"])
    {
        if (!pt.is_array() || pt.size() < 3)
            continue;
        // Convert upstream RH height-normalized offsets into Lucia LH local meters.
        const Mathematics::Vector3 localPt(
            attachLocal.x + pt[0].get<float>() * height,
            attachLocal.y + pt[1].get<float>() * height,
            attachLocal.z - pt[2].get<float>() * height);
        const Editor::SceneTools::GizmoPoint cur = context.ToDrawFrame(LocalToWorld(xf, localPt));
        context.DrawColoredLine(prev, cur, color, 2.0f);
        prev = cur;
    }
    context.DrawWireSphere(prev, std::max(0.08f, height * 0.015f), color, 1.5f);
}

void DrawRootProp(Editor::SceneTools::GizmoRenderContext& context,
                  const Components::WorldTransform& xf,
                  const nlohmann::json& prop)
{
    if (!prop.is_object())
        return;
    const std::string kind = prop.value("kind", "rock");
    const float x = prop.value("x", 0.0f);
    const float z = prop.value("z", 0.0f);
    const float lift = prop.value("lift", 0.0f);
    const float w = std::max(0.1f, prop.value("width", 1.0f));
    const float h = std::max(0.1f, prop.value("height", 0.7f));
    const float d = std::max(0.1f, prop.value("depth", 1.0f));
    const Mathematics::Vector3 localCenter(x, lift + h * 0.5f, -z);
    const Editor::SceneTools::GizmoPoint center = context.ToDrawFrame(LocalToWorld(xf, localCenter));
    const Color color(0.95f, 0.65f, 0.25f, 0.90f);

    if (kind == "sphere")
    {
        context.DrawWireSphere(center, std::max({w, h, d}) * 0.5f, color, 1.5f);
    }
    else if (kind == "cylinder")
    {
        const Mathematics::Vector3 bottomLocal(x, lift, -z);
        const Mathematics::Vector3 topLocal(x, lift + h, -z);
        const Mathematics::Vector3 upLocal = Mathematics::Vector3(
            xf.Basis.GetGLM() * glm::vec3(0.0f, 1.0f, 0.0f));
        const float r = std::max(w, d) * 0.5f;
        context.DrawWireCircle(context.ToDrawFrame(LocalToWorld(xf, bottomLocal)), upLocal, r, color, 1.5f);
        context.DrawWireCircle(context.ToDrawFrame(LocalToWorld(xf, topLocal)), upLocal, r, color, 1.5f);
    }
    else
    {
        const Mathematics::Vector3 halfExtents(w * 0.5f, h * 0.5f, d * 0.5f);
        context.DrawWireBox(center, halfExtents, color, 1.5f);
    }
}

void DrawProcThreeTreeGizmo(Editor::SceneTools::GizmoRenderContext& context,
                            const ECS::World& world,
                            ECS::EntityHandle entity)
{
    const auto* comp = world.GetComponent<Components::ProcThreeTree>(entity);
    const auto* xf = world.GetComponent<Components::WorldTransform>(entity);
    if (!comp || !xf)
        return;

    const std::string recipeStr = ProcThreeTree::GetRecipeJson(*comp);
    const auto recipe = nlohmann::json::parse(recipeStr, nullptr, false);
    const float height = ResolveTreeHeight(world, entity, recipe);
    const glm::vec3 upWs = glm::normalize(xf->Basis.GetGLM() * glm::vec3(0.0f, 1.0f, 0.0f));
    const Mathematics::Vector3 up(upWs.x, upWs.y, upWs.z);

    if (recipe.is_object())
    {
        if (recipe.contains("branchSketch") && recipe["branchSketch"].is_object())
        {
            const auto& sketch = recipe["branchSketch"];
            if (sketch.contains("trunk"))
                DrawBranchPolyline(context, *xf, sketch["trunk"], height, Color(0.45f, 0.90f, 0.45f, 1.0f));
            if (sketch.contains("branches") && sketch["branches"].is_array())
            {
                for (const auto& br : sketch["branches"])
                    DrawBranchPolyline(context, *xf, br, height, Color(0.35f, 0.95f, 0.55f, 1.0f));
            }
        }

        if (recipe.contains("rootSite") && recipe["rootSite"].is_object())
        {
            const auto& site = recipe["rootSite"];
            if (site.contains("props") && site["props"].is_array())
            {
                for (const auto& prop : site["props"])
                    DrawRootProp(context, *xf, prop);
            }
        }

        float cutHeight = recipe.value("cutHeight", 0.0f);
        const SculptState& state = SharedSculptState();
        if (state.HasPreviewCutHeight && state.ActiveEntity == entity)
            cutHeight = state.PreviewCutHeight;
        if (cutHeight > 0.01f)
        {
            const Editor::SceneTools::GizmoPoint ringCenter = context.ToDrawFrame(
                LocalToWorld(*xf, Mathematics::Vector3(0.0f, cutHeight, 0.0f)));
            context.DrawWireCircle(ringCenter, up, std::max(0.4f, height * 0.09f),
                                   Color(1.0f, 0.35f, 0.25f, 1.0f), 2.5f);
        }
    }

    if (comp->GenerateColliders)
    {
        const float colH = std::max(0.6f, height * 0.45f);
        const float colR = std::max(0.18f, height * 0.032f);
        const Color colColor(0.25f, 0.85f, 1.0f, 0.55f);
        context.DrawWireCircle(context.ToDrawFrame(xf->Position), up, colR, colColor, 1.0f);
        context.DrawWireCircle(
            context.ToDrawFrame(LocalToWorld(*xf, Mathematics::Vector3(0.0f, colH, 0.0f))),
            up, colR, colColor, 1.0f);
    }

    const SculptState& state = SharedSculptState();
    if (state.Dragging && state.ActiveEntity == entity && state.StrokePoints.size() >= 2)
    {
        const Color liveColor(1.0f, 0.92f, 0.30f, 1.0f);
        for (std::size_t i = 1; i < state.StrokePoints.size(); ++i)
        {
            context.DrawColoredLine(
                context.ToDrawFrame(state.StrokePoints[i - 1]),
                context.ToDrawFrame(state.StrokePoints[i]),
                liveColor, 3.0f);
        }
    }
}

class ProcThreeTreeSculptTool final : public Editor::SceneTools::ISceneTool
{
public:
    explicit ProcThreeTreeSculptTool(SceneViewController& view)
        : m_View(view)
    {
    }

    const char* GetName() const override { return "ProcThreeTreeSculptTool"; }

    void OnDeactivated() override
    {
        CancelDrag();
    }

    std::string_view StatusText() const override
    {
        const SculptState& state = SharedSculptState();
        switch (state.Mode)
        {
        case SculptMode::BranchSketch:
            return "TreeGen Sculpt [1: Branch Sketch] — Drag across the tree to add a branch | Delete removes last | 1/2/3 mode";
        case SculptMode::RootObstacle:
            return "TreeGen Sculpt [2: Root Obstacle] — Click ground around tree to place obstacle | Delete removes last | 1/2/3 mode";
        case SculptMode::SawCut:
            return "TreeGen Sculpt [3: Saw Cut] — Drag vertically on trunk to set cut height | Delete clears cut | 1/2/3 mode";
        }
        return {};
    }

    bool OnKeyEvent(const Editor::SceneTools::SceneKeyEvent& event) override
    {
        if (!event.pressed)
            return false;
        SculptState& state = SharedSculptState();
        const int key = static_cast<int>(event.keyCode);
        if (key == Input::kKeyCode_1)
        {
            state.Mode = SculptMode::BranchSketch;
            return true;
        }
        if (key == Input::kKeyCode_2)
        {
            state.Mode = SculptMode::RootObstacle;
            return true;
        }
        if (key == Input::kKeyCode_3)
        {
            state.Mode = SculptMode::SawCut;
            return true;
        }
        if (key == Input::kKeyCode_Escape && state.Dragging)
        {
            CancelDrag();
            return true;
        }
        return false;
    }

    bool DeleteSelection() override
    {
        ECS::EntityHandle entity = ResolveTargetEntity();
        if (!entity.IsValid())
            return false;
        ECS::World& world = m_View.GetWorld();
        auto* comp = world.GetComponent<Components::ProcThreeTree>(entity);
        if (!comp)
            return false;
        const std::string oldStr = ProcThreeTree::GetRecipeJson(*comp);
        nlohmann::json recipe = nlohmann::json::parse(oldStr, nullptr, false);
        if (!recipe.is_object())
            return false;

        const SculptMode mode = SharedSculptState().Mode;
        if (mode == SculptMode::BranchSketch)
        {
            if (!recipe.contains("branchSketch") || !recipe["branchSketch"].is_object())
                return false;
            auto& sketch = recipe["branchSketch"];
            if (!sketch.contains("branches") || !sketch["branches"].is_array() || sketch["branches"].empty())
                return false;
            sketch["branches"].erase(sketch["branches"].end() - 1);
            ExecuteRecipeEdit(entity, oldStr, recipe.dump(), "Remove Sketched Branch");
            return true;
        }
        if (mode == SculptMode::RootObstacle)
        {
            if (!recipe.contains("rootSite") || !recipe["rootSite"].is_object())
                return false;
            auto& site = recipe["rootSite"];
            if (!site.contains("props") || !site["props"].is_array() || site["props"].empty())
                return false;
            site["props"].erase(site["props"].end() - 1);
            ExecuteRecipeEdit(entity, oldStr, recipe.dump(), "Remove Root Obstacle");
            return true;
        }
        if (recipe.contains("cutHeight"))
        {
            recipe.erase("cutHeight");
            ExecuteRecipeEdit(entity, oldStr, recipe.dump(), "Clear Saw Cut");
            return true;
        }
        return false;
    }

    void OnPointerEvent(const Editor::SceneTools::ScenePointerEvent& event) override
    {
        if (event.button != Editor::SceneTools::PointerButton::Left && !SharedSculptState().Dragging)
            return;

        SculptState& state = SharedSculptState();
        ECS::EntityHandle entity = state.Dragging ? state.ActiveEntity : ResolveTargetEntity();
        if (!entity.IsValid())
            return;
        ECS::World& world = m_View.GetWorld();
        const auto* xf = world.GetComponent<Components::WorldTransform>(entity);
        const auto* comp = world.GetComponent<Components::ProcThreeTree>(entity);
        if (!xf || !comp)
            return;

        if (state.Mode == SculptMode::RootObstacle)
        {
            if (event.phase != Editor::SceneTools::PointerPhase::Down)
                return;
            const glm::vec3 upWs = glm::normalize(xf->Basis.GetGLM() * glm::vec3(0.0f, 1.0f, 0.0f));
            Mathematics::WorldPosition hit{};
            if (!IntersectRayPlane(event.Ray, xf->Position, Mathematics::Vector3(upWs.x, upWs.y, upWs.z), hit))
                return;
            const Mathematics::Vector3 local = WorldToLocal(*xf, hit);
            const std::string oldStr = ProcThreeTree::GetRecipeJson(*comp);
            nlohmann::json recipe = nlohmann::json::parse(oldStr, nullptr, false);
            if (!recipe.is_object())
                recipe = nlohmann::json{{"species", "English Oak"}, {"seed", 334}};
            if (!recipe.contains("rootSite") || !recipe["rootSite"].is_object())
                recipe["rootSite"] = nlohmann::json{{"slope", 0.0}, {"props", nlohmann::json::array()}};
            auto& props = recipe["rootSite"]["props"];
            if (!props.is_array())
                props = nlohmann::json::array();
            if (props.size() >= kMaxRootProps)
                props.erase(props.begin());
            props.push_back(nlohmann::json{
                {"kind", state.ObstacleKind},
                {"x", std::clamp(local.x, -10.0f, 10.0f)},
                {"z", std::clamp(-local.z, -10.0f, 10.0f)},
                {"lift", 0.0},
                {"width", 1.1},
                {"height", 0.75},
                {"depth", 1.0},
            });
            if (recipe.value("surfaceRoots", 0.0f) < 0.01f)
                recipe["surfaceRoots"] = 0.55;
            ExecuteRecipeEdit(entity, oldStr, recipe.dump(), "Place Root Obstacle");
            return;
        }

        const Mathematics::Vector3 camNormal(-event.CameraForward.x, -event.CameraForward.y, -event.CameraForward.z);
        Mathematics::WorldPosition hit{};
        if (!IntersectRayPlane(event.Ray, xf->Position, camNormal, hit))
            return;

        if (state.Mode == SculptMode::SawCut)
        {
            const std::string oldStr = ProcThreeTree::GetRecipeJson(*comp);
            nlohmann::json recipe = nlohmann::json::parse(oldStr, nullptr, false);
            const float height = ResolveTreeHeight(world, entity, recipe);
            const float localY = WorldToLocal(*xf, hit).y;
            const float clampedY = std::clamp(localY, 0.35f, height * 0.92f);
            if (event.phase == Editor::SceneTools::PointerPhase::Down)
            {
                state.Dragging = true;
                state.ActiveEntity = entity;
                state.HasPreviewCutHeight = true;
                state.PreviewCutHeight = clampedY;
            }
            else if (event.phase == Editor::SceneTools::PointerPhase::Move && state.Dragging)
            {
                state.PreviewCutHeight = clampedY;
            }
            else if (event.phase == Editor::SceneTools::PointerPhase::Up && state.Dragging)
            {
                if (!recipe.is_object())
                    recipe = nlohmann::json{{"species", "English Oak"}, {"seed", 334}};
                recipe["cutHeight"] = clampedY;
                ExecuteRecipeEdit(entity, oldStr, recipe.dump(), "Set Saw Cut Height");
                CancelDrag();
            }
            return;
        }

        // BranchSketch mode
        if (event.phase == Editor::SceneTools::PointerPhase::Down)
        {
            state.Dragging = true;
            state.ActiveEntity = entity;
            state.StrokePoints.clear();
            state.StrokePoints.push_back(hit);
        }
        else if (event.phase == Editor::SceneTools::PointerPhase::Move && state.Dragging)
        {
            if (state.StrokePoints.empty())
                return;
            const Mathematics::WorldPosition& last = state.StrokePoints.back();
            const double dx = hit.X - last.X;
            const double dy = hit.Y - last.Y;
            const double dz = hit.Z - last.Z;
            if ((dx * dx + dy * dy + dz * dz) >= 0.04 && state.StrokePoints.size() < kMaxBranchSketchPoints)
                state.StrokePoints.push_back(hit);
        }
        else if (event.phase == Editor::SceneTools::PointerPhase::Up && state.Dragging)
        {
            if (state.StrokePoints.size() >= 2)
            {
                const std::string oldStr = ProcThreeTree::GetRecipeJson(*comp);
                nlohmann::json recipe = nlohmann::json::parse(oldStr, nullptr, false);
                if (!recipe.is_object())
                    recipe = nlohmann::json{{"species", "English Oak"}, {"seed", 334}};
                const float height = ResolveTreeHeight(world, entity, recipe);
                const Mathematics::Vector3 startLocal = WorldToLocal(*xf, state.StrokePoints.front());
                const float attachT = std::clamp(startLocal.y / height, 0.08f, 0.92f);
                const Mathematics::Vector3 anchorLocal(0.0f, attachT * height, 0.0f);

                nlohmann::json pts = nlohmann::json::array();
                for (std::size_t i = 1; i < state.StrokePoints.size(); ++i)
                {
                    const Mathematics::Vector3 lp = WorldToLocal(*xf, state.StrokePoints[i]);
                    const float rx = std::clamp((lp.x - anchorLocal.x) / height, -3.5f, 3.5f);
                    const float ry = std::clamp((lp.y - anchorLocal.y) / height, -3.5f, 3.5f);
                    const float rz = std::clamp(-(lp.z - anchorLocal.z) / height, -3.5f, 3.5f);
                    pts.push_back(nlohmann::json::array({rx, ry, rz}));
                }

                if (!recipe.contains("branchSketch") || !recipe["branchSketch"].is_object())
                    recipe["branchSketch"] = nlohmann::json{{"branches", nlohmann::json::array()}};
                auto& branches = recipe["branchSketch"]["branches"];
                if (!branches.is_array())
                    branches = nlohmann::json::array();
                int nextId = 1;
                for (const auto& br : branches)
                    nextId = std::max(nextId, br.value("id", 0) + 1);
                if (branches.size() < kMaxBranchSketchCount && !pts.empty())
                {
                    branches.push_back(nlohmann::json{
                        {"id", nextId},
                        {"parent", 0},
                        {"path", nlohmann::json::array()},
                        {"t", attachT},
                        {"points", std::move(pts)},
                        {"width", 1.0},
                        {"taper", 0.06},
                        {"shoots", 6},
                        {"reach", 1.0},
                        {"foliage", 1.0},
                    });
                    ExecuteRecipeEdit(entity, oldStr, recipe.dump(), "Sketch Branch");
                }
            }
            CancelDrag();
        }
    }

    void GatherGizmos(Editor::SceneTools::GizmoCollector& /*collector*/) override {}

private:
    void CancelDrag()
    {
        SculptState& state = SharedSculptState();
        state.Dragging = false;
        state.ActiveEntity = {};
        state.StrokePoints.clear();
        state.HasPreviewCutHeight = false;
    }

    ECS::EntityHandle ResolveTargetEntity() const
    {
        ECS::World& world = m_View.GetWorld();
        for (const ECS::EntityHandle entity : m_View.GetSelectedEntities())
        {
            if (entity.IsValid() && world.IsValid(entity) && world.HasComponent<Components::ProcThreeTree>(entity))
                return entity;
        }
        const ActiveSelectionSnapshot snap = GetLastActiveSelection();
        if (snap.World == &world && snap.Entity.IsValid() && world.IsValid(snap.Entity) &&
            world.HasComponent<Components::ProcThreeTree>(snap.Entity))
        {
            return snap.Entity;
        }
        return {};
    }

    void ExecuteRecipeEdit(ECS::EntityHandle entity,
                           const std::string& oldRecipe,
                           const std::string& newRecipe,
                           const char* label)
    {
        auto cmd = std::make_unique<ModifyProcThreeTreeRecipeCommand>(
            &m_View.GetWorld(), entity, oldRecipe, newRecipe, label, nullptr);
        if (Editor::UndoRedoService* undo = m_View.GetUndoRedoService())
            undo->Execute(std::move(cmd));
        else
            cmd->Do();
    }

    SceneViewController& m_View;
};

} // namespace

void RegisterProcThreeTreeViewportTools()
{
    const ECS::ComponentTypeId typeId = ECS::GetComponentTypeId<Components::ProcThreeTree>();
    Editor::SceneTools::ComponentGizmoRegistry::Get().Register(typeId, &DrawProcThreeTreeGizmo);

    Editor::SceneViewToolStripEntry entry;
    entry.Id = kSculptToolId;
    entry.Tooltip = "TreeGen Sculpt (Branch Sketch / Root Obstacle / Saw Cut)";
    entry.Icon = kSculptIcon;
    entry.IsAvailable = &HasAnyProcThreeTreeEntity;
    entry.UnavailableReason = "Add a TreeGen Studio Plant entity to sculpt in the Scene View";
    entry.CreateTool = [](SceneViewController& view) -> std::unique_ptr<Editor::SceneTools::ISceneTool> {
        return std::make_unique<ProcThreeTreeSculptTool>(view);
    };
    entry.ContextMenuItems = [](const OpenColorPickerWindowFn&) {
        std::vector<ContextMenuManipulator::Item> items;
        auto addMode = [&](const char* label, SculptMode mode) {
            ContextMenuManipulator::Item item;
            item.Path = label;
            item.State = [mode]() {
                ContextMenuManipulator::ItemState st{};
                st.Checked = (SharedSculptState().Mode == mode);
                return st;
            };
            item.OnActivate = [mode]() { SharedSculptState().Mode = mode; };
            items.push_back(std::move(item));
        };
        addMode("Branch Sketch (1)", SculptMode::BranchSketch);
        addMode("Root Obstacle (2)", SculptMode::RootObstacle);
        addMode("Saw Cut Height (3)", SculptMode::SawCut);
        ContextMenuManipulator::Item sep;
        sep.Separator = true;
        items.push_back(std::move(sep));
        for (const char* kind : {"rock", "box", "sphere", "cylinder", "ramp"})
        {
            ContextMenuManipulator::Item item;
            item.Path = std::string("Obstacle/") + kind;
            const std::string kindStr = kind;
            item.State = [kindStr]() {
                ContextMenuManipulator::ItemState st{};
                st.Checked = (SharedSculptState().ObstacleKind == kindStr);
                return st;
            };
            item.OnActivate = [kindStr]() {
                SharedSculptState().ObstacleKind = kindStr;
                SharedSculptState().Mode = SculptMode::RootObstacle;
            };
            items.push_back(std::move(item));
        }
        return items;
    };
    Editor::SceneViewToolStripRegistry::Get().Register(std::move(entry));
}

void UnregisterProcThreeTreeViewportTools()
{
    const ECS::ComponentTypeId typeId = ECS::GetComponentTypeId<Components::ProcThreeTree>();
    Editor::SceneTools::ComponentGizmoRegistry::Get().Unregister(typeId);
    Editor::SceneViewToolStripRegistry::Get().Unregister(kSculptToolId);
}

} // namespace GameEngine::ProcThreeTreeEditor
