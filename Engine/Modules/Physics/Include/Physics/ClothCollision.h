#pragma once

#include "Physics/PhysicsTypes.h"

#include <array>
#include <cstdint>
#include <limits>
#include <span>
#include <vector>

namespace GameEngine::Physics
{

/// Maximum number of oriented half-space planes in a single bone convex hull.
inline constexpr uint32 kMaxBoneHullPlanes = 64u;

/// Half-space plane `{x | Dot(Normal, x) - Offset <= 0}` in local bone space (outward normal).
struct BoneHullPlane
{
    Vector3 Normal{0.0f, 1.0f, 0.0f};
    float32 Offset = 0.0f;
};

/// Result of resolving a cloth particle against a bone convex hull.
struct BoneHullContactResult
{
    bool Collided = false;
    bool UsedEntryFace = false;
    uint32 FaceIndex = 0u;
    Vector3 PushOutPosition{};
    Vector3 PushOutNormal{0.0f, 1.0f, 0.0f};
    float32 PenetrationDepth = 0.0f;
};

/// Convex hull collider per bone storing up to 64 oriented half-space planes.
/// Resolves penetrating cloth particles along the segment entry path face with
/// nearest-face fallback when entry cannot be determined.
class BoneConvexHull
{
public:
    BoneConvexHull() = default;

    void Clear();
    bool AddPlane(const Vector3& normal, float32 offset);
    void BuildBox(const Vector3& halfExtents, const Vector3& center = Vector3{});
    void BuildCapsuleApproximation(float32 radius, float32 halfHeight, uint32 planeCount = 32u);
    void BuildFromPoints(std::span<const Vector3> points, uint32 maxPlanes = kMaxBoneHullPlanes);

    uint32 GetPlaneCount() const { return m_PlaneCount; }
    const std::array<BoneHullPlane, kMaxBoneHullPlanes>& GetPlanes() const { return m_Planes; }

    /// Signed distance to hull surface in local space (< 0 inside, > 0 outside).
    float32 SignedDistanceLocal(const Vector3& localPoint, uint32* outNearestFace = nullptr) const;

    /// Resolves a local-space cloth particle segment against the hull.
    BoneHullContactResult ResolveLocal(const Vector3& previousLocal,
                                       const Vector3& currentLocal,
                                       float32 skinThickness = 0.0f) const;

    /// Resolves a world-space cloth particle segment against a bone-posed hull.
    BoneHullContactResult ResolveWorld(const Vector3& previousWorld,
                                       const Vector3& currentWorld,
                                       const Vector3& bonePosition,
                                       const Quaternion& boneRotation,
                                       float32 skinThickness = 0.0f) const;

private:
    std::array<BoneHullPlane, kMaxBoneHullPlanes> m_Planes{};
    uint32 m_PlaneCount = 0u;
};

struct CollisionAabb
{
    Vector3 Min{0.0f, 0.0f, 0.0f};
    Vector3 Max{0.0f, 0.0f, 0.0f};

    void Expand(const Vector3& point);
    void Expand(const CollisionAabb& other);
    bool Overlaps(const CollisionAabb& other) const;
    float32 DistanceSquared(const Vector3& point) const;
};

/// Persistent nearest-surface attachment linking a cloth particle to a specific
/// triangle on an animated collider mesh so the particle rides with the triangle
/// across a substep.
struct TriangleSurfaceAttachment
{
    static constexpr uint32 kInvalidTriangle = std::numeric_limits<uint32>::max();

    uint32 TriangleIndex = kInvalidTriangle;
    float32 BaryU = 1.0f;
    float32 BaryV = 0.0f;
    float32 BaryW = 0.0f;
    /// Signed offset along the triangle face normal.
    float32 NormalOffset = 0.0f;
    Vector3 LastNormal{0.0f, 1.0f, 0.0f};

