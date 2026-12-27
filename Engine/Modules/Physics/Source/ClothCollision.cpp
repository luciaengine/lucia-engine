#include "Physics/ClothCollision.h"
#include "Mathematics/Geometry.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>

namespace GameEngine::Physics
{
namespace
{

constexpr float32 kEpsilon = 1.0e-7f;
constexpr float32 kGoldenAngle = 2.39996322972865332f;
constexpr uint32 kBvhLeafThreshold = 4u;

Vector3 MakeFibonacciDirection(uint32 index, uint32 total)
{
    const float32 n = static_cast<float32>(std::max(total, 1u));
    const float32 y = 1.0f - (static_cast<float32>(index) + 0.5f) * (2.0f / n);
    const float32 r = std::sqrt(std::max(1.0f - y * y, 0.0f));
    const float32 theta = kGoldenAngle * static_cast<float32>(index);
    return Vector3{std::cos(theta) * r, y, std::sin(theta) * r}.NormalizeOr(Vector3{0.0f, 1.0f, 0.0f});
}

void ClosestPointOnTriangle(const Vector3& p,
                            const Vector3& a,
                            const Vector3& b,
                            const Vector3& c,
                            float32& outU,
                            float32& outV,
                            float32& outW,
                            Vector3& outClosest)
{
    const Vector3 ab = b - a;
    const Vector3 ac = c - a;
    const Vector3 ap = p - a;

    const float32 d1 = Vector3::Dot(ab, ap);
    const float32 d2 = Vector3::Dot(ac, ap);
    if (d1 <= 0.0f && d2 <= 0.0f)
    {
        outU = 1.0f;
        outV = 0.0f;
        outW = 0.0f;
        outClosest = a;
        return;
    }

    const Vector3 bp = p - b;
    const float32 d3 = Vector3::Dot(ab, bp);
    const float32 d4 = Vector3::Dot(ac, bp);
    if (d3 >= 0.0f && d4 <= d3)
    {
        outU = 0.0f;
        outV = 1.0f;
        outW = 0.0f;
        outClosest = b;
        return;
    }

    const float32 vc = d1 * d4 - d3 * d2;
    if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f)
    {
        const float32 v = d1 / std::max(d1 - d3, kEpsilon);
        outU = 1.0f - v;
        outV = v;
        outW = 0.0f;
        outClosest = a + ab * v;
        return;
    }

    const Vector3 cp = p - c;
    const float32 d5 = Vector3::Dot(ab, cp);
    const float32 d6 = Vector3::Dot(ac, cp);
    if (d6 >= 0.0f && d5 <= d6)
    {
        outU = 0.0f;
        outV = 0.0f;
        outW = 1.0f;
        outClosest = c;
        return;
    }

    const float32 vb = d5 * d2 - d1 * d6;
    if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f)
    {
        const float32 w = d2 / std::max(d2 - d6, kEpsilon);
        outU = 1.0f - w;
        outV = 0.0f;
        outW = w;
        outClosest = a + ac * w;
        return;
    }

    const float32 va = d3 * d6 - d5 * d4;
    if (va <= 0.0f && (d4 - d3) >= 0.0f && (d5 - d6) >= 0.0f)
    {
        const float32 w = (d4 - d3) / std::max((d4 - d3) + (d5 - d6), kEpsilon);
        outU = 0.0f;
        outV = 1.0f - w;
        outW = w;
        outClosest = Mathematics::Lerp(b, c, w);
        return;
    }

    const float32 denom = 1.0f / std::max(va + vb + vc, kEpsilon);
    const float32 v = vb * denom;
    const float32 w = vc * denom;
    const float32 u = 1.0f - v - w;
    outU = u;
    outV = v;
    outW = w;
    outClosest = a * u + b * v + c * w;
}

CollisionAabb ComputeTriangleBounds(const Vector3& a, const Vector3& b, const Vector3& c)
{
    CollisionAabb box{a, a};
    box.Expand(b);
    box.Expand(c);
    return box;
}

Vector3 ComputeTriangleNormal(const Vector3& a, const Vector3& b, const Vector3& c)
{
    return Vector3::Cross(b - a, c - a).NormalizeOr(Vector3{0.0f, 1.0f, 0.0f});
}

} // namespace

