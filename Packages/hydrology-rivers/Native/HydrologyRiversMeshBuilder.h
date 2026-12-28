#pragma once

#include "HydrologyRiversComponent.h"
#include "Mathematics/Geometry.h"
#include "Mathematics/Vector4.h"

#include <cstdint>
#include <memory>
#include <string_view>

namespace GameEngine
{
struct Mesh;
}

namespace GameEngine::HydrologyRivers
{

inline constexpr std::string_view kProceduralProviderId = "HydrologyRivers";

struct HydrologyRiversMeshOutput
{
    std::shared_ptr<Mesh> CpuMesh;
    Mathematics::BoundingBox LocalBounds{};
    Mathematics::Vector4 BaseColor{0.12f, 0.44f, 0.64f, 1.0f};
    float Roughness = 0.12f;
    float Metallic = 0.05f;
    bool DoubleSided = true;
    bool IsTreeOrFoliage = false;
    std::uint64_t Hash = 0u;
};

/// Computes a deterministic non-zero hash over all sanitized parameters that affect the river mesh.
std::uint64_t HashHydrologyRiversMesh(const Components::HydrologyRiver& comp);

/// Builds a 3D river channel / carved valley ribbon GameEngine::Mesh from the HydrologySolver and
/// VectorRiverNetwork outputs for `comp`.
HydrologyRiversMeshOutput BuildHydrologyRiversMesh(const Components::HydrologyRiver& comp);

} // namespace GameEngine::HydrologyRivers
