#pragma once

#include "GeoloJsTypes.h"

#include <array>
#include <cstdint>

namespace GameEngine::GeoloJs
{

struct FormationBuildParams
{
    GeoloMode Mode = GeoloMode::Outcrop;
    uint8_t Variant = 0u;
    Lithology Rock = Lithology::Sandstone;
    LodTier Lod = LodTier::Mid;
    uint32_t Seed = 42u;
    float Process = 0.55f;        // cooling / erosion / shrinkage / rain / porosity
    float Weathering = 0.35f;
    float Transport = 0.0f;
    float StrataStrength = 0.65f;
    float FractureDensity = 0.50f;
    std::array<float, 3> Scale{1.0f, 1.0f, 1.0f};
    int32_t GravelCount = 28;
    float GravelSpread = 2.4f;
};

// Cooling-coupled basalt column width matching upstream basalt.js columnWidth().
float BasaltColumnWidth(float cooling) noexcept;

// Builds a bedrock outcrop using Kuhn 6-tetrahedron marching tetrahedra with
// stratified bedding planes, joint networks, corestones, and Taubin smoothing.
GeoloMeshData BuildBedrockOutcrop(const FormationBuildParams& params);

// Builds polygonal basalt column formations (Organ, Rosette, Causeway).
GeoloMeshData BuildBasaltFormation(const FormationBuildParams& params);

// Builds differentially eroded hoodoo towers sharing horizontal strata (Spires, Goblins, Chimneys, Mushroom).
GeoloMeshData BuildHoodooFormation(const FormationBuildParams& params);

// Builds vaulted natural arches with clear passage (Gate, Bridge, SeaArch).
GeoloMeshData BuildArchFormation(const FormationBuildParams& params);

// Builds concretions (Whole, Split septarian, Trovant).
GeoloMeshData BuildConcretionFormation(const FormationBuildParams& params);

// Builds fluted karst limestone blades (Corridor, Maze, Blade).
GeoloMeshData BuildTsingyFormation(const FormationBuildParams& params);

// Builds porous tufa formations (Lump, Pillar, Ledge).
GeoloMeshData BuildTufaFormation(const FormationBuildParams& params);

// Builds geological landforms (Fold, Tafoni, GraniteTor, Talus, Pavement, Mesa, SeaStack, RocheMoutonnee, Potholes).
GeoloMeshData BuildLandformFormation(const FormationBuildParams& params);

// Unified dispatch for all GeoloMode values including stones and gravel beds.
GeoloMeshData BuildGeoloGeometry(const FormationBuildParams& params);

// Tileable procedural stone surface generator matching upstream surfaces.js.
SurfaceTileData GenerateSurfaceTile(SurfaceType type, uint32_t size = 128u, int32_t seed = 421);

} // namespace GameEngine::GeoloJs