// -----------------------------------------------------------------------------
// BoneConvexHull
// -----------------------------------------------------------------------------

void BoneConvexHull::Clear()
{
    m_PlaneCount = 0u;
}

bool BoneConvexHull::AddPlane(const Vector3& normal, float32 offset)
{
    if (m_PlaneCount >= kMaxBoneHullPlanes)
        return false;
    const float32 len = normal.Length();
    if (!(len > kEpsilon))
        return false;
    m_Planes[m_PlaneCount] = BoneHullPlane{normal * (1.0f / len), offset};
    ++m_PlaneCount;
    return true;
}

void BoneConvexHull::BuildBox(const Vector3& halfExtents, const Vector3& center)
{
    Clear();
    const float32 hx = std::max(halfExtents.x, 1.0e-4f);
    const float32 hy = std::max(halfExtents.y, 1.0e-4f);
    const float32 hz = std::max(halfExtents.z, 1.0e-4f);
    AddPlane(Vector3{1.0f, 0.0f, 0.0f}, center.x + hx);
    AddPlane(Vector3{-1.0f, 0.0f, 0.0f}, -center.x + hx);
    AddPlane(Vector3{0.0f, 1.0f, 0.0f}, center.y + hy);
    AddPlane(Vector3{0.0f, -1.0f, 0.0f}, -center.y + hy);
    AddPlane(Vector3{0.0f, 0.0f, 1.0f}, center.z + hz);
    AddPlane(Vector3{0.0f, 0.0f, -1.0f}, -center.z + hz);
}

void BoneConvexHull::BuildCapsuleApproximation(float32 radius, float32 halfHeight, uint32 planeCount)
{
    Clear();
    const float32 r = std::max(radius, 1.0e-4f);
    const float32 h = std::max(halfHeight, 0.0f);
    const uint32 clampedCount = std::clamp(planeCount, 6u, kMaxBoneHullPlanes);

    for (uint32 i = 0; i < clampedCount; ++i)
    {
        const Vector3 dir = MakeFibonacciDirection(i, clampedCount);
        // Support function of a vertical Y-axis capsule with halfHeight h and radius r.
        const float32 supportOffset = h * std::abs(dir.y) + r;
        AddPlane(dir, supportOffset);
    }
}

void BoneConvexHull::BuildFromPoints(std::span<const Vector3> points, uint32 maxPlanes)
{
    Clear();
    if (points.empty())
        return;

    const uint32 clampedMax = std::clamp(maxPlanes, 6u, kMaxBoneHullPlanes);
    for (uint32 i = 0; i < clampedMax; ++i)
    {
        const Vector3 dir = MakeFibonacciDirection(i, clampedMax);
        float32 maxDot = -std::numeric_limits<float32>::max();
        for (const Vector3& p : points)
            maxDot = std::max(maxDot, Vector3::Dot(dir, p));
        AddPlane(dir, maxDot);
    }
}

float32 BoneConvexHull::SignedDistanceLocal(const Vector3& localPoint, uint32* outNearestFace) const
{
    if (m_PlaneCount == 0u)
    {
        if (outNearestFace)
            *outNearestFace = 0u;
        return std::numeric_limits<float32>::max();
    }

    float32 maxSignedDist = -std::numeric_limits<float32>::max();
    uint32 nearestFace = 0u;
    for (uint32 i = 0; i < m_PlaneCount; ++i)
    {
        const float32 d = Vector3::Dot(m_Planes[i].Normal, localPoint) - m_Planes[i].Offset;
        if (d > maxSignedDist)
        {
            maxSignedDist = d;
            nearestFace = i;
        }
    }

    if (outNearestFace)
        *outNearestFace = nearestFace;
    return maxSignedDist;
}

