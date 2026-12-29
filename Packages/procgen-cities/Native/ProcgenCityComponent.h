#pragma once

#include "ProcgenCitiesTypes.h"

#include <cstdint>
#include <type_traits>

namespace GameEngine::Components
{

/// Authored procedural city spawner component.
/// Trivially copyable POD for ECS storage, scene serialization, and snapshot undo/redo.
struct ProcgenCity
{
    uint32_t Seed = 2026u;
    uint8_t Plan = static_cast<uint8_t>(ProcgenCities::CityPlan::Downtown);
    uint8_t Surface = static_cast<uint8_t>(ProcgenCities::RoadSurface::Asphalt);
    uint8_t Circuit = static_cast<uint8_t>(ProcgenCities::CircuitStyle::Downtown);
    bool RaceCircuit = false;

    float WorldRadius = 120.0f;
    float GridAngleDegrees = 12.0f;
    float StreetBend = 0.0f;
    float RadialBlend = 0.35f;
    float HighwaySpacing = 48.0f;
    float LocalSpacing = 22.0f;

    float HighwayHalfWidth = 5.0f;
    float LocalHalfWidth = 2.8f;
    float RoadThickness = 0.02f;

    float FloorHeight = 3.2f;
    int32_t CommercialMinFloors = 4;
    int32_t CommercialMaxFloors = 10;
    int32_t ResidentialMinFloors = 2;
    int32_t ResidentialMaxFloors = 5;
    int32_t MaxBuildings = 80;

    bool CastsShadows = true;
    bool UseRichSceneHierarchy = false;
    uint8_t Padding0[2] = {0u, 0u};
    uint32_t Revision = 1u;

    bool operator==(const ProcgenCity&) const = default;
};

static_assert(std::is_trivially_copyable_v<ProcgenCity>,
              "ProcgenCity must remain trivially copyable.");
static_assert(sizeof(ProcgenCity) <= 256u,
              "ProcgenCity must stay compact (<= 256 bytes).");

} // namespace GameEngine::Components

namespace GameEngine::ProcgenCities
{

inline CitySettings ToCitySettings(const Components::ProcgenCity& comp)
{
    CitySettings s{};
    s.Seed = comp.Seed;
    s.Plan = (comp.Plan < static_cast<uint8_t>(CityPlan::Count))
                 ? static_cast<CityPlan>(comp.Plan)
                 : CityPlan::Downtown;
    s.Surface = (comp.Surface < static_cast<uint8_t>(RoadSurface::Count))
                    ? static_cast<RoadSurface>(comp.Surface)
                    : RoadSurface::Asphalt;
    s.Circuit = (comp.Circuit <= static_cast<uint8_t>(CircuitStyle::Midtown))
                    ? static_cast<CircuitStyle>(comp.Circuit)
                    : CircuitStyle::Downtown;
    s.RaceCircuit = comp.RaceCircuit;
    s.Roads.WorldRadius = comp.WorldRadius;
    s.Roads.GridAngleDegrees = comp.GridAngleDegrees;
    s.Roads.StreetBend = comp.StreetBend;
    s.Roads.RadialBlend = comp.RadialBlend;
    s.Roads.HighwaySpacing = comp.HighwaySpacing;
    s.Roads.LocalSpacing = comp.LocalSpacing;
    s.Lots.HighwayHalfWidth = comp.HighwayHalfWidth;
    s.Lots.LocalHalfWidth = comp.LocalHalfWidth;
    s.Buildings.FloorHeight = comp.FloorHeight;
    s.Buildings.CommercialMinFloors = comp.CommercialMinFloors;
    s.Buildings.CommercialMaxFloors = comp.CommercialMaxFloors;
    s.Buildings.ResidentialMinFloors = comp.ResidentialMinFloors;
    s.Buildings.ResidentialMaxFloors = comp.ResidentialMaxFloors;
    s.Sanitize();
    return s;
}

inline Components::ProcgenCity MakeCityComponent(const CitySettings& settings, int32_t maxBuildings = 80)
{
    CitySettings clean = settings;
    clean.Sanitize();
    Components::ProcgenCity comp{};
    comp.Seed = clean.Seed;
    comp.Plan = static_cast<uint8_t>(clean.Plan);
    comp.Surface = static_cast<uint8_t>(clean.Surface);
    comp.Circuit = static_cast<uint8_t>(clean.Circuit);
    comp.RaceCircuit = clean.RaceCircuit;
    comp.WorldRadius = clean.Roads.WorldRadius;
    comp.GridAngleDegrees = clean.Roads.GridAngleDegrees;
    comp.StreetBend = clean.Roads.StreetBend;
    comp.RadialBlend = clean.Roads.RadialBlend;
    comp.HighwaySpacing = clean.Roads.HighwaySpacing;
    comp.LocalSpacing = clean.Roads.LocalSpacing;
    comp.HighwayHalfWidth = clean.Lots.HighwayHalfWidth;
    comp.LocalHalfWidth = clean.Lots.LocalHalfWidth;
    comp.RoadThickness = 0.02f;
    comp.FloorHeight = clean.Buildings.FloorHeight;
    comp.CommercialMinFloors = clean.Buildings.CommercialMinFloors;
    comp.CommercialMaxFloors = clean.Buildings.CommercialMaxFloors;
    comp.ResidentialMinFloors = clean.Buildings.ResidentialMinFloors;
    comp.ResidentialMaxFloors = clean.Buildings.ResidentialMaxFloors;
    comp.MaxBuildings = maxBuildings;
    comp.CastsShadows = true;
    comp.Revision = 1u;
    return comp;
}

inline void SanitizeCityComponent(Components::ProcgenCity& comp)
{
    if (comp.Plan >= static_cast<uint8_t>(CityPlan::Count))
        comp.Plan = static_cast<uint8_t>(CityPlan::Downtown);
    if (comp.Surface >= static_cast<uint8_t>(RoadSurface::Count))
        comp.Surface = static_cast<uint8_t>(RoadSurface::Asphalt);
    if (comp.Circuit > static_cast<uint8_t>(CircuitStyle::Midtown))
        comp.Circuit = static_cast<uint8_t>(CircuitStyle::Downtown);
    const CitySettings clean = ToCitySettings(comp);
    comp.WorldRadius = clean.Roads.WorldRadius;
    comp.GridAngleDegrees = clean.Roads.GridAngleDegrees;
    comp.StreetBend = clean.Roads.StreetBend;
    comp.RadialBlend = clean.Roads.RadialBlend;
    comp.HighwaySpacing = clean.Roads.HighwaySpacing;
    comp.LocalSpacing = clean.Roads.LocalSpacing;
    comp.HighwayHalfWidth = clean.Lots.HighwayHalfWidth;
    comp.LocalHalfWidth = clean.Lots.LocalHalfWidth;
    comp.FloorHeight = clean.Buildings.FloorHeight;
    comp.CommercialMinFloors = clean.Buildings.CommercialMinFloors;
    comp.CommercialMaxFloors = clean.Buildings.CommercialMaxFloors;
    comp.ResidentialMinFloors = clean.Buildings.ResidentialMinFloors;
    comp.ResidentialMaxFloors = clean.Buildings.ResidentialMaxFloors;
    if (comp.RoadThickness < 0.01f) comp.RoadThickness = 0.01f;
    if (comp.RoadThickness > 2.0f) comp.RoadThickness = 2.0f;
    if (comp.MaxBuildings < 1) comp.MaxBuildings = 1;
    if (comp.MaxBuildings > 256) comp.MaxBuildings = 256;
}

} // namespace GameEngine::ProcgenCities
