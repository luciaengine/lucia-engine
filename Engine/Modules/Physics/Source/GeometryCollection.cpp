#include "Physics/GeometryCollection.h"

#include "Mathematics/Geometry.h"
#include "Mathematics/Interpolation.h"
#include "Physics/PhysicsShapes.h"
#include "Physics/PhysicsWorld.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <queue>
#include <unordered_map>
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

constexpr float32 kDefaultMeshDensity = 2400.0f;
constexpr float32 kDefaultMeshDamageThreshold = 50.0f;
constexpr float32 kDefaultMeshBondStrengthPerArea = 200.0f;
constexpr double kPi = 3.14159265358979323846;

struct CellKey
{
    int64_t x = 0;
    int64_t y = 0;
    int64_t z = 0;

    bool operator==(const CellKey& other) const = default;
};

struct CellKeyHash
{
    size_t operator()(const CellKey& k) const noexcept
    {
        uint64 h = 14695981039346656037ULL;
        const auto mix = [&h](int64_t v)
        {
            uint64 u = static_cast<uint64>(v);
            h ^= u;
            h *= 1099511628211ULL;
        };
        mix(k.x);
        mix(k.y);
        mix(k.z);
        return static_cast<size_t>(h);
    }
};

struct ExactVec3Key
{
    uint32 x = 0u;
    uint32 y = 0u;
    uint32 z = 0u;

    bool operator==(const ExactVec3Key& other) const = default;
};

struct ExactVec3KeyHash
{
    size_t operator()(const ExactVec3Key& k) const noexcept
    {
        uint64 h = static_cast<uint64>(k.x) * 73856093ULL;
        h ^= static_cast<uint64>(k.y) * 19349663ULL;
        h ^= static_cast<uint64>(k.z) * 83492791ULL;
        return static_cast<size_t>(h);
    }
};

uint32 FloatBitsCanonical(const float32 v)
{
    const float32 normalized = (v == 0.0f) ? 0.0f : v;
    uint32 bits = 0u;
    static_assert(sizeof(float32) == sizeof(uint32));
    std::memcpy(&bits, &normalized, sizeof(uint32));
    return bits;
}

uint64 MakeUndirectedEdgeKey(const uint32 a, const uint32 b)
{
    const uint32 lo = std::min(a, b);
    const uint32 hi = std::max(a, b);
    return (static_cast<uint64>(lo) << 32u) | static_cast<uint64>(hi);
}

void WeldPositions(
    const std::vector<Vector3>& positions,
    const float32 epsilon,
    std::vector<uint32>& outWeldIds,
    std::vector<Vector3>& outCanonPositions)
{
    outWeldIds.clear();
    outWeldIds.resize(positions.size(), 0u);
    outCanonPositions.clear();
    outCanonPositions.reserve(positions.size());

    if (epsilon <= 0.0f)
    {
        std::unordered_map<ExactVec3Key, uint32, ExactVec3KeyHash> map;
        map.reserve(positions.size());
        for (size_t i = 0u; i < positions.size(); ++i)
        {
            const Vector3& p = positions[i];
            const ExactVec3Key key{FloatBitsCanonical(p.x), FloatBitsCanonical(p.y), FloatBitsCanonical(p.z)};
            auto it = map.find(key);
            if (it == map.end())
            {
                const uint32 id = static_cast<uint32>(outCanonPositions.size());
                outCanonPositions.push_back(p);
                map.emplace(key, id);
                outWeldIds[i] = id;
            }
            else
            {
                outWeldIds[i] = it->second;
            }
        }
        return;
    }

    const double cellSize = static_cast<double>(epsilon);
    const double epsSq = cellSize * cellSize;
    std::unordered_map<CellKey, std::vector<uint32>, CellKeyHash> grid;
    std::unordered_map<ExactVec3Key, uint32, ExactVec3KeyHash> exactMap;
    grid.reserve(positions.size());
    exactMap.reserve(positions.size());

    for (size_t i = 0u; i < positions.size(); ++i)
    {
        const Vector3& p = positions[i];
        const ExactVec3Key exactKey{FloatBitsCanonical(p.x), FloatBitsCanonical(p.y), FloatBitsCanonical(p.z)};
        auto exactIt = exactMap.find(exactKey);
        if (exactIt != exactMap.end())
        {
            outWeldIds[i] = exactIt->second;
            continue;
        }

        const CellKey base{
            static_cast<int64_t>(std::floor(static_cast<double>(p.x) / cellSize)),
            static_cast<int64_t>(std::floor(static_cast<double>(p.y) / cellSize)),
            static_cast<int64_t>(std::floor(static_cast<double>(p.z) / cellSize)),
        };

        // Pick the lowest canonical ID within epsilon so clustering is deterministic
        // and never splits identical coordinates when a later point lands closer.
        uint32 foundId = std::numeric_limits<uint32>::max();

        for (int64_t dz = -1; dz <= 1; ++dz)
        {
            for (int64_t dy = -1; dy <= 1; ++dy)
            {
                for (int64_t dx = -1; dx <= 1; ++dx)
                {
                    const CellKey neighbor{base.x + dx, base.y + dy, base.z + dz};
                    auto it = grid.find(neighbor);
                    if (it == grid.end())
                        continue;
                    for (const uint32 candId : it->second)
                    {
                        if (candId >= foundId)
                            continue;
                        const Vector3& c = outCanonPositions[candId];
                        const double ex = static_cast<double>(p.x) - static_cast<double>(c.x);
                        const double ey = static_cast<double>(p.y) - static_cast<double>(c.y);
                        const double ez = static_cast<double>(p.z) - static_cast<double>(c.z);
                        const double dSq = ex * ex + ey * ey + ez * ez;
                        if (dSq <= epsSq)
                            foundId = candId;
                    }
                }
            }
        }

        if (foundId == std::numeric_limits<uint32>::max())
        {
            foundId = static_cast<uint32>(outCanonPositions.size());
            outCanonPositions.push_back(p);
            grid[base].push_back(foundId);
        }

        exactMap.emplace(exactKey, foundId);
        outWeldIds[i] = foundId;
    }
}

void ComputeMeshBounds(const FractureTriangleMesh& mesh, Vector3& outMin, Vector3& outMax)
{
    if (mesh.Positions.empty())
    {
        outMin = Vector3(0.0f, 0.0f, 0.0f);
        outMax = Vector3(0.0f, 0.0f, 0.0f);
        return;
    }
    outMin = mesh.Positions[0];
    outMax = mesh.Positions[0];
    for (const Vector3& p : mesh.Positions)
    {
        outMin.x = std::min(outMin.x, p.x);
        outMin.y = std::min(outMin.y, p.y);
        outMin.z = std::min(outMin.z, p.z);
        outMax.x = std::max(outMax.x, p.x);
        outMax.y = std::max(outMax.y, p.y);
        outMax.z = std::max(outMax.z, p.z);
    }
}

struct SliceVertex
{
    Vector3 position{};
    Vector3 normal{};
    Vector2 uv{};
    uint32 weldId = 0u;
};

struct HalfMeshBuilder
{
    FractureTriangleMesh mesh{};
    std::vector<uint32> weldIds{};

    void AddTriangle(const SliceVertex& a, const SliceVertex& b, const SliceVertex& c)
    {
        if (a.weldId == b.weldId || b.weldId == c.weldId || c.weldId == a.weldId)
            return;

        const uint32 base = static_cast<uint32>(mesh.Positions.size());
        mesh.Positions.push_back(a.position);
        mesh.Positions.push_back(b.position);
        mesh.Positions.push_back(c.position);
        mesh.Normals.push_back(a.normal);
        mesh.Normals.push_back(b.normal);
        mesh.Normals.push_back(c.normal);
        mesh.UVs.push_back(a.uv);
        mesh.UVs.push_back(b.uv);
        mesh.UVs.push_back(c.uv);
        weldIds.push_back(a.weldId);
        weldIds.push_back(b.weldId);
        weldIds.push_back(c.weldId);
        mesh.Indices.push_back(base + 0u);
        mesh.Indices.push_back(base + 1u);
        mesh.Indices.push_back(base + 2u);
    }
};

struct Point2D
{
    double x = 0.0;
    double y = 0.0;
};

struct CapTri
{
    uint32 a = 0u;
    uint32 b = 0u;
    uint32 c = 0u;
};

double Cross2D(const Point2D& a, const Point2D& b, const Point2D& c)
{
    return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
}

double SignedLoopArea2D(const std::vector<uint32>& loop, const std::vector<Point2D>& pts)
{
    if (loop.size() < 3u)
        return 0.0;
    double sum = 0.0;
    const size_t n = loop.size();
    for (size_t i = 0u; i < n; ++i)
    {
        const Point2D& a = pts[loop[i]];
        const Point2D& b = pts[loop[(i + 1u) % n]];
        sum += a.x * b.y - b.x * a.y;
    }
    return 0.5 * sum;
}

bool PointInPolygon2D(const Point2D& p, const std::vector<uint32>& loop, const std::vector<Point2D>& pts)
{
    bool inside = false;
    const size_t n = loop.size();
    for (size_t i = 0u, j = n - 1u; i < n; j = i++)
    {
        const Point2D& a = pts[loop[i]];
        const Point2D& b = pts[loop[j]];
        const bool crossesY = ((a.y > p.y) != (b.y > p.y));
        if (crossesY)
        {
            const double intersectX = (b.x - a.x) * (p.y - a.y) / (b.y - a.y) + a.x;
            if (p.x < intersectX)
                inside = !inside;
        }
    }
    return inside;
}

bool PointInTriangle2D(
    const Point2D& p,
    const Point2D& a,
    const Point2D& b,
    const Point2D& c,
    const double eps)
{
    const double c1 = Cross2D(a, b, p);
    const double c2 = Cross2D(b, c, p);
    const double c3 = Cross2D(c, a, p);
    return c1 >= -eps && c2 >= -eps && c3 >= -eps;
}

bool SamePoint2D(const Point2D& a, const Point2D& b, const double epsSq)
{
    const double dx = a.x - b.x;
    const double dy = a.y - b.y;
    return (dx * dx + dy * dy) <= epsSq;
}