BoneHullContactResult BoneConvexHull::ResolveLocal(const Vector3& previousLocal,
                                                   const Vector3& currentLocal,
                                                   float32 skinThickness) const
{
    BoneHullContactResult result{};
    result.PushOutPosition = currentLocal;
    if (m_PlaneCount == 0u)
        return result;

    const float32 skin = std::max(skinThickness, 0.0f);
    uint32 nearestFace = 0u;
    const float32 currentSignedDist = SignedDistanceLocal(currentLocal, &nearestFace);
    if (currentSignedDist > skin)
        return result;

    result.Collided = true;

    // Step 1: Try Cyrus-Beck segment clipping to identify the entry path face
    // when previousLocal started outside the inflated hull.
    const float32 prevSignedDist = SignedDistanceLocal(previousLocal, nullptr);
    const Vector3 moveDir = currentLocal - previousLocal;
    const float32 moveLenSq = moveDir.LengthSquared();

    bool foundEntryFace = false;
    uint32 entryFace = nearestFace;

    if (prevSignedDist > skin && moveLenSq > 1.0e-12f)
    {
        float32 tEnter = 0.0f;
        float32 tExit = 1.0f;
        bool validSegment = true;

        for (uint32 i = 0; i < m_PlaneCount; ++i)
        {
            const BoneHullPlane& plane = m_Planes[i];
            const float32 offsetWithSkin = plane.Offset + skin;
            const float32 dPrev = Vector3::Dot(plane.Normal, previousLocal) - offsetWithSkin;
            const float32 denom = Vector3::Dot(plane.Normal, moveDir);

            if (std::abs(denom) <= kEpsilon)
            {
                if (dPrev > 0.0f)
                {
                    validSegment = false;
                    break;
                }
                continue;
            }

            const float32 t = -dPrev / denom;
            if (denom < 0.0f)
            {
                // Entering half-space from outside to inside.
                if (t > tEnter)
                {
                    tEnter = t;
                    entryFace = i;
                    foundEntryFace = true;
                }
            }
            else
            {
                // Exiting half-space from inside to outside.
                tExit = std::min(tExit, t);
            }

            if (tEnter > tExit + 1.0e-5f)
            {
                validSegment = false;
                break;
            }
        }

        if (!validSegment || !foundEntryFace || tEnter < -1.0e-4f || tEnter > 1.0f + 1.0e-4f)
            foundEntryFace = false;
    }

    // Step 2: Push out along entry face; if unavailable or invalid, fall back to nearest face.
    if (foundEntryFace)
    {
        const BoneHullPlane& plane = m_Planes[entryFace];
        const float32 planeDist = Vector3::Dot(plane.Normal, currentLocal) - (plane.Offset + skin);
        const float32 pushDist = std::max(-planeDist, 0.0f);
        result.UsedEntryFace = true;
        result.FaceIndex = entryFace;
        result.PushOutNormal = plane.Normal;
        result.PenetrationDepth = pushDist;
        result.PushOutPosition = currentLocal + plane.Normal * pushDist;
        return result;
    }

    // Nearest-face fallback (e.g., previous particle was already inside the hull).
    const BoneHullPlane& fallback = m_Planes[nearestFace];
    const float32 pushDist = std::max(skin - currentSignedDist, 0.0f);
    result.UsedEntryFace = false;
    result.FaceIndex = nearestFace;
    result.PushOutNormal = fallback.Normal;
    result.PenetrationDepth = pushDist;
    result.PushOutPosition = currentLocal + fallback.Normal * pushDist;
    return result;
}

BoneHullContactResult BoneConvexHull::ResolveWorld(const Vector3& previousWorld,
                                                   const Vector3& currentWorld,
                                                   const Vector3& bonePosition,
                                                   const Quaternion& boneRotation,
                                                   float32 skinThickness) const
{
    const Quaternion invRot = boneRotation.Normalized().Conjugated();
    const Vector3 prevLocal = invRot.Rotate(previousWorld - bonePosition);
    const Vector3 currLocal = invRot.Rotate(currentWorld - bonePosition);

    BoneHullContactResult result = ResolveLocal(prevLocal, currLocal, skinThickness);
    const Quaternion rot = boneRotation.Normalized();
    result.PushOutPosition = bonePosition + rot.Rotate(result.PushOutPosition);
    result.PushOutNormal = rot.Rotate(result.PushOutNormal).NormalizeOr(Vector3{0.0f, 1.0f, 0.0f});
    return result;
}

