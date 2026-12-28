#pragma once

#include "BotanicalGrowthComponent.h"
#include "Mathematics/Geometry.h"
#include "Mathematics/Vector4.h"

#include <cstdint>
#include <memory>
#include <string_view>

namespace GameEngine
{
struct Mesh;
}

namespace GameEngine::BotanicalGrowth
{

inline constexpr std::string_view kProceduralProviderId = "BotanicalGrowth";

struct BotanicalGrowthMeshOutput
{
    std::shared_ptr<Mesh> CpuMesh;
    Mathematics::BoundingBox LocalBounds{};
    Mathematics::Vector4 BaseColor{0.36f, 0.27f, 0.19f, 1.0f};
    float Roughness = 0.82f;
    float Metallic = 0.0f;
    bool DoubleSided = false;
    bool IsTreeOrFoliage = true;
    std::uint64_t Hash = 0u;
};

/// Computes a deterministic non-zero hash over all sanitized parameters that affect the generated mesh.
std::uint64_t HashBotanicalGrowthMesh(const Components::BotanicalGrowth& comp);

/// Builds a 3D GameEngine::Mesh driven by `comp` and the BotanicalGrowth solver outputs.
BotanicalGrowthMeshOutput BuildBotanicalGrowthMesh(const Components::BotanicalGrowth& comp);

} // namespace GameEngine::BotanicalGrowth
