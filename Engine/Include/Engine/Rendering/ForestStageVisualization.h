#pragma once

#include "Rendering/Camera/CameraTypes.h"
#include "Rendering/Core/GPUScene.h"
#include "Types/Types.h"

#include <array>
#include <optional>

namespace GameEngine::Engine::Renderer
{
class RenderServices;

/// Submitted forest draw counts for one camera. LOD counters count mesh parts.
struct ForestStageCounts
{
    std::array<uint64, Rendering::kMaxMeshLODs> LodParts{};
    uint64 PackedClusterParts = 0;
    uint64 PackedClusterMaskedParts = 0;
    uint64 PackedMeshTriangles = 0;
    uint64 FadingTrees = 0;
    double FarthestMeshMeters = 0;
    uint64 Impostors = 0;
    uint64 ArchiveCardPages = 0;
    uint64 Splats = 0;
    uint64 OverviewPages = 0;
    uint64 FrustumCulledPages = 0;
    uint64 GpuCulledTrees = 0;
    bool UsedForestHzb = false;
};

inline constexpr float kForestRangeEnd = 150.0f;

/// Session-only controls for packed forests in editor Scene Views.
struct ForestStageControls
{
    bool MeshLods = true;
    bool Impostors = true;
    bool SilhouetteStrips = true;
    bool CanopyOverview = true;
    bool DistantShadows = true;
    bool Hzb = true;
    float LodBudgetPercent = 100.0f;
    float MeshLodStartPercent = 0.0f;
    float MeshLodEndPercent = kForestRangeEnd;
    /// Relative to each stand's authored detail distance. Zero uses screen coverage.
    float ImpostorStartPercent = 0.0f;
    float DetailDistancePercent = 100.0f;
    float ImpostorSizePercent = 125.0f;
    /// 0 leaves the forest visible to the camera's far clip.
    float CullDistance = 0.0f;
};

/// Apply changes to packed forest rendering without editing scene assets.
void SetForestStageControls(RenderServices& services, const ForestStageControls& controls);

/// Request throttled GPU counters for packed forests in Scene View.
void EnableForestStageVisualization(RenderServices& services, bool enabled);

/// Return the most recent completed samples for the view and world.
std::optional<ForestStageCounts> ReadForestStageCounts(RenderServices& services, Rendering::ViewId view, uint64 world);

} // namespace GameEngine::Engine::Renderer