// -----------------------------------------------------------------------------
// CollisionAabb
// -----------------------------------------------------------------------------

void CollisionAabb::Expand(const Vector3& point)
{
    Min.x = std::min(Min.x, point.x);
    Min.y = std::min(Min.y, point.y);
    Min.z = std::min(Min.z, point.z);
    Max.x = std::max(Max.x, point.x);
    Max.y = std::max(Max.y, point.y);
    Max.z = std::max(Max.z, point.z);
}

void CollisionAabb::Expand(const CollisionAabb& other)
{
    Expand(other.Min);
    Expand(other.Max);
}

bool CollisionAabb::Overlaps(const CollisionAabb& other) const
{
    return Min.x <= other.Max.x && Max.x >= other.Min.x &&
           Min.y <= other.Max.y && Max.y >= other.Min.y &&
           Min.z <= other.Max.z && Max.z >= other.Min.z;
}

float32 CollisionAabb::DistanceSquared(const Vector3& point) const
{
    float32 distSq = 0.0f;
    for (int axis = 0; axis < 3; ++axis)
    {
        const float32 v = point[axis];
        if (v < Min[axis])
        {
            const float32 d = Min[axis] - v;
            distSq += d * d;
        }
        else if (v > Max[axis])
        {
            const float32 d = v - Max[axis];
            distSq += d * d;
        }
    }
    return distSq;
}

// -----------------------------------------------------------------------------
// AnimatedColliderMesh
// -----------------------------------------------------------------------------

void AnimatedColliderMesh::Initialize(std::span<const Vector3> restPositions,
                                      std::span<const uint32> triangleIndices)
{
    m_CurrentPositions.assign(restPositions.begin(), restPositions.end());
    m_StartPositions = m_CurrentPositions;
    m_Indices.assign(triangleIndices.begin(), triangleIndices.end());
    m_Nodes.clear();

    const uint32 triCount = static_cast<uint32>(m_Indices.size() / 3u);
    m_TriangleOrder.resize(triCount);
    std::iota(m_TriangleOrder.begin(), m_TriangleOrder.end(), 0u);

    if (triCount == 0u || m_CurrentPositions.empty())
        return;

    m_Nodes.reserve(static_cast<size_t>(triCount) * 2u);
    BuildNode(0u, triCount);
    RefitNode(0u, m_StartPositions, true);
    RefitNode(0u, m_CurrentPositions, false);
}