void MergeHoleIntoOuter(
    std::vector<uint32>& outer,
    const std::vector<uint32>& hole,
    const std::vector<Point2D>& pts)
{
    if (outer.size() < 3u || hole.size() < 3u)
        return;

    // Rightmost vertex M of hole.
    size_t holeMIdx = 0u;
    for (size_t i = 1u; i < hole.size(); ++i)
    {
        const Point2D& cur = pts[hole[i]];
        const Point2D& best = pts[hole[holeMIdx]];
        if (cur.x > best.x || (cur.x == best.x && cur.y < best.y))
            holeMIdx = i;
    }
    const Point2D mPt = pts[hole[holeMIdx]];

    // Horizontal ray +X from M to find closest visible intersection on outer loop.
    bool foundHit = false;
    double bestHitX = std::numeric_limits<double>::max();
    Point2D bestHitPt{};
    size_t hitEdgeStart = 0u;
    size_t hitEdgeEnd = 0u;
    bool hitAtVertex = false;
    size_t hitVertexIdx = 0u;

    const size_t outerN = outer.size();
    for (size_t i = 0u; i < outerN; ++i)
    {
        const size_t j = (i + 1u) % outerN;
        const Point2D& a = pts[outer[i]];
        const Point2D& b = pts[outer[j]];

        if (std::abs(a.y - mPt.y) <= 1e-12 && a.x >= mPt.x - 1e-12)
        {
            if (a.x < bestHitX)
            {
                bestHitX = a.x;
                bestHitPt = a;
                hitAtVertex = true;
                hitVertexIdx = i;
                foundHit = true;
            }
            continue;
        }

        const bool spansY = (a.y <= mPt.y && b.y > mPt.y) || (b.y <= mPt.y && a.y > mPt.y);
        if (!spansY)
            continue;

        const double t = (mPt.y - a.y) / (b.y - a.y);
        const double hitX = a.x + t * (b.x - a.x);
        if (hitX >= mPt.x - 1e-12 && hitX < bestHitX)
        {
            bestHitX = hitX;
            bestHitPt = Point2D{hitX, mPt.y};
            hitEdgeStart = i;
            hitEdgeEnd = j;
            hitAtVertex = false;
            foundHit = true;
        }
    }

    size_t outerPIdx = 0u;
    if (!foundHit)
    {
        // Fallback: closest outer vertex with x >= mPt.x, else globally closest.
        double bestDistSq = std::numeric_limits<double>::max();
        bool foundRight = false;
        for (size_t i = 0u; i < outerN; ++i)
        {
            const Point2D& p = pts[outer[i]];
            const double dx = p.x - mPt.x;
            const double dy = p.y - mPt.y;
            const double dSq = dx * dx + dy * dy;
            if (p.x >= mPt.x - 1e-12)
            {
                if (!foundRight || dSq < bestDistSq)
                {
                    foundRight = true;
                    bestDistSq = dSq;
                    outerPIdx = i;
                }
            }
            else if (!foundRight && dSq < bestDistSq)
            {
                bestDistSq = dSq;
                outerPIdx = i;
            }
        }
    }
    else if (hitAtVertex)
    {
        outerPIdx = hitVertexIdx;
    }
    else
    {
        outerPIdx = (pts[outer[hitEdgeStart]].x >= pts[outer[hitEdgeEnd]].x) ? hitEdgeStart : hitEdgeEnd;
        const Point2D pPt = pts[outer[outerPIdx]];

        // Ensure triangle (M, I, P) is oriented CCW for PointInTriangle2D test.
        const double triOrient = Cross2D(mPt, bestHitPt, pPt);
        const bool isLeft = (triOrient >= 0.0);

        double bestTan = std::numeric_limits<double>::max();
        double bestDistSq = std::numeric_limits<double>::max();
        size_t bestReflexIdx = outerPIdx;

        for (size_t i = 0u; i < outerN; ++i)
        {
            if (i == outerPIdx)
                continue;
            const Point2D& prev = pts[outer[(i + outerN - 1u) % outerN]];
            const Point2D& curr = pts[outer[i]];
            const Point2D& next = pts[outer[(i + 1u) % outerN]];

            // Only reflex vertices can obstruct visibility.
            if (Cross2D(prev, curr, next) > 1e-12)
                continue;

            const bool inside = isLeft
                ? PointInTriangle2D(curr, mPt, bestHitPt, pPt, 1e-12)
                : PointInTriangle2D(curr, mPt, pPt, bestHitPt, 1e-12);
            if (!inside)
                continue;

            const double dx = curr.x - mPt.x;
            const double dy = std::abs(curr.y - mPt.y);
            if (dx < -1e-12)
                continue;
            const double tanAngle = (dx > 1e-12) ? (dy / dx) : std::numeric_limits<double>::max();
            const double distSq = dx * dx + dy * dy;
            if (tanAngle < bestTan - 1e-12 || (std::abs(tanAngle - bestTan) <= 1e-12 && distSq < bestDistSq))
            {
                bestTan = tanAngle;
                bestDistSq = distSq;
                bestReflexIdx = i;
            }
        }
        outerPIdx = bestReflexIdx;
    }

    // Splice hole into outer using duplicate bridge edge (P -> M -> hole -> M -> P).
    std::vector<uint32> merged;
    merged.reserve(outer.size() + hole.size() + 2u);
    for (size_t i = 0u; i <= outerPIdx; ++i)
        merged.push_back(outer[i]);
    for (size_t k = 0u; k < hole.size(); ++k)
        merged.push_back(hole[(holeMIdx + k) % hole.size()]);
    merged.push_back(hole[holeMIdx]);
    merged.push_back(outer[outerPIdx]);
    for (size_t i = outerPIdx + 1u; i < outer.size(); ++i)
        merged.push_back(outer[i]);
    outer = std::move(merged);
}

void EmitLoopFan(const std::vector<uint32>& loop, std::vector<CapTri>& outTris)
{
    if (loop.size() < 3u)
        return;
    const uint32 root = loop[0];
    for (size_t i = 1u; i + 1u < loop.size(); ++i)
    {
        const uint32 b = loop[i];
        const uint32 c = loop[i + 1u];
        if (root != b && b != c && c != root)
            outTris.push_back(CapTri{root, b, c});
    }
}

void TriangulateSimplePolygon2D(
    std::vector<uint32> poly,
    const std::vector<Point2D>& pts,
    std::vector<CapTri>& outTris)
{
    // Scale-aware epsilons derived from polygon bounds.
    if (poly.size() < 3u)
        return;

    // Remove consecutive duplicate vertex IDs without altering directed edge balance.
    std::vector<uint32> cleaned;
    cleaned.reserve(poly.size());
    for (const uint32 id : poly)
    {
        if (cleaned.empty() || cleaned.back() != id)
            cleaned.push_back(id);
    }
    while (cleaned.size() >= 2u && cleaned.front() == cleaned.back())
        cleaned.pop_back();
    poly = std::move(cleaned);
    if (poly.size() < 3u)
        return;

    double minX = pts[poly[0]].x;
    double maxX = minX;
    double minY = pts[poly[0]].y;
    double maxY = minY;
    for (const uint32 id : poly)
    {
        minX = std::min(minX, pts[id].x);
        maxX = std::max(maxX, pts[id].x);
        minY = std::min(minY, pts[id].y);
        maxY = std::max(maxY, pts[id].y);
    }
    const double span = std::max(maxX - minX, maxY - minY);
    const double areaEps = std::max(1.0e-12, span * span * 1.0e-12);
    const double insideEps = std::max(1.0e-12, span * span * 1.0e-11);
    const double samePtEpsSq = std::max(1.0e-16, span * span * 1.0e-14);

    size_t maxIterations = poly.size() * 8u + 32u;
    while (poly.size() > 3u && maxIterations-- > 0u)
    {
        const size_t n = poly.size();
        bool clipped = false;

        // Pass 0: strictly positive-area ears containing no other distinct vertex.
        // Pass 1: allow collinear ears (cross >= -areaEps) for subdivided straight boundaries.
        for (int pass = 0; pass < 2 && !clipped; ++pass)
        {
            const double minCross = (pass == 0) ? areaEps : -areaEps;
            const double triEps = (pass == 0) ? insideEps : -insideEps;

            for (size_t i = 0u; i < n; ++i)
            {
                const uint32 prevId = poly[(i + n - 1u) % n];
                const uint32 currId = poly[i];
                const uint32 nextId = poly[(i + 1u) % n];
                if (prevId == currId || currId == nextId || prevId == nextId)
                {
                    poly.erase(poly.begin() + static_cast<std::ptrdiff_t>(i));
                    clipped = true;
                    break;
                }

                const Point2D& a = pts[prevId];
                const Point2D& b = pts[currId];
                const Point2D& c = pts[nextId];
                const double cross = Cross2D(a, b, c);
                if (cross < minCross)
                    continue;

                bool containsOther = false;
                if (cross > areaEps)
                {
                    for (size_t k = 0u; k < n; ++k)
                    {
                        const uint32 testId = poly[k];
                        if (testId == prevId || testId == currId || testId == nextId)
                            continue;
                        const Point2D& p = pts[testId];
                        if (SamePoint2D(p, a, samePtEpsSq) ||
                            SamePoint2D(p, b, samePtEpsSq) ||
                            SamePoint2D(p, c, samePtEpsSq))
                        {
                            continue;
                        }
                        if (PointInTriangle2D(p, a, b, c, triEps))
                        {
                            containsOther = true;
                            break;
                        }
                    }
                }

                if (!containsOther)
                {
                    outTris.push_back(CapTri{prevId, currId, nextId});
                    poly.erase(poly.begin() + static_cast<std::ptrdiff_t>(i));
                    clipped = true;
                    break;
                }
            }
        }

        if (!clipped)
        {
            // Fallback A: pick non-negative ear with smallest cross.
            size_t bestIdx = n;
            double bestCross = std::numeric_limits<double>::max();
            for (size_t i = 0u; i < n; ++i)
            {
                const Point2D& a = pts[poly[(i + n - 1u) % n]];
                const Point2D& b = pts[poly[i]];
                const Point2D& c = pts[poly[(i + 1u) % n]];
                const double cross = Cross2D(a, b, c);
                if (cross >= -areaEps && cross < bestCross)
                {
                    bestCross = cross;
                    bestIdx = i;
                }
            }
            if (bestIdx == n)
            {
                // Fallback B: never leave boundary edges open on a numerical fold/sliver;
                // a fan triangulation is an exact 1-chain preserving every directed boundary edge.
                EmitLoopFan(poly, outTris);
                poly.clear();
                break;
            }
            const uint32 prevId = poly[(bestIdx + n - 1u) % n];
            const uint32 currId = poly[bestIdx];
            const uint32 nextId = poly[(bestIdx + 1u) % n];
            if (prevId != currId && currId != nextId && prevId != nextId)
                outTris.push_back(CapTri{prevId, currId, nextId});
            poly.erase(poly.begin() + static_cast<std::ptrdiff_t>(bestIdx));
        }
    }

    if (poly.size() >= 3u)
        EmitLoopFan(poly, outTris);
}

