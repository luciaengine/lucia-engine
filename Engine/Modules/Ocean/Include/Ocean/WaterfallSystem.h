#pragma once

#include "Mathematics/Vector2.h"
#include "Mathematics/Vector3.h"
#include "Types/Types.h"

#include <vector>

namespace GameEngine::Ocean
{

struct WaterfallDescriptor
{
    Mathematics::Vector3 CrestStart{};
    Mathematics::Vector3 CrestEnd{4.0f, 0.0f, 0.0f};
    Mathematics::Vector3 OutflowDirection{0.0f, 0.0f, 1.0f};
    float32 FlowSpeedMetersPerSec = 3.0f;
    float32 DropHeightMeters = 8.0f;
    float32 Gravity = 9.81f;
    uint32 SegmentsWidth = 12u;
    uint32 SegmentsDrop = 16u;
};

struct WaterfallVertex
{
    Mathematics::Vector3 Position{};
    Mathematics::Vector3 Normal{0.0f, 0.0f, 1.0f};
    Mathematics::Vector2 Uv{};
    /// Peaks near crest lip (0) and plunge pool impact (1).
    float32 FoamWeight = 0.0f;
    float32 VelocityMagnitude = 0.0f;
};

struct WaterfallMistEmitter
{
    Mathematics::Vector3 Position{};
    Mathematics::Vector3 DriftDirection{0.0f, 1.0f, 0.0f};
    float32 Radius = 1.0f;
    float32 Intensity = 1.0f;
};

struct WaterfallMeshData
{
    std::vector<WaterfallVertex> Vertices;
    std::vector<uint32> Indices;
    std::vector<WaterfallMistEmitter> MistEmitters;
    float32 TotalFallTimeSec = 0.0f;
    float32 PlungeSpeedMetersPerSec = 0.0f;
};

struct WaterfallGpuParams
{
    float32 SheetPhase = 0.0f;
    float32 FoamPhase = 0.0f;
    float32 MistPhase = 0.0f;
    float32 BaseOpacity = 0.78f;
};

/// Build a continuous ballistic waterfall sheet mesh and plunge-pool mist emitter row.
WaterfallMeshData BuildWaterfallGeometry(const WaterfallDescriptor& desc);

/// Advance wrapped GPU scroll phases without floating-point precision drift.
void AdvanceWaterfallAnimation(WaterfallGpuParams& params, float32 dt, float32 flowSpeed);

} // namespace GameEngine::Ocean
