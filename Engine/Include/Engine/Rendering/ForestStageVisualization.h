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
    uint64 Impostors = 0;
    uint64 Splats = 0;
    uint64 OverviewPages = 0;
    uint64 FrustumCulledPages = 0;
    uint64 GpuCulledTrees = 0;
    bool UsedForestHzb = false;
};

/// Request throttled GPU counters for packed forests in Scene View.
void EnableForestStageVisualization(RenderServices& services, bool enabled);

/// Return the most recent completed samples for the view and world.
std::optional<ForestStageCounts> ReadForestStageCounts(RenderServices& services, Rendering::ViewId view, uint64 world);

} // namespace GameEngine::Engine::Renderer
