// Boolean / CSG mesh cutter adapted from Falcon (MIT, Copyright (c) 2026 Tebarem,
// https://github.com/Tebarem/falcon).

#pragma once

#include "LevelDesign/PolyMesh.h"
#include "Mathematics/Quaternion.h"

#include <vector>

namespace GameEngine::LevelDesign
{

enum class CutOp : uint8
{
    Subtract = 0,
    Intersect = 1,
};

enum class CutShape : uint8
{
    Box = 0,
    Cylinder = 1,
    Sphere = 2,
    Damage = 3,
    ConvexMesh = 4,
};

struct CutVolume
{
    CutOp Op = CutOp::Subtract;
    CutShape Shape = CutShape::Box;
    Mathematics::Vector3 Center{};
    Mathematics::Vector3 HalfExtents{0.5f, 0.5f, 0.5f};
    Mathematics::Quaternion Rotation = Mathematics::Quaternion::Identity();
    uint32 Segments = 16u;
    uint32 Seed = 1u;
    float32 DamageRoughness = 0.25f;
    uint32 CapMaterialSlot = 0u;
    PolyMesh CustomCutter;
};

PolyMesh BuildCutterMesh(const CutVolume& volume);
PolyMesh ApplyMeshCut(const PolyMesh& target, const CutVolume& volume);

} // namespace GameEngine::LevelDesign
