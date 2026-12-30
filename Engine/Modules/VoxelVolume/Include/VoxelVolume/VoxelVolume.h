// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT
// Transvoxel SDF chunk mesher using Eric Lengyel's MIT Transvoxel tables.

#pragma once

#include "Mathematics/Vector3.h"
#include "Types/Types.h"

#include <cstdint>
#include <vector>

namespace GameEngine::VoxelVolume
{

struct VoxelVertex
{
    Mathematics::Vector3 Position{};
    Mathematics::Vector3 Normal{0.0f, 1.0f, 0.0f};
};

struct VoxelMesh
{
    std::vector<VoxelVertex> Vertices;
    std::vector<uint32> Indices;
};

enum class CsgOp : uint8
{
    Add = 0,      // union (solid)
    Subtract = 1, // carve (air)
    SmoothAdd = 2,
};

/// Chunked signed-distance-field volume (negative = solid, positive = air) meshed via Transvoxel tables
/// with left-handed triangle winding matching Lucia Engine conventions.
class SdfChunk
{
  public:
    SdfChunk(int32 sizeX = 16,
             int32 sizeY = 16,
             int32 sizeZ = 16,
             float32 voxelSizeMeters = 1.0f,
             const Mathematics::Vector3& origin = Mathematics::Vector3{});

    int32 SizeX() const { return m_SizeX; }
    int32 SizeY() const { return m_SizeY; }
    int32 SizeZ() const { return m_SizeZ; }
    float32 VoxelSize() const { return m_VoxelSize; }

    float32 Get(int32 x, int32 y, int32 z) const;
    void Set(int32 x, int32 y, int32 z, float32 sdfValue);

    /// Evaluates central-difference SDF gradient normalized as outward surface normal.
    Mathematics::Vector3 SampleNormal(int32 x, int32 y, int32 z) const;

    void ApplySphere(const Mathematics::Vector3& center, float32 radius, CsgOp op = CsgOp::Add, float32 smoothK = 0.5f);
    void ApplyBox(const Mathematics::Vector3& center, const Mathematics::Vector3& halfExtents, CsgOp op = CsgOp::Add);
    void ApplyCapsule(const Mathematics::Vector3& a, const Mathematics::Vector3& b, float32 radius, CsgOp op = CsgOp::Add);

    /// Extracts an isosurface mesh using the Transvoxel regular cell tables (left-handed winding).
    VoxelMesh ExtractMesh(float32 isoLevel = 0.0f) const;

    /// Returns the number of non-empty regular Transvoxel equivalence classes (sanity helper for tests).
    static size_t GetRegularCaseCount();
    static size_t GetTransitionCaseCount();

  private:
    size_t Index(int32 x, int32 y, int32 z) const;
    Mathematics::Vector3 CellWorldPos(int32 x, int32 y, int32 z) const;

    int32 m_SizeX = 16;
    int32 m_SizeY = 16;
    int32 m_SizeZ = 16;
    float32 m_VoxelSize = 1.0f;
    Mathematics::Vector3 m_Origin{};
    std::vector<float32> m_Sdf; // (SizeX+1) * (SizeY+1) * (SizeZ+1)
};

} // namespace GameEngine::VoxelVolume
