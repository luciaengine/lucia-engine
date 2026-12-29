#pragma once

#include "GeoloJsTypes.h"

#include <array>
#include <cstdint>
#include <string_view>

namespace GameEngine::GeoloJs
{

struct StoneBuildParams
{
    uint32_t Seed = 42u;
    std::string_view Id = "stone";
    Lithology Rock = Lithology::Sandstone;
    StoneKind Kind = StoneKind::Boulder;
    LodTier Lod = LodTier::Mid;
    std::array<float, 3> Size{1.0f, 0.6f, 0.8f};
    float Age = 0.3f;
    float Weathering = 0.3f;
    float Transport = 0.0f;
    bool ToolMarks = false;
};

struct GravelClusterParams
{
    uint32_t Seed = 42u;
    Lithology Rock = Lithology::Sandstone;
    LodTier Lod = LodTier::Far;
    int32_t Count = 28;
    float Spread = 2.4f;
    float MinSize = 0.08f;
    float MaxSize = 0.32f;
    float Transport = 0.45f;
    float Weathering = 0.35f;
};

// Generates a single deterministic, closed stone mesh (all 9 GeoloJS stone kinds).
GeoloMeshData BuildGeoloStone(const StoneBuildParams& params);

// Generates a combined gravel/cobble scatter cluster resting on Y = 0.
GeoloMeshData BuildGeoloGravelCluster(const GravelClusterParams& params);

// Generates a periodic RGBA albedo + tangent-space normal tile of crushed stone gravel.
GravelTileData GenerateGravelTile(uint32_t seed,
                                  Lithology rock,
                                  uint32_t resolution = 128u,
                                  float tileMeters = 1.0f,
                                  const std::vector<float>& sampleDiameters = {});

} // namespace GameEngine::GeoloJs
