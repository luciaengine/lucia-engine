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
    bool CastsShadows = true;
    std::uint8_t PendingAction = 0u; // 0=None, 1=StampCenter, 2=DriveTest, 3=Clear
    std::uint32_t ActionNonce = 0u;
    std::uint32_t LastStampCount = 0u;
    float LastMaxSink = 0.0f;
    float LastDisplacedVolume = 0.0f;

    bool operator==(const TreadmarksSurface& o) const noexcept
    {
        return Kind == o.Kind &&
               DemoContact == o.DemoContact &&
               DefaultTread == o.DefaultTread &&
               DefaultSole == o.DefaultSole &&
               Resolution == o.Resolution &&
               Levels == o.Levels &&
               CellSize == o.CellSize &&
               MaxSink == o.MaxSink &&
               Wetness == o.Wetness &&
               SnowCohesion == o.SnowCohesion &&
               WeatherRefillRate == o.WeatherRefillRate &&
               EmitAudioEvents == o.EmitAudioEvents &&
               CastsShadows == o.CastsShadows &&
               PendingAction == o.PendingAction &&
               ActionNonce == o.ActionNonce;
    }
};

} // namespace GameEngine::Components
