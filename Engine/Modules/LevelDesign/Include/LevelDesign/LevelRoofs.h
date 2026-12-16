// Parametric roof generator adapted from Falcon (MIT, Copyright (c) 2026 Tebarem,
// https://github.com/Tebarem/falcon).

#pragma once

#include "LevelDesign/PolyMesh.h"

namespace GameEngine::LevelDesign
{

enum class RoofStyle : uint8
{
    Flat = 0,
    Shed = 1,
    Gable = 2,
    Hip = 3,
    Pyramid = 4,
};

struct LevelRoofDesc
{
    RoofStyle Style = RoofStyle::Gable;
    float32 Width = 6.0f;
    float32 Depth = 8.0f;
    float32 Height = 2.2f;
    float32 Overhang = 0.3f;
    float32 Thickness = 0.2f;
    uint32 MaterialSlot = 0u;
};

struct PolygonRoofDesc
{
    float32 Height = 2.4f;
    float32 Overhang = 0.3f;
    uint32 RingSteps = 4u;
    uint32 MaterialSlot = 0u;
    uint32 SoffitMaterialSlot = 0u;
};

PolyMesh BuildRoofMesh(const LevelRoofDesc& roof);

/// Builds a mitered hip roof over an arbitrary simple XZ footprint polygon (convex or concave).
PolyMesh BuildPolygonHipRoof(std::span<const Mathematics::Vector2> footprintXZ,
                             const PolygonRoofDesc& desc);

} // namespace GameEngine::LevelDesign
