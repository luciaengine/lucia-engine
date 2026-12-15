// Parametric mitered walls and openings adapted from Falcon (MIT, Copyright (c) 2026 Tebarem,
// https://github.com/Tebarem/falcon).

#pragma once

#include "LevelDesign/PolyMesh.h"
#include "Mathematics/Vector2.h"

#include <vector>

namespace GameEngine::LevelDesign
{

enum class WallAlign : uint8
{
    Center = 0,
    Left = 1,
    Right = 2,
};

struct LevelWallDesc
{
    std::vector<Mathematics::Vector2> Points; // 2D (x, z) polyline
    bool Closed = false;
    float32 Height = 3.0f;
    float32 Thickness = 0.25f;
    WallAlign Align = WallAlign::Center;
    bool HasFloorSlab = false;
    bool HasCeilingSlab = false;
    float32 SlabThickness = 0.2f;
    float32 FloorOffsetMeters = 0.005f;
    float32 MiterLimit = 4.0f;
    uint32 OuterMaterial = 0u;
    uint32 InnerMaterial = 0u;
    uint32 TopMaterial = 0u;
    uint32 SlabMaterial = 0u;
};

struct WallOpening
{
    float32 Distance = 0.0f;
    float32 SillHeight = 0.0f;
    float32 Width = 1.0f;
    float32 Height = 2.0f;
};

struct WallOpeningPlacement
{
    Mathematics::Vector3 Center{};
    Mathematics::Vector3 Forward{0.0f, 0.0f, 1.0f};
    Mathematics::Vector3 Right{1.0f, 0.0f, 0.0f};
    float32 Width = 1.0f;
    float32 Height = 2.0f;
};

bool EvaluateWallPathAt(const LevelWallDesc& wall, const WallOpening& opening,
                        WallOpeningPlacement& outPlacement);

PolyMesh BuildWallMesh(const LevelWallDesc& wall);

} // namespace GameEngine::LevelDesign
