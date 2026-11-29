#include "ForestNearMeshCandidates.h"

#include "Assets/HlodSelect.h"
#include "ForestPlacementGpuData.h"
#include "Engine/Rendering/Impostors/ImpostorStage.h"
#include "Engine/Rendering/MeshLODThresholds.h"
#include "Rendering/Core/GPUScene.h"
#include "Rendering/Common/Frustum.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <tuple>

namespace GameEngine::Engine::Renderer
{
namespace
{

bool Nearer(const ForestNearMeshCandidate& a, const ForestNearMeshCandidate& b)
{
    return std::tie(a.DistanceSquared, a.Ticket.Page, a.LocalPlacement) <
           std::tie(b.DistanceSquared, b.Ticket.Page, b.LocalPlacement);
}

double AxisDistance(double eye, float localMin, float localMax)
{
    return eye - std::clamp(eye, static_cast<double>(localMin), static_cast<double>(localMax));
}

double PageDistanceSquared(const PageStreaming::PlacementPage& page, const Mathematics::WorldPosition& eye)
{
    const double x = AxisDistance(eye.X - page.Origin.X, page.LocalMin.x, page.LocalMax.x);
    const double y = AxisDistance(eye.Y - page.Origin.Y, page.LocalMin.y, page.LocalMax.y);
    const double z = AxisDistance(eye.Z - page.Origin.Z, page.LocalMin.z, page.LocalMax.z);
    return x * x + y * y + z * z;
}

std::array<float, Rendering::kMaxMeshLODs - 1u> PartThresholds(
    const Rendering::GPUMesh& mesh, uint32 count, float defaultSse, float tightSse)
{
    std::array<float, Rendering::kMaxMeshLODs - 1u> thresholds{};
    const float sseScale = (mesh.lodFlags & Rendering::kGPUMeshLodTightClassBit) != 0 ? tightSse : defaultSse;
    float previous = Rendering::kLodEffNone;
    for (uint32 level = 0; level + 1u < count; ++level)
    {
        previous = Rendering::LodEffectiveThreshold(mesh.lodThreshold[level], (mesh.lodFlags & (1u << level)) != 0,
                                                     sseScale, mesh.lodSseScaleCeil, previous);
        thresholds[level] = previous;
    }
    return thresholds;
}

} // namespace

std::optional<ForestMeshTransform> PackForestMeshTransform(const ForestNearMeshCandidate& tree)
{
    constexpr double limit = (static_cast<double>(Rendering::kSectorAxisMax) + 1.5) * Mathematics::kWorldSectorSize;
    if (!(std::abs(tree.Root.X) < limit && std::abs(tree.Root.Y) < limit && std::abs(tree.Root.Z) < limit) ||
        !std::isfinite(tree.Yaw) || !std::isfinite(tree.Scale) || tree.Scale <= 0.0f)
        return std::nullopt;

    Mathematics::Vector3Int sector;
    Mathematics::Vector3 local;
    tree.Root.ToSector(sector, local);
    for (const int32 axis : {sector.X, sector.Y, sector.Z})
        if (axis < Rendering::kSectorAxisMin || axis > Rendering::kSectorAxisMax)
            return std::nullopt;

    ForestMeshTransform row{
        {local.x, local.y, local.z, tree.Scale}, std::sin(tree.Yaw), std::cos(tree.Yaw), {},
        ForestHandoffFadeCode(tree.MeshWeight, false), {}};
    Rendering::PackSector(sector.X, sector.Y, sector.Z, row.SectorPacked[0], row.SectorPacked[1]);
    return row;
}

float ForestPartCardEntryCoverage(const Rendering::GPUMesh& mesh, float defaultSse, float tightSse)
{
    const uint32 count = std::clamp(mesh.lodCount, 1u, Rendering::kMaxMeshLODs);
    if (count == 1u)
        return Rendering::kLodEffNone;
    if (!(mesh.lodCoverageScale > 0.0f) || !std::isfinite(mesh.lodCoverageScale))
        return 0.0f;

    const auto thresholds = PartThresholds(mesh, count, defaultSse, tightSse);
    const float threshold = thresholds[count - 2u];
    const float margin = 1.0f + ImpostorStage::kSwitchHysteresis;
    return std::max(0.0f, threshold / (mesh.lodCoverageScale * margin));
}

uint32 SelectForestMeshLod(const Rendering::GPUMesh& mesh, float modelCoverage,
                           float defaultSse, float tightSse, uint32 forceLod)
{
    const uint32 count = std::clamp(mesh.lodCount, 1u, Rendering::kMaxMeshLODs);
    if (forceLod != 0xFFFFFFFFu)
        return std::min(forceLod, count - 1u);
    const float coverage = modelCoverage * mesh.lodCoverageScale;
    const auto thresholds = PartThresholds(mesh, count, defaultSse, tightSse);
    for (uint32 level = 0; level + 1u < count; ++level)
        if (coverage >= thresholds[level])
            return level;
    return count - 1u;
}

uint32 SelectForestDistanceLod(uint32 lodCount, double distance, float start, float end)
{
    if (lodCount <= 1 || distance < start)
        return 0;
    if (distance >= end || end <= start)
        return lodCount - 1;
    const double fraction = (distance - start) / (end - start);
    return std::min(lodCount - 1, static_cast<uint32>(fraction * (lodCount - 1)));
}

void CollectForestNearMeshCandidates(const ForestPlacementRuntime& runtime,
    std::span<const ForestDetailDraw> draws, const ForestNearMeshView& view, const Mathematics::Vector4& modelSphere,
    size_t maxCandidates, std::vector<ForestNearMeshCandidate>& output,
    std::span<const ForestMeshOwnedPlacement> previousOwners)
{
    output.clear();
    if (maxCandidates == 0 || !std::isfinite(modelSphere.w) || modelSphere.w <= 0 ||
        !std::isfinite(view.ImpostorCoverage) || view.ImpostorCoverage < 0 ||
        !std::isfinite(view.DeformationMargin) || view.DeformationMargin < 0 ||
        !std::isfinite(view.MeshPreferenceDistance) || view.MeshPreferenceDistance < 0 ||
        !std::isfinite(view.ProjectionScaleY) || view.ProjectionScaleY <= 0 || !std::isfinite(view.GlobalLodBias))
        return;

    const auto& eye = view.PlacementView.Eye;
    const auto archive = runtime.Store().Pages();
    // Authored page bounds contain the model sphere center at every scale and yaw.
    // Round the broadphase outward so a page at the threshold takes the exact test.
    constexpr double kCoverageMargin = 1.00001;
    const bool useDistance = view.MeshPreferenceDistance > 0.0f;
    constexpr double kHandoffVariation = 0.12;
    constexpr double kFadeWidth = 0.24;
    const double distanceMargin = view.Crossfade ? 1.0 : 1.0 + kHandoffVariation;
    const double coverageMargin = view.Crossfade ? 1.0 / (1.0 - kFadeWidth * 0.5) : 1.0;
    const double maxDistance = useDistance ? view.MeshPreferenceDistance * distanceMargin * kCoverageMargin :
        (view.Orthographic || view.ImpostorCoverage == 0.0f) ? std::numeric_limits<double>::infinity() :
        std::max(1.0e-4, modelSphere.w * PageStreaming::PackedPlacement::kMaxScale *
            view.ProjectionScaleY * std::exp2(static_cast<double>(view.GlobalLodBias)) /
            view.ImpostorCoverage) * kCoverageMargin * coverageMargin;
    const float coverageBias = std::exp2(view.GlobalLodBias);
    const float meshEnterCoverage = view.ImpostorCoverage * (1.0f + ImpostorStage::kSwitchHysteresis);
    bool budgetLimited = false;
    for (const auto& detail : draws)
    {
        // A page in the handoff band is too far for a mesh and draws only part of its trees.
        if (detail.DetailWeight < 1.0f)
            continue;
        const auto records = runtime.ReadyPlacements(detail.Ticket);
        if (records.empty() || PageDistanceSquared(archive[detail.Ticket.Page], eye) > maxDistance * maxDistance)
            continue;

        const auto& origin = archive[detail.Ticket.Page].Origin;
        for (uint32 row = 0; row < records.size(); ++row)
        {
            const auto& packed = records[row];
            const float scale = static_cast<float>(packed.UniformScale());
            const float yaw = static_cast<float>(packed.YawRadians());
            const float sinYaw = std::sin(yaw);
            const float cosYaw = std::cos(yaw);
            const Mathematics::WorldPosition root{origin.X + packed.LocalX(), origin.Y + packed.LocalY(), origin.Z + packed.LocalZ()};
            const Mathematics::Vector3 centerOffset{
                modelSphere.x * cosYaw + modelSphere.z * sinYaw, modelSphere.y,
                -modelSphere.x * sinYaw + modelSphere.z * cosYaw};
            const Mathematics::Vector3 center = root - eye + centerOffset * scale;
            const double distanceSquared = static_cast<double>(center.x) * center.x +
                static_cast<double>(center.y) * center.y + static_cast<double>(center.z) * center.z;
            ForestNearMeshCandidate candidate{detail.Ticket, row, root, yaw, scale, distanceSquared, 0.0f};
            const float radius = scale * modelSphere.w;
            const float coverage = view.Orthographic
                ? radius * view.ProjectionScaleY
                : Hlod::SphereCoverageAtDistance(std::sqrt(distanceSquared), radius, view.ProjectionScaleY, coverageBias);
            // Stagger the handoff across trees using their baked random rotation.
            // The same tree keeps its threshold while the camera moves.
            const double relativeYaw = packed.Yaw / PageStreaming::PackedPlacement::kYawSteps;
            const double handoff = view.MeshPreferenceDistance * (1.0 + kHandoffVariation * (2.0 * relativeYaw - 1.0));
            if (view.Crossfade && useDistance)
                candidate.MeshWeight = static_cast<float>(std::clamp(
                    (1.0 - std::sqrt(distanceSquared) / view.MeshPreferenceDistance) / kFadeWidth, 0.0, 1.0));
            else if (view.Crossfade && view.ImpostorCoverage > 0.0f)
                candidate.MeshWeight = static_cast<float>(std::clamp(
                    (coverage / view.ImpostorCoverage - (1.0 - kFadeWidth * 0.5)) / kFadeWidth, 0.0, 1.0));

            const bool takesMesh = view.Crossfade ? candidate.MeshWeight > 0.0f : useDistance
                ? distanceSquared < handoff * handoff
                : view.Orthographic
                ? coverage > view.ImpostorCoverage
                : coverage >= view.ImpostorCoverage &&
                  (coverage >= meshEnterCoverage ||
                   std::ranges::binary_search(previousOwners, ForestMeshOwnedPlacement{detail.Ticket, row}));
            const float frustumRadius = scale * (modelSphere.w + view.DeformationMargin);
            if (!takesMesh || !Rendering::TestSphereFrustum(center, frustumRadius, view.PlacementView.EyeRelativePlanes.data()))
                continue;
            candidate.Coverage = coverage;
            if (output.size() == maxCandidates)
            {
                budgetLimited = true;
                if (!Nearer(candidate, output.front()))
                    continue;
            }
            if (output.size() < maxCandidates)
            {
                output.push_back(candidate);
                std::push_heap(output.begin(), output.end(), Nearer);
            }
            else
            {
                std::pop_heap(output.begin(), output.end(), Nearer);
                output.back() = candidate;
                std::push_heap(output.begin(), output.end(), Nearer);
            }
        }
    }
    std::sort_heap(output.begin(), output.end(), Nearer);
    if (view.Crossfade && budgetLimited && maxCandidates > 1)
    {
        const double limit = std::sqrt(output.back().DistanceSquared);
        if (limit > 0.0)
            for (auto& tree : output)
                tree.MeshWeight = std::min(tree.MeshWeight, static_cast<float>(std::clamp(
                    (1.0 - std::sqrt(tree.DistanceSquared) / limit) / kFadeWidth, 0.0, 1.0)));
        std::erase_if(output, [](const ForestNearMeshCandidate& tree) { return tree.MeshWeight <= 0.0f; });
    }
}

} // namespace GameEngine::Engine::Renderer
