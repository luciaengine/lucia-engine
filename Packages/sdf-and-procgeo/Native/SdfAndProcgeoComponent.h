#pragma once

#include "BranchingSdf.h"
#include "OrganismGrowth.h"
#include "RoadJunction.h"
#include "RockFormation.h"
#include "SdfScene.h"

#include <cstdint>
#include <type_traits>

namespace GameEngine::SdfAndProcgeo
{

enum class SdfAndProcgeoMode : std::uint8_t
{
    SdfScene = 0,
    RockFormation = 1,
    RoadJunction = 2,
    BranchingSdf = 3,
    OrganismGrowth = 4
};

inline const char* SdfAndProcgeoModeLabel(SdfAndProcgeoMode mode)
{
    switch (mode)
    {
    case SdfAndProcgeoMode::SdfScene: return "Live SDF Scenes";
    case SdfAndProcgeoMode::RockFormation: return "Procedural Rock Formations";
    case SdfAndProcgeoMode::RoadJunction: return "Road Junction Meshing";
    case SdfAndProcgeoMode::BranchingSdf: return "Branching SDF Growth";
    case SdfAndProcgeoMode::OrganismGrowth: return "Genome Organism Growth";
    }
    return "Live SDF Scenes";
}

} // namespace GameEngine::SdfAndProcgeo

namespace GameEngine::Components
{

struct SdfProceduralGeometry
{
    ::GameEngine::SdfAndProcgeo::SdfAndProcgeoMode Mode =
        ::GameEngine::SdfAndProcgeo::SdfAndProcgeoMode::SdfScene;
    ::GameEngine::SdfAndProcgeo::SdfTraceSettings Sdf{};
    ::GameEngine::SdfAndProcgeo::RockFormationSettings Rock{};
    ::GameEngine::SdfAndProcgeo::RoadJunctionSettings Road{};
    ::GameEngine::SdfAndProcgeo::BranchingSdfSettings Branch{};
    ::GameEngine::SdfAndProcgeo::OrganismGrowthSettings Organism{};

    bool operator==(const SdfProceduralGeometry&) const = default;

    void Sanitize()
    {
        if (static_cast<std::uint8_t>(Mode) >
            static_cast<std::uint8_t>(::GameEngine::SdfAndProcgeo::SdfAndProcgeoMode::OrganismGrowth))
        {
            Mode = ::GameEngine::SdfAndProcgeo::SdfAndProcgeoMode::SdfScene;
        }
        Sdf.Sanitize();
        Rock.Sanitize();
        Road.Sanitize();
        Branch.Sanitize();
        Organism.Sanitize();
    }
};

static_assert(std::is_trivially_copyable_v<SdfProceduralGeometry>,
              "SdfProceduralGeometry must remain trivially copyable for ECS");
static_assert(sizeof(SdfProceduralGeometry) <= 512,
              "SdfProceduralGeometry must stay <= 512 bytes so ECS chunks stay compact");

} // namespace GameEngine::Components