uint32 AnimatedColliderMesh::BuildNode(uint32 begin, uint32 end)
{
    const uint32 nodeIndex = static_cast<uint32>(m_Nodes.size());
    m_Nodes.push_back(BvhNode{});

    CollisionAabb centroidBounds{};
    bool firstCentroid = true;
    CollisionAabb nodeBounds{};
    bool firstBox = true;

    for (uint32 i = begin; i < end; ++i)
    {
        const uint32 tri = m_TriangleOrder[i];
        const Vector3& a = m_CurrentPositions[m_Indices[tri * 3u + 0u]];
        const Vector3& b = m_CurrentPositions[m_Indices[tri * 3u + 1u]];
        const Vector3& c = m_CurrentPositions[m_Indices[tri * 3u + 2u]];
        const CollisionAabb triBox = ComputeTriangleBounds(a, b, c);
        const Vector3 centroid = (a + b + c) * (1.0f / 3.0f);

        if (firstBox)
        {
            nodeBounds = triBox;
            firstBox = false;
        }
        else
        {
            nodeBounds.Expand(triBox);
        }

        if (firstCentroid)
        {
            centroidBounds = CollisionAabb{centroid, centroid};
            firstCentroid = false;
        }
        else
        {
            centroidBounds.Expand(centroid);
        }
    }

    const uint32 count = end - begin;
    if (count <= kBvhLeafThreshold)
    {
        m_Nodes[nodeIndex].Bounds = nodeBounds;
        m_Nodes[nodeIndex].StartBounds = nodeBounds;
        m_Nodes[nodeIndex].FirstTriangle = begin;
        m_Nodes[nodeIndex].TriangleCount = count;
        return nodeIndex;
    }

    const Vector3 extent = centroidBounds.Max - centroidBounds.Min;
    int splitAxis = 0;
    if (extent.y > extent.x && extent.y >= extent.z)
        splitAxis = 1;
    else if (extent.z > extent.x && extent.z > extent.y)
        splitAxis = 2;

    const uint32 mid = begin + count / 2u;
    std::nth_element(
        m_TriangleOrder.begin() + static_cast<std::ptrdiff_t>(begin),
        m_TriangleOrder.begin() + static_cast<std::ptrdiff_t>(mid),
        m_TriangleOrder.begin() + static_cast<std::ptrdiff_t>(end),
        [&](uint32 lhs, uint32 rhs) {
            const Vector3& a0 = m_CurrentPositions[m_Indices[lhs * 3u + 0u]];
            const Vector3& a1 = m_CurrentPositions[m_Indices[lhs * 3u + 1u]];
            const Vector3& a2 = m_CurrentPositions[m_Indices[lhs * 3u + 2u]];
            const Vector3& b0 = m_CurrentPositions[m_Indices[rhs * 3u + 0u]];
            const Vector3& b1 = m_CurrentPositions[m_Indices[rhs * 3u + 1u]];
            const Vector3& b2 = m_CurrentPositions[m_Indices[rhs * 3u + 2u]];
            return (a0[splitAxis] + a1[splitAxis] + a2[splitAxis]) <
                   (b0[splitAxis] + b1[splitAxis] + b2[splitAxis]);
        });

    const uint32 left = BuildNode(begin, mid);
    const uint32 right = BuildNode(mid, end);
    m_Nodes[nodeIndex].LeftChild = left;
    m_Nodes[nodeIndex].RightChild = right;
    m_Nodes[nodeIndex].Bounds = nodeBounds;
    m_Nodes[nodeIndex].StartBounds = nodeBounds;
    return nodeIndex;
}

void AnimatedColliderMesh::RefitNode(uint32 nodeIndex, std::span<const Vector3> positions, bool writeStartBounds)
{
    BvhNode& node = m_Nodes[nodeIndex];
    if (node.IsLeaf())
    {
        bool first = true;
        CollisionAabb box{};
        for (uint32 i = 0; i < node.TriangleCount; ++i)
        {
            const uint32 tri = m_TriangleOrder[node.FirstTriangle + i];
            const Vector3& a = positions[m_Indices[tri * 3u + 0u]];
            const Vector3& b = positions[m_Indices[tri * 3u + 1u]];
            const Vector3& c = positions[m_Indices[tri * 3u + 2u]];
            const CollisionAabb triBox = ComputeTriangleBounds(a, b, c);
            if (first)
            {
                box = triBox;
                first = false;
            }
            else
            {
                box.Expand(triBox);
            }
        }
        if (writeStartBounds)
            node.StartBounds = box;
        else
            node.Bounds = box;
        return;
    }

    RefitNode(node.LeftChild, positions, writeStartBounds);
    RefitNode(node.RightChild, positions, writeStartBounds);

    CollisionAabb box = writeStartBounds ? m_Nodes[node.LeftChild].StartBounds : m_Nodes[node.LeftChild].Bounds;
    box.Expand(writeStartBounds ? m_Nodes[node.RightChild].StartBounds : m_Nodes[node.RightChild].Bounds);
    if (writeStartBounds)
        node.StartBounds = box;
    else
        node.Bounds = box;
}

void AnimatedColliderMesh::Refit(std::span<const Vector3> positions)
{
    if (positions.size() != m_CurrentPositions.size() || m_Nodes.empty())
        return;
    m_StartPositions = m_CurrentPositions;
    m_CurrentPositions.assign(positions.begin(), positions.end());
    RefitNode(0u, m_StartPositions, true);
    RefitNode(0u, m_CurrentPositions, false);
}

void AnimatedColliderMesh::UpdateSubstepPoses(std::span<const Vector3> startPositions,
                                              std::span<const Vector3> endPositions)
{
    if (startPositions.size() != m_CurrentPositions.size() ||
        endPositions.size() != m_CurrentPositions.size() ||
        m_Nodes.empty())
    {
        return;
    }
    m_StartPositions.assign(startPositions.begin(), startPositions.end());
    m_CurrentPositions.assign(endPositions.begin(), endPositions.end());
    RefitNode(0u, m_StartPositions, true);
    RefitNode(0u, m_CurrentPositions, false);
}

