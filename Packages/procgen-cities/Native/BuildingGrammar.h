#pragma once

#include "BlockLotFiller.h"
#include "ProcgenCitiesTypes.h"

#include <cstdint>
#include <vector>

namespace GameEngine::ProcgenCities
{

enum class FloorRole : std::uint8_t
{
    Podium = 0,
    Shaft = 1,
    Crown = 2
};

enum class FacadeOpeningKind : std::uint8_t
{
    Wall = 0,
    Window = 1,
    Door = 2
};

enum class MeshPartTag : std::uint8_t
{
    Wall = 0,
    Window = 1,
    Door = 2,
    Slab = 3,
    Roof = 4,
    Reveal,
    Mullion
};

struct FacadeBay
{
    int WallIndex = 0;
    int BayIndex = 0;
    FacadeOpeningKind Kind = FacadeOpeningKind::Window;
    float OffsetAlongWall = 0.0f;
    float Width = 2.0f;
    float SillHeight = 0.9f;
    float OpeningHeight = 1.6f;
};

struct BuildingFloor
{
    int FloorIndex = 0;
    FloorRole Role = FloorRole::Shaft;
    float BaseElevation = 0.0f;
    float Height = 3.2f;
    OrientedBox2D Footprint;
    std::vector<FacadeBay> Bays;
};

struct BuildingMesh
{
    std::vector<Mathematics::Vector3> Positions;
    std::vector<Mathematics::Vector3> Normals;
    std::vector<std::uint32_t> Indices;
    std::vector<MeshPartTag> TriangleTags;

    bool IsValid() const
    {
        return !Positions.empty() &&
               Positions.size() == Normals.size() &&
               Indices.size() % 3 == 0 &&
               TriangleTags.size() == Indices.size() / 3;
    }
};

struct GeneratedBuilding
{
    std::uint32_t Id = 0;
    std::uint32_t LotId = 0;
    ZoneType Zone = ZoneType::Residential;
    RoofType Roof = RoofType::Flat;
    float TotalHeight = 0.0f;
    std::vector<BuildingFloor> Floors;
    BuildingMesh Mesh;
};

// Clean-room footprint-driven massing, facade bay subdivision, and roof synthesis.
GeneratedBuilding GenerateBuilding(
    const BuildingLot& lot,
    const BuildingGrammarParams& params,
    std::uint32_t seed);

std::vector<GeneratedBuilding> GenerateBuildingsForLots(
    const std::vector<BuildingLot>& lots,
    const BuildingGrammarParams& params,
    std::uint32_t seed);

} // namespace GameEngine::ProcgenCities
