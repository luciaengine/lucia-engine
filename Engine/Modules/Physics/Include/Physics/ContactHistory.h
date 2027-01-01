#pragma once

#include "Physics/PhysicsEvents.h"

#include <span>
#include <vector>

namespace GameEngine::Physics
{
// Portable geometry for contacts with exactly one possible manifold key per body pair.
// The receiver keeps its own body handles, solver constraints and collision impulses.
struct ContactShape
{
    enum class Kind : uint8 { Box, Sphere, Capsule, Plane };
    Kind Type{};
    Vector3 Dimensions{};
    float32 Radius = 0;
    float32 Extent = 0;
    float32 PlaneOffset = 0;
    uint32 Layer = 0;
    bool Sensor = false;
};

class ContactHistory
{
public:
    /// Read active pairs after the previous step has delivered its callbacks.
    /// Return false if the limit or subshape keys prevent a complete snapshot.
    virtual bool ReadPairs(std::vector<ContactEvent>& pairs, size_t limit) const = 0;
    /// Return false for a body without a portable shape.
    virtual bool Describe(BodyHandle body, ContactShape& shape) const = 0;
    /// Replace the event history between these bodies while the world is stopped.
    virtual void Replace(std::span<const BodyHandle> bodies, std::span<const ContactEvent> pairs) = 0;

protected:
    ~ContactHistory() = default;
};
} // namespace GameEngine::Physics
