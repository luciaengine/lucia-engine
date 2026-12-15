// Surface acoustic profile adapted from Falcon (MIT, Copyright (c) 2026 Tebarem,
// https://github.com/Tebarem/falcon).

#pragma once

#include "Types/Types.h"

#include <string>

namespace GameEngine::Audio
{

struct SurfaceAudioProfile
{
    float32 Gain = 1.0f;
    float32 Pitch = 1.0f;
    float32 Hardness = 0.5f;     // 0 = soft cloth/earth, 1 = glass/metal
    float32 Roughness = 0.5f;    // 0 = polished, 1 = coarse grit
    float32 ResonanceHz = 320.0f;
    float32 DecaySeconds = 0.25f;
    std::string SurfaceTag;
};

} // namespace GameEngine::Audio
