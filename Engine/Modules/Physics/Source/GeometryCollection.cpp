#include "Physics/GeometryCollection.h"

#include "Mathematics/Geometry.h"
#include "Mathematics/Interpolation.h"
#include "Physics/PhysicsShapes.h"
#include "Physics/PhysicsWorld.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace GameEngine::Physics
{

namespace
{

constexpr float32 kGeomEps = 1e-5f;

struct PolyFace
{
    std::vector<Vector3> verts;
    int32 neighborSeed = -1;
};

float32 NextFloat01(uint64& state)
{
    state = Hashing::Fnv1a64(&state, sizeof(state), Hashing::kFnv1a64OffsetBasis + 1u);
    return static_cast<float32>((state >> 40u) & 0xFFFFFFu) / static_cast<float32>(0x1000000u);
}

Vector3 NormalizeSafe(const Vector3& v, const Vector3& fallback)
{
    const float32 lenSq = v.LengthSquared();
    if (lenSq <= kGeomEps * kGeomEps)
        return fallback;
    const float32 inv = 1.0f / std::sqrt(lenSq);
    return Vector3(v.x * inv, v.y * inv, v.z * inv);
}

void BuildOrthonormalBasis(const Vector3& n, Vector3& outU, Vector3& outV)
{
    const Vector3 ref = (std::abs(n.y) < 0.9f) ? Vector3(0.0f, 1.0f, 0.0f) : Vector3(1.0f, 0.0f, 0.0f);
    outU = NormalizeSafe(Vector3::Cross(ref, n), Vector3(1.0f, 0.0f, 0.0f));
    outV = NormalizeSafe(Vector3::Cross(n, outU), Vector3(0.0f, 0.0f, 1.0f));
}

std::vector<Vector3> DeduplicateLoop(const std::vector<Vector3>& pts)
{
    std::vector<Vector3> out;
    out.reserve(pts.size());
    for (const Vector3& p : pts)
    {
        if (out.empty() || (p - out.back()).LengthSquared() > kGeomEps * kGeomEps)
            out.push_back(p);
    }
    if (out.size() >= 2u && (out.front() - out.back()).LengthSquared() <= kGeomEps * kGeomEps)
        out.pop_back();
    return out;
}

std::vector<PolyFace> MakeBoxFaces(const Vector3& bMin, const Vector3& bMax)
{
    const Vector3 c000(bMin.x, bMin.y, bMin.z);
    const Vector3 c100(bMax.x, bMin.y, bMin.z);
    const Vector3 c110(bMax.x, bMax.y, bMin.z);
    const Vector3 c010(bMin.x, bMax.y, bMin.z);
    const Vector3 c001(bMin.x, bMin.y, bMax.z);
    const Vector3 c101(bMax.x, bMin.y, bMax.z);
    const Vector3 c111(bMax.x, bMax.y, bMax.z);
    const Vector3 c011(bMin.x, bMax.y, bMax.z);

    return {
        PolyFace{{c000, c010, c110, c100}, -1}, // -Z
        PolyFace{{c001, c101, c111, c011}, -1}, // +Z
        PolyFace{{c000, c001, c011, c010}, -1}, // -X
        PolyFace{{c100, c110, c111, c101}, -1}, // +X
        PolyFace{{c000, c100, c101, c001}, -1}, // -Y
        PolyFace{{c010, c011, c111, c110}, -1}, // +Y
    };
}

std::vector<PolyFace> ClipConvexCellByPlane(
    const std::vector<PolyFace>& faces,
    const Vector3& planePoint,
    const Vector3& planeNormal,
    const int32 neighborSeed)
{
    std::vector<PolyFace> nextFaces;
    nextFaces.reserve(faces.size() + 1u);
    std::vector<Vector3> cutPoints;

    for (const PolyFace& face : faces)
    {
        if (face.verts.size() < 3u)
            continue;

        std::vector<Vector3> clipped;
        clipped.reserve(face.verts.size() + 2u);
        const size_t n = face.verts.size();
        for (size_t i = 0u; i < n; ++i)
        {
            const Vector3& a = face.verts[i];
            const Vector3& b = face.verts[(i + 1u) % n];
            const float32 da = Vector3::Dot(a - planePoint, planeNormal);
            const float32 db = Vector3::Dot(b - planePoint, planeNormal);
            const bool insideA = (da <= kGeomEps);
            const bool insideB = (db <= kGeomEps);

            if (insideA)
                clipped.push_back(a);

            if (insideA != insideB)
            {
                const float32 denom = da - db;
                const float32 t = (std::abs(denom) > 1e-12f) ? Math::Clamp01(da / denom) : 0.5f;
                const Vector3 hit = Mathematics::Lerp(a, b, t);
                clipped.push_back(hit);
                cutPoints.push_back(hit);
            }
            else if (std::abs(da) <= kGeomEps)
            {
                cutPoints.push_back(a);
            }
        }

        clipped = DeduplicateLoop(clipped);
        if (clipped.size() >= 3u)
            nextFaces.push_back(PolyFace{std::move(clipped), face.neighborSeed});
    }

    // Build cap face on cutting plane if >= 3 unique cut vertices exist.
    std::vector<Vector3> uniqueCut;
    uniqueCut.reserve(cutPoints.size());
    for (const Vector3& p : cutPoints)
    {
        bool dup = false;
        for (const Vector3& u : uniqueCut)
        {
            if ((p - u).LengthSquared() <= 1e-8f)
            {
                dup = true;
                break;
            }
        }
        if (!dup)
            uniqueCut.push_back(p);
    }

    if (uniqueCut.size() >= 3u)
    {
        Vector3 center(0.0f, 0.0f, 0.0f);
        for (const Vector3& p : uniqueCut)
            center = center + p;
        center = center / static_cast<float32>(uniqueCut.size());

        Vector3 uAxis, vAxis;
        BuildOrthonormalBasis(planeNormal, uAxis, vAxis);
        std::sort(
            uniqueCut.begin(),
            uniqueCut.end(),
            [&](const Vector3& a, const Vector3& b)
            {
                const Vector3 da = a - center;
                const Vector3 db = b - center;
                const float32 angA = std::atan2(Vector3::Dot(da, vAxis), Vector3::Dot(da, uAxis));
                const float32 angB = std::atan2(Vector3::Dot(db, vAxis), Vector3::Dot(db, uAxis));
                return angA < angB;
            });

        nextFaces.push_back(PolyFace{std::move(uniqueCut), neighborSeed});
    }

    return nextFaces;
}

float32 ComputePolygonArea(const std::vector<Vector3>& poly)
{
    if (poly.size() < 3u)
        return 0.0f;
    Vector3 areaVec(0.0f, 0.0f, 0.0f);
    const Vector3& p0 = poly[0];
    for (size_t i = 1u; i + 1u < poly.size(); ++i)
        areaVec = areaVec + Vector3::Cross(poly[i] - p0, poly[i + 1u] - p0);
    return 0.5f * areaVec.Length();
}

void FinalizePolyhedronMesh(const std::vector<PolyFace>& faces, FracturePieceMesh& outMesh)
{
    Vector3 avgRef(0.0f, 0.0f, 0.0f);
    uint32 ptCount = 0u;
    for (const PolyFace& f : faces)
    {
        for (const Vector3& v : f.verts)
        {
            avgRef = avgRef + v;
            ++ptCount;
        }
    }
    if (ptCount == 0u)
        return;
    avgRef = avgRef / static_cast<float32>(ptCount);

    float32 signedVolumeSum = 0.0f;
    Vector3 weightedCentroid(0.0f, 0.0f, 0.0f);

    for (const PolyFace& f : faces)
    {
        if (f.verts.size() < 3u)
            continue;
        const Vector3& v0 = f.verts[0];
        for (size_t i = 1u; i + 1u < f.verts.size(); ++i)
        {
            const Vector3& v1 = f.verts[i];
            const Vector3& v2 = f.verts[i + 1u];
            const float32 tetVol = Vector3::Dot(v0 - avgRef, Vector3::Cross(v1 - avgRef, v2 - avgRef)) / 6.0f;
            const Vector3 tetCentroid = (avgRef + v0 + v1 + v2) * 0.25f;
            signedVolumeSum += tetVol;
            weightedCentroid = weightedCentroid + tetCentroid * tetVol;
        }
    }

    const float32 absVol = std::abs(signedVolumeSum);
    outMesh.volume = absVol;
    outMesh.centroid = (absVol > 1e-9f) ? (weightedCentroid / signedVolumeSum) : avgRef;

    Vector3 localMin(std::numeric_limits<float32>::max(), std::numeric_limits<float32>::max(), std::numeric_limits<float32>::max());
    Vector3 localMax(std::numeric_limits<float32>::lowest(), std::numeric_limits<float32>::lowest(), std::numeric_limits<float32>::lowest());

    for (const PolyFace& f : faces)
    {
        if (f.verts.size() < 3u)
            continue;
        const uint32 baseIdx = static_cast<uint32>(outMesh.vertices.size());
        for (const Vector3& worldV : f.verts)
        {
            const Vector3 localV = worldV - outMesh.centroid;
            outMesh.vertices.push_back(localV);
            localMin.x = std::min(localMin.x, localV.x);
            localMin.y = std::min(localMin.y, localV.y);
            localMin.z = std::min(localMin.z, localV.z);
            localMax.x = std::max(localMax.x, localV.x);
            localMax.y = std::max(localMax.y, localV.y);
            localMax.z = std::max(localMax.z, localV.z);
        }
        for (size_t i = 1u; i + 1u < f.verts.size(); ++i)
        {
            outMesh.indices.push_back(baseIdx);
            outMesh.indices.push_back(baseIdx + static_cast<uint32>(i));
            outMesh.indices.push_back(baseIdx + static_cast<uint32>(i + 1u));
        }
    }

    outMesh.halfExtents = (localMax - localMin) * 0.5f;
}

} // namespace

float32 GeometryCollectionAsset::TotalVolume() const
{
    float32 total = 0.0f;
    for (const FracturePieceMesh& piece : pieces)
        total += piece.volume;
    return total;
}

GeometryCollectionAsset BuildVoronoiBoxCollection(const VoronoiFractureDesc& desc)
{
    GeometryCollectionAsset asset{};
    asset.density = std::max(desc.density, 1.0f);
    asset.baseDamageThreshold = std::max(desc.baseDamageThreshold, 1.0f);

    const Vector3 bMin(
        std::min(desc.boundsMin.x, desc.boundsMax.x),
        std::min(desc.boundsMin.y, desc.boundsMax.y),
        std::min(desc.boundsMin.z, desc.boundsMax.z));
    const Vector3 bMax(
        std::max(desc.boundsMin.x, desc.boundsMax.x),
        std::max(desc.boundsMin.y, desc.boundsMax.y),
        std::max(desc.boundsMin.z, desc.boundsMax.z));
    const Vector3 span = bMax - bMin;

    const uint32 count = std::max(desc.seedCount, 1u);
    std::vector<Vector3> seeds;
    seeds.reserve(count);

    uint64 rng = (static_cast<uint64>(desc.randomSeed) << 32u) | 0xA5A55A5AULL;
    for (uint32 i = 0u; i < count; ++i)
    {
        for (uint32 attempt = 0u; attempt < 16u; ++attempt)
        {
            const Vector3 candidate(
                bMin.x + (0.08f + 0.84f * NextFloat01(rng)) * span.x,
                bMin.y + (0.08f + 0.84f * NextFloat01(rng)) * span.y,
                bMin.z + (0.08f + 0.84f * NextFloat01(rng)) * span.z);

            bool tooClose = false;
            for (const Vector3& existing : seeds)
            {
                if ((candidate - existing).LengthSquared() < 1e-4f)
                {
                    tooClose = true;
                    break;
                }
            }
            if (!tooClose || attempt == 15u)
            {
                seeds.push_back(candidate);
                break;
            }
        }
    }

    const std::vector<PolyFace> baseBox = MakeBoxFaces(bMin, bMax);
    std::vector<std::vector<PolyFace>> cellFaces(count);
    std::vector<int32> seedToPieceIndex(count, -1);

    for (uint32 i = 0u; i < count; ++i)
    {
        std::vector<PolyFace> current = baseBox;
        for (uint32 j = 0u; j < count; ++j)
        {
            if (i == j)
                continue;
            const Vector3 diff = seeds[j] - seeds[i];
            if (diff.LengthSquared() <= 1e-10f)
                continue;
            const Vector3 n = NormalizeSafe(diff, Vector3(1.0f, 0.0f, 0.0f));
            const Vector3 mid = (seeds[i] + seeds[j]) * 0.5f;
            current = ClipConvexCellByPlane(current, mid, n, static_cast<int32>(j));
            if (current.empty())
                break;
        }

        FracturePieceMesh mesh{};
        FinalizePolyhedronMesh(current, mesh);
        if (mesh.volume > 1e-7f && !mesh.vertices.empty())
        {
            seedToPieceIndex[i] = static_cast<int32>(asset.pieces.size());
            cellFaces[i] = std::move(current);
            asset.pieces.push_back(std::move(mesh));

            bool anchored = false;
            if (desc.anchorBottomPieces)
                anchored = (asset.pieces.back().centroid.y <= bMin.y + std::max(desc.anchorBandHeight, 0.01f));
            asset.anchoredFlags.push_back(anchored ? 1u : 0u);
        }
    }

    for (uint32 i = 0u; i < count; ++i)
    {
        const int32 pieceA = seedToPieceIndex[i];
        if (pieceA < 0)
            continue;
        for (const PolyFace& face : cellFaces[i])
        {
            if (face.neighborSeed < 0 || static_cast<uint32>(face.neighborSeed) >= count)
                continue;
            const int32 pieceB = seedToPieceIndex[static_cast<uint32>(face.neighborSeed)];
            if (pieceB < 0 || pieceA == pieceB)
                continue;

            const uint32 a = static_cast<uint32>(std::min(pieceA, pieceB));
            const uint32 b = static_cast<uint32>(std::max(pieceA, pieceB));
            const float32 area = ComputePolygonArea(face.verts);
            if (area <= 1e-6f)
                continue;

            auto it = std::find_if(
                asset.edges.begin(),
                asset.edges.end(),
                [a, b](const FractureConnectivityEdge& e) { return e.pieceA == a && e.pieceB == b; });
            if (it == asset.edges.end())
            {
                FractureConnectivityEdge edge{};
                edge.pieceA = a;
                edge.pieceB = b;
                edge.contactArea = area;
                edge.maxStrain = std::max(area * desc.bondStrengthPerArea, asset.baseDamageThreshold * 0.25f);
                edge.broken = false;
                asset.edges.push_back(edge);
            }
            else
            {
                it->contactArea = std::max(it->contactArea, area);
                it->maxStrain = std::max(it->contactArea * desc.bondStrengthPerArea, asset.baseDamageThreshold * 0.25f);
            }
        }
    }

    return asset;
}

GeometryCollectionInstance::~GeometryCollectionInstance()
{
    Shutdown();
}

void GeometryCollectionInstance::Shutdown()
{
    if (m_World)
    {
        for (FracturePieceRuntime& p : m_Pieces)
        {
            if (p.body.IsValid() && m_World->IsBodyValid(p.body))
                m_World->DestroyBody(p.body);
            if (p.shape.IsValid() && m_World->IsShapeValid(p.shape))
                m_World->DestroyShape(p.shape);
            p.body = {};
            p.shape = {};
        }
    }
    m_World = nullptr;
    m_Meshes.clear();
    m_Edges.clear();
    m_Pieces.clear();
    m_HasAnchors = false;
}

void GeometryCollectionInstance::Initialize(
    const GeometryCollectionAsset& asset,
    const Transform& worldTransform,
    PhysicsWorld* const world)
{
    Shutdown();
    m_World = world;
    m_WorldTransform = worldTransform;
    m_Meshes = asset.pieces;
    m_Edges = asset.edges;
    for (FractureConnectivityEdge& edge : m_Edges)
        edge.broken = false;

    m_Pieces.resize(m_Meshes.size());
    m_HasAnchors = false;

    for (uint32 i = 0u; i < static_cast<uint32>(m_Meshes.size()); ++i)
    {
        FracturePieceRuntime& rt = m_Pieces[i];
        rt.pieceIndex = i;
        rt.clusterId = 0u;
        rt.accumulatedStrain = 0.0f;
        rt.damageThreshold = asset.baseDamageThreshold;
        rt.mass = std::max(m_Meshes[i].volume * asset.density, 0.05f);
        rt.anchored = (i < asset.anchoredFlags.size()) && (asset.anchoredFlags[i] != 0u);
        rt.state = rt.anchored ? FracturePieceState::Anchored : FracturePieceState::IntactCluster;
        if (rt.anchored)
            m_HasAnchors = true;
    }
}

Vector3 GeometryCollectionInstance::ComputePieceWorldPosition(const uint32 pieceIdx) const
{
    const Vector3 rootOrigin = m_WorldTransform.position - WorldPosition{};
    return rootOrigin + m_WorldTransform.rotation.Rotate(m_Meshes[pieceIdx].centroid);
}

void GeometryCollectionInstance::SpawnDynamicBodyForPiece(const uint32 pieceIdx, const Vector3& impulseVelocity)
{
    if (!m_World || pieceIdx >= m_Meshes.size() || pieceIdx >= m_Pieces.size())
        return;

    FracturePieceRuntime& rt = m_Pieces[pieceIdx];
    if (rt.body.IsValid())
        return;

    const FracturePieceMesh& mesh = m_Meshes[pieceIdx];
    ShapeHandle shape{};
    if (m_World->GetActiveBackend() == PhysicsBackend::Jolt &&
        mesh.vertices.size() >= 4u &&
        mesh.halfExtents.x >= 0.02f && mesh.halfExtents.y >= 0.02f && mesh.halfExtents.z >= 0.02f)
    {
        ConvexHullShapeDef hull{};
        hull.points = mesh.vertices;
        shape = m_World->CreateShape(hull);
    }

    if (!shape.IsValid())
    {
        BoxShapeDef box{};
        box.halfExtents = Vector3(
            std::max(mesh.halfExtents.x, 0.02f),
            std::max(mesh.halfExtents.y, 0.02f),
            std::max(mesh.halfExtents.z, 0.02f));
        shape = m_World->CreateShape(box);
    }

    if (!shape.IsValid())
        return;

    BodySettings bodySettings{};
    bodySettings.shape = shape;
    bodySettings.motionType = MotionType::Dynamic;
    bodySettings.layer = Layers::Dynamic;
    bodySettings.position = WorldPosition::FromVector3(ComputePieceWorldPosition(pieceIdx));
    bodySettings.rotation = m_WorldTransform.rotation;
    bodySettings.mass = rt.mass;
    bodySettings.linearVelocity = impulseVelocity;
    bodySettings.startAwake = true;
    bodySettings.allowSleep = true;
    bodySettings.userData = pieceIdx;

    const BodyHandle body = m_World->CreateBody(bodySettings);
    if (!body.IsValid())
    {
        m_World->DestroyShape(shape);
        return;
    }

    rt.shape = shape;
    rt.body = body;
}

uint32 GeometryCollectionInstance::EvaluateClusterConnectivity(
    const Vector3& impulseOrigin,
    const float32 impulseMagnitude,
    const bool radialMode,
    const Vector3& directImpulse)
{
    for (FractureConnectivityEdge& edge : m_Edges)
    {
        if (edge.broken)
            continue;
        if (edge.pieceA >= m_Pieces.size() || edge.pieceB >= m_Pieces.size())
            continue;

        const FracturePieceRuntime& a = m_Pieces[edge.pieceA];
        const FracturePieceRuntime& b = m_Pieces[edge.pieceB];
        const float32 avgStrain = 0.5f * (a.accumulatedStrain + b.accumulatedStrain);
        if (avgStrain >= edge.maxStrain ||
            a.accumulatedStrain >= a.damageThreshold ||
            b.accumulatedStrain >= b.damageThreshold ||
            a.state == FracturePieceState::DetachedDynamic ||
            b.state == FracturePieceState::DetachedDynamic)
        {
            edge.broken = true;
        }
    }

    const uint32 count = static_cast<uint32>(m_Pieces.size());
    if (count == 0u)
        return 0u;

    std::vector<uint8> visited(count, 0u);
    std::vector<uint32> componentNodes;
    std::vector<uint32> queue;
    uint32 nextClusterId = 0u;

    struct ClusterInfo
    {
        uint32 id = 0u;
        uint32 size = 0u;
        bool hasAnchor = false;
    };
    std::vector<ClusterInfo> clusters;

    for (uint32 root = 0u; root < count; ++root)
    {
        if (visited[root] != 0u || m_Pieces[root].state == FracturePieceState::DetachedDynamic)
            continue;

        componentNodes.clear();
        queue.clear();
        queue.push_back(root);
        visited[root] = 1u;

        bool hasAnchor = false;
        size_t qHead = 0u;
        while (qHead < queue.size())
        {
            const uint32 u = queue[qHead++];
            componentNodes.push_back(u);
            m_Pieces[u].clusterId = nextClusterId;
            if (m_Pieces[u].state == FracturePieceState::Anchored)
                hasAnchor = true;

            for (const FractureConnectivityEdge& edge : m_Edges)
            {
                if (edge.broken)
                    continue;
                uint32 v = count;
                if (edge.pieceA == u)
                    v = edge.pieceB;
                else if (edge.pieceB == u)
                    v = edge.pieceA;

                if (v < count && visited[v] == 0u && m_Pieces[v].state != FracturePieceState::DetachedDynamic)
                {
                    visited[v] = 1u;
                    queue.push_back(v);
                }
            }
        }

        clusters.push_back(ClusterInfo{nextClusterId, static_cast<uint32>(componentNodes.size()), hasAnchor});
        ++nextClusterId;
    }

    uint32 largestClusterId = 0u;
    uint32 largestClusterSize = 0u;
    for (const ClusterInfo& c : clusters)
    {
        if (c.size > largestClusterSize)
        {
            largestClusterSize = c.size;
            largestClusterId = c.id;
        }
    }

    uint32 newlyDetached = 0u;
    for (uint32 i = 0u; i < count; ++i)
    {
        FracturePieceRuntime& p = m_Pieces[i];
        if (p.state != FracturePieceState::IntactCluster)
            continue;

        bool shouldDetach = false;
        if (m_HasAnchors)
        {
            const bool supported = (p.clusterId < clusters.size()) && clusters[p.clusterId].hasAnchor;
            if (!supported)
                shouldDetach = true;
        }
        else
        {
            if (p.accumulatedStrain >= p.damageThreshold || p.clusterId != largestClusterId)
                shouldDetach = true;
        }

        if (shouldDetach)
        {
            p.state = FracturePieceState::DetachedDynamic;
            Vector3 velocity = directImpulse / std::max(p.mass, 0.05f);
            if (radialMode)
            {
                const Vector3 outDir = NormalizeSafe(ComputePieceWorldPosition(i) - impulseOrigin, Vector3(0.0f, 1.0f, 0.0f));
                velocity = outDir * (impulseMagnitude / std::max(p.mass, 0.05f));
            }
            SpawnDynamicBodyForPiece(i, velocity);
            ++newlyDetached;
        }
    }

    return newlyDetached;
}

uint32 GeometryCollectionInstance::ApplyRadialStrain(
    const Vector3& worldOrigin,
    const float32 radius,
    const float32 peakStrain,
    const float32 radialImpulse)
{
    if (m_Pieces.empty() || radius <= 1e-4f || peakStrain <= 0.0f)
        return 0u;

    for (uint32 i = 0u; i < static_cast<uint32>(m_Pieces.size()); ++i)
    {
        const Vector3 worldPos = ComputePieceWorldPosition(i);
        const float32 dist = (worldPos - worldOrigin).Length();
        if (dist < radius)
        {
            const float32 falloff = Math::Clamp01(1.0f - dist / radius);
            m_Pieces[i].accumulatedStrain += peakStrain * falloff;
        }
    }

    return EvaluateClusterConnectivity(worldOrigin, radialImpulse, true, Vector3{});
}

uint32 GeometryCollectionInstance::ApplyImpactStrain(
    const uint32 pieceIndex,
    const float32 impactStrain,
    const Vector3& impactImpulse)
{
    if (pieceIndex >= m_Pieces.size() || impactStrain <= 0.0f)
        return 0u;

    m_Pieces[pieceIndex].accumulatedStrain += impactStrain;
    const Vector3 origin = ComputePieceWorldPosition(pieceIndex);
    return EvaluateClusterConnectivity(origin, 0.0f, false, impactImpulse);
}

void GeometryCollectionInstance::SyncTransformsFromPhysics(std::vector<Transform>& outPieceWorldTransforms) const
{
    outPieceWorldTransforms.resize(m_Pieces.size());
    for (uint32 i = 0u; i < static_cast<uint32>(m_Pieces.size()); ++i)
    {
        const FracturePieceRuntime& rt = m_Pieces[i];
        if (rt.state == FracturePieceState::DetachedDynamic && m_World && rt.body.IsValid() && m_World->IsBodyValid(rt.body))
        {
            outPieceWorldTransforms[i] = m_World->GetBodyTransform(rt.body);
        }
        else
        {
            Transform t{};
            t.position = WorldPosition::FromVector3(ComputePieceWorldPosition(i));
            t.rotation = m_WorldTransform.rotation;
            outPieceWorldTransforms[i] = t;
        }
    }
}

uint32 GeometryCollectionInstance::GetDetachedPieceCount() const
{
    uint32 n = 0u;
    for (const FracturePieceRuntime& p : m_Pieces)
    {
        if (p.state == FracturePieceState::DetachedDynamic)
            ++n;
    }
    return n;
}

uint32 GeometryCollectionInstance::GetIntactPieceCount() const
{
    uint32 n = 0u;
    for (const FracturePieceRuntime& p : m_Pieces)
    {
        if (p.state != FracturePieceState::DetachedDynamic)
            ++n;
    }
    return n;
}

} // namespace GameEngine::Physics