const CollisionAabb& AnimatedColliderMesh::GetRootBounds() const
{
    return m_Nodes.empty() ? m_EmptyBounds : m_Nodes[0].Bounds;
}

const CollisionAabb& AnimatedColliderMesh::GetStartRootBounds() const
{
    return m_Nodes.empty() ? m_EmptyBounds : m_Nodes[0].StartBounds;
}

Vector3 AnimatedColliderMesh::EvaluateAttachment(const TriangleSurfaceAttachment& attachment,
                                                 bool useStartPose) const
{
    const auto& positions = useStartPose ? m_StartPositions : m_CurrentPositions;
    const uint32 triCount = static_cast<uint32>(m_Indices.size() / 3u);
    if (!attachment.IsValid() || attachment.TriangleIndex >= triCount)
        return Vector3{};

    const uint32 t = attachment.TriangleIndex * 3u;
    const Vector3& a = positions[m_Indices[t + 0u]];
    const Vector3& b = positions[m_Indices[t + 1u]];
    const Vector3& c = positions[m_Indices[t + 2u]];
    const Vector3 basePoint = a * attachment.BaryU + b * attachment.BaryV + c * attachment.BaryW;
    const Vector3 normal = ComputeTriangleNormal(a, b, c);
    return basePoint + normal * attachment.NormalOffset;
}

void AnimatedColliderMesh::QueryNearestNode(uint32 nodeIndex,
                                            const Vector3& point,
                                            std::span<const Vector3> positions,
                                            bool useStartPose,
                                            float32& inOutBestDistSq,
                                            NearestTriangleQueryResult& inOutBest) const
{
    const BvhNode& node = m_Nodes[nodeIndex];
    const CollisionAabb& box = useStartPose ? node.StartBounds : node.Bounds;
    if (box.DistanceSquared(point) > inOutBestDistSq)
        return;

    if (node.IsLeaf())
    {
        for (uint32 i = 0; i < node.TriangleCount; ++i)
        {
            const uint32 tri = m_TriangleOrder[node.FirstTriangle + i];
            const Vector3& a = positions[m_Indices[tri * 3u + 0u]];
            const Vector3& b = positions[m_Indices[tri * 3u + 1u]];
            const Vector3& c = positions[m_Indices[tri * 3u + 2u]];

            float32 u = 0.0f;
            float32 v = 0.0f;
            float32 w = 0.0f;
            Vector3 closest{};
            ClosestPointOnTriangle(point, a, b, c, u, v, w, closest);
            const float32 distSq = (point - closest).LengthSquared();
            if (distSq < inOutBestDistSq)
            {
                inOutBestDistSq = distSq;
                inOutBest.Found = true;
                inOutBest.TriangleIndex = tri;
                inOutBest.BaryU = u;
                inOutBest.BaryV = v;
                inOutBest.BaryW = w;
                inOutBest.ClosestPoint = closest;
                inOutBest.FaceNormal = ComputeTriangleNormal(a, b, c);
                inOutBest.Distance = std::sqrt(std::max(distSq, 0.0f));
            }
        }
        return;
    }

    const CollisionAabb& leftBox = useStartPose ? m_Nodes[node.LeftChild].StartBounds : m_Nodes[node.LeftChild].Bounds;
    const CollisionAabb& rightBox = useStartPose ? m_Nodes[node.RightChild].StartBounds : m_Nodes[node.RightChild].Bounds;
    const float32 leftDistSq = leftBox.DistanceSquared(point);
    const float32 rightDistSq = rightBox.DistanceSquared(point);

    if (leftDistSq <= rightDistSq)
    {
        if (leftDistSq <= inOutBestDistSq)
            QueryNearestNode(node.LeftChild, point, positions, useStartPose, inOutBestDistSq, inOutBest);
        if (rightDistSq <= inOutBestDistSq)
            QueryNearestNode(node.RightChild, point, positions, useStartPose, inOutBestDistSq, inOutBest);
    }
    else
    {
        if (rightDistSq <= inOutBestDistSq)
            QueryNearestNode(node.RightChild, point, positions, useStartPose, inOutBestDistSq, inOutBest);
        if (leftDistSq <= inOutBestDistSq)
            QueryNearestNode(node.LeftChild, point, positions, useStartPose, inOutBestDistSq, inOutBest);
    }
}

