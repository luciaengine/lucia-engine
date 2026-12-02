#pragma once

#include "Physics/PhysicsShapes.h"

#include <span>
#include <vector>

#include <Jolt/Jolt.h>
#include <Jolt/Math/Mat44.h>
#include <Jolt/Math/Vec3.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/Shape/Shape.h>

namespace JPH
{
class Body;
class ShapeFilter;
} // namespace JPH

namespace GameEngine::Physics
{

// A heightfield shape built with its apron (HeightFieldShapeDef::Apron) as a ring of cells around
// its own grid, so Jolt sees the edges of the border as edges inside one surface. The ring cells
// lie on the surface of the next heightfield: a contact past the border belongs to that one.
// Immutable: the simulation reads it on worker threads.
class HeightFieldRing
{
public:
    // The samples a ringed shape has on a side.
    static constexpr uint32 RingedSampleCount(uint32 sampleCount) { return sampleCount + 2u; }

    // The sample at (x, z) of the ringed grid: `samples` is the heightfield's own grid of
    // `sampleCount` on a side, `apron` its apron or empty. A ring sample with no apron is a hole.
    static float32 RingedSample(std::span<const float32> samples, std::span<const float32> apron, uint32 sampleCount,
                                uint32 x, uint32 z);

    // `offset` and `scale` are those of the heightfield's own grid, in shape space.
    HeightFieldRing(uint32 sampleCount, JPH::Vec3Arg offset, JPH::Vec3Arg scale);

    // Collides `body` with `field` as the simulation does by default, without the contacts whose
    // point on the field is past the border of its own grid. `field` has the ringed shape itself as
    // its shape. The arguments are those of JPH::PhysicsSystem::SimCollideBodyVsBody.
    void Collide(const JPH::Body& body, const JPH::Body& field, JPH::Mat44Arg bodyTransform, JPH::Mat44Arg fieldTransform,
                 JPH::CollideShapeSettings& ioSettings, JPH::CollideShapeCollector& ioCollector,
                 const JPH::ShapeFilter& shapeFilter) const;

    // True when `point`, in shape space, is past a border of the heightfield's own grid.
    bool IsPastTheBorder(JPH::Vec3Arg point) const;

private:
    JPH::Vec3 m_MinCorner = JPH::Vec3::sZero();
    JPH::Vec3 m_MaxCorner = JPH::Vec3::sZero();
};
} // namespace GameEngine::Physics
