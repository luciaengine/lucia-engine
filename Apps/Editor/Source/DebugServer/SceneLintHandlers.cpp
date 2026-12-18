#include "DebugServer/SceneLintHandlers.h"

#include "Assets/AssetManager.h"
#include "Assets/AssetRegistry.h"
#include "Components/Rendering/Light.h"
#include "Components/Rendering/LocalBounds.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Transform.h"
#include "Core/Engine.h"
#include "DebugServer/DebugServerReply.h"
#include "DebugServer/EditorDebugServer.h"
#include "ECS/ECSTemplates.h"
#include "ECS/World.h"
#include "LevelDesign/SceneBoundsLint.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <stdexcept>

namespace GameEngine
{
namespace
{
using json = nlohmann::json;
using Mathematics::WorldPosition;
using Editor::RefuseRequest;

constexpr std::size_t kMaxAnalyzedBounds = 8192;
constexpr std::uint32_t kMaxIssues = 1000;

WorldPosition ReadWorldPoint(const json& point)
{
    if (!point.is_array() || point.size() != 3)
        throw std::invalid_argument("Provide camera points as [x, y, z].");
    const WorldPosition result{point.at(0).get<double>(), point.at(1).get<double>(), point.at(2).get<double>()};
    if (!std::isfinite(result.X) || !std::isfinite(result.Y) || !std::isfinite(result.Z))
        throw std::invalid_argument("Use finite world coordinates.");
    return result;
}

bool IsFiniteOrdered(const Mathematics::AABB& bounds)
{
    for (std::size_t axis = 0; axis < 3; ++axis)
        if (!std::isfinite(bounds.min[axis]) || !std::isfinite(bounds.max[axis]) ||
            !std::isfinite(bounds.max[axis] - bounds.min[axis]) || bounds.min[axis] > bounds.max[axis])
            return false;
    return true;
}

bool Nonnegative(float value)
{
    return std::isfinite(value) && value >= 0.0f;
}

struct LintReport
{
    json Issues = json::array();
    std::size_t Count = 0;
    std::size_t Limit = 0;

    void Add(json issue)
    {
        ++Count;
        if (Issues.size() < Limit)
            Issues.push_back(std::move(issue));
    }
};

void CheckReference(const AssetRegistry* registry, const GUID& guid, std::string_view type,
                    const std::string& id, LintReport& report)
{
    AssetMetadata metadata;
    if (registry && !guid.IsNull() && !registry->TryGetAssetMetadata(guid, metadata))
        report.Add({{"kind", "unregisteredAsset"}, {"entityId", id}, {"asset", guid.ToString()}, {"assetRole", type},
                    {"message", "The mesh asset reference is missing from the asset registry."}});
}

void CheckLight(const Components::Light& light, ECS::EntityHandle entity, LintReport& report)
{
    if (!light.CastsLight)
        return;

    const bool colorValid = std::all_of(std::begin(light.Color), std::end(light.Color), Nonnegative);
    const bool punctual = light.Type == Components::LightType::Point || light.Type == Components::LightType::Spot;
    const bool coneValid = light.Type != Components::LightType::Spot ||
        (Nonnegative(light.InnerAngle) && Nonnegative(light.OuterAngle) && light.InnerAngle <= light.OuterAngle);
    if (!Nonnegative(light.Intensity) || !colorValid ||
        (punctual && !Nonnegative(light.Range)) || !coneValid)
        report.Add({{"kind", "invalidLight"}, {"entityId", entity.ToString()},
                    {"message", "Check light intensity, color, range, and spot cone angles."}});
}

struct SceneLintScan
{
    ECS::World& World;
    const AssetRegistry* Registry;
    LintReport& Report;
    std::optional<WorldPosition> Anchor;
    std::vector<LevelDesign::SceneLintBounds> Bounds;
    std::size_t MeshCount = 0;
    std::size_t WithoutBounds = 0;
    std::size_t BoundedMeshes = 0;

