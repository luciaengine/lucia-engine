// Acoustic scene, volumetric occlusion, and optional Steam Audio loader adapted from Falcon
// (MIT, Copyright (c) 2026 Tebarem, https://github.com/Tebarem/falcon).

#include "Audio/AcousticScene.h"

#include "Audio/AcousticPropagation.h"
#include "Mathematics/Interpolation.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <numbers>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace GameEngine::Audio
{
namespace
{

constexpr uint32 kBvhLeafTarget = 4u;
constexpr uint32 kBvhBins = 12u;
constexpr uint32 kMaxBvhDepth = 48u;
constexpr float32 kBvhAabbPad = 1.0e-4f;
constexpr float32 kMinCentroidExtent = 1.0e-6f;

struct Aabb
{
    Mathematics::Vector3 Min{std::numeric_limits<float32>::infinity(),
                             std::numeric_limits<float32>::infinity(),
                             std::numeric_limits<float32>::infinity()};
    Mathematics::Vector3 Max{-std::numeric_limits<float32>::infinity(),
                             -std::numeric_limits<float32>::infinity(),
                             -std::numeric_limits<float32>::infinity()};

    void Expand(const Mathematics::Vector3& p)
    {
        Min.x = std::min(Min.x, p.x);
        Min.y = std::min(Min.y, p.y);
        Min.z = std::min(Min.z, p.z);
        Max.x = std::max(Max.x, p.x);
        Max.y = std::max(Max.y, p.y);
        Max.z = std::max(Max.z, p.z);
    }

    void Expand(const Mathematics::Vector3& bmin, const Mathematics::Vector3& bmax)
    {
        Expand(bmin);
        Expand(bmax);
    }

    float32 SurfaceArea() const
    {
        const float32 dx = Max.x - Min.x;
        const float32 dy = Max.y - Min.y;
        const float32 dz = Max.z - Min.z;
        if (dx < 0.0f || dy < 0.0f || dz < 0.0f)
            return 0.0f;
        return 2.0f * (dx * dy + dy * dz + dz * dx);
    }
};

struct SahBin
{
    Aabb Bounds{};
    uint32 Count = 0u;
};

bool RayIntersectsAabb(const Mathematics::Vector3& origin,
                       const Mathematics::Vector3& dir,
                       const Mathematics::Vector3& bmin,
                       const Mathematics::Vector3& bmax,
                       float32 maxT,
                       float32& outTMin)
{
    float32 tMin = 0.0f;
    float32 tMax = maxT;
    for (size_t axis = 0u; axis < 3u; ++axis)
    {
        const float32 d = dir[axis];
        const float32 o = origin[axis];
        if (std::fabs(d) < 1.0e-8f)
        {
            if (o < bmin[axis] || o > bmax[axis])
                return false;
            continue;
        }
        const float32 invD = 1.0f / d;
        float32 t0 = (bmin[axis] - o) * invD;
        float32 t1 = (bmax[axis] - o) * invD;
        if (t0 > t1)
            std::swap(t0, t1);
        tMin = std::max(tMin, t0);
        tMax = std::min(tMax, t1);
        if (tMax < tMin)
            return false;
    }
    outTMin = tMin;
    return true;
}

bool RayTriangleAnyHit(const Mathematics::Vector3& origin, const Mathematics::Vector3& dir,
                       float32 maxT, const Mathematics::Vector3& v0,
                       const Mathematics::Vector3& v1, const Mathematics::Vector3& v2,
                       float32& outT)
{
    const Mathematics::Vector3 e1 = v1 - v0;
    const Mathematics::Vector3 e2 = v2 - v0;
    const Mathematics::Vector3 pvec = Mathematics::Vector3::Cross(dir, e2);
    const float32 det = Mathematics::Vector3::Dot(e1, pvec);
    if (std::fabs(det) < 1.0e-8f)
        return false;

    const float32 invDet = 1.0f / det;
    const Mathematics::Vector3 tvec = origin - v0;
    const float32 u = Mathematics::Vector3::Dot(tvec, pvec) * invDet;
    if (u < 0.0f || u > 1.0f)
        return false;

    const Mathematics::Vector3 qvec = Mathematics::Vector3::Cross(tvec, e1);
    const float32 v = Mathematics::Vector3::Dot(dir, qvec) * invDet;
    if (v < 0.0f || u + v > 1.0f)
        return false;

    const float32 t = Mathematics::Vector3::Dot(e2, qvec) * invDet;
    if (t <= 1.0e-4f || t >= maxT - 1.0e-4f)
        return false;

    outT = t;
    return true;
}

void BuildOrthonormalBasis(const Mathematics::Vector3& forward, Mathematics::Vector3& outRight,
                           Mathematics::Vector3& outUp)
{
    const Mathematics::Vector3 ref =
        std::fabs(forward.y) < 0.9f ? Mathematics::Vector3(0.0f, 1.0f, 0.0f)
                                    : Mathematics::Vector3(1.0f, 0.0f, 0.0f);
    outRight = Mathematics::Vector3::Cross(ref, forward)
                   .NormalizeOr(Mathematics::Vector3(1.0f, 0.0f, 0.0f));
    outUp = Mathematics::Vector3::Cross(forward, outRight)
                .NormalizeOr(Mathematics::Vector3(0.0f, 1.0f, 0.0f));
}

} // namespace

AcousticScene::~AcousticScene()
{
    UnloadSteamAudio();
}

const char* AcousticScene::DefaultSteamAudioLibraryName()
{
#ifdef _WIN32
    return "phonon.dll";
#elif defined(__APPLE__)
    return "libphonon.dylib";
#else
    return "libphonon.so";
#endif
}

void AcousticScene::ClearGeometry()
{
    m_Materials.clear();
    m_Triangles.clear();
    m_Fingerprint = 0;
    InvalidateBvh();
}

uint32 AcousticScene::AddMesh(std::span<const Mathematics::Vector3> vertices,
                              std::span<const uint32> indices,
                              const AcousticMaterial& material)
{
    const uint32 matIdx = static_cast<uint32>(m_Materials.size());
    m_Materials.push_back(material);

    for (size_t i = 0; i + 2u < indices.size(); i += 3u)
    {
        const uint32 i0 = indices[i + 0u];
        const uint32 i1 = indices[i + 1u];
        const uint32 i2 = indices[i + 2u];
        if (i0 >= vertices.size() || i1 >= vertices.size() || i2 >= vertices.size())
            continue;
        m_Triangles.push_back(Triangle{vertices[i0], vertices[i1], vertices[i2], matIdx});
    }
    RecomputeFingerprint();
    InvalidateBvh();
    return matIdx;
}

size_t AcousticScene::BvhNodeCount() const
{
    std::lock_guard<std::mutex> lock(m_BvhMutex);
    return m_BvhNodes.size();
}

void AcousticScene::InvalidateBvh()
{
    std::lock_guard<std::mutex> lock(m_BvhMutex);
    m_BvhNodes.clear();
    m_BvhTriIndices.clear();
    m_BvhDirty.store(true, std::memory_order_release);
}

void AcousticScene::EnsureBvhBuilt() const
{
    if (!m_BvhDirty.load(std::memory_order_acquire))
        return;
    std::lock_guard<std::mutex> lock(m_BvhMutex);
    if (!m_BvhDirty.load(std::memory_order_relaxed))
        return;
    RebuildBvhLocked();
    m_BvhDirty.store(false, std::memory_order_release);
}

void AcousticScene::RebuildBvhLocked() const
{
    m_BvhNodes.clear();
    m_BvhTriIndices.clear();
    if (m_Triangles.empty())
        return;

    const size_t triCount = m_Triangles.size();
    m_BvhTriIndices.resize(triCount);
    std::vector<TriangleBuildInfo> buildInfo(triCount);
    for (size_t i = 0u; i < triCount; ++i)
    {
        const Triangle& tri = m_Triangles[i];
        Aabb box{};
        box.Expand(tri.V0);
        box.Expand(tri.V1);
        box.Expand(tri.V2);
        box.Min.x -= kBvhAabbPad;
        box.Min.y -= kBvhAabbPad;
        box.Min.z -= kBvhAabbPad;
        box.Max.x += kBvhAabbPad;
        box.Max.y += kBvhAabbPad;
        box.Max.z += kBvhAabbPad;

        buildInfo[i].BoundsMin = box.Min;
        buildInfo[i].BoundsMax = box.Max;
        buildInfo[i].Centroid = (tri.V0 + tri.V1 + tri.V2) * (1.0f / 3.0f);
        m_BvhTriIndices[i] = static_cast<uint32>(i);
    }

    m_BvhNodes.reserve(std::max<size_t>(1u, triCount * 2u));
    m_BvhNodes.emplace_back();
    BuildBvhNodeLocked(0u, 0u, static_cast<uint32>(triCount), 0u, buildInfo);
}

void AcousticScene::BuildBvhNodeLocked(uint32 nodeIdx, uint32 begin, uint32 end, uint32 depth,
                                       std::span<const TriangleBuildInfo> buildInfo) const
{
    Aabb nodeBounds{};
    Aabb centroidBounds{};
    for (uint32 i = begin; i < end; ++i)
    {
        const TriangleBuildInfo& info = buildInfo[m_BvhTriIndices[i]];
        nodeBounds.Expand(info.BoundsMin, info.BoundsMax);
        centroidBounds.Expand(info.Centroid);
    }

    m_BvhNodes[nodeIdx].BoundsMin = nodeBounds.Min;
    m_BvhNodes[nodeIdx].BoundsMax = nodeBounds.Max;

    const uint32 count = end - begin;
    if (count <= kBvhLeafTarget || depth >= kMaxBvhDepth)
    {
        m_BvhNodes[nodeIdx].LeftOrFirst = begin;
        m_BvhNodes[nodeIdx].TriCount = count;
        return;
    }

    // Evaluate binned SAH splits along every axis with non-degenerate centroid extent.
    const float32 parentArea = nodeBounds.SurfaceArea();
    float32 bestCost = std::numeric_limits<float32>::infinity();
    int32 bestAxis = -1;
    uint32 bestSplitBin = 0u;
    float32 bestAxisMin = 0.0f;
    float32 bestAxisScale = 0.0f;

    std::array<SahBin, kBvhBins> bins{};
    std::array<float32, kBvhBins - 1u> leftAreas{};
    std::array<uint32, kBvhBins - 1u> leftCounts{};
    std::array<float32, kBvhBins - 1u> rightAreas{};
    std::array<uint32, kBvhBins - 1u> rightCounts{};

    for (size_t axis = 0u; axis < 3u; ++axis)
    {
        const float32 cMin = centroidBounds.Min[axis];
        const float32 cExtent = centroidBounds.Max[axis] - cMin;
        if (cExtent <= kMinCentroidExtent)
            continue;

        bins.fill(SahBin{});
        const float32 scale = static_cast<float32>(kBvhBins) / cExtent;
        for (uint32 i = begin; i < end; ++i)
        {
            const TriangleBuildInfo& info = buildInfo[m_BvhTriIndices[i]];
            const float32 rel = (info.Centroid[axis] - cMin) * scale;
            const uint32 b = std::min<uint32>(kBvhBins - 1u, static_cast<uint32>(std::max(0.0f, rel)));
            bins[b].Bounds.Expand(info.BoundsMin, info.BoundsMax);
            ++bins[b].Count;
        }

        Aabb leftBox{};
        uint32 leftCount = 0u;
        for (size_t i = 0u; i + 1u < kBvhBins; ++i)
        {
            leftCount += bins[i].Count;
            if (bins[i].Count > 0u)
                leftBox.Expand(bins[i].Bounds.Min, bins[i].Bounds.Max);
            leftCounts[i] = leftCount;
            leftAreas[i] = leftCount > 0u ? leftBox.SurfaceArea() : 0.0f;
        }

        Aabb rightBox{};
        uint32 rightCount = 0u;
        for (size_t i = kBvhBins - 1u; i > 0u; --i)
        {
            rightCount += bins[i].Count;
            if (bins[i].Count > 0u)
                rightBox.Expand(bins[i].Bounds.Min, bins[i].Bounds.Max);
            rightCounts[i - 1u] = rightCount;
            rightAreas[i - 1u] = rightCount > 0u ? rightBox.SurfaceArea() : 0.0f;
        }

        for (size_t i = 0u; i + 1u < kBvhBins; ++i)
        {
            if (leftCounts[i] == 0u || rightCounts[i] == 0u)
                continue;
            const float32 cost =
                static_cast<float32>(leftCounts[i]) * leftAreas[i] +
                static_cast<float32>(rightCounts[i]) * rightAreas[i];
            if (cost < bestCost)
            {
                bestCost = cost;
                bestAxis = static_cast<int32>(axis);
                bestSplitBin = static_cast<uint32>(i + 1u);
                bestAxisMin = cMin;
                bestAxisScale = scale;
            }
        }
    }

    uint32 split = begin;
    const float32 leafCost = parentArea * static_cast<float32>(count);
    if (bestAxis >= 0 && bestCost < leafCost)
    {
        const size_t axis = static_cast<size_t>(bestAxis);
        auto it = std::partition(
            m_BvhTriIndices.begin() + static_cast<std::ptrdiff_t>(begin),
            m_BvhTriIndices.begin() + static_cast<std::ptrdiff_t>(end),
            [&](uint32 triIdx) {
                const float32 rel = (buildInfo[triIdx].Centroid[axis] - bestAxisMin) * bestAxisScale;
                const uint32 b = std::min<uint32>(kBvhBins - 1u, static_cast<uint32>(std::max(0.0f, rel)));
                return b < bestSplitBin;
            });
        split = static_cast<uint32>(it - m_BvhTriIndices.begin());
    }

    if (split == begin || split == end)
    {
        // Median fallback on longest centroid axis keeps tree balanced on skewed or tied inputs.
        size_t fallbackAxis = 0u;
        float32 bestExtent = centroidBounds.Max.x - centroidBounds.Min.x;
        const float32 extY = centroidBounds.Max.y - centroidBounds.Min.y;
        const float32 extZ = centroidBounds.Max.z - centroidBounds.Min.z;
        if (extY > bestExtent)
        {
            bestExtent = extY;
            fallbackAxis = 1u;
        }
        if (extZ > bestExtent)
            fallbackAxis = 2u;

        split = begin + count / 2u;
        std::nth_element(
            m_BvhTriIndices.begin() + static_cast<std::ptrdiff_t>(begin),
            m_BvhTriIndices.begin() + static_cast<std::ptrdiff_t>(split),
            m_BvhTriIndices.begin() + static_cast<std::ptrdiff_t>(end),
            [&](uint32 a, uint32 b) {
                return buildInfo[a].Centroid[fallbackAxis] < buildInfo[b].Centroid[fallbackAxis];
            });
    }

    const uint32 leftIdx = static_cast<uint32>(m_BvhNodes.size());
    m_BvhNodes.emplace_back();
    m_BvhNodes.emplace_back();
    m_BvhNodes[nodeIdx].LeftOrFirst = leftIdx;
    m_BvhNodes[nodeIdx].TriCount = 0u;

    BuildBvhNodeLocked(leftIdx, begin, split, depth + 1u, buildInfo);
    BuildBvhNodeLocked(leftIdx + 1u, split, end, depth + 1u, buildInfo);
}

bool AcousticScene::TraceClosestHit(const Mathematics::Vector3& origin,
                                    const Mathematics::Vector3& dir,
                                    float32 maxT,
                                    float32& outT,
                                    uint32& outTriIndex) const
{
    if (m_Triangles.empty() || maxT <= 0.0f)
        return false;

    EnsureBvhBuilt();
    if (m_BvhNodes.empty())
        return false;

    float32 bestT = maxT;
    uint32 bestTri = 0u;
    bool hitAny = false;

    std::array<uint32, 64> stack{};
    size_t stackTop = 0u;
    stack[stackTop++] = 0u;

    while (stackTop > 0u)
    {
        const uint32 nodeIdx = stack[--stackTop];
        const BvhNode& node = m_BvhNodes[nodeIdx];

        float32 nodeTMin = 0.0f;
        if (!RayIntersectsAabb(origin, dir, node.BoundsMin, node.BoundsMax, bestT, nodeTMin))
            continue;

        if (node.TriCount > 0u)
        {
            const uint32 end = node.LeftOrFirst + node.TriCount;
            for (uint32 i = node.LeftOrFirst; i < end; ++i)
            {
                const uint32 triIdx = m_BvhTriIndices[i];
                const Triangle& tri = m_Triangles[triIdx];
                float32 t = 0.0f;
                if (RayTriangleAnyHit(origin, dir, bestT, tri.V0, tri.V1, tri.V2, t))
                {
                    bestT = t;
                    bestTri = triIdx;
                    hitAny = true;
                }
            }
            continue;
        }

        const uint32 leftIdx = node.LeftOrFirst;
        const uint32 rightIdx = leftIdx + 1u;
        float32 tLeft = 0.0f;
        float32 tRight = 0.0f;
        const bool hitLeft =
            RayIntersectsAabb(origin, dir, m_BvhNodes[leftIdx].BoundsMin,
                              m_BvhNodes[leftIdx].BoundsMax, bestT, tLeft);
        const bool hitRight =
            RayIntersectsAabb(origin, dir, m_BvhNodes[rightIdx].BoundsMin,
                              m_BvhNodes[rightIdx].BoundsMax, bestT, tRight);

        if (hitLeft && hitRight)
        {
            // Push far child first so near child pops first and tightens bestT faster.
            const uint32 nearIdx = (tLeft <= tRight) ? leftIdx : rightIdx;
            const uint32 farIdx = (tLeft <= tRight) ? rightIdx : leftIdx;
            if (stackTop + 2u <= stack.size())
            {
                stack[stackTop++] = farIdx;
                stack[stackTop++] = nearIdx;
            }
        }
        else if (hitLeft && stackTop < stack.size())
        {
            stack[stackTop++] = leftIdx;
        }
        else if (hitRight && stackTop < stack.size())
        {
            stack[stackTop++] = rightIdx;
        }
    }

    if (hitAny)
    {
        outT = bestT;
        outTriIndex = bestTri;
    }
    return hitAny;
}

void AcousticScene::RecomputeFingerprint()
{
    uint64 h = Hashing::kFnv1a64OffsetBasis;
    h = Hashing::Fnv1a64Value(h, static_cast<uint64>(m_Triangles.size()));
    h = Hashing::Fnv1a64Value(h, static_cast<uint64>(m_Materials.size()));
    for (const AcousticMaterial& m : m_Materials)
        h = Hashing::Fnv1a64Value(h, m);
    for (const Triangle& t : m_Triangles)
    {
        h = Hashing::Fnv1a64Value(h, t.V0.x);
        h = Hashing::Fnv1a64Value(h, t.V0.y);
        h = Hashing::Fnv1a64Value(h, t.V0.z);
        h = Hashing::Fnv1a64Value(h, t.V1.x);
        h = Hashing::Fnv1a64Value(h, t.V1.y);
        h = Hashing::Fnv1a64Value(h, t.V1.z);
        h = Hashing::Fnv1a64Value(h, t.V2.x);
        h = Hashing::Fnv1a64Value(h, t.V2.y);
        h = Hashing::Fnv1a64Value(h, t.V2.z);
        h = Hashing::Fnv1a64Value(h, t.MaterialIndex);
    }
    m_Fingerprint = h;
}

DirectAcousticPath AcousticScene::EvaluateDirectPath(const Mathematics::Vector3& source,
                                                       const Mathematics::Vector3& listener,
                                                       float32 sourceRadius,
                                                       uint32 rayCount) const
{
    DirectAcousticPath path;
    const Mathematics::Vector3 delta = source - listener;
    const float32 distSq = Mathematics::Vector3::Dot(delta, delta);
    if (distSq <= 1.0e-8f)
        return path;

    path.Distance = std::sqrt(distSq);
    // Physically motivated 3-band air absorption (low, mid, high).
    path.AirAbsorption.x = std::exp(-0.0002f * path.Distance);
    path.AirAbsorption.y = std::exp(-0.0012f * path.Distance);
    path.AirAbsorption.z = std::exp(-0.0055f * path.Distance);

    if (m_Triangles.empty() || rayCount == 0u)
        return path;

    const Mathematics::Vector3 mainDir = delta * (1.0f / path.Distance);
    Mathematics::Vector3 right{};
    Mathematics::Vector3 up{};
    BuildOrthonormalBasis(mainDir, right, up);

    const uint32 samples = std::clamp(rayCount, 1u, 64u);
    uint32 unoccluded = 0u;
    Mathematics::Vector3 transSum{};
    constexpr float32 kGoldenAngle = 2.39996323f;

    for (uint32 i = 0; i < samples; ++i)
    {
        Mathematics::Vector3 target = source;
        if (i > 0u && sourceRadius > 0.0f)
        {
            const float32 r =
                sourceRadius * std::sqrt((static_cast<float32>(i) + 0.5f) / static_cast<float32>(samples));
            const float32 theta = static_cast<float32>(i) * kGoldenAngle;
            target = source + right * (r * std::cos(theta)) + up * (r * std::sin(theta));
        }

        const Mathematics::Vector3 rayDelta = target - listener;
        const float32 rayDist = rayDelta.Length();
        if (rayDist <= 1.0e-6f)
        {
            ++unoccluded;
            transSum.x += 1.0f;
            transSum.y += 1.0f;
            transSum.z += 1.0f;
            continue;
        }
        const Mathematics::Vector3 rayDir = rayDelta * (1.0f / rayDist);

        float32 bestT = rayDist;
        uint32 hitTri = 0u;
        if (!TraceClosestHit(listener, rayDir, bestT, bestT, hitTri))
        {
            ++unoccluded;
            transSum.x += 1.0f;
            transSum.y += 1.0f;
            transSum.z += 1.0f;
        }
        else
        {
            const uint32 hitMat = m_Triangles[hitTri].MaterialIndex;
            const AcousticMaterial& mat = m_Materials[hitMat];
            transSum.x += Math::Clamp01(mat.TransmissionLow);
            transSum.y += Math::Clamp01(mat.TransmissionMid);
            transSum.z += Math::Clamp01(mat.TransmissionHigh);
        }
    }

    const float32 invSamples = 1.0f / static_cast<float32>(samples);
    path.Occlusion = static_cast<float32>(unoccluded) * invSamples;
    path.Transmission = transSum * invSamples;
    return path;
}

RoomReverbEstimate AcousticScene::EvaluateRoomReverb(const Mathematics::Vector3& listenerPosition,
                                                       uint32 rayCount,
                                                       float32 maxRayDistance) const
{
    RoomReverbEstimate est{};
    if (m_Triangles.empty() || rayCount == 0u || maxRayDistance <= 0.0f)
        return est;

    const uint32 samples = std::clamp(rayCount, 4u, 64u);
    constexpr float32 kGoldenAngle = 2.39996323f;

    uint32 hitCount = 0u;
    float32 distanceSum = 0.0f;
    float32 absorptionSum = 0.0f;

    for (uint32 i = 0; i < samples; ++i)
    {
        const float32 y = 1.0f - (2.0f * (static_cast<float32>(i) + 0.5f) / static_cast<float32>(samples));
        const float32 radiusAtY = std::sqrt(std::max(0.0f, 1.0f - y * y));
        const float32 theta = kGoldenAngle * static_cast<float32>(i);
        const Mathematics::Vector3 dir{
            std::cos(theta) * radiusAtY,
            y,
            std::sin(theta) * radiusAtY,
        };

        float32 bestT = maxRayDistance;
        uint32 hitTri = 0u;
        if (TraceClosestHit(listenerPosition, dir, bestT, bestT, hitTri))
        {
            ++hitCount;
            distanceSum += bestT;
            const uint32 hitMat = m_Triangles[hitTri].MaterialIndex;
            const AcousticMaterial& mat = m_Materials[hitMat];
            absorptionSum += Math::Clamp01(mat.Absorption);
        }
    }

    if (hitCount == 0u)
        return est;

    est.EnclosureRatio = static_cast<float32>(hitCount) / static_cast<float32>(samples);
    est.MeanFreePathMeters = distanceSum / static_cast<float32>(hitCount);
    const float32 meanAbsorption = absorptionSum / static_cast<float32>(hitCount);

    const float32 sizeNorm = Math::Clamp01(est.MeanFreePathMeters / std::max(4.0f, maxRayDistance * 0.75f));
    est.RoomSize = 0.15f + 0.80f * sizeNorm;
    est.Damping = std::clamp(0.15f + meanAbsorption * 0.75f, 0.10f, 0.90f);
    est.WetMix = Math::Clamp01(est.EnclosureRatio * (0.18f + 0.37f * (1.0f - meanAbsorption * 0.5f)));
    return est;
}

AcousticRayHit AcousticScene::Raycast(const Mathematics::Vector3& origin,
                                      const Mathematics::Vector3& direction,
                                      float32 maxDistance) const
{
    AcousticRayHit hit{};
    if (m_Triangles.empty() || maxDistance <= 0.0f)
        return hit;

    const float32 dirLen = direction.Length();
    if (dirLen <= 1.0e-6f)
        return hit;
    const Mathematics::Vector3 unitDir = direction * (1.0f / dirLen);

    float32 bestT = maxDistance;
    uint32 hitTri = 0u;
    if (!TraceClosestHit(origin, unitDir, maxDistance, bestT, hitTri))
        return hit;

    const Triangle& tri = m_Triangles[hitTri];
    Mathematics::Vector3 normal =
        Mathematics::Vector3::Cross(tri.V1 - tri.V0, tri.V2 - tri.V0)
            .NormalizeOr(unitDir * -1.0f);
    if (Mathematics::Vector3::Dot(normal, unitDir) > 0.0f)
        normal = normal * -1.0f;

    hit.Hit = true;
    hit.Distance = bestT;
    hit.Position = origin + unitDir * bestT;
    hit.Normal = normal;
    hit.Material = m_Materials[tri.MaterialIndex];
    return hit;
}

bool AcousticScene::FindDiffractionEdge(const Mathematics::Vector3& listener,
                                        const Mathematics::Vector3& source,
                                        Mathematics::Vector3& outEdgePoint) const
{
    const Mathematics::Vector3 delta = source - listener;
    const float32 directDist = delta.Length();
    if (m_Triangles.empty() || directDist <= 1.0e-4f)
        return false;

    const Mathematics::Vector3 dir = delta * (1.0f / directDist);
    float32 hitT = 0.0f;
    uint32 hitTri = 0u;
    if (!TraceClosestHit(listener, dir, directDist, hitT, hitTri))
        return false;

    const Mathematics::Vector3 hitPos = listener + dir * hitT;
    Mathematics::Vector3 right{};
    Mathematics::Vector3 up{};
    BuildOrthonormalBasis(dir, right, up);

    auto isDetourClear = [this, &listener, &source, &dir](const Mathematics::Vector3& candidate) -> bool {
        const Mathematics::Vector3 legA = candidate - listener;
        const float32 distA = legA.Length();
        if (distA > 1.0e-4f)
        {
            float32 t = 0.0f;
            uint32 tri = 0u;
            if (TraceClosestHit(listener, legA * (1.0f / distA), distA, t, tri))
                return false;
        }
        const Mathematics::Vector3 legB = source - candidate;
        const float32 distB = legB.Length();
        if (distB > 1.0e-4f)
        {
            float32 t = 0.0f;
            uint32 tri = 0u;
            if (TraceClosestHit(candidate, legB * (1.0f / distB), distB, t, tri))
                return false;
        }
        // Probe directly across the candidate along `dir` so a point lying exactly on a
        // zero-thickness wall plane is not misclassified as clear due to endpoint epsilon.
        const Mathematics::Vector3 probeStart = candidate - dir * 0.05f;
        float32 probeT = 0.0f;
        uint32 probeTri = 0u;
        if (TraceClosestHit(probeStart, dir, 0.10f, probeT, probeTri))
            return false;
        return true;
    };

    static constexpr std::array<float32, 7> kSearchRadii{0.5f, 1.0f, 2.0f, 4.0f, 6.0f, 8.0f, 12.0f};
    constexpr uint32 kRadialDirs = 8u;
    bool found = false;
    float32 bestDetour = std::numeric_limits<float32>::infinity();
    Mathematics::Vector3 bestPoint{};

    for (uint32 d = 0u; d < kRadialDirs; ++d)
    {
        const float32 angle =
            (2.0f * std::numbers::pi_v<float32> * static_cast<float32>(d)) /
            static_cast<float32>(kRadialDirs);
        const Mathematics::Vector3 radial = right * std::cos(angle) + up * std::sin(angle);

        float32 prevRadius = 0.0f;
        for (float32 radius : kSearchRadii)
        {
            const Mathematics::Vector3 candidate = hitPos + radial * radius;
            if (!isDetourClear(candidate))
            {
                prevRadius = radius;
                continue;
            }

            // Binary-refine along the radial ray to hug the silhouette edge closely.
            float32 lo = prevRadius;
            float32 hi = radius;
            for (int iter = 0; iter < 5; ++iter)
            {
                const float32 mid = 0.5f * (lo + hi);
                if (isDetourClear(hitPos + radial * mid))
                    hi = mid;
                else
                    lo = mid;
            }

            const Mathematics::Vector3 refined = hitPos + radial * hi;
            const float32 detour = (refined - listener).Length() + (source - refined).Length();
            if (detour < bestDetour)
            {
                bestDetour = detour;
                bestPoint = refined;
                found = true;
            }
            break;
        }
    }

    if (found)
        outEdgePoint = bestPoint;
    return found;
}

DiffractionResult AcousticScene::EvaluateEdgeDiffraction(const Mathematics::Vector3& listener,
                                                         const Mathematics::Vector3& source,
                                                         const Mathematics::Vector3& edgePoint) const
{
    const AcousticRaycastCallback cb = [this](const Mathematics::Vector3& origin,
                                              const Mathematics::Vector3& direction,
                                              float32 maxDistance) -> AcousticRayHit {
        return Raycast(origin, direction, maxDistance);
    };
    return AcousticPropagation::EvaluateEdgeDiffraction(listener, source, edgePoint, cb);
}

DiffractionResult AcousticScene::EvaluateAutoEdgeDiffraction(
    const Mathematics::Vector3& listener,
    const Mathematics::Vector3& source) const
{
    const Mathematics::Vector3 delta = source - listener;
    const float32 directDist = delta.Length();
    if (m_Triangles.empty() || directDist <= 1.0e-4f)
        return AcousticPropagation::ComputeEdgeDiffraction(listener, source, source, false);

    float32 hitT = 0.0f;
    uint32 hitTri = 0u;
    if (!TraceClosestHit(listener, delta * (1.0f / directDist), directDist, hitT, hitTri))
        return AcousticPropagation::ComputeEdgeDiffraction(listener, source, source, false);

    Mathematics::Vector3 edgePoint{};
    if (FindDiffractionEdge(listener, source, edgePoint))
        return AcousticPropagation::ComputeEdgeDiffraction(listener, source, edgePoint, true);

    DiffractionResult enclosed{};
    enclosed.IsBlocked = true;
    enclosed.DirectDistanceMeters = directDist;
    enclosed.DetourDistanceMeters = directDist;
    enclosed.PathDifferenceMeters = 0.0f;
    enclosed.AttenuationLow = 0.0f;
    enclosed.AttenuationMid = 0.0f;
    enclosed.AttenuationHigh = 0.0f;
    enclosed.BroadbandGain = 0.0f;
    enclosed.SuggestedLowPassCutoffHz = 300.0f;
    enclosed.ApparentDirection = delta * (1.0f / directDist);
    return enclosed;
}

bool AcousticScene::TryLoadSteamAudio(const std::filesystem::path& libraryOverride)
{
    UnloadSteamAudio();
    const std::filesystem::path path = libraryOverride.empty()
                                           ? std::filesystem::path(DefaultSteamAudioLibraryName())
                                           : libraryOverride;
#ifdef _WIN32
    m_PhononLibrary = static_cast<void*>(LoadLibraryW(path.c_str()));
    if (m_PhononLibrary == nullptr)
        return false;
    const void* sym = reinterpret_cast<const void*>(
        GetProcAddress(static_cast<HMODULE>(m_PhononLibrary), "iplContextCreate"));
#else
    m_PhononLibrary = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (m_PhononLibrary == nullptr)
        return false;
    const void* sym = dlsym(m_PhononLibrary, "iplContextCreate");
#endif
    if (sym == nullptr)
    {
        UnloadSteamAudio();
        return false;
    }
    return true;
}

void AcousticScene::UnloadSteamAudio()
{
    if (m_PhononLibrary == nullptr)
        return;
#ifdef _WIN32
    FreeLibrary(static_cast<HMODULE>(m_PhononLibrary));
#else
    dlclose(m_PhononLibrary);
#endif
    m_PhononLibrary = nullptr;
}

// ── Schroeder/FDN stereo reverb ────────────────────────────────────────────

ReverbProcessor::ReverbProcessor(uint32 sampleRate)
    : m_SampleRate(std::max(8000u, sampleRate))
{
    const float32 scale = static_cast<float32>(m_SampleRate) / 44100.0f;
    static constexpr uint32 kCombDelaysL[4] = {1116u, 1188u, 1277u, 1356u};
    static constexpr uint32 kCombDelaysR[4] = {1139u, 1211u, 1300u, 1379u};
    static constexpr uint32 kAllpassDelaysL[2] = {556u, 441u};
    static constexpr uint32 kAllpassDelaysR[2] = {579u, 464u};

    for (size_t i = 0; i < 4u; ++i)
    {
        m_CombsL[i].Buffer.assign(
            std::max<size_t>(16u, static_cast<size_t>(static_cast<float32>(kCombDelaysL[i]) * scale)),
            0.0f);
        m_CombsR[i].Buffer.assign(
            std::max<size_t>(16u, static_cast<size_t>(static_cast<float32>(kCombDelaysR[i]) * scale)),
            0.0f);
    }
    for (size_t i = 0; i < 2u; ++i)
    {
        m_AllpassL[i].Buffer.assign(
            std::max<size_t>(16u, static_cast<size_t>(static_cast<float32>(kAllpassDelaysL[i]) * scale)),
            0.0f);
        m_AllpassR[i].Buffer.assign(
            std::max<size_t>(16u, static_cast<size_t>(static_cast<float32>(kAllpassDelaysR[i]) * scale)),
            0.0f);
    }
    SetParameters(0.65f, 0.35f, 0.25f);
}

void ReverbProcessor::SetParameters(float32 roomSize, float32 damping, float32 wetMix)
{
    m_Feedback = 0.70f + Math::Clamp01(roomSize) * 0.25f;
    m_Damping = std::clamp(damping, 0.0f, 0.95f) * 0.45f;
    m_WetMix = Math::Clamp01(wetMix);
}

void ReverbProcessor::Reset()
{
    for (auto& c : m_CombsL)
    {
        std::fill(c.Buffer.begin(), c.Buffer.end(), 0.0f);
        c.Index = 0u;
        c.FilterStore = 0.0f;
    }
    for (auto& c : m_CombsR)
    {
        std::fill(c.Buffer.begin(), c.Buffer.end(), 0.0f);
        c.Index = 0u;
        c.FilterStore = 0.0f;
    }
    for (auto& a : m_AllpassL)
    {
        std::fill(a.Buffer.begin(), a.Buffer.end(), 0.0f);
        a.Index = 0u;
    }
    for (auto& a : m_AllpassR)
    {
        std::fill(a.Buffer.begin(), a.Buffer.end(), 0.0f);
        a.Index = 0u;
    }
}

void ReverbProcessor::ProcessStereoBlock(std::span<const float32> monoInput,
                                           std::span<float32> leftOut,
                                           std::span<float32> rightOut)
{
    const size_t n = std::min({monoInput.size(), leftOut.size(), rightOut.size()});
    const float32 dryMix = 1.0f - m_WetMix;
    const float32 damp1 = m_Damping;
    const float32 damp2 = 1.0f - damp1;

    auto processChannel = [&](float32 input, std::array<CombFilter, 4>& combs,
                              std::array<AllpassFilter, 2>& allpasses) -> float32 {
        float32 acc = 0.0f;
        const float32 scaledIn = input * 0.12f;
        for (CombFilter& c : combs)
        {
            const float32 out = c.Buffer[c.Index];
            c.FilterStore = out * damp2 + c.FilterStore * damp1;
            if (std::fabs(c.FilterStore) < 1.0e-18f)
                c.FilterStore = 0.0f;
            c.Buffer[c.Index] = scaledIn + c.FilterStore * m_Feedback;
            c.Index = (c.Index + 1u) % c.Buffer.size();
            acc += out;
        }
        for (AllpassFilter& a : allpasses)
        {
            const float32 bufOut = a.Buffer[a.Index];
            const float32 out = -acc + bufOut;
            a.Buffer[a.Index] = acc + bufOut * 0.5f;
            a.Index = (a.Index + 1u) % a.Buffer.size();
            acc = out;
        }
        return acc;
    };

    for (size_t i = 0; i < n; ++i)
    {
        const float32 in = monoInput[i];
        const float32 wetL = processChannel(in, m_CombsL, m_AllpassL);
        const float32 wetR = processChannel(in, m_CombsR, m_AllpassR);
        leftOut[i] = in * dryMix + wetL * m_WetMix;
        rightOut[i] = in * dryMix + wetR * m_WetMix;
    }
}

} // namespace GameEngine::Audio
