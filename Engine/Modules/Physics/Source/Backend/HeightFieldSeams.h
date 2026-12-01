#pragma once

#include "Physics/PhysicsShapes.h"

#include <span>
#include <vector>

#include <Jolt/Jolt.h>
#include <Jolt/Math/Real.h>
#include <Jolt/Math/Vec3.h>

namespace JPH
{
class Body;
class CollideShapeResult;
class HeightFieldShape;
} // namespace JPH

namespace GameEngine::Physics
{

// How the surface of one heightfield continues past its borders (HeightFieldShapeDef::Apron). Jolt
// keeps the outer edges of a heightfield as colliding edges, so a body that crosses a border gets a
// contact that points back along the surface. Immutable: the contact listener reads it on worker threads.
class HeightFieldSeams
{
public:
    // `apron` has HeightFieldApronSize(sampleCount) values. `offset` and `scale` are those of the shape.
    HeightFieldSeams(uint32 sampleCount, JPH::Vec3Arg offset, JPH::Vec3Arg scale, std::span<const float32> apron);

    // True when `contact` is with a border edge or corner of `field` and its normal is not a normal
    // that the continued surface can give there. `field` is body 2 of the contact and has this
    // heightfield as its shape. A border with no apron sample is the end of the surface: never true.
    bool IsGhostContact(const JPH::Body& field, JPH::RVec3Arg baseOffset, const JPH::CollideShapeResult& contact) const;

private:
    // The apron sample past `border` at index `along` of that border, in heightfield space.
    // False when the surface does not continue there.
    bool ApronPoint(HeightFieldBorder border, uint32 along, JPH::Vec3& outPoint) const;
    bool CornerApronPoint(bool maxX, bool maxZ, JPH::Vec3& outPoint) const;

    bool IsGhostEdgeContact(const JPH::HeightFieldShape& shape, HeightFieldBorder border, float32 alongBorder,
                            JPH::Vec3Arg triangleNormal, JPH::Vec3Arg contactNormal) const;
    // The surface point at grid sample (x, z), each from -1 to the sample count: from the shape inside
    // the grid, from the apron one step past it. False for a hole and where the surface does not continue.
    bool GridPoint(const JPH::HeightFieldShape& shape, int32 x, int32 z, JPH::Vec3& outPoint) const;

    bool IsGhostVertexContact(const JPH::HeightFieldShape& shape, int32 x, int32 z, JPH::Vec3Arg contactNormal) const;

    uint32 m_SampleCount = 0;
    JPH::Vec3 m_Offset = JPH::Vec3::sZero();
    JPH::Vec3 m_Scale = JPH::Vec3::sReplicate(1.0f);
    std::vector<float32> m_Apron;
};
} // namespace GameEngine::Physics
