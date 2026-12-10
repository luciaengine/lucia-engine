#pragma once

#include "Physics/PhysicsTypes.h"

#include <algorithm>
#include <cstddef>
#include <limits>
#include <memory>
#include <variant>
#include <vector>

namespace GameEngine::Physics
{
struct SphereShapeDef
{
    float32 radius = 0.5f;

    SphereShapeDef Scaled(const Vector3& scale) const
    {
        const float32 s = std::max({scale.x, scale.y, scale.z});
        return SphereShapeDef{radius * s};
    }
};

struct BoxShapeDef
{
    Vector3 halfExtents{0.5f, 0.5f, 0.5f};

    BoxShapeDef Scaled(const Vector3& scale) const
    {
        return BoxShapeDef{Vector3(halfExtents.x * scale.x, halfExtents.y * scale.y, halfExtents.z * scale.z)};
    }
};

enum class CapsuleAxis : uint8
{
    X,
    Y,
    Z,
};

struct CapsuleShapeDef
{
    float32 radius = 0.5f;
    float32 halfHeight = 0.5f;
    CapsuleAxis axis = CapsuleAxis::Y;

    CapsuleShapeDef Scaled(const Vector3& scale) const
    {
        float32 heightScale = 1.0f;
        float32 radiusScale = 1.0f;
        switch (axis)
        {
        case CapsuleAxis::X:
            heightScale = scale.x;
            radiusScale = (scale.y + scale.z) * 0.5f;
            break;
        case CapsuleAxis::Y:
            heightScale = scale.y;
            radiusScale = (scale.x + scale.z) * 0.5f;
            break;
        case CapsuleAxis::Z:
            heightScale = scale.z;
            radiusScale = (scale.x + scale.y) * 0.5f;
            break;
        }
        return CapsuleShapeDef{radius * radiusScale, halfHeight * heightScale, axis};
    }
};

// Infinite plane (negative half-space is solid), bounded by halfExtent for broadphase.
// Uses the convention normal . x + d = 0.
struct PlaneShapeDef
{
    Vector3 normal{0.0f, 1.0f, 0.0f};
    float32 d = 0.0f;
    float32 halfExtent = 1000.0f;
};

struct ConvexHullShapeDef
{
    std::vector<Vector3> points;
};

struct MeshShapeDef
{
    std::vector<Vector3> vertices;
    std::vector<uint32> indices;
};

struct CompoundShapeChild
{
    ShapeHandle shape{};
    Vector3 position{0.0f, 0.0f, 0.0f};
    Quaternion rotation = Quaternion::Identity();
    Vector3 bakedScale{1.0f, 1.0f, 1.0f};
};

struct CompoundShapeDef
{
    std::vector<CompoundShapeChild> children;
};

/// A HeightFieldShapeDef sample of this value has no collision: every cell that touches it is a hole.
inline constexpr float32 kHeightFieldNoCollision = std::numeric_limits<float32>::max();

/// A border of a heightfield: the side a row of HeightFieldShapeDef::Apron lies past.
enum class HeightFieldBorder : uint32
{
    MinX,
    MaxX,
    MinZ,
    MaxZ
};

/// The count of values in the apron of a heightfield with `sampleCount` samples on a side.
constexpr std::size_t HeightFieldApronSize(uint32 sampleCount)
{
    return static_cast<std::size_t>(4u) * sampleCount + 4u;
}

/// The index in an apron of the sample past `border` at index `along` of that border (the Z index on
/// an X border, the X index on a Z border).
constexpr std::size_t HeightFieldApronIndex(HeightFieldBorder border, uint32 along, uint32 sampleCount)
{
    return static_cast<std::size_t>(border) * sampleCount + along;
}

/// The index in an apron of the sample past the corner on the given X and Z borders.
constexpr std::size_t HeightFieldApronCornerIndex(bool maxX, bool maxZ, uint32 sampleCount)
{
    return static_cast<std::size_t>(4u) * sampleCount + (maxX ? 1u : 0u) + (maxZ ? 2u : 0u);
}

struct HeightFieldShapeDef
{
    std::vector<float32> Samples;    // row-major height values (NxN); kHeightFieldNoCollision marks a hole
    uint32 SampleCount = 0;         // N for NxN grid
    Vector3 Offset{0.0f, 0.0f, 0.0f};
    Vector3 Scale{1.0f, 1.0f, 1.0f};
    /// The surface one sample past each border, in the units of Samples (HeightFieldApronSize values, or
    /// empty; kHeightFieldNoCollision where the surface ends): a border edge then collides as an edge
    /// inside the surface. The shape must be a body's own shape: no compound child, no center of mass offset.
    std::vector<float32> Apron;
    // The height band, in sample units, that the samples' source declares; none while HeightBandMin >= HeightBandMax.
    // A grid whose samples all have one height encodes this band, so an in-place edit inside it fits.
    float32 HeightBandMin = 0.0f;
    float32 HeightBandMax = 0.0f;
};

/// A heightfield shape the backend built ahead of its registration
/// (PhysicsWorld::GetHeightFieldShapeBuilder), on any thread. Opaque: only the backend that built
/// it reads it.
class PreparedHeightFieldShape
{
public:
    virtual ~PreparedHeightFieldShape() = default;
};

/// A prepared heightfield shape, registered by CreateShape without building it again. The baked
/// scale is ignored, as it is for a HeightFieldShapeDef.
struct PreparedHeightFieldShapeDef
{
    std::shared_ptr<const PreparedHeightFieldShape> Shape;
};

/// Builds a heightfield shape without registering it, on any thread and concurrently with the
/// simulation; returns null when the build fails. Holds no state of the world that handed it out,
/// so a job may still run it after that world is gone. PhysicsWorld never hands out a null builder.
using HeightFieldShapeBuilder =
    std::shared_ptr<const PreparedHeightFieldShape> (*)(const HeightFieldShapeDef& definition);

using ShapeDefinition = std::variant<
    SphereShapeDef,
    BoxShapeDef,
    CapsuleShapeDef,
    PlaneShapeDef,
    ConvexHullShapeDef,
    MeshShapeDef,
    CompoundShapeDef,
    HeightFieldShapeDef,
    PreparedHeightFieldShapeDef>;

} // namespace GameEngine::Physics

