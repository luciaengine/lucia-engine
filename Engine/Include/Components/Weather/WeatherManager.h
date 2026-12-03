#pragma once

#include "Types/Types.h"

namespace GameEngine::Components
{
enum class WeatherCondition : int32
{
    Clear,
    Cloudy,
    Mist,
    Rain,
    Storm,
    Snow,
    Hail,
};

enum class WeatherSeason : int32
{
    Spring,
    Summer,
    Autumn,
    Winter,
};

enum class WeatherSurface : int32
{
    Automatic,
    Dry,
    Wet,
};

/// Scene weather, its local solar clock and the continuous outputs available to gameplay.
struct WeatherManager
{
    WeatherCondition Condition = WeatherCondition::Clear;
    WeatherSurface Surface = WeatherSurface::Automatic;
    float32 TransitionSeconds = 5.0f; // @ge-range 0 3600
    float32 DryingSeconds = 30.0f; // @ge-range 0 86400
    float64 TimeOfDayHours = 10.0; // @ge-range 0 24
    int32 DayOfYear = 80; // @ge-range 1 365
    // @ge-tooltip Real seconds per solar day. Zero holds the clock.
    float32 DayLengthSeconds = 0.0f; // @ge-range 0 86400
    bool SouthernHemisphere = false;
    WeatherSeason Season = WeatherSeason::Spring; // @ge-readonly
    float32 CloudCover = 0.0f; // @ge-readonly
    float32 Fog = 0.0f; // @ge-readonly
    float32 WindSpeed = 1.0f; // @ge-readonly
    float32 Rain = 0.0f; // @ge-readonly
    float32 Snow = 0.0f; // @ge-readonly
    float32 Hail = 0.0f; // @ge-readonly
    float32 Wetness = 0.0f; // @ge-readonly
    WeatherCondition PreviousTarget = WeatherCondition::Clear; // @ge-readonly
    float32 RemainingSeconds = 0.0f; // @ge-readonly
};
}