float32 CapHalfMesh(
    HalfMeshBuilder& half,
    const std::vector<Vector3>& canonPositions,
    const std::vector<uint8>& isOnPlane,
    const Vector3& planePoint,
    const Vector3& capNormal,
    const float32 interiorUvScale)
{
    std::unordered_map<uint64, int32> edgeNet;
    const size_t triCount = half.mesh.Indices.size() / 3u;
    edgeNet.reserve(triCount);

    for (size_t t = 0u; t < triCount; ++t)
    {
        const uint32 w[3] = {
            half.weldIds[t * 3u + 0u],
            half.weldIds[t * 3u + 1u],
            half.weldIds[t * 3u + 2u],
        };
        for (uint32 e = 0u; e < 3u; ++e)
        {
            const uint32 u = w[e];
            const uint32 v = w[(e + 1u) % 3u];
            if (u >= isOnPlane.size() || v >= isOnPlane.size())
                continue;
            if (isOnPlane[u] == 0u || isOnPlane[v] == 0u || u == v)
                continue;
            const uint64 key = MakeUndirectedEdgeKey(u, v);
            edgeNet[key] += (u < v) ? 1 : -1;
        }
    }

    // Build outgoing adjacency for reversed unpaired boundary edges (which wind CCW in cap basis).
    std::unordered_map<uint32, std::vector<uint32>> outgoing;
    for (const auto& [key, net] : edgeNet)
    {
        if (net == 0)
            continue;
        const uint32 lo = static_cast<uint32>(key >> 32u);
        const uint32 hi = static_cast<uint32>(key & 0xFFFFFFFFu);
        const uint32 capFrom = (net > 0) ? hi : lo;
        const uint32 capTo = (net > 0) ? lo : hi;
        const int32 count = std::abs(net);
        auto& list = outgoing[capFrom];
        for (int32 c = 0; c < count; ++c)
            list.push_back(capTo);
    }

    if (outgoing.empty())
        return 0.0f;

    Vector3 uAxis, vAxis;
    BuildOrthonormalBasis(capNormal, uAxis, vAxis);

    std::vector<Point2D> pts2D(canonPositions.size());
    for (const auto& [vtx, neighbors] : outgoing)
    {
        const Vector3 rel = canonPositions[vtx] - planePoint;
        pts2D[vtx] = Point2D{
            static_cast<double>(Vector3::Dot(rel, uAxis)),
            static_cast<double>(Vector3::Dot(rel, vAxis)),
        };
        for (const uint32 nb : neighbors)
        {
            const Vector3 relNb = canonPositions[nb] - planePoint;
            pts2D[nb] = Point2D{
                static_cast<double>(Vector3::Dot(relNb, uAxis)),
                static_cast<double>(Vector3::Dot(relNb, vAxis)),
            };
        }
    }

    // Stitch directed edges into simple closed loops.
    size_t totalEdges = 0u;
    for (const auto& [vtx, neighbors] : outgoing)
    {
        (void)vtx;
        totalEdges += neighbors.size();
    }

    std::vector<std::vector<uint32>> loops;
    for (auto& [startVtx, startList] : outgoing)
    {
        while (!startList.empty())
        {
            std::vector<uint32> loop;
            const uint32 origin = startVtx;
            uint32 prev = origin;
            uint32 curr = startList.back();
            startList.pop_back();
            loop.push_back(origin);

            size_t guard = totalEdges + 16u;
            while (curr != origin && guard-- > 0u)
            {
                loop.push_back(curr);
                auto it = outgoing.find(curr);
                if (it == outgoing.end() || it->second.empty())
                    break;

                auto& candList = it->second;
                size_t chosenIdx = 0u;
                if (candList.size() > 1u)
                {
                    // Pick smallest interior angle on the left side of incoming edge prev -> curr.
                    const double backX = pts2D[prev].x - pts2D[curr].x;
                    const double backY = pts2D[prev].y - pts2D[curr].y;
                    const double backAngle = std::atan2(backY, backX);
                    double bestInteriorAngle = std::numeric_limits<double>::max();
                    for (size_t i = 0u; i < candList.size(); ++i)
                    {
                        const uint32 next = candList[i];
                        const double outX = pts2D[next].x - pts2D[curr].x;
                        const double outY = pts2D[next].y - pts2D[curr].y;
                        const double outAngle = std::atan2(outY, outX);
                        // Clockwise sweep from backAngle to outAngle lies in (0, 2*pi].
                        double cwAngle = backAngle - outAngle;
                        while (cwAngle <= 0.0)
                            cwAngle += 2.0 * kPi;
                        while (cwAngle > 2.0 * kPi)
                            cwAngle -= 2.0 * kPi;
                        if (cwAngle < bestInteriorAngle)
                        {
                            bestInteriorAngle = cwAngle;
                            chosenIdx = i;
                        }
                    }
                }

                const uint32 next = candList[chosenIdx];
                candList.erase(candList.begin() + static_cast<std::ptrdiff_t>(chosenIdx));
                prev = curr;
                curr = next;
            }

            if (loop.size() >= 3u)
                loops.push_back(std::move(loop));
        }
    }

    struct LoopInfo
    {
        std::vector<uint32> verts;
        double absArea = 0.0;
        std::vector<std::vector<uint32>> holes;
    };

    std::vector<LoopInfo> outers;
    std::vector<std::vector<uint32>> holes;
    std::vector<std::vector<uint32>> fallbackLoops;
    for (std::vector<uint32>& loop : loops)
    {
        const double area = SignedLoopArea2D(loop, pts2D);
        if (area > 1.0e-12)
            outers.push_back(LoopInfo{std::move(loop), area, {}});
        else if (area < -1.0e-12)
            holes.push_back(std::move(loop));
        else
            fallbackLoops.push_back(std::move(loop));
    }

    // Assign each hole to its smallest enclosing outer loop; preserve any unenclosed sliver loop.
    for (std::vector<uint32>& hole : holes)
    {
        if (hole.empty())
            continue;
        const Point2D& sample = pts2D[hole[0]];
        size_t bestOuter = outers.size();
        double bestArea = std::numeric_limits<double>::max();
        for (size_t i = 0u; i < outers.size(); ++i)
        {
            if (outers[i].absArea < bestArea && PointInPolygon2D(sample, outers[i].verts, pts2D))
            {
                bestArea = outers[i].absArea;
                bestOuter = i;
            }
        }
        if (bestOuter < outers.size())
            outers[bestOuter].holes.push_back(std::move(hole));
        else
            fallbackLoops.push_back(std::move(hole));
    }

    double totalCapArea = 0.0;
    auto emitCapTris = [&](const std::vector<CapTri>& tris)
    {
        for (const CapTri& tri : tris)
        {
            const Vector3& pa = canonPositions[tri.a];
            const Vector3& pb = canonPositions[tri.b];
            const Vector3& pc = canonPositions[tri.c];

            const Vector2 uva(
                static_cast<float32>(pts2D[tri.a].x) * interiorUvScale,
                static_cast<float32>(pts2D[tri.a].y) * interiorUvScale);
            const Vector2 uvb(
                static_cast<float32>(pts2D[tri.b].x) * interiorUvScale,
                static_cast<float32>(pts2D[tri.b].y) * interiorUvScale);
            const Vector2 uvc(
                static_cast<float32>(pts2D[tri.c].x) * interiorUvScale,
                static_cast<float32>(pts2D[tri.c].y) * interiorUvScale);

            half.AddTriangle(
                SliceVertex{pa, capNormal, uva, tri.a},
                SliceVertex{pb, capNormal, uvb, tri.b},
                SliceVertex{pc, capNormal, uvc, tri.c});

            const Vector3 e1 = pb - pa;
            const Vector3 e2 = pc - pa;
            totalCapArea += 0.5 * static_cast<double>(Vector3::Cross(e1, e2).Length());
        }
    };

    for (LoopInfo& outer : outers)
    {
        // Sort holes by rightmost vertex X descending before bridging.
        std::sort(
            outer.holes.begin(),
            outer.holes.end(),
            [&pts2D](const std::vector<uint32>& a, const std::vector<uint32>& b)
            {
                double maxXa = std::numeric_limits<double>::lowest();
                for (const uint32 id : a)
                    maxXa = std::max(maxXa, pts2D[id].x);
                double maxXb = std::numeric_limits<double>::lowest();
                for (const uint32 id : b)
                    maxXb = std::max(maxXb, pts2D[id].x);
                return maxXa > maxXb;
            });

        for (const std::vector<uint32>& hole : outer.holes)
            MergeHoleIntoOuter(outer.verts, hole, pts2D);

        std::vector<CapTri> tris;
        TriangulateSimplePolygon2D(std::move(outer.verts), pts2D, tris);
        emitCapTris(tris);
    }

    // Never leave sliver/unenclosed boundary loops open.
    for (const std::vector<uint32>& loop : fallbackLoops)
    {
        std::vector<CapTri> tris;
        EmitLoopFan(loop, tris);
        emitCapTris(tris);
    }

    return static_cast<float32>(totalCapArea);
}

bool RayIntersectsTriangle(
    const Vector3& origin,
    const Vector3& dir,
    const Vector3& v0,
    const Vector3& v1,
    const Vector3& v2,
    float32& outT)
{
    constexpr float32 kRayEps = 1.0e-7f;
    const Vector3 e1 = v1 - v0;
    const Vector3 e2 = v2 - v0;
    const Vector3 h = Vector3::Cross(dir, e2);
    const float32 a = Vector3::Dot(e1, h);
    if (std::abs(a) < kRayEps)
        return false;

    const float32 f = 1.0f / a;
    const Vector3 s = origin - v0;
    const float32 u = f * Vector3::Dot(s, h);
    if (u < -1.0e-6f || u > 1.0f + 1.0e-6f)
        return false;

    const Vector3 q = Vector3::Cross(s, e1);
    const float32 v = f * Vector3::Dot(dir, q);
    if (v < -1.0e-6f || u + v > 1.0f + 1.0e-6f)
        return false;

    const float32 t = f * Vector3::Dot(e2, q);
    if (t > kRayEps)
    {
        outT = t;
        return true;
    }
    return false;
}

bool PointInClosedMesh(const FractureTriangleMesh& mesh, const Vector3& point)
{
    static const Vector3 kDirections[3] = {
        NormalizeSafe(Vector3(0.731f, 0.517f, 0.445f), Vector3(1.0f, 0.0f, 0.0f)),
        NormalizeSafe(Vector3(-0.413f, 0.809f, 0.418f), Vector3(0.0f, 1.0f, 0.0f)),
        NormalizeSafe(Vector3(0.293f, -0.587f, 0.755f), Vector3(0.0f, 0.0f, 1.0f)),
    };

    const size_t triCount = mesh.Indices.size() / 3u;
    int32 insideVotes = 0;

    for (const Vector3& dir : kDirections)
    {
        std::vector<float32> hits;
        for (size_t t = 0u; t < triCount; ++t)
        {
            const uint32 i0 = mesh.Indices[t * 3u + 0u];
            const uint32 i1 = mesh.Indices[t * 3u + 1u];
            const uint32 i2 = mesh.Indices[t * 3u + 2u];
            if (i0 >= mesh.Positions.size() || i1 >= mesh.Positions.size() || i2 >= mesh.Positions.size())
                continue;
            float32 hitT = 0.0f;
            if (RayIntersectsTriangle(point, dir, mesh.Positions[i0], mesh.Positions[i1], mesh.Positions[i2], hitT))
                hits.push_back(hitT);
        }

        // Deduplicate near-identical hit distances from shared triangle edges.
        std::sort(hits.begin(), hits.end());
        uint32 uniqueHits = 0u;
        float32 lastT = -1.0f;
        for (const float32 ht : hits)
        {
            if (uniqueHits == 0u || ht - lastT > 1.0e-4f)
            {
                ++uniqueHits;
                lastT = ht;
            }
        }
        if ((uniqueHits & 1u) != 0u)
            ++insideVotes;
    }

    return insideVotes >= 2;
}

