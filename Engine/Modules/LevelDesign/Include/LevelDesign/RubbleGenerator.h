// Procedural fractured rubble generator adapted from Falcon (MIT, Copyright (c) 2026 Tebarem,
// https://github.com/Tebarem/falcon).

#pragma once

#include "LevelDesign/PolyMesh.h"

#include <vector>

namespace GameEngine::LevelDesign
{

struct RubbleOptions
{
    uint32 PieceCount = 5u;
    float32 MinRadius = 0.12f;
    float32 MaxRadius = 0.45f;
    uint32 Seed = 1u;
    uint32 MaterialSlot = 0u;
};

std::vector<PolyMesh> GenerateRubblePieces(const RubbleOptions& options = {});

} // namespace GameEngine::LevelDesign