NearestTriangleQueryResult AnimatedColliderMesh::FindNearestSurface(const Vector3& point,
                                                                      float32 maxDistance,
                                                                      bool useStartPose) const
{
    NearestTriangleQueryResult result{};
    if (m_Nodes.empty() || !(maxDistance >= 0.0f))
        return result;

    float32 bestDistSq = (maxDistance == std::numeric_limits<float32>::max())
                             ? std::numeric_limits<float32>::max()
                             : (maxDistance * maxDistance);
    const auto& positions = useStartPose ? m_StartPositions : m_CurrentPositions;
    QueryNearestNode(0u, point, positions, useStartPose, bestDistSq, result);
    return result;
}

AnimatedMeshCollisionResult AnimatedColliderMesh::ResolveSubstepParticle(
    const Vector3& previousParticlePos,
    const Vector3& candidateParticlePos,
    const TriangleSurfaceAttachment& previousAttachment,
    float32 skinThickness) const
{
    AnimatedMeshCollisionResult result{};
    result.ResolvedPosition = candidateParticlePos;
    result.Attachment = previousAttachment;
    if (m_Nodes.empty())
        return result;

    const float32 skin = std::max(skinThickness, 0.0f);

    // Carry the particle along its previous triangle attachment across the substep.
    Vector3 carriedStart = previousParticlePos;
    Vector3 carriedCandidate = candidateParticlePos;
    if (previousAttachment.IsValid() && previousAttachment.TriangleIndex < GetTriangleCount())
    {
        const Vector3 anchorStart = EvaluateAttachment(previousAttachment, true);
        const Vector3 anchorEnd = EvaluateAttachment(previousAttachment, false);
        const Vector3 carryDelta = anchorEnd - anchorStart;
        carriedStart = anchorStart;
        carriedCandidate = candidateParticlePos + carryDelta;
    }

    const NearestTriangleQueryResult nearestStart = FindNearestSurface(carriedStart,
                                                                       std::numeric_limits<float32>::max(),
                                                                       true);
    const NearestTriangleQueryResult nearestEnd = FindNearestSurface(carriedCandidate);
    if (!nearestEnd.Found)
        return result;

    // Determine outward side from the start pose so fast-moving colliders keep the particle outside.
    float32 outwardSign = 1.0f;
    if (previousAttachment.IsValid())
    {
        outwardSign = (previousAttachment.NormalOffset >= 0.0f) ? 1.0f : -1.0f;
    }
    else if (nearestStart.Found)
    {
        const float32 startSigned = Vector3::Dot(carriedStart - nearestStart.ClosestPoint, nearestStart.FaceNormal);
        outwardSign = (startSigned >= 0.0f) ? 1.0f : -1.0f;
    }

    const Vector3 outwardNormal = nearestEnd.FaceNormal * outwardSign;
    const float32 endSigned = Vector3::Dot(carriedCandidate - nearestEnd.ClosestPoint, outwardNormal);

    result.Attachment.TriangleIndex = nearestEnd.TriangleIndex;
    result.Attachment.BaryU = nearestEnd.BaryU;
    result.Attachment.BaryV = nearestEnd.BaryV;
    result.Attachment.BaryW = nearestEnd.BaryW;
    result.Attachment.LastNormal = outwardNormal;

    if (endSigned < skin)
    {
        result.Collided = true;
        result.ContactNormal = outwardNormal;
        result.ResolvedPosition = nearestEnd.ClosestPoint + outwardNormal * skin;
        result.Attachment.NormalOffset = skin * outwardSign;
    }
    else
    {
        result.ContactNormal = outwardNormal;
        result.ResolvedPosition = carriedCandidate;
        result.Attachment.NormalOffset = endSigned * outwardSign;
    }

    return result;
}

} // namespace GameEngine::Physics
