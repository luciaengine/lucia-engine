#pragma once

#include "TreadmarksTypes.h"

#include <cstdint>

namespace GameEngine::Components
{

struct TreadmarksSurface
{
    Treadmarks::SurfaceKind Kind = Treadmarks::SurfaceKind::Snow;
    Treadmarks::ContactKind DemoContact = Treadmarks::ContactKind::Tyre;
    Treadmarks::TyreTread DefaultTread = Treadmarks::TyreTread::Truck;
    Treadmarks::SoleProfile DefaultSole = Treadmarks::SoleProfile::Boot;
    std::uint32_t Resolution = 128u;
    std::uint32_t Levels = 2u;
    float CellSize = 0.02f;
    float MaxSink = 0.095f;
    float Wetness = 0.0f;
    float SnowCohesion = 0.54f;
    float WeatherRefillRate = 0.0f;
    bool EmitAudioEvents = true;
};

} // namespace GameEngine::Components