    void ReadMesh(ECS::EntityHandle entity, const Components::MeshRenderer& renderer)
    {
        if (renderer.shadowCasting == Components::ShadowCasting::ShadowsOnly)
            return;
        ++MeshCount;
        const auto id = entity.ToString();
        CheckReference(Registry, renderer.modelAssetGuid.ToGuid(), "model", id, Report);
        CheckReference(Registry, renderer.materialAssetGuid.ToGuid(), "material", id, Report);

        const auto* localBounds = World.GetComponent<Components::LocalBounds>(entity);
        const auto* transform = World.GetComponent<Components::WorldTransform>(entity);
        if (!localBounds || !transform || localBounds->Box.RadiusSquared() == 0.0f)
        {
            ++WithoutBounds;
            return;
        }

        const WorldPosition position = transform->GetPosition();
        if (!std::isfinite(position.X) || !std::isfinite(position.Y) || !std::isfinite(position.Z))
        {
            Report.Add({{"kind", "invalidBounds"}, {"entityId", id},
                        {"message", "Check the mesh world transform for invalid coordinates."}});
            return;
        }
        const auto anchor = Anchor ? *Anchor : position.FrameAnchor();
        const auto bounds = localBounds->Box.TransformToAABB(transform->ToMatrix4x4(position - anchor).Data());
        if (!IsFiniteOrdered(bounds))
        {
            Report.Add({{"kind", "invalidBounds"}, {"entityId", id},
                        {"message", "Check the mesh bounds and world transform for invalid coordinates."}});
            return;
        }
        Anchor = anchor;
        ++BoundedMeshes;
        if (Bounds.size() < kMaxAnalyzedBounds)
            Bounds.push_back({id, bounds});
    }
};

} // namespace

json InspectLiveSceneForLint(const json& params, ECS::World& world, const AssetRegistry* registry)
{
    if (!params.is_object())
        return RefuseRequest("Provide lint options as an object.");
    LevelDesign::SceneBoundsLintOptions options;
    options.OverlapTolerance = params.value("overlapTolerance", options.OverlapTolerance);
    options.SupportTolerance = params.value("supportTolerance", options.SupportTolerance);
    options.CheckSupport = params.value("checkSupport", options.CheckSupport);
    const double ground = params.value("groundY", 0.0);
    const auto issueLimit = params.value("maxIssues", std::int64_t{200});
    if (!Nonnegative(options.OverlapTolerance) || !Nonnegative(options.SupportTolerance) ||
        !std::isfinite(ground) || issueLimit < 1 || issueLimit > kMaxIssues ||
        (params.contains("maxIssues") && !params.at("maxIssues").is_number_integer()))
        return RefuseRequest("Use nonnegative finite tolerances, a finite ground height, and 1–1000 max issues.");

    LintReport report;
    report.Limit = static_cast<std::size_t>(issueLimit);
    SceneLintScan scan{world, registry, report, {}, {}};
    WorldPosition eye;
    WorldPosition target;
    if (params.contains("camera"))
    {
        const auto& camera = params.at("camera");
        eye = ReadWorldPoint(camera.at("eye"));
        target = ReadWorldPoint(camera.at("target"));
    }
    world.Query<ECS::Read<Components::MeshRenderer>>().Each(
        [&scan](ECS::EntityHandle entity, const Components::MeshRenderer& renderer) { scan.ReadMesh(entity, renderer); });
    world.Query<ECS::Read<Components::Light>>().Each(
        [&report](ECS::EntityHandle entity, const Components::Light& light) { CheckLight(light, entity, report); });

    std::sort(scan.Bounds.begin(), scan.Bounds.end(), [](const auto& a, const auto& b) { return a.Id < b.Id; });
    const auto anchor = scan.Anchor.value_or(WorldPosition{});
    options.Ground = static_cast<float>(ground - anchor.Y);
    if (options.CheckSupport && !std::isfinite(options.Ground))
        return RefuseRequest("Use a ground height closer to the scene.");
    options.MaxIssues = report.Limit - report.Issues.size();
    const auto boundsResult = LevelDesign::LintSceneBounds(scan.Bounds, options);
    for (const auto& issue : boundsResult.Issues)
    {
        const auto& id = scan.Bounds[issue.Object].Id;
        if (issue.Kind == LevelDesign::SceneBoundsIssueKind::Overlap)
            report.Add({{"kind", "overlapCandidate"}, {"entityId", id}, {"otherEntityId", scan.Bounds[issue.Other].Id},
                        {"measurement", issue.Measurement}, {"message", "The world mesh bounds overlap."}});
        else
            report.Add({{"kind", "unsupportedCandidate"}, {"entityId", id}, {"measurement", issue.Measurement},
                        {"message", "The mesh bounds are above ground with no nearby supporting mesh bounds."}});
    }
    report.Count += boundsResult.TotalIssues - boundsResult.Issues.size();

    json response{
        {"issues", std::move(report.Issues)},
        {"totalIssues", report.Count},
        {"issuesTruncated", report.Count > report.Limit},
        {"meshCount", scan.MeshCount},
        {"meshesWithoutBounds", scan.WithoutBounds},
        {"boundsAnalyzed", scan.Bounds.size()},
        {"boundsTruncated", scan.BoundedMeshes > scan.Bounds.size()},
        {"assetRegistryChecked", registry != nullptr},
        {"limitations", {
            "Overlap and support use axis-aligned mesh envelopes. Inspect candidate findings in the Scene View.",
            "Support uses the supplied ground plane and mesh bounds. It does not sample terrain or physics.",
            "Framing uses a 64 by 36 bounds sample. Materials, cameras' render layers, and non-mesh objects are omitted."
        }}
    };
    if (params.contains("camera"))
    {
        const auto& camera = params.at("camera");
        const auto cameraAnchor = eye.FrameAnchor();
        const auto offset = anchor - cameraAnchor;
        auto framingBounds = scan.Bounds;
        for (auto& object : framingBounds)
        {
            object.Bounds.min = object.Bounds.min + offset;
            object.Bounds.max = object.Bounds.max + offset;
        }
        const auto view = LevelDesign::InspectSceneBounds(framingBounds,
            {eye - cameraAnchor, target - cameraAnchor, camera.value("verticalFovDegrees", 60.0f),
             camera.value("near", 0.1f), camera.value("far", 10000.0f)});
        if (!view)
            return RefuseRequest("Use distinct camera eye and target, a field of view in (0, 179), and 0 < near < far.");
        json coverage = json::array();
        for (std::size_t i = 0; i < scan.Bounds.size(); ++i)
            coverage.push_back({{"entityId", scan.Bounds[i].Id}, {"projected", view->Projected[i]},
                                {"visible", view->Visible[i]}});
        response["framing"] = {{"width", LevelDesign::PlacementView::Width},
                               {"height", LevelDesign::PlacementView::Height}, {"coverage", std::move(coverage)}};
    }
    return response;
}

void RegisterSceneLintHandlers(EditorDebugServer& server)
{
    server.RegisterHandler("lint_scene", [](const EditorDebugServer::RequestContext& ctx) -> json
    {
        auto& engine = EngineCore::GetInstance();
        auto* world = engine.GetPrimaryWorld();
        if (!world)
            return RefuseRequest("Open a scene to lint its contents.");
        const auto* manager = engine.TryGetAssetManager();
        try
        {
            return InspectLiveSceneForLint(ctx.params, *world, manager ? &manager->GetRegistry() : nullptr);
        }
        catch (const json::exception& error)
        {
            return RefuseRequest(error.what());
        }
        catch (const std::invalid_argument& error)
        {
            return RefuseRequest(error.what());
        }
    });
}
} // namespace GameEngine