void ComputeMeshVolumeAndCentroid(
    const FractureTriangleMesh& mesh,
    float32& outVolume,
    Vector3& outCentroid)
{
    outVolume = 0.0f;
    outCentroid = Vector3(0.0f, 0.0f, 0.0f);
    if (mesh.Positions.empty() || mesh.Indices.size() < 3u)
        return;

    const Vector3 ref = mesh.Positions[0];
    double volSum = 0.0;
    double cx = 0.0;
    double cy = 0.0;
    double cz = 0.0;

    const size_t triCount = mesh.Indices.size() / 3u;
    for (size_t t = 0u; t < triCount; ++t)
    {
        const uint32 i0 = mesh.Indices[t * 3u + 0u];
        const uint32 i1 = mesh.Indices[t * 3u + 1u];
        const uint32 i2 = mesh.Indices[t * 3u + 2u];
        if (i0 >= mesh.Positions.size() || i1 >= mesh.Positions.size() || i2 >= mesh.Positions.size())
            continue;

        const Vector3& p0 = mesh.Positions[i0];
        const Vector3& p1 = mesh.Positions[i1];
        const Vector3& p2 = mesh.Positions[i2];
        const double ax = static_cast<double>(p0.x - ref.x);
        const double ay = static_cast<double>(p0.y - ref.y);
        const double az = static_cast<double>(p0.z - ref.z);
        const double bx = static_cast<double>(p1.x - ref.x);
        const double by = static_cast<double>(p1.y - ref.y);
        const double bz = static_cast<double>(p1.z - ref.z);
        const double ex = static_cast<double>(p2.x - ref.x);
        const double ey = static_cast<double>(p2.y - ref.y);
        const double ez = static_cast<double>(p2.z - ref.z);

        const double crossX = by * ez - bz * ey;
        const double crossY = bz * ex - bx * ez;
        const double crossZ = bx * ey - by * ex;
        const double tetVol = (ax * crossX + ay * crossY + az * crossZ) / 6.0;
        volSum += tetVol;
        cx += tetVol * (ax + bx + ex) * 0.25;
        cy += tetVol * (ay + by + ey) * 0.25;
        cz += tetVol * (az + bz + ez) * 0.25;
    }

    outVolume = static_cast<float32>(volSum);
    if (std::abs(volSum) > 1.0e-12)
    {
        outCentroid = Vector3(
            ref.x + static_cast<float32>(cx / volSum),
            ref.y + static_cast<float32>(cy / volSum),
            ref.z + static_cast<float32>(cz / volSum));
    }
    else
    {
        Vector3 bMin, bMax;
        ComputeMeshBounds(mesh, bMin, bMax);
        outCentroid = (bMin + bMax) * 0.5f;
    }
}

FracturePieceMesh ConvertToFracturePieceMesh(const FractureTriangleMesh& mesh)
{
    FracturePieceMesh piece{};
    float32 signedVol = 0.0f;
    Vector3 centroid{};
    ComputeMeshVolumeAndCentroid(mesh, signedVol, centroid);

    piece.volume = std::abs(signedVol);
    piece.centroid = centroid;
    piece.vertices.reserve(mesh.Positions.size());
    piece.indices = mesh.Indices;

    Vector3 localMin(
        std::numeric_limits<float32>::max(),
        std::numeric_limits<float32>::max(),
        std::numeric_limits<float32>::max());
    Vector3 localMax(
        std::numeric_limits<float32>::lowest(),
        std::numeric_limits<float32>::lowest(),
        std::numeric_limits<float32>::lowest());

    for (const Vector3& p : mesh.Positions)
    {
        const Vector3 local = p - centroid;
        piece.vertices.push_back(local);
        localMin.x = std::min(localMin.x, local.x);
        localMin.y = std::min(localMin.y, local.y);
        localMin.z = std::min(localMin.z, local.z);
        localMax.x = std::max(localMax.x, local.x);
        localMax.y = std::max(localMax.y, local.y);
        localMax.z = std::max(localMax.z, local.z);
    }

    if (!mesh.Positions.empty())
        piece.halfExtents = (localMax - localMin) * 0.5f;
    return piece;
}

std::vector<FractureTriangleMesh> SplitConnectedComponents(const FractureTriangleMesh& mesh, const float32 weldEps)
{
    std::vector<FractureTriangleMesh> components;
    const size_t triCount = mesh.Indices.size() / 3u;
    if (triCount == 0u)
        return components;

    std::vector<uint32> weldIds;
    std::vector<Vector3> canonPos;
    WeldPositions(mesh.Positions, weldEps, weldIds, canonPos);

    std::vector<std::vector<uint32>> vertTris(canonPos.size());
    for (size_t t = 0u; t < triCount; ++t)
    {
        const uint32 ti = static_cast<uint32>(t);
        for (uint32 c = 0u; c < 3u; ++c)
        {
            const uint32 idx = mesh.Indices[t * 3u + c];
            if (idx < weldIds.size())
                vertTris[weldIds[idx]].push_back(ti);
        }
    }

    std::vector<uint8> visitedTri(triCount, 0u);
    std::queue<uint32> queue;
    const bool hasNormals = (mesh.Normals.size() == mesh.Positions.size());
    const bool hasUVs = (mesh.UVs.size() == mesh.Positions.size());

    for (size_t root = 0u; root < triCount; ++root)
    {
        if (visitedTri[root] != 0u)
            continue;

        std::vector<uint32> compTris;
        queue.push(static_cast<uint32>(root));
        visitedTri[root] = 1u;

        while (!queue.empty())
        {
            const uint32 t = queue.front();
            queue.pop();
            compTris.push_back(t);

            for (uint32 c = 0u; c < 3u; ++c)
            {
                const uint32 idx = mesh.Indices[static_cast<size_t>(t) * 3u + c];
                if (idx >= weldIds.size())
                    continue;
                for (const uint32 adj : vertTris[weldIds[idx]])
                {
                    if (visitedTri[adj] == 0u)
                    {
                        visitedTri[adj] = 1u;
                        queue.push(adj);
                    }
                }
            }
        }

        if (compTris.size() == triCount)
        {
            components.push_back(mesh);
            return components;
        }

        FractureTriangleMesh comp{};
        comp.Positions.reserve(compTris.size() * 3u);
        comp.Normals.reserve(compTris.size() * 3u);
        comp.UVs.reserve(compTris.size() * 3u);
        comp.Indices.reserve(compTris.size() * 3u);

        std::unordered_map<uint32, uint32> remap;
        for (const uint32 t : compTris)
        {
            for (uint32 c = 0u; c < 3u; ++c)
            {
                const uint32 oldIdx = mesh.Indices[static_cast<size_t>(t) * 3u + c];
                if (oldIdx >= mesh.Positions.size())
                    continue;
                auto it = remap.find(oldIdx);
                uint32 newIdx = 0u;
                if (it == remap.end())
                {
                    newIdx = static_cast<uint32>(comp.Positions.size());
                    remap.emplace(oldIdx, newIdx);
                    comp.Positions.push_back(mesh.Positions[oldIdx]);
                    comp.Normals.push_back(hasNormals ? mesh.Normals[oldIdx] : Vector3(0.0f, 1.0f, 0.0f));
                    comp.UVs.push_back(hasUVs ? mesh.UVs[oldIdx] : Vector2(0.0f, 0.0f));
                }
                else
                {
                    newIdx = it->second;
                }
                comp.Indices.push_back(newIdx);
            }
        }
        components.push_back(std::move(comp));
    }

    return components;
}

struct ContactFacePatch
{
    float32 area = 0.0f;
    Vector3 minBounds{};
    Vector3 maxBounds{};
};

ContactFacePatch ComputeContactPatchOnPlane(
    const FractureTriangleMesh& mesh,
    const Vector3& planePoint,
    const Vector3& outwardNormal,
    const float32 planeEps)
{
    ContactFacePatch patch{};
    patch.minBounds = Vector3(
        std::numeric_limits<float32>::max(),
        std::numeric_limits<float32>::max(),
        std::numeric_limits<float32>::max());
    patch.maxBounds = Vector3(
        std::numeric_limits<float32>::lowest(),
        std::numeric_limits<float32>::lowest(),
        std::numeric_limits<float32>::lowest());

    double areaSum = 0.0;
    const size_t triCount = mesh.Indices.size() / 3u;
    for (size_t t = 0u; t < triCount; ++t)
    {
        const uint32 i0 = mesh.Indices[t * 3u + 0u];
        const uint32 i1 = mesh.Indices[t * 3u + 1u];
        const uint32 i2 = mesh.Indices[t * 3u + 2u];
        if (i0 >= mesh.Positions.size() || i1 >= mesh.Positions.size() || i2 >= mesh.Positions.size())
            continue;

        const Vector3& a = mesh.Positions[i0];
        const Vector3& b = mesh.Positions[i1];
        const Vector3& c = mesh.Positions[i2];

        const float32 da = std::abs(Vector3::Dot(a - planePoint, outwardNormal));
        const float32 db = std::abs(Vector3::Dot(b - planePoint, outwardNormal));
        const float32 dc = std::abs(Vector3::Dot(c - planePoint, outwardNormal));
        if (da > planeEps || db > planeEps || dc > planeEps)
            continue;

        const Vector3 cross = Vector3::Cross(b - a, c - a);
        const float32 crossLen = cross.Length();
        if (crossLen <= 1.0e-10f)
            continue;
        const float32 align = Vector3::Dot(cross / crossLen, outwardNormal);
        if (align < 0.98f)
            continue;

        areaSum += 0.5 * static_cast<double>(crossLen);
        for (const Vector3* p : {&a, &b, &c})
        {
            patch.minBounds.x = std::min(patch.minBounds.x, p->x);
            patch.minBounds.y = std::min(patch.minBounds.y, p->y);
            patch.minBounds.z = std::min(patch.minBounds.z, p->z);
            patch.maxBounds.x = std::max(patch.maxBounds.x, p->x);
            patch.maxBounds.y = std::max(patch.maxBounds.y, p->y);
            patch.maxBounds.z = std::max(patch.maxBounds.z, p->z);
        }
    }

    patch.area = static_cast<float32>(areaSum);
    return patch;
}