    bool IsValid() const { return TriangleIndex != kInvalidTriangle; }
};

struct NearestTriangleQueryResult
{
    bool Found = false;
    uint32 TriangleIndex = TriangleSurfaceAttachment::kInvalidTriangle;
    float32 BaryU = 1.0f;
    float32 BaryV = 0.0f;
    float32 BaryW = 0.0f;
    Vector3 ClosestPoint{};
    Vector3 FaceNormal{0.0f, 1.0f, 0.0f};
    float32 Distance = 0.0f;
};

struct AnimatedMeshCollisionResult
{
    bool Collided = false;
    Vector3 ResolvedPosition{};
    Vector3 ContactNormal{0.0f, 1.0f, 0.0f};
    TriangleSurfaceAttachment Attachment{};
};

/// Fixed-topology triangle mesh collider with a binary BVH refitted in place at
/// substep start and end poses. Supports nearest-surface attachment carry across
/// moving/rotating triangles.
class AnimatedColliderMesh
{
public:
    void Initialize(std::span<const Vector3> restPositions, std::span<const uint32> triangleIndices);

    /// Refits BVH bounding boxes in place for a deformed pose with the same topology.
    void Refit(std::span<const Vector3> positions);

    /// Stores both substep start and end poses and refits both BVH bound arrays.
    void UpdateSubstepPoses(std::span<const Vector3> startPositions, std::span<const Vector3> endPositions);

    uint32 GetVertexCount() const { return static_cast<uint32>(m_CurrentPositions.size()); }
    uint32 GetTriangleCount() const { return static_cast<uint32>(m_Indices.size() / 3u); }
    uint32 GetNodeCount() const { return static_cast<uint32>(m_Nodes.size()); }
    const CollisionAabb& GetRootBounds() const;
    const CollisionAabb& GetStartRootBounds() const;

    const std::vector<Vector3>& GetCurrentPositions() const { return m_CurrentPositions; }
    const std::vector<Vector3>& GetStartPositions() const { return m_StartPositions; }
    const std::vector<uint32>& GetIndices() const { return m_Indices; }

    /// Evaluates a world position carried by an existing attachment at either start or end pose.
    Vector3 EvaluateAttachment(const TriangleSurfaceAttachment& attachment, bool useStartPose = false) const;

    /// BVH-accelerated nearest-surface query against the current (end) pose.
    NearestTriangleQueryResult FindNearestSurface(const Vector3& point,
                                                  float32 maxDistance = std::numeric_limits<float32>::max(),
                                                  bool useStartPose = false) const;

    /// Resolves a cloth particle moving from start to end across a substep, carrying
    /// any valid attachment with its triangle before resolving contact at the end pose.
    AnimatedMeshCollisionResult ResolveSubstepParticle(const Vector3& previousParticlePos,
                                                       const Vector3& candidateParticlePos,
                                                       const TriangleSurfaceAttachment& previousAttachment,
                                                       float32 skinThickness) const;

private:
    struct BvhNode
    {
        CollisionAabb Bounds{};
        CollisionAabb StartBounds{};
        uint32 LeftChild = 0u;
        uint32 RightChild = 0u;
        uint32 FirstTriangle = 0u;
        uint32 TriangleCount = 0u;

        bool IsLeaf() const { return TriangleCount > 0u; }
    };

    uint32 BuildNode(uint32 begin, uint32 end);
    void RefitNode(uint32 nodeIndex, std::span<const Vector3> positions, bool writeStartBounds);
    void QueryNearestNode(uint32 nodeIndex,
                          const Vector3& point,
                          std::span<const Vector3> positions,
                          bool useStartPose,
                          float32& inOutBestDistSq,
                          NearestTriangleQueryResult& inOutBest) const;

    std::vector<Vector3> m_StartPositions;
    std::vector<Vector3> m_CurrentPositions;
    std::vector<uint32> m_Indices;
    std::vector<uint32> m_TriangleOrder;
    std::vector<BvhNode> m_Nodes;
    CollisionAabb m_EmptyBounds{};
};

} // namespace GameEngine::Physics
