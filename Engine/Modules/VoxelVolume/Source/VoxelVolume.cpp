// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT
// Transvoxel SDF chunk mesher using Eric Lengyel's MIT Transvoxel data tables.

#include "VoxelVolume/VoxelVolume.h"

#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace GameEngine::VoxelVolume
{
namespace TransvoxelTables
{
#include "TransvoxelTablesRaw.inc"
} // namespace TransvoxelTables

namespace
{

constexpr std::array<std::array<int32, 3>, 8> kCornerOffsets = {{
    {0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {1, 1, 0},
    {0, 0, 1}, {1, 0, 1}, {0, 1, 1}, {1, 1, 1},
}};

float32 SmoothMin(float32 a, float32 b, float32 k)
{
    if (k <= 1e-5f)
        return std::min(a, b);
    const float32 h = std::max(k - std::fabs(a - b), 0.0f) / k;
    return std::min(a, b) - h * h * k * 0.25f;
}

float32 ApplyCsg(float32 current, float32 primitive, CsgOp op, float32 smoothK)
{
    switch (op)
    {
        case CsgOp::Add:
            return std::min(current, primitive);
        case CsgOp::Subtract:
            return std::max(current, -primitive);
        case CsgOp::SmoothAdd:
            return SmoothMin(current, primitive, smoothK);
    }
    return current;
}

} // namespace

SdfChunk::SdfChunk(int32 sizeX,
                   int32 sizeY,
                   int32 sizeZ,
                   float32 voxelSizeMeters,
                   const Mathematics::Vector3& origin)
    : m_SizeX(std::max(1, sizeX))
    , m_SizeY(std::max(1, sizeY))
    , m_SizeZ(std::max(1, sizeZ))
    , m_VoxelSize(std::max(0.01f, voxelSizeMeters))
    , m_Origin(origin)
{
    // Positive = empty air; negative = solid interior.
    m_Sdf.assign(static_cast<size_t>(m_SizeX + 1) * (m_SizeY + 1) * (m_SizeZ + 1), 100.0f);
}

size_t SdfChunk::Index(int32 x, int32 y, int32 z) const
{
    const int32 cx = std::clamp(x, 0, m_SizeX);
    const int32 cy = std::clamp(y, 0, m_SizeY);
    const int32 cz = std::clamp(z, 0, m_SizeZ);
    return (static_cast<size_t>(cz) * (m_SizeY + 1) + cy) * (m_SizeX + 1) + cx;
}

Mathematics::Vector3 SdfChunk::CellWorldPos(int32 x, int32 y, int32 z) const
{
    return m_Origin + Mathematics::Vector3(x * m_VoxelSize, y * m_VoxelSize, z * m_VoxelSize);
}

float32 SdfChunk::Get(int32 x, int32 y, int32 z) const
{
    return m_Sdf[Index(x, y, z)];
}

void SdfChunk::Set(int32 x, int32 y, int32 z, float32 sdfValue)
{
    if (x < 0 || y < 0 || z < 0 || x > m_SizeX || y > m_SizeY || z > m_SizeZ)
        return;
    m_Sdf[Index(x, y, z)] = sdfValue;
}

Mathematics::Vector3 SdfChunk::SampleNormal(int32 x, int32 y, int32 z) const
{
    const float32 gx = Get(x + 1, y, z) - Get(x - 1, y, z);
    const float32 gy = Get(x, y + 1, z) - Get(x, y - 1, z);
    const float32 gz = Get(x, y, z + 1) - Get(x, y, z - 1);
    return Mathematics::Vector3(gx, gy, gz).NormalizeOr(Mathematics::Vector3(0.0f, 1.0f, 0.0f));
}

void SdfChunk::ApplySphere(const Mathematics::Vector3& center, float32 radius, CsgOp op, float32 smoothK)
{
    for (int32 z = 0; z <= m_SizeZ; ++z)
    {
        for (int32 y = 0; y <= m_SizeY; ++y)
        {
            for (int32 x = 0; x <= m_SizeX; ++x)
            {
                const float32 d = (CellWorldPos(x, y, z) - center).Length() - radius;
                const size_t idx = Index(x, y, z);
                m_Sdf[idx] = ApplyCsg(m_Sdf[idx], d, op, smoothK);
            }
        }
    }
}

void SdfChunk::ApplyBox(const Mathematics::Vector3& center, const Mathematics::Vector3& halfExtents, CsgOp op)
{
    for (int32 z = 0; z <= m_SizeZ; ++z)
    {
        for (int32 y = 0; y <= m_SizeY; ++y)
        {
            for (int32 x = 0; x <= m_SizeX; ++x)
            {
                const Mathematics::Vector3 p = CellWorldPos(x, y, z) - center;
                const float32 qx = std::fabs(p.x) - halfExtents.x;
                const float32 qy = std::fabs(p.y) - halfExtents.y;
                const float32 qz = std::fabs(p.z) - halfExtents.z;
                const float32 ox = std::max(qx, 0.0f);
                const float32 oy = std::max(qy, 0.0f);
                const float32 oz = std::max(qz, 0.0f);
                const float32 inside = std::max({qx, qy, qz});
                const float32 d = std::sqrt(ox * ox + oy * oy + oz * oz) + std::min(inside, 0.0f);
                const size_t idx = Index(x, y, z);
                m_Sdf[idx] = ApplyCsg(m_Sdf[idx], d, op, 0.0f);
            }
        }
    }
}

void SdfChunk::ApplyCapsule(const Mathematics::Vector3& a, const Mathematics::Vector3& b, float32 radius, CsgOp op)
{
    const Mathematics::Vector3 ab = b - a;
    const float32 abLenSq = std::max(1e-6f, ab.LengthSquared());
    for (int32 z = 0; z <= m_SizeZ; ++z)
    {
        for (int32 y = 0; y <= m_SizeY; ++y)
        {
            for (int32 x = 0; x <= m_SizeX; ++x)
            {
                const Mathematics::Vector3 p = CellWorldPos(x, y, z);
                const float32 h = Math::Clamp01(Mathematics::Vector3::Dot(p - a, ab) / abLenSq);
                const float32 d = (p - (a + ab * h)).Length() - radius;
                const size_t idx = Index(x, y, z);
                m_Sdf[idx] = ApplyCsg(m_Sdf[idx], d, op, 0.0f);
            }
        }
    }
}

VoxelMesh SdfChunk::ExtractMesh(float32 isoLevel) const
{
    VoxelMesh mesh{};

    for (int32 z = 0; z < m_SizeZ; ++z)
    {
        for (int32 y = 0; y < m_SizeY; ++y)
        {
            for (int32 x = 0; x < m_SizeX; ++x)
            {
                float32 cornerVal[8];
                Mathematics::Vector3 cornerPos[8];
                Mathematics::Vector3 cornerNorm[8];
                uint32 caseCode = 0u;

                for (int32 c = 0; c < 8; ++c)
                {
                    const int32 cx = x + kCornerOffsets[c][0];
                    const int32 cy = y + kCornerOffsets[c][1];
                    const int32 cz = z + kCornerOffsets[c][2];
                    cornerVal[c] = Get(cx, cy, cz) - isoLevel;
                    cornerPos[c] = CellWorldPos(cx, cy, cz);
                    cornerNorm[c] = SampleNormal(cx, cy, cz);
                    if (cornerVal[c] < 0.0f)
                        caseCode |= (1u << c);
                }

                if (caseCode == 0u || caseCode == 255u)
                    continue;

                const unsigned char cellClass = TransvoxelTables::regularCellClass[caseCode];
                const auto& cellData = TransvoxelTables::regularCellData[cellClass];
                const long vCount = cellData.GetVertexCount();
                const long tCount = cellData.GetTriangleCount();
                if (vCount <= 0 || tCount <= 0)
                    continue;

                const uint32 baseVert = static_cast<uint32>(mesh.Vertices.size());
                for (long v = 0; v < vCount; ++v)
                {
                    const unsigned short edgeCode = TransvoxelTables::regularVertexData[caseCode][v];
                    const int32 v0 = (edgeCode >> 4) & 0x0F;
                    const int32 v1 = edgeCode & 0x0F;
                    const float32 d0 = cornerVal[v0];
                    const float32 d1 = cornerVal[v1];
                    const float32 denom = d0 - d1;
                    const float32 t = (std::fabs(denom) > 1e-6f) ? Math::Clamp01(d0 / denom) : 0.5f;

                    const Mathematics::Vector3 pos = cornerPos[v0] + (cornerPos[v1] - cornerPos[v0]) * t;
                    const Mathematics::Vector3 norm = (cornerNorm[v0] + (cornerNorm[v1] - cornerNorm[v0]) * t)
                                                          .NormalizeOr(Mathematics::Vector3(0.0f, 1.0f, 0.0f));
                    mesh.Vertices.push_back(VoxelVertex{pos, norm});
                }

                for (long tri = 0; tri < tCount; ++tri)
                {
                    // Reverse winding order for left-handed +Z forward / +Y up coordinates.
                    const uint32 i0 = baseVert + cellData.vertexIndex[tri * 3 + 0];
                    const uint32 i1 = baseVert + cellData.vertexIndex[tri * 3 + 2];
                    const uint32 i2 = baseVert + cellData.vertexIndex[tri * 3 + 1];
                    mesh.Indices.push_back(i0);
                    mesh.Indices.push_back(i1);
                    mesh.Indices.push_back(i2);
                }
            }
        }
    }

    return mesh;
}

size_t SdfChunk::GetRegularCaseCount()
{
    return 256u;
}

size_t SdfChunk::GetTransitionCaseCount()
{
    return 512u;
}

} // namespace GameEngine::VoxelVolume
