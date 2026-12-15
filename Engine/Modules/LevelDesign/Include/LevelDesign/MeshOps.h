// ProBuilder-style mesh primitives & edit operators adapted from Falcon
// (MIT, Copyright (c) 2026 Tebarem, https://github.com/Tebarem/falcon).

#pragma once

#include "LevelDesign/PolyMesh.h"

#include <span>

namespace GameEngine::LevelDesign
{

// Primitives
PolyMesh MakeBox(const Mathematics::Vector3& size = {1.0f, 1.0f, 1.0f});
PolyMesh MakePlane(float32 width = 2.0f, float32 depth = 2.0f, uint32 segsX = 1u, uint32 segsZ = 1u);
PolyMesh MakeCylinder(float32 radius = 0.5f, float32 height = 2.0f, uint32 segments = 16u);
PolyMesh MakeCone(float32 radius = 0.5f, float32 height = 2.0f, uint32 segments = 16u);
PolyMesh MakeSphere(float32 radius = 0.5f, uint32 rings = 10u, uint32 sectors = 16u);
PolyMesh MakeTorus(float32 majorRadius = 0.75f, float32 minorRadius = 0.25f,
                   uint32 majorSegs = 16u, uint32 minorSegs = 10u);
PolyMesh MakePipe(float32 outerRadius = 0.6f, float32 innerRadius = 0.4f, float32 height = 2.0f,
                  uint32 segments = 16u);
PolyMesh MakeArch(float32 width = 2.0f, float32 height = 2.5f, float32 depth = 0.5f,
                  float32 thickness = 0.35f, uint32 segments = 8u);
PolyMesh MakeStairs(float32 width = 1.5f, float32 height = 2.0f, float32 depth = 3.0f,
                    uint32 steps = 8u);
PolyMesh MakeCurvedStairs(float32 innerRadius = 1.0f, float32 outerRadius = 2.2f,
                          float32 height = 2.4f, float32 angleDeg = 90.0f, uint32 steps = 10u);

// Editing operations (all return a new immutable PolyMesh)
PolyMesh ExtrudeFaces(const PolyMesh& mesh, std::span<const uint32> faceIndices, float32 distance);
PolyMesh InsetFaces(const PolyMesh& mesh, std::span<const uint32> faceIndices, float32 amount);
PolyMesh BevelEdges(const PolyMesh& mesh, float32 width, uint32 segments = 1u,
                    float32 curve = 1.0f);
PolyMesh SubdivideFaces(const PolyMesh& mesh, std::span<const uint32> faceIndices);
PolyMesh WeldVertices(const PolyMesh& mesh, float32 epsilon = 1.0e-4f);
PolyMesh DeleteFaces(const PolyMesh& mesh, std::span<const uint32> faceIndices);
PolyMesh FlipNormals(const PolyMesh& mesh, std::span<const uint32> faceIndices = {});
PolyMesh SetFaceMaterial(const PolyMesh& mesh, std::span<const uint32> faceIndices,
                         uint32 materialSlot);
PolyMesh SetFaceSmoothing(const PolyMesh& mesh, std::span<const uint32> faceIndices,
                          uint32 smoothingGroup);
PolyMesh AutoSmooth(const PolyMesh& mesh, float32 maxAngleDeg = 40.0f);
PolyMesh UvFit(const PolyMesh& mesh, std::span<const uint32> faceIndices);
PolyMesh UvAlign(const PolyMesh& mesh, std::span<const uint32> faceIndices,
                 const Mathematics::Vector2& offset);

} // namespace GameEngine::LevelDesign