bool AabbsOverlap(const Vector3& minA, const Vector3& maxA, const Vector3& minB, const Vector3& maxB, const float32 eps)
{
    return (minA.x <= maxB.x + eps && maxA.x >= minB.x - eps) &&
           (minA.y <= maxB.y + eps && maxA.y >= minB.y - eps) &&
           (minA.z <= maxB.z + eps && maxA.z >= minB.z - eps);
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

float32 ComputeSignedMeshVolume(const FractureTriangleMesh& mesh)
{
    float32 volume = 0.0f;
    Vector3 unusedCentroid{};
    ComputeMeshVolumeAndCentroid(mesh, volume, unusedCentroid);
    return volume;
}

bool IsMeshClosedWatertight(const FractureTriangleMesh& mesh, const float32 epsilon)
{
    if (mesh.Positions.empty() || mesh.Indices.size() < 12u || (mesh.Indices.size() % 3u) != 0u)
        return false;

    std::vector<uint32> weldIds;
    std::vector<Vector3> canonPos;
    WeldPositions(mesh.Positions, epsilon, weldIds, canonPos);

    std::unordered_map<uint64, int32> edgeBalance;
    const size_t triCount = mesh.Indices.size() / 3u;
    edgeBalance.reserve(triCount * 2u);
    uint32 validTris = 0u;

    for (size_t t = 0u; t < triCount; ++t)
    {
        const uint32 i0 = mesh.Indices[t * 3u + 0u];
        const uint32 i1 = mesh.Indices[t * 3u + 1u];
        const uint32 i2 = mesh.Indices[t * 3u + 2u];
        if (i0 >= weldIds.size() || i1 >= weldIds.size() || i2 >= weldIds.size())
            return false;

        const uint32 w0 = weldIds[i0];
        const uint32 w1 = weldIds[i1];
        const uint32 w2 = weldIds[i2];
        if (w0 == w1 || w1 == w2 || w2 == w0)
            continue;

        ++validTris;
        const uint32 verts[3] = {w0, w1, w2};
        for (uint32 e = 0u; e < 3u; ++e)
        {
            const uint32 u = verts[e];
            const uint32 v = verts[(e + 1u) % 3u];
            const uint64 key = MakeUndirectedEdgeKey(u, v);
            edgeBalance[key] += (u < v) ? 1 : -1;
        }
    }

    if (validTris < 4u)
        return false;

    for (const auto& [key, balance] : edgeBalance)
    {
        (void)key;
        if (balance != 0)
            return false;
    }

    return true;
}

MeshSliceResult SliceClosedMeshByPlane(
    const FractureTriangleMesh& mesh,
    const Vector3& planePoint,
    const Vector3& planeNormal,
    const float32 interiorUvScale)
{
    MeshSliceResult result{};

    if (mesh.Positions.empty() || mesh.Indices.size() < 3u || (mesh.Indices.size() % 3u) != 0u)
        return result;

    const float32 nLenSq = planeNormal.LengthSquared();
    if (nLenSq <= 1.0e-12f)
    {
        result.Positive = mesh;
        return result;
    }
    const Vector3 normal = planeNormal * (1.0f / std::sqrt(nLenSq));

    Vector3 bMin, bMax;
    ComputeMeshBounds(mesh, bMin, bMax);
    const float32 diag = (bMax - bMin).Length();
    const float32 weldEps = std::clamp(diag * 1.0e-6f, 1.0e-6f, 1.0e-4f);
    const float32 planeEps = std::clamp(diag * 1.0e-5f, 1.0e-6f, 1.0e-4f);

    std::vector<uint32> inputWeldIds;
    std::vector<Vector3> canonPositions;
    WeldPositions(mesh.Positions, weldEps, inputWeldIds, canonPositions);

    const size_t uniqueCount = canonPositions.size();
    std::vector<float32> signedDist(uniqueCount, 0.0f);
    std::vector<int32> sides(uniqueCount, 0);
    std::vector<uint8> isOnPlane(uniqueCount, 0u);

    bool anyPos = false;
    bool anyNeg = false;
    for (size_t w = 0u; w < uniqueCount; ++w)
    {
        const float32 d = Vector3::Dot(canonPositions[w] - planePoint, normal);
        if (d > planeEps)
        {
            signedDist[w] = d;
            sides[w] = 1;
            anyPos = true;
        }
        else if (d < -planeEps)
        {
            signedDist[w] = d;
            sides[w] = -1;
            anyNeg = true;
        }
        else
        {
            signedDist[w] = 0.0f;
            sides[w] = 0;
            isOnPlane[w] = 1u;
            canonPositions[w] = canonPositions[w] - normal * d;
        }
    }

    if (!anyNeg)
    {
        result.Positive = mesh;
        result.DidSlice = false;
        return result;
    }
    if (!anyPos)
    {
        result.Negative = mesh;
        result.DidSlice = false;
        return result;
    }

    const bool hasNormals = (mesh.Normals.size() == mesh.Positions.size());
    const bool hasUVs = (mesh.UVs.size() == mesh.Positions.size());

    std::unordered_map<uint64, uint32> edgeSplitCache;
    auto getOrCreateSplitVertex = [&](const SliceVertex& a, const SliceVertex& b) -> SliceVertex
    {
        const uint32 lo = std::min(a.weldId, b.weldId);
        const uint32 hi = std::max(a.weldId, b.weldId);
        const uint64 key = MakeUndirectedEdgeKey(lo, hi);

        const float32 dLo = signedDist[lo];
        const float32 dHi = signedDist[hi];
        const float32 denom = dLo - dHi;
        const float32 tCanon = (std::abs(denom) > 1.0e-12f) ? Math::Clamp01(dLo / denom) : 0.5f;

        uint32 splitWeldId = 0u;
        auto it = edgeSplitCache.find(key);
        if (it == edgeSplitCache.end())
        {
            Vector3 hitPos = Mathematics::Lerp(canonPositions[lo], canonPositions[hi], tCanon);
            const float32 err = Vector3::Dot(hitPos - planePoint, normal);
            hitPos = hitPos - normal * err;

            splitWeldId = static_cast<uint32>(canonPositions.size());
            canonPositions.push_back(hitPos);
            signedDist.push_back(0.0f);
            sides.push_back(0);
            isOnPlane.push_back(1u);
            edgeSplitCache.emplace(key, splitWeldId);
        }
        else
        {
            splitWeldId = it->second;
        }

        const float32 tAttr = (a.weldId == lo) ? tCanon : (1.0f - tCanon);
        const Vector3 nInterp = NormalizeSafe(Mathematics::Lerp(a.normal, b.normal, tAttr), normal);
        const Vector2 uvInterp(
            a.uv.x + (b.uv.x - a.uv.x) * tAttr,
            a.uv.y + (b.uv.y - a.uv.y) * tAttr);
        return SliceVertex{canonPositions[splitWeldId], nInterp, uvInterp, splitWeldId};
    };

    HalfMeshBuilder posBuilder{};
    HalfMeshBuilder negBuilder{};
    const size_t triCount = mesh.Indices.size() / 3u;
    posBuilder.mesh.Positions.reserve(triCount * 3u);
    negBuilder.mesh.Positions.reserve(triCount * 3u);

    for (size_t t = 0u; t < triCount; ++t)
    {
        const uint32 i0 = mesh.Indices[t * 3u + 0u];
        const uint32 i1 = mesh.Indices[t * 3u + 1u];
        const uint32 i2 = mesh.Indices[t * 3u + 2u];
        if (i0 >= mesh.Positions.size() || i1 >= mesh.Positions.size() || i2 >= mesh.Positions.size())
            continue;

        const uint32 w0 = inputWeldIds[i0];
        const uint32 w1 = inputWeldIds[i1];
        const uint32 w2 = inputWeldIds[i2];
        if (w0 == w1 || w1 == w2 || w2 == w0)
            continue;

        const Vector3& p0 = canonPositions[w0];
        const Vector3& p1 = canonPositions[w1];
        const Vector3& p2 = canonPositions[w2];
        const Vector3 faceCross = Vector3::Cross(p1 - p0, p2 - p0);
        const Vector3 faceNormal = NormalizeSafe(faceCross, normal);

        SliceVertex v[3] = {
            SliceVertex{p0, hasNormals ? mesh.Normals[i0] : faceNormal, hasUVs ? mesh.UVs[i0] : Vector2(0.0f, 0.0f), w0},
            SliceVertex{p1, hasNormals ? mesh.Normals[i1] : faceNormal, hasUVs ? mesh.UVs[i1] : Vector2(0.0f, 0.0f), w1},
            SliceVertex{p2, hasNormals ? mesh.Normals[i2] : faceNormal, hasUVs ? mesh.UVs[i2] : Vector2(0.0f, 0.0f), w2},
        };
        const int32 s[3] = {sides[w0], sides[w1], sides[w2]};

        const int32 posCount = (s[0] > 0 ? 1 : 0) + (s[1] > 0 ? 1 : 0) + (s[2] > 0 ? 1 : 0);
        const int32 negCount = (s[0] < 0 ? 1 : 0) + (s[1] < 0 ? 1 : 0) + (s[2] < 0 ? 1 : 0);

        if (posCount > 0 && negCount == 0)
        {
            posBuilder.AddTriangle(v[0], v[1], v[2]);
            continue;
        }
        if (negCount > 0 && posCount == 0)
        {
            negBuilder.AddTriangle(v[0], v[1], v[2]);
            continue;
        }
        if (posCount == 0 && negCount == 0)
        {
            // Coplanar triangle: route to the side for which it already faces outward.
            if (Vector3::Dot(faceNormal, normal) > 0.0f)
                negBuilder.AddTriangle(v[0], v[1], v[2]);
            else
                posBuilder.AddTriangle(v[0], v[1], v[2]);
            continue;
        }

        // Triangle strictly straddles the plane (posCount >= 1 && negCount >= 1).
        if (posCount == 1 && negCount == 1)
        {
            // One vertex sits on the plane; rotate so v0 is on-plane.
            uint32 r0 = 0u;
            if (s[1] == 0)
                r0 = 1u;
            else if (s[2] == 0)
                r0 = 2u;
            const uint32 r1 = (r0 + 1u) % 3u;
            const uint32 r2 = (r0 + 2u) % 3u;

            const SliceVertex m = getOrCreateSplitVertex(v[r1], v[r2]);
            if (s[r1] > 0)
            {
                posBuilder.AddTriangle(v[r0], v[r1], m);
                negBuilder.AddTriangle(v[r0], m, v[r2]);
            }
            else
            {
                negBuilder.AddTriangle(v[r0], v[r1], m);
                posBuilder.AddTriangle(v[r0], m, v[r2]);
            }
        }
        else
        {
            // One lone vertex on one side, two on the opposite side; rotate so v0 is lone.
            const bool loneIsPos = (posCount == 1);
            uint32 r0 = 0u;
            if (loneIsPos)
            {
                if (s[1] > 0)
                    r0 = 1u;
                else if (s[2] > 0)
                    r0 = 2u;
            }
            else
            {
                if (s[1] < 0)
                    r0 = 1u;
                else if (s[2] < 0)
                    r0 = 2u;
            }
            const uint32 r1 = (r0 + 1u) % 3u;
            const uint32 r2 = (r0 + 2u) % 3u;

            const SliceVertex m1 = getOrCreateSplitVertex(v[r0], v[r1]);
            const SliceVertex m2 = getOrCreateSplitVertex(v[r0], v[r2]);

            HalfMeshBuilder& loneBuilder = loneIsPos ? posBuilder : negBuilder;
            HalfMeshBuilder& pairBuilder = loneIsPos ? negBuilder : posBuilder;

            loneBuilder.AddTriangle(v[r0], m1, m2);
            pairBuilder.AddTriangle(m1, v[r1], v[r2]);
            pairBuilder.AddTriangle(m1, v[r2], m2);
        }
    }

    if (posBuilder.mesh.Indices.empty())
    {
        result.Negative = mesh;
        result.DidSlice = false;
        return result;
    }
    if (negBuilder.mesh.Indices.empty())
    {
        result.Positive = mesh;
        result.DidSlice = false;
        return result;
    }

    const float32 posCapArea = CapHalfMesh(posBuilder, canonPositions, isOnPlane, planePoint, normal * -1.0f, interiorUvScale);
    const float32 negCapArea = CapHalfMesh(negBuilder, canonPositions, isOnPlane, planePoint, normal, interiorUvScale);

    result.Positive = std::move(posBuilder.mesh);
    result.Negative = std::move(negBuilder.mesh);
    result.CutArea = std::max(posCapArea, negCapArea);
    result.DidSlice = true;
    return result;
}

GeometryCollectionAsset BuildVoronoiMeshCollection(
    const FractureTriangleMesh& sourceMesh,
    const VoronoiMeshFractureDesc& desc)
{
    GeometryCollectionAsset asset{};
    asset.density = kDefaultMeshDensity;
    asset.baseDamageThreshold = kDefaultMeshDamageThreshold;

    if (sourceMesh.Positions.empty() || sourceMesh.Indices.size() < 12u || desc.CellCount == 0u)
        return asset;

    const float32 sourceVol = std::abs(ComputeSignedMeshVolume(sourceMesh));
    if (sourceVol <= desc.MinCellVolume)
        return asset;

    if (desc.CellCount == 1u)
    {
        FracturePieceMesh single = ConvertToFracturePieceMesh(sourceMesh);
        if (single.volume >= desc.MinCellVolume)
        {
            asset.pieces.push_back(std::move(single));
            asset.anchoredFlags.push_back(0u);
        }
        return asset;
    }

    Vector3 bMin, bMax;
    ComputeMeshBounds(sourceMesh, bMin, bMax);
    const Vector3 span = bMax - bMin;
    const float32 diag = span.Length();
    if (diag <= 1.0e-6f)
        return asset;

    const float32 weldEps = std::clamp(diag * 1.0e-6f, 1.0e-6f, 1.0e-4f);
    const float32 planeEps = std::clamp(diag * 2.0e-4f, 1.0e-5f, 1.0e-3f);

    // Deterministic interior seed sampling via rejection against closed-mesh ray parity test.
    const uint32 targetCount = desc.CellCount;
    std::vector<Vector3> seeds;
    seeds.reserve(targetCount);

    uint64 rng = (static_cast<uint64>(desc.Seed) << 32u) | 0x9E3779B9ULL;
    float32 minSeedDistSq = (diag * diag) / static_cast<float32>(std::max(targetCount * 4u, 4u));
    const uint32 maxAttempts = targetCount * 256u;

    for (uint32 attempt = 0u; attempt < maxAttempts && seeds.size() < targetCount; ++attempt)
    {
        if (attempt > 0u && (attempt % (targetCount * 32u)) == 0u)
            minSeedDistSq *= 0.25f;

        const Vector3 candidate(
            bMin.x + (0.02f + 0.96f * NextFloat01(rng)) * span.x,
            bMin.y + (0.02f + 0.96f * NextFloat01(rng)) * span.y,
            bMin.z + (0.02f + 0.96f * NextFloat01(rng)) * span.z);

        bool tooClose = false;
        for (const Vector3& existing : seeds)
        {
            if ((candidate - existing).LengthSquared() < minSeedDistSq)
            {
                tooClose = true;
                break;
            }
        }
        if (tooClose)
            continue;

        if (PointInClosedMesh(sourceMesh, candidate))
            seeds.push_back(candidate);
    }

    // Fallback if a very thin shell prevented filling all seeds via rejection sampling.
    if (seeds.size() < targetCount)
    {
        const size_t triCount = sourceMesh.Indices.size() / 3u;
        const float32 inwardStep = std::max(diag * 0.01f, 1.0e-3f);
        for (uint32 attempt = 0u; attempt < targetCount * 16u && seeds.size() < targetCount; ++attempt)
        {
            const size_t tri = static_cast<size_t>(NextFloat01(rng) * static_cast<float32>(triCount)) % triCount;
            const Vector3& a = sourceMesh.Positions[sourceMesh.Indices[tri * 3u + 0u]];
            const Vector3& b = sourceMesh.Positions[sourceMesh.Indices[tri * 3u + 1u]];
            const Vector3& c = sourceMesh.Positions[sourceMesh.Indices[tri * 3u + 2u]];
            const Vector3 triNormal = NormalizeSafe(Vector3::Cross(b - a, c - a), Vector3(0.0f, 1.0f, 0.0f));
            const Vector3 candidate = (a + b + c) * (1.0f / 3.0f) - triNormal * inwardStep;

            bool tooClose = false;
            for (const Vector3& existing : seeds)
            {
                if ((candidate - existing).LengthSquared() < 1.0e-6f)
                {
                    tooClose = true;
                    break;
                }
            }
            if (!tooClose && PointInClosedMesh(sourceMesh, candidate))
                seeds.push_back(candidate);
        }
    }

    if (seeds.empty())
        return asset;

    struct ClipPlaneRecord
    {
        uint32 neighborSeed = 0u;
        Vector3 point{};
        Vector3 normal{};
    };

    struct PieceRecord
    {
        uint32 seedIndex = 0u;
        FractureTriangleMesh mesh{};
        std::vector<ClipPlaneRecord> clipPlanes;
    };

    std::vector<PieceRecord> pieces;
    pieces.reserve(seeds.size());

    const uint32 seedCount = static_cast<uint32>(seeds.size());
    for (uint32 i = 0u; i < seedCount; ++i)
    {
        FractureTriangleMesh cellMesh = sourceMesh;
        std::vector<ClipPlaneRecord> activePlanes;
        bool validCell = true;

        for (uint32 j = 0u; j < seedCount; ++j)
        {
            if (i == j)
                continue;

            const Vector3 diff = seeds[j] - seeds[i];
            if (diff.LengthSquared() <= 1.0e-10f)
                continue;

            const Vector3 mid = (seeds[i] + seeds[j]) * 0.5f;
            const Vector3 n = NormalizeSafe(diff, Vector3(1.0f, 0.0f, 0.0f));
            MeshSliceResult slice = SliceClosedMeshByPlane(cellMesh, mid, n, desc.InteriorUvScale);

            if (slice.DidSlice)
            {
                cellMesh = std::move(slice.Negative);
                activePlanes.push_back(ClipPlaneRecord{j, mid, n});
            }
            else if (slice.Negative.Positions.empty())
            {
                validCell = false;
                break;
            }
        }

        if (!validCell || cellMesh.Indices.size() < 12u)
            continue;

        // Split disconnected islands (can occur when clipping concave meshes like L-shapes).
        std::vector<FractureTriangleMesh> components = SplitConnectedComponents(cellMesh, weldEps);
        for (FractureTriangleMesh& comp : components)
        {
            const float32 compVol = std::abs(ComputeSignedMeshVolume(comp));
            if (compVol < desc.MinCellVolume || comp.Indices.size() < 12u)
                continue;

            PieceRecord rec{};
            rec.seedIndex = i;
            rec.mesh = std::move(comp);
            rec.clipPlanes = activePlanes;
            pieces.push_back(std::move(rec));
        }
    }

    // Build exact piece-to-neighbor contact patches after all clipping is finalized.
    struct PieceNeighborPatch
    {
        uint32 pieceIdx = 0u;
        ContactFacePatch patch{};
    };
    std::unordered_map<uint64, std::vector<PieceNeighborPatch>> seedPairPatches;

    for (uint32 pIdx = 0u; pIdx < static_cast<uint32>(pieces.size()); ++pIdx)
    {
        const PieceRecord& rec = pieces[pIdx];
        for (const ClipPlaneRecord& cp : rec.clipPlanes)
        {
            const ContactFacePatch patch = ComputeContactPatchOnPlane(rec.mesh, cp.point, cp.normal, planeEps);
            if (patch.area < desc.BondAreaThreshold)
                continue;
            const uint64 dirKey = (static_cast<uint64>(rec.seedIndex) << 32u) | static_cast<uint64>(cp.neighborSeed);
            seedPairPatches[dirKey].push_back(PieceNeighborPatch{pIdx, patch});
        }
    }

    asset.pieces.reserve(pieces.size());
    asset.anchoredFlags.resize(pieces.size(), 0u);
    for (const PieceRecord& rec : pieces)
        asset.pieces.push_back(ConvertToFracturePieceMesh(rec.mesh));

    // Emit deduplicated structural connectivity edges between touching pieces.
    const float32 overlapEps = std::max(planeEps * 2.0f, 1.0e-3f);
    std::unordered_map<uint64, float32> pieceEdgeAreas;

    for (const auto& [dirKey, patchesAB] : seedPairPatches)
    {
        const uint32 seedA = static_cast<uint32>(dirKey >> 32u);
        const uint32 seedB = static_cast<uint32>(dirKey & 0xFFFFFFFFu);
        if (seedA >= seedB)
            continue;

        const uint64 revKey = (static_cast<uint64>(seedB) << 32u) | static_cast<uint64>(seedA);
        auto revIt = seedPairPatches.find(revKey);
        if (revIt == seedPairPatches.end())
            continue;

        for (const PieceNeighborPatch& pa : patchesAB)
        {
            for (const PieceNeighborPatch& pb : revIt->second)
            {
                if (pa.pieceIdx == pb.pieceIdx)
                    continue;
                if (!AabbsOverlap(pa.patch.minBounds, pa.patch.maxBounds, pb.patch.minBounds, pb.patch.maxBounds, overlapEps))
                    continue;

                const float32 area = std::min(pa.patch.area, pb.patch.area);
                if (area < desc.BondAreaThreshold)
                    continue;

                const uint64 pKey = MakeUndirectedEdgeKey(pa.pieceIdx, pb.pieceIdx);
                auto edgeIt = pieceEdgeAreas.find(pKey);
                if (edgeIt == pieceEdgeAreas.end())
                    pieceEdgeAreas.emplace(pKey, area);
                else
                    edgeIt->second = std::max(edgeIt->second, area);
            }
        }
    }

    asset.edges.reserve(pieceEdgeAreas.size());
    for (const auto& [pKey, area] : pieceEdgeAreas)
    {
        FractureConnectivityEdge edge{};
        edge.pieceA = static_cast<uint32>(pKey >> 32u);
        edge.pieceB = static_cast<uint32>(pKey & 0xFFFFFFFFu);
        edge.contactArea = area;
        edge.maxStrain = std::max(area * kDefaultMeshBondStrengthPerArea, asset.baseDamageThreshold * 0.25f);
        edge.broken = false;
        asset.edges.push_back(edge);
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
    m_Clusters.clear();
    m_NextDebrisIslandId = 1u;
    m_HasAnchors = false;
}

float32 GeometryCollectionInstance::ResolveClusterThreshold(const uint32 clusterId,
                                                            const uint32 level,
                                                            const float32 fallbackBase) const
{
    (void)clusterId;
    if (level < m_ClusterConfig.LevelDamageThresholds.size())
        return std::max(0.01f, m_ClusterConfig.LevelDamageThresholds[level]);
    const float32 scale = std::max(0.01f, m_ClusterConfig.LevelThresholdScale);
    return std::max(0.01f, fallbackBase * std::pow(scale, static_cast<float32>(level)));
}

FractureClusterRuntime& GeometryCollectionInstance::GetOrCreateCluster(const uint32 clusterId,
                                                                       const uint32 parentClusterId,
                                                                       const uint32 level,
                                                                       const float32 threshold)
{
    for (FractureClusterRuntime& cluster : m_Clusters)
    {
        if (cluster.clusterId == clusterId)
            return cluster;
    }
    FractureClusterRuntime created{};
    created.clusterId = clusterId;
    created.parentClusterId = parentClusterId;
    created.level = level;
    created.damageThreshold = std::max(0.01f, threshold);
    m_Clusters.push_back(created);
    return m_Clusters.back();
}

const FractureClusterRuntime* GeometryCollectionInstance::GetClusterRuntime(const uint32 clusterId) const
{
    for (const FractureClusterRuntime& cluster : m_Clusters)
    {
        if (cluster.clusterId == clusterId)
            return &cluster;
    }
    return nullptr;
}

void GeometryCollectionInstance::RebuildClusterMetadata()
{
    for (FractureClusterRuntime& cluster : m_Clusters)
    {
        cluster.pieceCount = 0u;
        cluster.hasAnchor = false;
    }

    for (FracturePieceRuntime& piece : m_Pieces)
    {
        FractureClusterRuntime& cluster =
            GetOrCreateCluster(piece.clusterId, piece.parentClusterId, piece.clusterLevel, piece.clusterDamageThreshold);
        ++cluster.pieceCount;
        if (piece.anchored)
            cluster.hasAnchor = true;
        piece.clusterLevel = cluster.level;
        piece.parentClusterId = cluster.parentClusterId;
        piece.clusterDamageThreshold = cluster.damageThreshold;
        piece.clusterStrain = cluster.accumulatedStrain;
    }
}

void GeometryCollectionInstance::SetClusterConfig(const FractureClusterConfig& config)
{
    m_ClusterConfig = config;
    for (FractureClusterRuntime& cluster : m_Clusters)
        cluster.damageThreshold = ResolveClusterThreshold(cluster.clusterId, cluster.level, m_BaseDamageThreshold);
    for (FracturePieceRuntime& piece : m_Pieces)
    {
        if (const FractureClusterRuntime* cluster = GetClusterRuntime(piece.clusterId))
            piece.clusterDamageThreshold = cluster->damageThreshold;
    }
}

void GeometryCollectionInstance::AssignPieceCluster(const uint32 pieceIndex,
                                                    const uint32 clusterId,
                                                    const uint32 parentClusterId,
                                                    const uint32 level,
                                                    const float32 damageThreshold)
{
    if (pieceIndex >= m_Pieces.size())
        return;

    const float32 clampedThreshold = std::max(0.01f, damageThreshold);
    FractureClusterRuntime& cluster = GetOrCreateCluster(clusterId, parentClusterId, level, clampedThreshold);
    cluster.parentClusterId = parentClusterId;
    cluster.level = level;
    cluster.damageThreshold = clampedThreshold;

    FracturePieceRuntime& piece = m_Pieces[pieceIndex];
    piece.clusterId = clusterId;
    piece.parentClusterId = parentClusterId;
    piece.clusterLevel = level;
    piece.clusterDamageThreshold = clampedThreshold;
    piece.clusterStrain = cluster.accumulatedStrain;
    RebuildClusterMetadata();
}

void GeometryCollectionInstance::Initialize(
    const GeometryCollectionAsset& asset,
    const Transform& worldTransform,
    PhysicsWorld* const world)
{
    Shutdown();
    m_World = world;
    m_WorldTransform = worldTransform;
    m_BaseDamageThreshold = std::max(0.01f, asset.baseDamageThreshold);
    m_Meshes = asset.pieces;
    m_Edges = asset.edges;
    for (FractureConnectivityEdge& edge : m_Edges)
        edge.broken = false;

    m_Pieces.resize(m_Meshes.size());
    m_Clusters.clear();
    m_NextDebrisIslandId = 1u;
    m_HasAnchors = false;

    for (uint32 i = 0u; i < static_cast<uint32>(m_Meshes.size()); ++i)
    {
        FracturePieceRuntime& rt = m_Pieces[i];
        rt.pieceIndex = i;
        rt.clusterId = (i < asset.initialClusterIds.size()) ? asset.initialClusterIds[i] : 0u;
        rt.parentClusterId = (rt.clusterId < asset.parentClusterIds.size())
                                 ? asset.parentClusterIds[rt.clusterId]
                                 : kInvalidClusterId;
        rt.clusterLevel = (rt.parentClusterId == kInvalidClusterId) ? 0u : 1u;
        rt.debrisIslandId = kInvalidClusterId;
        rt.accumulatedStrain = 0.0f;
        rt.damageThreshold = m_BaseDamageThreshold;
        rt.clusterStrain = 0.0f;
        rt.clusterDamageThreshold = (rt.clusterId < asset.clusterDamageThresholds.size())
                                        ? std::max(0.01f, asset.clusterDamageThresholds[rt.clusterId])
                                        : ResolveClusterThreshold(rt.clusterId, rt.clusterLevel, m_BaseDamageThreshold);
        rt.mass = std::max(m_Meshes[i].volume * asset.density, 0.05f);
        rt.restTimer = 0.0f;
        rt.anchored = (i < asset.anchoredFlags.size()) && (asset.anchoredFlags[i] != 0u);
        rt.sleeping = false;
        rt.cachedLinearVelocity = {};
        rt.cachedAngularVelocity = {};
        rt.state = rt.anchored ? FracturePieceState::Anchored : FracturePieceState::IntactCluster;
        if (rt.anchored)
            m_HasAnchors = true;
    }

    RebuildClusterMetadata();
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

void GeometryCollectionInstance::PropagateStrainFromSources(
    const std::vector<std::pair<uint32, float32>>& directSources)
{
    const uint32 count = static_cast<uint32>(m_Pieces.size());
    if (count == 0u || directSources.empty())
        return;

    // Accumulate direct strain on pieces and their owning clusters first.
    for (const auto& [srcIdx, directStrain] : directSources)
    {
        if (srcIdx >= count || directStrain <= 0.0f)
            continue;
        FracturePieceRuntime& piece = m_Pieces[srcIdx];
        piece.accumulatedStrain += directStrain;
        for (FractureClusterRuntime& cluster : m_Clusters)
        {
            if (cluster.clusterId == piece.clusterId)
            {
                cluster.accumulatedStrain += directStrain;
                break;
            }
        }
    }

    const float32 propagationFactor = Math::Clamp01(m_ClusterConfig.StrainPropagationFactor);
    const float32 edgeDecay = Math::Clamp01(m_ClusterConfig.EdgeStrainDecay);
    const uint32 maxHops = m_ClusterConfig.MaxPropagationHops;

    if (propagationFactor > 0.0f && maxHops > 0u)
    {
        // Build adjacency list over unbroken edges once per propagation call.
        std::vector<std::vector<uint32>> adjacency(count);
        for (const FractureConnectivityEdge& edge : m_Edges)
        {
            if (edge.broken || edge.pieceA >= count || edge.pieceB >= count)
                continue;
            adjacency[edge.pieceA].push_back(edge.pieceB);
            adjacency[edge.pieceB].push_back(edge.pieceA);
        }

        struct HopEntry
        {
            uint32 pieceIdx = 0u;
            uint32 hop = 0u;
            float32 strain = 0.0f;
        };

        std::vector<uint8> visited(count, 0u);
        std::vector<HopEntry> bfsQueue;
        bfsQueue.reserve(count);

        for (const auto& [srcIdx, directStrain] : directSources)
        {
            if (srcIdx >= count || directStrain <= 0.0f)
                continue;

            std::fill(visited.begin(), visited.end(), 0u);
            bfsQueue.clear();
            visited[srcIdx] = 1u;
            bfsQueue.push_back(HopEntry{srcIdx, 0u, directStrain});

            size_t head = 0u;
            while (head < bfsQueue.size())
            {
                const HopEntry current = bfsQueue[head++];
                if (current.hop >= maxHops)
                    continue;

                const float32 stepFactor = (current.hop == 0u) ? propagationFactor : edgeDecay;
                const float32 transferred = current.strain * stepFactor;
                if (transferred <= 1.0e-4f)
                    continue;

                for (const uint32 neighbor : adjacency[current.pieceIdx])
                {
                    if (visited[neighbor] != 0u || m_Pieces[neighbor].state == FracturePieceState::DetachedDynamic)
                        continue;
                    visited[neighbor] = 1u;
                    m_Pieces[neighbor].accumulatedStrain += transferred;
                    for (FractureClusterRuntime& cluster : m_Clusters)
                    {
                        if (cluster.clusterId == m_Pieces[neighbor].clusterId)
                        {
                            cluster.accumulatedStrain += transferred;
                            break;
                        }
                    }
                    bfsQueue.push_back(HopEntry{neighbor, current.hop + 1u, transferred});
                }
            }
        }
    }

    EvaluateClusterDamageHierarchy();
}

void GeometryCollectionInstance::EvaluateClusterDamageHierarchy()
{
    if (m_Clusters.empty())
        return;

    // Evaluate clusters from deepest level upward so excess damage propagates to parent clusters.
    std::vector<size_t> order(m_Clusters.size());
    for (size_t i = 0u; i < order.size(); ++i)
        order[i] = i;
    std::sort(order.begin(),
              order.end(),
              [&](size_t a, size_t b)
              {
                  if (m_Clusters[a].level != m_Clusters[b].level)
                      return m_Clusters[a].level > m_Clusters[b].level;
                  return m_Clusters[a].clusterId < m_Clusters[b].clusterId;
              });

    const float32 propagationFactor = Math::Clamp01(m_ClusterConfig.StrainPropagationFactor);
    for (const size_t idx : order)
    {
        FractureClusterRuntime& cluster = m_Clusters[idx];
        if (cluster.broken || cluster.accumulatedStrain < cluster.damageThreshold)
            continue;

        cluster.broken = true;
        const float32 excess = cluster.accumulatedStrain - cluster.damageThreshold;
        if (excess <= 0.0f)
            continue;

        if (cluster.parentClusterId != kInvalidClusterId)
        {
            for (FractureClusterRuntime& parent : m_Clusters)
            {
                if (parent.clusterId == cluster.parentClusterId)
                {
                    parent.accumulatedStrain += excess * propagationFactor;
                    break;
                }
            }
        }

        const float32 memberShare = excess * propagationFactor / static_cast<float32>(std::max(1u, cluster.pieceCount));
        for (FracturePieceRuntime& piece : m_Pieces)
        {
            if (piece.clusterId == cluster.clusterId && piece.state == FracturePieceState::IntactCluster)
                piece.accumulatedStrain += memberShare;
        }
    }

    for (FracturePieceRuntime& piece : m_Pieces)
    {
        if (const FractureClusterRuntime* cluster = GetClusterRuntime(piece.clusterId))
        {
            piece.clusterStrain = cluster->accumulatedStrain;
            piece.clusterDamageThreshold = cluster->damageThreshold;
        }
    }
}

uint32 GeometryCollectionInstance::EvaluateClusterConnectivity(
    const Vector3& impulseOrigin,
    const float32 impulseMagnitude,
    const float32 impulseRadius,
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
    std::vector<uint32> componentIdByPiece(count, 0u);
    uint32 nextComponentId = 0u;

    struct ClusterInfo
    {
        uint32 id = 0u;
        uint32 size = 0u;
        bool hasAnchor = false;
    };
    std::vector<ClusterInfo> components;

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
            componentIdByPiece[u] = nextComponentId;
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

        components.push_back(ClusterInfo{nextComponentId, static_cast<uint32>(componentNodes.size()), hasAnchor});
        ++nextComponentId;
    }

    uint32 largestComponentId = 0u;
    uint32 largestComponentSize = 0u;
    for (const ClusterInfo& c : components)
    {
        if (c.size > largestComponentSize)
        {
            largestComponentSize = c.size;
            largestComponentId = c.id;
        }
    }

    const float32 falloffPower = std::max(0.0f, m_ClusterConfig.ImpulseFalloffPower);
    std::vector<uint32> islandByComponent(components.size(), kInvalidClusterId);
    uint32 newlyDetached = 0u;

    for (uint32 i = 0u; i < count; ++i)
    {
        FracturePieceRuntime& p = m_Pieces[i];
        if (p.state != FracturePieceState::IntactCluster)
            continue;

        const uint32 compId = componentIdByPiece[i];
        bool shouldDetach = false;
        if (m_HasAnchors)
        {
            const bool supported = (compId < components.size()) && components[compId].hasAnchor;
            if (!supported)
                shouldDetach = true;
        }
        else
        {
            if (p.accumulatedStrain >= p.damageThreshold || compId != largestComponentId)
                shouldDetach = true;
        }

        if (shouldDetach)
        {
            p.state = FracturePieceState::DetachedDynamic;
            p.restTimer = 0.0f;
            p.sleeping = false;
            if (compId < islandByComponent.size())
            {
                if (islandByComponent[compId] == kInvalidClusterId)
                    islandByComponent[compId] = m_NextDebrisIslandId++;
                p.debrisIslandId = islandByComponent[compId];
            }
            else
            {
                p.debrisIslandId = m_NextDebrisIslandId++;
            }

            Vector3 velocity = directImpulse / std::max(p.mass, 0.05f);
            if (radialMode)
            {
                const Vector3 offset = ComputePieceWorldPosition(i) - impulseOrigin;
                const float32 dist = offset.Length();
                const float32 falloff = (impulseRadius > 1.0e-4f)
                                            ? std::pow(Math::Clamp01(1.0f - dist / impulseRadius), falloffPower)
                                            : 1.0f;
                const Vector3 outDir = NormalizeSafe(offset, Vector3(0.0f, 1.0f, 0.0f));
                velocity = outDir * ((impulseMagnitude * falloff) / std::max(p.mass, 0.05f));
            }
            p.cachedLinearVelocity = velocity;
            p.cachedAngularVelocity = {};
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

    std::vector<std::pair<uint32, float32>> directSources;
    for (uint32 i = 0u; i < static_cast<uint32>(m_Pieces.size()); ++i)
    {
        const Vector3 worldPos = ComputePieceWorldPosition(i);
        const float32 dist = (worldPos - worldOrigin).Length();
        if (dist < radius)
        {
            const float32 falloff = Math::Clamp01(1.0f - dist / radius);
            const float32 strain = peakStrain * falloff;
            if (strain > 0.0f)
                directSources.emplace_back(i, strain);
        }
    }

    PropagateStrainFromSources(directSources);
    return EvaluateClusterConnectivity(worldOrigin, radialImpulse, radius, true, Vector3{});
}

uint32 GeometryCollectionInstance::ApplyImpactStrain(
    const uint32 pieceIndex,
    const float32 impactStrain,
    const Vector3& impactImpulse)
{
    if (pieceIndex >= m_Pieces.size() || impactStrain <= 0.0f)
        return 0u;

    std::vector<std::pair<uint32, float32>> directSources;
    directSources.emplace_back(pieceIndex, impactStrain);
    PropagateStrainFromSources(directSources);

    const Vector3 origin = ComputePieceWorldPosition(pieceIndex);
    return EvaluateClusterConnectivity(origin, 0.0f, 0.0f, false, impactImpulse);
}

uint32 GeometryCollectionInstance::ApplyRadialImpulse(const Vector3& worldOrigin,
                                                      const float32 radius,
                                                      const float32 peakImpulse)
{
    if (m_Pieces.empty() || radius <= 1.0e-4f || peakImpulse <= 0.0f)
        return 0u;

    const float32 falloffPower = std::max(0.0f, m_ClusterConfig.ImpulseFalloffPower);
    uint32 affected = 0u;
    for (uint32 i = 0u; i < static_cast<uint32>(m_Pieces.size()); ++i)
    {
        FracturePieceRuntime& p = m_Pieces[i];
        if (p.state != FracturePieceState::DetachedDynamic)
            continue;

        Vector3 piecePos = ComputePieceWorldPosition(i);
        if (m_World && p.body.IsValid() && m_World->IsBodyValid(p.body))
            piecePos = m_World->GetBodyTransform(p.body).position - WorldPosition{};

        const Vector3 offset = piecePos - worldOrigin;
        const float32 dist = offset.Length();
        if (dist >= radius)
            continue;

        const float32 falloff = std::pow(Math::Clamp01(1.0f - dist / radius), falloffPower);
        if (falloff <= 0.0f)
            continue;

        const Vector3 impulse = NormalizeSafe(offset, Vector3(0.0f, 1.0f, 0.0f)) * (peakImpulse * falloff);
        if (p.debrisIslandId != kInvalidClusterId)
            WakeDebrisIsland(p.debrisIslandId);
        p.restTimer = 0.0f;
        p.sleeping = false;

        if (m_World && p.body.IsValid() && m_World->IsBodyValid(p.body))
        {
            m_World->SetBodyActive(p.body, true);
            m_World->AddImpulse(p.body, impulse);
            p.cachedLinearVelocity = m_World->GetLinearVelocity(p.body);
        }
        else
        {
            p.cachedLinearVelocity = p.cachedLinearVelocity + impulse / std::max(p.mass, 0.05f);
        }
        ++affected;
    }

    return affected;
}

void GeometryCollectionInstance::WakeDebrisIsland(const uint32 islandId)
{
    if (islandId == kInvalidClusterId)
        return;

    for (FracturePieceRuntime& p : m_Pieces)
    {
        if (p.state != FracturePieceState::DetachedDynamic || p.debrisIslandId != islandId)
            continue;
        p.restTimer = 0.0f;
        p.sleeping = false;
        if (m_World && p.body.IsValid() && m_World->IsBodyValid(p.body))
            m_World->SetBodyActive(p.body, true);
    }
}

void GeometryCollectionInstance::SetPieceVelocityForSimulation(const uint32 pieceIndex,
                                                               const Vector3& linearVelocity,
                                                               const Vector3& angularVelocity)
{
    if (pieceIndex >= m_Pieces.size())
        return;

    FracturePieceRuntime& p = m_Pieces[pieceIndex];
    p.cachedLinearVelocity = linearVelocity;
    p.cachedAngularVelocity = angularVelocity;

    const bool aboveSpeed =
        linearVelocity.Length() > m_ClusterConfig.SleepLinearSpeedThreshold ||
        angularVelocity.Length() > m_ClusterConfig.SleepAngularSpeedThreshold;

    if (m_World && p.body.IsValid() && m_World->IsBodyValid(p.body))
    {
        m_World->SetLinearVelocity(p.body, linearVelocity);
        m_World->SetAngularVelocity(p.body, angularVelocity);
    }

    if (aboveSpeed && p.debrisIslandId != kInvalidClusterId)
        WakeDebrisIsland(p.debrisIslandId);
    else if (aboveSpeed)
    {
        p.restTimer = 0.0f;
        p.sleeping = false;
    }
}

uint32 GeometryCollectionInstance::UpdateDebrisSleep(const float32 deltaTime)
{
    if (!m_ClusterConfig.AutoSleepDebris || deltaTime < 0.0f || m_Pieces.empty())
        return 0u;

    struct IslandSleepState
    {
        bool allResting = true;
        bool allReadyToSleep = true;
        bool hadSleeping = false;
    };

    FastHashMap<uint32, IslandSleepState> islands;

    const float32 linThreshold = std::max(0.0f, m_ClusterConfig.SleepLinearSpeedThreshold);
    const float32 angThreshold = std::max(0.0f, m_ClusterConfig.SleepAngularSpeedThreshold);
    const float32 stabilityDuration = std::max(0.0f, m_ClusterConfig.SleepStabilityDuration);

    for (FracturePieceRuntime& p : m_Pieces)
    {
        if (p.state != FracturePieceState::DetachedDynamic)
            continue;

        Vector3 linVel = p.cachedLinearVelocity;
        Vector3 angVel = p.cachedAngularVelocity;
        if (m_World && p.body.IsValid() && m_World->IsBodyValid(p.body))
        {
            linVel = m_World->GetLinearVelocity(p.body);
            angVel = m_World->GetAngularVelocity(p.body);
            p.cachedLinearVelocity = linVel;
            p.cachedAngularVelocity = angVel;
        }

        const bool resting = linVel.Length() <= linThreshold && angVel.Length() <= angThreshold;
        const uint32 islandKey = (p.debrisIslandId != kInvalidClusterId) ? p.debrisIslandId : (0x80000000u | p.pieceIndex);
        IslandSleepState& island = islands[islandKey];
        if (p.sleeping)
            island.hadSleeping = true;

        if (resting)
        {
            p.restTimer += deltaTime;
            if (p.restTimer < stabilityDuration)
                island.allReadyToSleep = false;
        }
        else
        {
            p.restTimer = 0.0f;
            island.allResting = false;
            island.allReadyToSleep = false;
        }
    }

    uint32 newlySlept = 0u;
    for (FracturePieceRuntime& p : m_Pieces)
    {
        if (p.state != FracturePieceState::DetachedDynamic)
            continue;
        const uint32 islandKey = (p.debrisIslandId != kInvalidClusterId) ? p.debrisIslandId : (0x80000000u | p.pieceIndex);
        const IslandSleepState& island = islands[islandKey];

        if (!island.allResting)
        {
            if (p.sleeping || island.hadSleeping)
            {
                p.sleeping = false;
                p.restTimer = 0.0f;
                if (m_World && p.body.IsValid() && m_World->IsBodyValid(p.body))
                    m_World->SetBodyActive(p.body, true);
            }
            continue;
        }

        if (island.allReadyToSleep && !p.sleeping)
        {
            p.sleeping = true;
            p.cachedLinearVelocity = {};
            p.cachedAngularVelocity = {};
            if (m_World && p.body.IsValid() && m_World->IsBodyValid(p.body))
                m_World->SetBodyActive(p.body, false);
            ++newlySlept;
        }
    }

    return newlySlept;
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

uint32 GeometryCollectionInstance::GetSleepingPieceCount() const
{
    uint32 n = 0u;
    for (const FracturePieceRuntime& p : m_Pieces)
    {
        if (p.state == FracturePieceState::DetachedDynamic && p.sleeping)
            ++n;
    }
    return n;
}

} // namespace GameEngine::Physics
