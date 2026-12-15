// Procedural wear/grime/streak mask baking adapted from Falcon (MIT, Copyright (c) 2026 Tebarem,
// https://github.com/Tebarem/falcon).

#pragma once

#include "LevelDesign/PolyMesh.h"

#include <vector>

namespace GameEngine::LevelDesign
{

struct WearSettings
{
    uint32 Resolution = 128u;
    float32 SharpAngleDeg = 30.0f;
    float32 FootHeight = 0.5f;
    float32 EdgeStrength = 1.0f;
    float32 GrimeStrength = 1.0f;
    float32 StreakStrength = 1.0f;
    uint32 Seed = 1u;
};

struct WearMaskImage
{
    uint32 Width = 0;
    uint32 Height = 0;
    // R = edge wear, G = crevice/foot grime, B = rain/drip streaks, A = combined wear
    std::vector<uint8> Rgba;
};

WearMaskImage BakeWearMask(const PolyMesh& mesh, const WearSettings& settings = {});

} // namespace GameEngine::LevelDesign
