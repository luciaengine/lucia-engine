#include "DebugServer/SceneLintHandlers.h"

#include "AssetCore/GUID.h"
#include "Components/Hierarchy.h"
#include "Components/Transform.h"
#include "Core/Engine.h"
#include "DebugServer/DebugServerReply.h"
#include "DebugServer/EditorDebugServer.h"
#include "ECS/World.h"
#include "Editor/Entities/EntityDuplicate.h"
#include "LevelDesign/AssemblyRecipe.h"
#include "LevelDesign/PlacementView.h"
#include "Placement/PlacementGizmos.h"
#include "PlayMode/PlayModeManager.h"
#include "Scene/SceneEditorController.h"
#include "TerrainECS/SurfaceHeightQuery.h"
#include "UndoRedo/DuplicateEntitiesCommand.h"
#include "UndoRedo/History/HistoryComponentTargets.h"
#include "UndoRedo/UndoRedoService.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>

namespace GameEngine
{
namespace
{
using json = nlohmann::json;
using Mathematics::Vector3;
using Mathematics::WorldPosition;
using Components::Transform;
using Editor::RefuseRequest;

struct PlacementEdit
{
    ECS::EntityHandle Entity;
    Transform Before;
    Transform After;
};

struct PlacementTerrainRead
{
    WorldPosition Position;
    float Height;
};

struct PlacementPlan
{
    Editor::HistoryWorldRef World;
    std::vector<PlacementEdit> Edits;
    std::string Token;
    bool CanApply = false;
    bool Assemble = false;
    Editor::UndoRedoService::NodeId Revision{};
    std::vector<PlacementTerrainRead> TerrainReads{};
};

bool IsRoot(ECS::World& world, ECS::EntityHandle entity)
{
    const auto* parent = world.GetComponent<Components::Parent>(entity);
    return !parent || !parent->Entity.IsValid();
}

Vector3 ReadVector(const json& value)
{
    if (!value.is_array() || value.size() != 3)
        throw std::invalid_argument("Expected [x, y, z]");
    Vector3 v{value.at(0).get<float>(), value.at(1).get<float>(), value.at(2).get<float>()};
    if (!std::isfinite(v.x) || !std::isfinite(v.y) || !std::isfinite(v.z))
        throw std::invalid_argument("Expected finite coordinates");
    return v;
}

LevelDesign::PlacementRelation ReadRelation(const std::string& name)
{
    using Relation = LevelDesign::PlacementRelation;
    if (name == "ground") return Relation::Ground;
    if (name == "on") return Relation::On;
    if (name == "against") return Relation::Against;
    if (name == "facing") return Relation::Facing;
    if (name == "span") return Relation::Span;
    if (name == "clearance") return Relation::Clearance;
    if (name == "gearRatio") return Relation::GearRatio;
    throw std::invalid_argument("Unknown placement relation: " + name);
}

std::optional<float> ReadPlacementTerrain(ECS::World& world, const WorldPosition& position)
{
    if (!std::isfinite(position.X) || !std::isfinite(position.Y) || !std::isfinite(position.Z))
        return {};
    const auto query = TerrainECS::ResolveSurfaceHeightQuery(world, position);
    if (!query.IsValid() || query.IsSpherical() || !query.ContainsXZ(position))
        return {};
    TerrainECS::SurfaceHeightSample height;
    const auto read = TerrainECS::SampleFinestSurfaceHeight(world, position, query, height);
    if (!read.Sampled || height.Detail != TerrainECS::SurfaceHeightDetail::Finest || !std::isfinite(height.Height))
        return {};
    return height.Height;
}

json ResolveTerrainConstraints(ECS::World& world, const WorldPosition& anchor,
                               std::span<const LevelDesign::PlacementObject> objects,
                               std::span<const std::size_t> sampledConstraints,
                               std::vector<LevelDesign::PlacementConstraint>& constraints,
                               PlacementPlan& plan)
{
    std::vector<LevelDesign::PlacementConstraint> withoutTerrain;
    withoutTerrain.reserve(constraints.size() - sampledConstraints.size());
    std::size_t sampleIndex = 0;
    for (std::size_t index = 0; index < constraints.size(); ++index)
    {
        if (sampleIndex < sampledConstraints.size() && sampledConstraints[sampleIndex] == index)
            ++sampleIndex;
        else
            withoutTerrain.push_back(constraints[index]);
    }
    const auto provisional = LevelDesign::SolvePlacement(objects, withoutTerrain);
    for (const auto index : sampledConstraints)
    {
        auto& constraint = constraints[index];
        const auto candidate = std::find_if(provisional.Objects.begin(), provisional.Objects.end(),
            [&constraint](const auto& object) { return object.Id == constraint.Object; });
        if (candidate == provisional.Objects.end())
            return RefuseRequest("Unknown object for terrain ground: " + constraint.Object);
        const auto objectIndex = static_cast<std::size_t>(candidate - provisional.Objects.begin());
        const auto position = plan.Edits[objectIndex].Before.Position +
            (candidate->Position - objects[objectIndex].Position);
        const auto height = ReadPlacementTerrain(world, position);
        if (!height)
            return RefuseRequest("No finest planar terrain height at the proposed position for " + constraint.Object);
        constraint.Point = WorldPosition{position.X, *height, position.Z} - anchor;
        plan.TerrainReads.push_back({position, *height});
    }
    return {};
}

json PreviewPlacement(const json& params, ECS::World& world, PlacementPlan& plan)
{
    const auto& entries = params.at("objects");
    const auto& rules = params.at("constraints");
    const auto zones = params.value("exclusions", json::array());
    if (!entries.is_array() || entries.empty() || entries.size() > 512 || !rules.is_array() ||
        rules.size() > 2048 || !zones.is_array() || zones.size() > 512)
        return RefuseRequest("Supply 1–512 objects, up to 2048 constraints and up to 512 exclusions");

    std::vector<LevelDesign::PlacementObject> objects;
    std::vector<LevelDesign::PlacementConstraint> constraints;
    std::vector<LevelDesign::PlacementExclusion> exclusions;
    std::vector<std::size_t> sampledConstraints;
    WorldPosition anchor;
    for (const auto& entry : entries)
    {
        ECS::EntityHandle entity;
        std::string error;
        if (!Editor::ReadEntityJson(entry.at("entityId"), "entityId", entity, error))
            return RefuseRequest(error);
        const auto* transform = world.IsValid(entity) ? world.GetComponent<Transform>(entity) : nullptr;
        if (!transform || !IsRoot(world, entity))
            return RefuseRequest("Placement requires a live root transform: " + entity.ToString());
        if (objects.empty())
            anchor = transform->Position.FrameAnchor();
        const auto& basis = transform->Basis.GetGLM();
        const auto scale = transform->GetScale();
        const auto unit = glm::mat3(basis[0] / scale.x, basis[1] / scale.y, basis[2] / scale.z);
        if (!(glm::determinant(unit) > 0.0f) || std::abs(glm::dot(unit[0], unit[1])) > 1e-5f ||
            std::abs(glm::dot(unit[1], unit[2])) > 1e-5f || std::abs(glm::dot(unit[0], unit[2])) > 1e-5f)
            return RefuseRequest("Remove shear, reflection or zero scale from " + entity.ToString());
        objects.push_back({entity.ToString(), transform->Position - anchor, transform->GetRotation(),
                           ReadVector(entry.at("halfExtents")), entry.value("pinned", false)});
        plan.Edits.push_back({entity, *transform, *transform});
    }
    const auto relative = [&anchor](const json& value) {
        if (!value.is_array() || value.size() != 3)
            throw std::invalid_argument("Expected a world point [x, y, z]");
        return WorldPosition{value.at(0).get<double>(), value.at(1).get<double>(), value.at(2).get<double>()} - anchor;
    };
    for (const auto& rule : rules)
    {
        LevelDesign::PlacementConstraint c;
        c.Relation = ReadRelation(rule.at("relation").get<std::string>());
        c.Object = rule.at("object").get<std::string>();
        c.Target = rule.value("target", "");
        c.EndTarget = rule.value("endTarget", "");
        if (c.Relation == LevelDesign::PlacementRelation::GearRatio)
        {
            if (c.Target.empty() || !rule.contains("ratio") || !rule.contains("axis") ||
                rule.contains("point") || rule.contains("normal") || rule.contains("gap") ||
                rule.contains("endTarget") || rule.contains("sampleTerrain"))
                return RefuseRequest("gearRatio requires target, ratio and axis, with optional phaseRadians");
            c.GearRatio = rule.at("ratio").get<float>();
            c.GearPhase = rule.value("phaseRadians", 0.0f);
            c.GearAxis = ReadVector(rule.at("axis"));
        }
        else if (rule.contains("ratio") || rule.contains("phaseRadians") || rule.contains("axis"))
            return RefuseRequest("ratio, phaseRadians and axis are only available for gearRatio");
        c.Gap = rule.value("gap", 0.0f);
        if (rule.contains("normal"))
            c.Normal = ReadVector(rule.at("normal"));
        if (c.Relation == LevelDesign::PlacementRelation::Ground ||
            (c.Relation == LevelDesign::PlacementRelation::Facing && c.Target.empty()))
            c.Point = rule.contains("point") ? relative(rule.at("point")) : WorldPosition{} - anchor;
        else if (rule.contains("point"))
            c.Point = ReadVector(rule.at("point"));
        if (rule.value("sampleTerrain", false))
        {
            if (c.Relation != LevelDesign::PlacementRelation::Ground || rule.contains("point") ||
                rule.contains("normal") || !c.Target.empty() || !c.EndTarget.empty())
                return RefuseRequest("sampleTerrain needs a ground relation with no point, normal, or targets");
            if (sampledConstraints.size() == 64)
                return RefuseRequest("Use at most 64 terrain ground samples per placement preview");
            sampledConstraints.push_back(constraints.size());
        }
        constraints.push_back(c);
    }
    for (const auto& zone : zones)
        exclusions.push_back({zone.at("id").get<std::string>(), relative(zone.at("min")), relative(zone.at("max"))});

    if (params.contains("assembly"))
    {
        if (objects.size() != 1 || objects.front().Pinned || !constraints.empty())
            return RefuseRequest("Assembly needs one unpinned prototype and an empty constraints list");
        const auto& grid = params.at("assembly");
        const int rows = grid.at("rows").get<int>();
        const int columns = grid.at("columns").get<int>();
        if (rows < 1 || columns < 1 || rows > 512 || columns > 512 || rows * columns > 512)
            return RefuseRequest("Use 1–512 cells per assembly");
        LevelDesign::AssemblyRecipe recipe;
        recipe.Id = "assembly";
        recipe.Rows = static_cast<uint32_t>(rows);
        recipe.Columns = static_cast<uint32_t>(columns);
        recipe.RowStep = ReadVector(grid.at("rowStep"));
        recipe.ColumnStep = ReadVector(grid.at("columnStep"));
        recipe.Origin = relative(grid.at("origin"));
        auto part = objects.front();
        part.Position = {};
        recipe.Parts.push_back({part, part.Id});
        const auto expanded = LevelDesign::ExpandAssemblyRecipe(recipe);
        if (!expanded.Issues.empty())
            return RefuseRequest(expanded.Issues.front().Message);
        const auto prototype = plan.Edits.front();
        plan.Edits.assign(expanded.Parts.size(), prototype);
        plan.Assemble = true;
        objects.clear();
        for (const auto& cell : expanded.Parts)
            objects.push_back(cell.Object);
    }
    if (!sampledConstraints.empty())
    {
        auto refusal = ResolveTerrainConstraints(world, anchor, objects, sampledConstraints, constraints, plan);
        if (Editor::IsRefusal(refusal))
            return refusal;
    }
    const auto result = LevelDesign::SolvePlacement(objects, constraints, exclusions);
    if (result.Issues.empty())
    {
        for (std::size_t index = 0; index < sampledConstraints.size(); ++index)
        {
            const auto& constraint = constraints[sampledConstraints[index]];
            const auto object = std::find_if(result.Objects.begin(), result.Objects.end(),
                [&constraint](const auto& candidate) { return candidate.Id == constraint.Object; });
            auto& sample = plan.TerrainReads[index];
            const auto objectIndex = static_cast<std::size_t>(object - result.Objects.begin());
            const auto finalPosition = plan.Edits[objectIndex].Before.Position +
                (object->Position - objects[objectIndex].Position);
            if (finalPosition.X == sample.Position.X && finalPosition.Z == sample.Position.Z)
                continue;
            const WorldPosition samplePoint{finalPosition.X, sample.Position.Y, finalPosition.Z};
            const auto height = ReadPlacementTerrain(world, samplePoint);
            if (!height || *height != sample.Height)
                return RefuseRequest("Placement moved " + constraint.Object +
                    " to a different terrain height. Split the ground and horizontal edits.");
            sample.Position = samplePoint;
        }
    }
    constexpr size_t kMaxReportedIssues = 256;
    json issues = json::array();
    for (const auto& issue : std::span(result.Issues).first(std::min(result.Issues.size(), kMaxReportedIssues)))
        issues.push_back({{"object", issue.Object}, {"target", issue.Target}, {"message", issue.Message},
                          {"residual", issue.Error}});
    json changes = json::array();
    if (result.Issues.empty() && result.Objects.size() == objects.size())
    {
        for (size_t i = 0; i < objects.size(); ++i)
        {
            auto& edit = plan.Edits[i];
            const auto& next = result.Objects[i];
            if (next.Id != objects[i].Id)
                return RefuseRequest("Placement result is out of order");
            if (objects[i].Pinned)
                continue;
            const auto& q = next.Rotation.GetGLM();
            auto scale = edit.Before.GetScale();
            if (next.HalfExtents.z != objects[i].HalfExtents.z)
            {
                if (objects[i].HalfExtents.z <= 0.0f)
                    return RefuseRequest("A span needs a positive initial Z half extent");
                scale.z *= next.HalfExtents.z / objects[i].HalfExtents.z;
                if (!std::isfinite(scale.z) || scale.z <= 0.0f)
                    return RefuseRequest("Span scale is out of range");
            }
            if (q != objects[i].Rotation.GetGLM() || scale.z != edit.Before.GetScale().z)
                edit.After = Transform::FromTRS(edit.Before.Position, next.Rotation, scale);
            const Vector3 delta = next.Position - (edit.Before.Position - anchor);
            edit.After.Position = edit.Before.Position + delta;
            if (!plan.Assemble && std::memcmp(&edit.Before, &edit.After, sizeof(Transform)) == 0)
                continue;
            const auto& p = edit.After.Position;
            changes.push_back({{plan.Assemble ? "partId" : "entityId", next.Id}, {"position", {p.X, p.Y, p.Z}},
                               {"scale", {scale.x, scale.y, scale.z}}, {"delta", {delta.x, delta.y, delta.z}}, {"rotation", {q.w, q.x, q.y, q.z}}});
        }
    }
    plan.CanApply = !changes.empty();
    json report{{"issues", std::move(issues)}, {"totalIssues", result.Issues.size()},
                {"issuesTruncated", result.Issues.size() > kMaxReportedIssues},
                {"changes", std::move(changes)}, {"planId", plan.Token}};
    if (params.contains("camera") && result.Issues.empty())
    {
        const auto& camera = params.at("camera");
        const auto view = LevelDesign::InspectPlacement(result.Objects,
            {relative(camera.at("eye")), relative(camera.at("target")), camera.value("verticalFovDegrees", 60.0f),
             camera.value("near", 0.1f), camera.value("far", 10000.0f)});
        if (!view)
            return RefuseRequest("Use distinct camera eye and target, a field of view in (0, 179) and 0 < near < far");
        json coverage = json::array();
        constexpr std::string_view symbols = "123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";
        for (size_t i = 0; i < objects.size(); ++i)
            coverage.push_back({{"entityId", objects[i].Id}, {"symbol", std::string(1, symbols[i % symbols.size()])},
                                {"projected", view->Projected[i]}, {"visible", view->Visible[i]}});
        std::string image;
        for (int sample : view->Samples)
        {
            image += sample < 0 ? '.' : symbols[static_cast<size_t>(sample) % symbols.size()];
            if (image.size() % (LevelDesign::PlacementView::Width + 1) == LevelDesign::PlacementView::Width)
                image += '\n';
        }
        report["framing"] = {{"coverage", coverage}, {"boundsPreview", image}};
    }
    Editor::SceneTools::PlacementGizmos::Get().Show(plan.World, anchor, objects, result, constraints, exclusions);
    return report;
}

json ApplyPlacement(PlacementPlan& plan, ECS::World& world, Editor::UndoRedoService& undo,
                    Editor::EditorChangeNotifications* notifications, Editor::SceneEditorController& scene)
{
    if (plan.World.Resolve() != &world)
        return RefuseRequest("The scene was replaced. Preview again.");
    if (!plan.TerrainReads.empty() && plan.Revision != undo.GetCurrentNodeId())
        return RefuseRequest("The scene changed since the terrain placement preview. Preview again.");
    for (const auto& sample : plan.TerrainReads)
    {
        const auto height = ReadPlacementTerrain(world, sample.Position);
        if (!height || *height != sample.Height)
            return RefuseRequest("The terrain height changed or is no longer available. Preview again.");
    }
    std::vector<ECS::EntityHandle> targets;
    for (const auto& edit : plan.Edits)
    {
        const auto* live = world.IsValid(edit.Entity) ? world.GetComponent<Transform>(edit.Entity) : nullptr;
        if (!live || !IsRoot(world, edit.Entity) || std::memcmp(live, &edit.Before, sizeof(Transform)) != 0)
            return RefuseRequest("Placement input changed: " + edit.Entity.ToString() + ". Preview again.");
        if (std::memcmp(&edit.Before, &edit.After, sizeof(Transform)) != 0)
            targets.push_back(edit.Entity);
    }

    if (plan.Assemble)
    {
        if (plan.Revision != undo.GetCurrentNodeId())
            return RefuseRequest("The scene changed since the assembly preview. Preview again.");
        Editor::EntityDuplicateBatch batch(world);
        json roots = json::array();
        for (const auto& edit : plan.Edits)
        {
            const auto group = Editor::DuplicateEntitySubtreeRoots(world, {edit.Entity}, &batch);
            if (group.NewRoots.empty())
                return RefuseRequest("Could not duplicate the complete assembly prototype");
            const auto root = group.NewRoots.front();
            auto* transform = world.GetComponentForWrite<Transform>(root);
            if (!transform)
                return RefuseRequest("Could not set the assembly prototype transform");
            *transform = edit.After;
            roots.push_back(Editor::EntityJson(root));
        }
        undo.CommitAlreadyApplied(std::make_unique<Editor::DuplicateEntitiesCommand>(
            "Assemble scene objects", Editor::NewEntitiesKind::Duplicated, &world, notifications,
            batch.Clones(), nullptr, nullptr), Editor::WorldStructureNotifier(notifications, &world));
        batch.Commit();
        scene.MarkSceneDirty();
        return {{"created", roots}};
    }

    auto snapshot = Editor::MultiEntityUndo::MakeComponentSnapshotTarget(
        &world, targets, ECS::GetComponentTypeId<Transform>(), notifications);
    auto step = undo.BeginInteractiveEdit("Place scene objects", std::move(snapshot));
    if (!step)
        return RefuseRequest("Could not begin placement edit");
    step.Preview([&]() {
        for (const auto& edit : plan.Edits)
            if (std::memcmp(&edit.Before, &edit.After, sizeof(Transform)) != 0)
                *world.GetComponentForWrite<Transform>(edit.Entity) = edit.After;
    });
    step.Commit();
    scene.MarkSceneDirty();
    return {{"applied", targets.size()}};
}
} // namespace

void RegisterPlacementHandlers(EditorDebugServer& server, Editor::UndoRedoService* undo,
                               Editor::EditorChangeNotifications* notifications,
                               Editor::SceneEditorController* scene, Editor::PlayModeManager* play)
{
    Editor::SceneTools::PlacementGizmos::Register();
    // One outstanding preview per editor. A subsequent preview invalidates the previous token.
    server.RegisterHandler("place_scene_objects",
        [=, pending = std::make_shared<PlacementPlan>()]
        (const EditorDebugServer::RequestContext& ctx) -> json {
            auto* world = EngineCore::GetInstance().GetPrimaryWorld();
            if (!world || !undo || !scene || scene->IsSceneBuildInProgress() ||
                (play && play->GetState() != Editor::PlayModeState::Edit) ||
                undo->HasOpenInteractiveEdit() || undo->GetPendingName() || undo->HasOpenCompound())
                return RefuseRequest("Finish scene loading, Play mode and open edits before placement");
            try
            {
                const auto action = ctx.params.at("action").get<std::string>();
                if (action == "preview")
                {
                    *pending = {};
                    Editor::SceneTools::PlacementGizmos::Get().Clear();
                    PlacementPlan next{Editor::HistoryWorldRef(world), {}, GUID::Generate().ToString()};
                    next.Revision = undo->GetCurrentNodeId();
                    json report = PreviewPlacement(ctx.params, *world, next);
                    *pending = Editor::IsRefusal(report) ? PlacementPlan{} : std::move(next);
                    return report;
                }
                if (action != "apply" && action != "discard")
                    return RefuseRequest("Use preview, apply or discard");
                if (pending->Token.empty() || ctx.params.value("planId", "") != pending->Token)
                    return RefuseRequest("Unknown placement preview. Preview again.");
                PlacementPlan plan = std::exchange(*pending, PlacementPlan{});
                Editor::SceneTools::PlacementGizmos::Get().Clear();
                if (action == "discard")
                    return {{"discarded", true}};
                if (!plan.CanApply)
                    return RefuseRequest("This placement preview has no applicable changes");
                return ApplyPlacement(plan, *world, *undo, notifications, *scene);
            }
            catch (const json::exception& e)
            {
                return RefuseRequest(e.what());
            }
            catch (const std::invalid_argument& e)
            {
                return RefuseRequest(e.what());
            }
        });
}
} // namespace GameEngine
