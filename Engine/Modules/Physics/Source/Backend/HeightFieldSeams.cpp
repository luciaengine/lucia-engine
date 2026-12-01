#include "HeightFieldSeams.h"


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

// 1 degree in radians: how far a contact normal may be outside the normals of the faces at an edge.
constexpr float32 kNormalTolerance = 0.0174533f;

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

bool HeightFieldSeams::IsGhostCornerContact(const JPH::HeightFieldShape& shape, bool maxX, bool maxZ,
                                            JPH::Vec3Arg triangleNormal, JPH::Vec3Arg contactNormal) const
{
    const uint32 last = m_SampleCount - 1u;
    const uint32 cornerX = maxX ? last : 0u;
    const uint32 cornerZ = maxZ ? last : 0u;
    JPH::Vec3 beyondX;
    JPH::Vec3 beyondZ;
    JPH::Vec3 beyondBoth;
    if (!ApronPoint(maxX ? HeightFieldBorder::MaxX : HeightFieldBorder::MinX, cornerZ, beyondX) ||
        !ApronPoint(maxZ ? HeightFieldBorder::MaxZ : HeightFieldBorder::MinZ, cornerX, beyondZ) || !CornerApronPoint(maxX, maxZ, beyondBoth))
        return false;

    const JPH::Vec3 corner = shape.GetPosition(cornerX, cornerZ);
    const JPH::Vec3 insideX = shape.GetPosition(maxX ? last - 1u : 1u, cornerZ);
    const JPH::Vec3 insideZ = shape.GetPosition(cornerX, maxZ ? last - 1u : 1u);
    const std::array<JPH::Vec3, 5> faceNormals{triangleNormal, UpwardNormal(corner, insideZ, beyondX),
                                               UpwardNormal(corner, insideX, beyondZ),
                                               UpwardNormal(corner, beyondX, beyondBoth),
                                               UpwardNormal(corner, beyondBoth, beyondZ)};

    // The faces at the corner give the normals inside the cone around their mean normal.
    JPH::Vec3 mean = JPH::Vec3::sZero();
    for (const JPH::Vec3& normal : faceNormals)
        mean += normal;
    mean = mean.NormalizedOr(triangleNormal);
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

    if (onX && onZ)
        return IsGhostCornerContact(shape, onMaxX, onMaxZ, triangleNormal, contactNormal);
    if (onX)
        return IsGhostEdgeContact(shape, onMaxX ? HeightFieldBorder::MaxX : HeightFieldBorder::MinX,
                                  (point.GetZ() - m_Offset.GetZ()) / m_Scale.GetZ(), triangleNormal, contactNormal);
    return IsGhostEdgeContact(shape, onMaxZ ? HeightFieldBorder::MaxZ : HeightFieldBorder::MinZ,
                              (point.GetX() - m_Offset.GetX()) / m_Scale.GetX(), triangleNormal, contactNormal);
}
} // namespace GameEngine::Physics
