#include "HeightFieldSeams.h"

#include "Mathematics/Angle.h"

#include <algorithm>
#include <array>
#include <cmath>

#include <Jolt/Physics/Body/Body.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/Shape/HeightFieldShape.h>

namespace GameEngine::Physics
{
namespace
{
// A contact point this near a border of the heightfield, in meters, is on that border.
constexpr float32 kBorderDistance = 1.0e-3f;

// cos(1 degree). A contact normal this near the triangle's normal is a contact with the triangle's
// face. Jolt uses the same limit for the edges inside a mesh.
constexpr float32 kFaceContactCosAngle = 0.999848f;

// How far a contact normal may be outside the normals of the faces at an edge or a vertex, in radians.
constexpr float32 kNormalTolerance = Mathematics::ToRadians(1.0f);

// Two faces that bend by less than this, in radians, are one flat surface.
constexpr float32 kFlatBend = 1.0e-3f;

float32 AngleBetween(JPH::Vec3Arg unitA, JPH::Vec3Arg unitB)
{
    return std::acos(std::clamp(unitA.Dot(unitB), -1.0f, 1.0f));
}

// The upward unit normal of the triangle (a, b, c). The winding does not matter.
JPH::Vec3 UpwardNormal(JPH::Vec3Arg a, JPH::Vec3Arg b, JPH::Vec3Arg c)
{
    const JPH::Vec3 normal = (b - a).Cross(c - a).NormalizedOr(JPH::Vec3::sAxisY());
    return normal.GetY() < 0.0f ? -normal : normal;
}
} // namespace

HeightFieldSeams::HeightFieldSeams(uint32 sampleCount, JPH::Vec3Arg offset, JPH::Vec3Arg scale,
                                   std::span<const float32> apron)
    : m_SampleCount(sampleCount), m_Offset(offset), m_Scale(scale), m_Apron(apron.begin(), apron.end())
{
}

bool HeightFieldSeams::ApronPoint(HeightFieldBorder border, uint32 along, JPH::Vec3& outPoint) const
{
    const float32 sample = m_Apron[HeightFieldApronIndex(border, along, m_SampleCount)];
    if (sample == kHeightFieldNoCollision)
        return false;
    const float32 past = static_cast<float32>(m_SampleCount);
    const float32 index = static_cast<float32>(along);
    JPH::Vec3 grid;
    switch (border)
    {
    case HeightFieldBorder::MinX:
        grid = JPH::Vec3(-1.0f, sample, index);
        break;
    case HeightFieldBorder::MaxX:
        grid = JPH::Vec3(past, sample, index);
        break;
    case HeightFieldBorder::MinZ:
        grid = JPH::Vec3(index, sample, -1.0f);
        break;
    case HeightFieldBorder::MaxZ:
        grid = JPH::Vec3(index, sample, past);
        break;
    }
    outPoint = m_Offset + m_Scale * grid;
    return true;
}

bool HeightFieldSeams::CornerApronPoint(bool maxX, bool maxZ, JPH::Vec3& outPoint) const
{
    const float32 sample = m_Apron[HeightFieldApronCornerIndex(maxX, maxZ, m_SampleCount)];
    if (sample == kHeightFieldNoCollision)
        return false;
    const float32 past = static_cast<float32>(m_SampleCount);
    outPoint = m_Offset + m_Scale * JPH::Vec3(maxX ? past : -1.0f, sample, maxZ ? past : -1.0f);
    return true;
}

bool HeightFieldSeams::IsGhostEdgeContact(const JPH::HeightFieldShape& shape, HeightFieldBorder border,
                                          float32 alongBorder,
                                          JPH::Vec3Arg triangleNormal, JPH::Vec3Arg contactNormal) const
{
    const uint32 last = m_SampleCount - 1u;
    const uint32 cell = static_cast<uint32>(std::clamp(alongBorder, 0.0f, static_cast<float32>(last - 1u)));

    // The border edge of the cell, and the vertex past the border of the triangle that shares the edge.
    // Jolt splits a cell (x, z) on the diagonal from (x, z) to (x + 1, z + 1).
    JPH::Vec3 first;
    JPH::Vec3 second;
    JPH::Vec3 beyond;
    bool continues = false;
    switch (border)
    {
    case HeightFieldBorder::MinX:
        first = shape.GetPosition(0u, cell);
        second = shape.GetPosition(0u, cell + 1u);
        continues = ApronPoint(border, cell, beyond);
        break;
    case HeightFieldBorder::MaxX:
        first = shape.GetPosition(last, cell);
        second = shape.GetPosition(last, cell + 1u);
        continues = ApronPoint(border, cell + 1u, beyond);
        break;
    case HeightFieldBorder::MinZ:
        first = shape.GetPosition(cell, 0u);
        second = shape.GetPosition(cell + 1u, 0u);
        continues = ApronPoint(border, cell, beyond);
        break;
    case HeightFieldBorder::MaxZ:
        first = shape.GetPosition(cell, last);
        second = shape.GetPosition(cell + 1u, last);
        continues = ApronPoint(border, cell + 1u, beyond);
        break;
    }
    if (!continues)
        return false;

    // A flat or concave edge gives no contact of its own: a body there touches a face.
    const JPH::Vec3 beyondNormal = UpwardNormal(first, second, beyond);
    const float32 bend = AngleBetween(triangleNormal, beyondNormal);
    const bool convex = (beyond - first).Dot(triangleNormal) < 0.0f && bend > kFlatBend;
    if (!convex)
        return true;

    // A convex edge gives the normals between the normals of its two faces.
    return AngleBetween(triangleNormal, contactNormal) + AngleBetween(contactNormal, beyondNormal) >
           bend + kNormalTolerance;
}

bool HeightFieldSeams::GridPoint(const JPH::HeightFieldShape& shape, int32 x, int32 z, JPH::Vec3& outPoint) const
{
    const int32 last = static_cast<int32>(m_SampleCount) - 1;
    const bool insideX = x >= 0 && x <= last;
    const bool insideZ = z >= 0 && z <= last;
    if (insideX && insideZ)
    {
        outPoint = shape.GetPosition(static_cast<uint32>(x), static_cast<uint32>(z));
        return !shape.IsNoCollision(static_cast<uint32>(x), static_cast<uint32>(z));
    }
    if (insideZ)
        return ApronPoint(x < 0 ? HeightFieldBorder::MinX : HeightFieldBorder::MaxX, static_cast<uint32>(z), outPoint);
    if (insideX)
        return ApronPoint(z < 0 ? HeightFieldBorder::MinZ : HeightFieldBorder::MaxZ, static_cast<uint32>(x), outPoint);
    return CornerApronPoint(x > last, z > last, outPoint);
}

bool HeightFieldSeams::IsGhostVertexContact(const JPH::HeightFieldShape& shape, int32 x, int32 z,
                                            JPH::Vec3Arg contactNormal) const
{
    // The six triangles at a vertex, as a fan over its neighbors in this order: Jolt splits a cell
    // (x, z) on the diagonal from (x, z) to (x + 1, z + 1).
    struct Step
    {
        int32 X;
        int32 Z;
    };
    constexpr std::array<Step, 6> kFan{Step{1, 0}, Step{1, 1}, Step{0, 1}, Step{-1, 0}, Step{-1, -1}, Step{0, -1}};
    JPH::Vec3 vertex;
    std::array<JPH::Vec3, kFan.size()> neighbors;
    if (!GridPoint(shape, x, z, vertex))
        return false;
    for (std::size_t index = 0; index < kFan.size(); ++index)
        if (!GridPoint(shape, x + kFan[index].X, z + kFan[index].Z, neighbors[index]))
            return false;

    // The faces at the vertex give the normals inside the cone around their mean normal.
    std::array<JPH::Vec3, kFan.size()> faceNormals;
    JPH::Vec3 mean = JPH::Vec3::sZero();
    for (std::size_t index = 0; index < kFan.size(); ++index)
    {
        faceNormals[index] = UpwardNormal(vertex, neighbors[index], neighbors[(index + 1u) % kFan.size()]);
        mean += faceNormals[index];
    }
    mean = mean.NormalizedOr(JPH::Vec3::sAxisY());
    float32 widest = 0.0f;
    for (const JPH::Vec3& normal : faceNormals)
        widest = std::max(widest, AngleBetween(mean, normal));
    return AngleBetween(mean, contactNormal) > widest + kNormalTolerance;
}

bool HeightFieldSeams::IsGhostContact(const JPH::Body& field, JPH::RVec3Arg baseOffset,
                                      const JPH::CollideShapeResult& contact) const
{
    const JPH::Vec3 point(field.GetInverseCenterOfMassTransform() * (baseOffset + JPH::RVec3(contact.mContactPointOn2)));
    const JPH::Vec3 maxCorner = m_Offset + m_Scale * JPH::Vec3::sReplicate(static_cast<float32>(m_SampleCount - 1u));
    const bool onMinX = point.GetX() < m_Offset.GetX() + kBorderDistance;
    const bool onMaxX = point.GetX() > maxCorner.GetX() - kBorderDistance;
    const bool onMinZ = point.GetZ() < m_Offset.GetZ() + kBorderDistance;
    const bool onMaxZ = point.GetZ() > maxCorner.GetZ() - kBorderDistance;
    const bool onX = onMinX || onMaxX;
    const bool onZ = onMinZ || onMaxZ;
    if (!onX && !onZ)
        return false;

    // The penetration axis points from body 1 into the field, so the normal out of the field is its negative.
    const JPH::HeightFieldShape& shape = static_cast<const JPH::HeightFieldShape&>(*field.GetShape());
    const JPH::Vec3 triangleNormal = shape.GetSurfaceNormal(contact.mSubShapeID2, point);
    const JPH::Vec3 contactNormal =
        field.GetRotation().Conjugated() * -contact.mPenetrationAxis.NormalizedOr(JPH::Vec3::sAxisY());
    if (triangleNormal.Dot(contactNormal) >= kFaceContactCosAngle)
        return false;

    // A contact on a vertex of the border can come from each edge that ends there, not only from the border edge.
    const float32 gridX = (point.GetX() - m_Offset.GetX()) / m_Scale.GetX();
    const float32 gridZ = (point.GetZ() - m_Offset.GetZ()) / m_Scale.GetZ();
    const float32 nearestX = std::round(gridX);
    const float32 nearestZ = std::round(gridZ);
    const bool onVertex = std::abs(gridX - nearestX) * m_Scale.GetX() < kBorderDistance &&
                          std::abs(gridZ - nearestZ) * m_Scale.GetZ() < kBorderDistance;
    if (onVertex)
        return IsGhostVertexContact(shape, static_cast<int32>(nearestX), static_cast<int32>(nearestZ), contactNormal);
    if (onX)
        return IsGhostEdgeContact(shape, onMaxX ? HeightFieldBorder::MaxX : HeightFieldBorder::MinX, gridZ, triangleNormal,
                                  contactNormal);
    return IsGhostEdgeContact(shape, onMaxZ ? HeightFieldBorder::MaxZ : HeightFieldBorder::MinZ, gridX, triangleNormal,
                              contactNormal);
}
} // namespace GameEngine::Physics
