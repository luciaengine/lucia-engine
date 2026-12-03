#pragma once

#include "Types/Types.h"

namespace GameEngine::Components
{
enum class WeatherParticleKind : int32
{
    Rain,
    Snow,
    Hail,
};

/// Connects the sky, volume effects, wind or precipitation emitter on this entity to scene weather.
struct WeatherReceiver
{
    WeatherParticleKind Particles = WeatherParticleKind::Rain;
    // @ge-tooltip Spawn particles when the selected precipitation rises above this amount.
    float32 EmissionThreshold = 0.01f; // @ge-range 0 1
};
}
