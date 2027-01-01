#pragma once

#include "Physics/PhysicsEvents.h"

#include <array>
#include <span>
#include <vector>

namespace GameEngine::Physics
{
// Child order, local poses and primitive geometry must match before rebinding a contact.
struct ContactShape
{
    enum class Kind : uint8 { Box, Sphere, Capsule, Plane, Compound, Mesh };
    Kind Type{};
    Vector3 Dimensions{};
    float32 Radius = 0;
    float32 Extent = 0;
    float32 PlaneOffset = 0;
    uint32 Layer = 0;
    bool Sensor = false;
    Vector3 Offset{};
    Vector3 Rotation{};
    float32 RotationW = 1;
    uint32 Key = ~0u; // Local backend subshape ID, never serialized.
    std::vector<ContactShape> Children;
};

struct MeshContact
{
    std::array<Vector3, 3> Vertices{};
};

// Handle is local to the receiving world. Only identity and checked numeric
// values cross the preview boundary.
struct JointSnapshot
{
    ConstraintHandle Handle{};
    BodyHandle A{}, B{};
    uint64 Settings{};
    uint8 Kind{};
    bool HasAxis{}; // Last three values form a unit axis.
    std::vector<float> Values;
};

struct SolverPoint
{
    Vector3 LocalA{}, LocalB{};
    float32 Impulse = 0;
};

struct ContactSnapshot : ContactEvent
{
    uint32 KeyA = ~0u, KeyB = ~0u;
    float32 Step = 0;
    Vector3 Friction{}; // Two tangent impulses and angular friction around the normal.
    std::vector<SolverPoint> Points;
};

class ContactHistory
{
public:
    /// Read active pairs after the previous step has delivered its callbacks.
    /// Return false if the limit or subshape keys prevent a complete snapshot.
    virtual bool ReadPairs(std::vector<ContactSnapshot>& pairs, size_t limit) const = 0;
    /// Return false for a body without a portable shape.
    virtual bool Describe(BodyHandle body, ContactShape& shape) const = 0;
    /// Fingerprint an immutable mesh once per contacted body per switch.
    virtual bool MeshSignature(BodyHandle body, uint64& signature) const = 0;
    /// Only read subshape keys obtained from the local solver. Resolve a remote
    /// face by local collision queries before accessing its triangle data.
    virtual bool ReadFace(BodyHandle body, uint32 key, MeshContact& face) const = 0;
    virtual bool FindFace(BodyHandle body, const MeshContact& face, uint32& key) const = 0;
    virtual bool ReadJoints(std::vector<JointSnapshot>& joints, float& step) const = 0;
    virtual bool RestoreJoints(std::span<const JointSnapshot> joints, float step) = 0;
    /// Replace the event history between these bodies while the world is stopped.
    virtual bool Replace(std::span<const BodyHandle> bodies, std::span<const ContactSnapshot> pairs) = 0;

protected:
    ~ContactHistory() = default;
};
} // namespace GameEngine::Physics
