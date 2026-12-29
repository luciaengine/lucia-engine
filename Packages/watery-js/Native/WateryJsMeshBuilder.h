#pragma once

#include "Mathematics/Geometry.h"
#include "Mathematics/Vector4.h"
#include "WateryJsComponent.h"
#include "WateryJsTypes.h"

#include <cstdint>
#include <memory>
#include <string_view>

namespace GameEngine
{
struct Mesh;
}

namespace GameEngine::WateryJs
{

inline constexpr std::string_view kWateryJsProviderId = "WateryJs";

struct WateryJsMeshOutput
{
    std::shared_ptr<Mesh> CpuMesh;
    Mathematics::BoundingBox LocalBounds{};
    Mathematics::Vector4 BaseColor{0.10f, 0.52f, 0.62f, 1.0f};
    float Roughness = 0.08f;
    float Metallic = 0.02f;
    bool DoubleSided = true;
    bool IsTreeOrFoliage = false;
    std::uint64_t Hash = 0u;
    WaterBodyStats Stats{};
};

/// Computes a deterministic non-zero hash over all sanitized parameters that affect the mesh.
std::uint64_t HashWateryWaterBody(const Components::WateryWaterBody& comp);

/// Builds the procedural CPU mesh for Lake/Pond, River, BreakingWave, or IceSheet bodies.
WateryJsMeshOutput BuildWateryWaterBodyMesh(const Components::WateryWaterBody& comp);

} // namespace GameEngine::WateryJs
