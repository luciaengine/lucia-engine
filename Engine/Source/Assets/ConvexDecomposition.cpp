#include "Assets/ConvexDecomposition.h"

#include "Assets/MeshGeometryUtils.h"
#include "Physics/PhysicsWorld.h"
#include "Mathematics/Geometry.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <queue>

namespace GameEngine
{
namespace
{
using Mathematics::AABB;
using Mathematics::Vector3;

struct VoxelCell
{
    int32 ix = 0;
    int32 iy = 0;
    int32 iz = 0;
    Vector3 center{};
};

float32 ComputeMeshVolume(const Mesh& mesh)
{
    double sum = 0.0;
    for (size_t i = 0; i + 2 < mesh.Indices.size(); i += 3)
    {
        const Vertex& va = mesh.Vertices[mesh.Indices[i]];
        const Vertex& vb = mesh.Vertices[mesh.Indices[i + 1]];
        const Vertex& vc = mesh.Vertices[mesh.Indices[i + 2]];
        const Vector3 a{va.Position[0], va.Position[1], va.Position[2]};
        const Vector3 b{vb.Position[0], vb.Position[1], vb.Position[2]};
        const Vector3 c{vc.Position[0], vc.Position[1], vc.Position[2]};
        sum += static_cast<double>(Vector3::Dot(a, Vector3::Cross(b, c)));
    }
    return static_cast<float32>(std::abs(sum) / 6.0);
}

std::vector<Vector3> ExtractUniqueHullCorners(const std::vector<VoxelCell>& cells,
                                             const Vector3& boundsMin,
                                             const Vector3& step)
{
    auto packCell = [](int32 x, int32 y, int32 z) -> uint64
    {
        return (static_cast<uint64>(static_cast<uint32>(x + 1024)) << 40u) |
               (static_cast<uint64>(static_cast<uint32>(y + 1024)) << 20u) |
               static_cast<uint64>(static_cast<uint32>(z + 1024));
    };

    std::vector<uint64> sortedCells;
    sortedCells.reserve(cells.size());
    for (const VoxelCell& c : cells)
        sortedCells.push_back(packCell(c.ix, c.iy, c.iz));
    std::sort(sortedCells.begin(), sortedCells.end());
    sortedCells.erase(std::unique(sortedCells.begin(), sortedCells.end()), sortedCells.end());

    auto hasCell = [&](int32 x, int32 y, int32 z) -> bool
    {
        return std::binary_search(sortedCells.begin(), sortedCells.end(), packCell(x, y, z));
    };

    struct CornerEntry
    {
        uint64 key;
        Vector3 pos;
    };
    std::vector<CornerEntry> entries;
    entries.reserve(cells.size() * 4u);

    for (const VoxelCell& c : cells)
    {
        // Skip completely interior voxels (surrounded on all 6 faces).
        if (hasCell(c.ix - 1, c.iy, c.iz) &&
            hasCell(c.ix + 1, c.iy, c.iz) &&
            hasCell(c.ix, c.iy - 1, c.iz) &&
            hasCell(c.ix, c.iy + 1, c.iz) &&
            hasCell(c.ix, c.iy, c.iz - 1) &&
            hasCell(c.ix, c.iy, c.iz + 1))
        {
            continue;
        }
        for (int dx = 0; dx <= 1; ++dx)
        {
            for (int dy = 0; dy <= 1; ++dy)
            {
                for (int dz = 0; dz <= 1; ++dz)
                {
                    const int32 gx = c.ix + dx;
                    const int32 gy = c.iy + dy;
                    const int32 gz = c.iz + dz;
                    entries.push_back({packCell(gx, gy, gz),
                                       Vector3{boundsMin.x + static_cast<float32>(gx) * step.x,
                                               boundsMin.y + static_cast<float32>(gy) * step.y,
                                               boundsMin.z + static_cast<float32>(gz) * step.z}});
                }
            }
        }
    }

    std::sort(entries.begin(), entries.end(), [](const CornerEntry& a, const CornerEntry& b) { return a.key < b.key; });
    entries.erase(std::unique(entries.begin(), entries.end(),
                              [](const CornerEntry& a, const CornerEntry& b) { return a.key == b.key; }),
                  entries.end());

    std::vector<Vector3> pts;
    pts.reserve(entries.size());
    for (const CornerEntry& e : entries)
        pts.push_back(e.pos);
    return pts;
}

std::vector<Vector3> CapHullVertices(std::span<const Vector3> pts, size_t maxVertices)
{
    if (pts.size() <= maxVertices)
        return {pts.begin(), pts.end()};

    // Sample extreme points along evenly distributed Fibonacci sphere directions.
    std::vector<Vector3> reduced;
    reduced.reserve(maxVertices);
    constexpr float32 kGoldenAngle = 2.39996323f;
    for (size_t k = 0; k < maxVertices; ++k)
    {
        const float32 y = 1.0f - 2.0f * (static_cast<float32>(k) + 0.5f) / static_cast<float32>(maxVertices);
        const float32 r = std::sqrt(std::max(0.0f, 1.0f - y * y));
        const float32 theta = kGoldenAngle * static_cast<float32>(k);
        const Vector3 dir{r * std::cos(theta), y, r * std::sin(theta)};
        size_t bestIdx = 0;
        float32 bestDot = -std::numeric_limits<float32>::infinity();
        for (size_t i = 0; i < pts.size(); ++i)
        {
            const float32 d = Vector3::Dot(pts[i], dir);
            if (d > bestDot)
            {
                bestDot = d;
                bestIdx = i;
            }
        }
        bool dup = false;
        for (const Vector3& existing : reduced)
        {
            if ((existing - pts[bestIdx]).LengthSquared() < 1.0e-8f)
            {
                dup = true;
                break;
            }
        }
        if (!dup)
            reduced.push_back(pts[bestIdx]);
    }
    return reduced;
}

struct PartCandidate
{
    std::vector<VoxelCell> cells;
    Mesh hullMesh;
    float32 hullVolume = 0.0f;
    float32 voxelVolume = 0.0f;
    float32 concavity = 0.0f;
    uint32 depth = 0;
};

PartCandidate BuildPartCandidate(std::vector<VoxelCell> cells,
                                 const Vector3& boundsMin,
                                 const Vector3& step,
                                 float32 voxelVol,
                                 uint32 depth)
{
    PartCandidate part;
    part.cells = std::move(cells);
    part.depth = depth;
    part.voxelVolume = static_cast<float32>(part.cells.size()) * voxelVol;

    const std::vector<Vector3> rawCorners = ExtractUniqueHullCorners(part.cells, boundsMin, step);
    const std::vector<Vector3> corners = CapHullVertices(rawCorners, 64u);
    part.hullMesh = MeshGeometryUtils::BuildConvexHull3D(corners);
    part.hullVolume = ComputeMeshVolume(part.hullMesh);
    part.concavity = part.hullVolume > 1.0e-7f
        ? std::max(0.0f, (part.hullVolume - part.voxelVolume) / part.hullVolume)
        : 0.0f;
    return part;
}

bool RayHitsTri(const Vector3& orig, const Vector3& dir,
                const Vector3& v0, const Vector3& v1, const Vector3& v2)
{
    const Vector3 e1 = v1 - v0;
    const Vector3 e2 = v2 - v0;
    const Vector3 h = Vector3::Cross(dir, e2);
    const float32 a = Vector3::Dot(e1, h);
    if (std::abs(a) < 1.0e-7f)
        return false;
    const float32 f = 1.0f / a;
    const Vector3 s = orig - v0;
    const float32 u = f * Vector3::Dot(s, h);
    if (u < 0.0f || u > 1.0f)
        return false;
    const Vector3 q = Vector3::Cross(s, e1);
    const float32 v = f * Vector3::Dot(dir, q);
    if (v < 0.0f || u + v > 1.0f)
        return false;
    return (f * Vector3::Dot(e2, q)) > 1.0e-6f;
}
} // namespace

std::vector<ConvexHullPart> DecomposeMeshToConvexHulls(const Mesh& mesh, const ConvexDecompositionSettings& settings)
{
    std::vector<ConvexHullPart> result;
    if (mesh.Vertices.empty() || mesh.Indices.size() < 3)
        return result;

    // Fast path: if the input mesh's own volume matches its 3D convex hull within threshold, return 1 hull.
    std::vector<Vector3> meshPts;
    meshPts.reserve(mesh.Vertices.size());
    AABB bounds = AABB::Empty();
    for (const Vertex& v : mesh.Vertices)
    {
        const Vector3 p{v.Position[0], v.Position[1], v.Position[2]};
        meshPts.push_back(p);
        bounds.Expand(p);
    }
    const Mesh singleHull = MeshGeometryUtils::BuildConvexHull3D(meshPts);
    const float32 meshVol = ComputeMeshVolume(mesh);
    const float32 singleHullVol = ComputeMeshVolume(singleHull);
    const float32 singleConcavity =
        singleHullVol > 1.0e-7f ? std::max(0.0f, (singleHullVol - meshVol) / singleHullVol) : 0.0f;

    if (singleConcavity <= settings.ConcavityThreshold || settings.MaxHulls <= 1u)
    {
        if (!singleHull.Vertices.empty())
        {
            ConvexHullPart part;
            part.HullMesh = singleHull;
            part.Volume = singleHullVol;
            for (const Vertex& v : singleHull.Vertices)
                part.Vertices.emplace_back(v.Position[0], v.Position[1], v.Position[2]);
            result.push_back(std::move(part));
        }
        return result;
    }

    // Voxelize interior occupancy on a cubic grid.
    const uint32 res = std::clamp(settings.VoxelResolution, 6u, 32u);
    const Vector3 extent = bounds.max - bounds.min;
    const Vector3 step{
        std::max(extent.x, 1.0e-4f) / static_cast<float32>(res),
        std::max(extent.y, 1.0e-4f) / static_cast<float32>(res),
        std::max(extent.z, 1.0e-4f) / static_cast<float32>(res)};
    const float32 voxelVol = step.x * step.y * step.z;

    const Vector3 dirs[3] = {
        Vector3{0.57735f, 0.71311f, 0.39765f}.Normalize(),
        Vector3{-0.3127f, 0.8413f, -0.4411f}.Normalize(),
        Vector3{0.7813f, -0.2537f, 0.5702f}.Normalize()};

    std::vector<VoxelCell> filled;
    for (uint32 z = 0; z < res; ++z)
    {
        for (uint32 y = 0; y < res; ++y)
        {
            for (uint32 x = 0; x < res; ++x)
            {
                const Vector3 c = bounds.min + Vector3{
                    (static_cast<float32>(x) + 0.5f) * step.x,
                    (static_cast<float32>(y) + 0.5f) * step.y,
                    (static_cast<float32>(z) + 0.5f) * step.z};

                int hits[3] = {0, 0, 0};
                for (size_t t = 0; t + 2 < mesh.Indices.size(); t += 3)
                {
                    const Vertex& va = mesh.Vertices[mesh.Indices[t]];
                    const Vertex& vb = mesh.Vertices[mesh.Indices[t + 1]];
                    const Vertex& vc = mesh.Vertices[mesh.Indices[t + 2]];
                    const Vector3 a{va.Position[0], va.Position[1], va.Position[2]};
                    const Vector3 b{vb.Position[0], vb.Position[1], vb.Position[2]};
                    const Vector3 cTri{vc.Position[0], vc.Position[1], vc.Position[2]};
                    for (int d = 0; d < 3; ++d)
                    {
                        if (RayHitsTri(c, dirs[d], a, b, cTri))
                            ++hits[d];
                    }
                }
                int votes = 0;
                for (int d = 0; d < 3; ++d)
                {
                    if ((hits[d] & 1) != 0)
                        ++votes;
                }
                if (votes >= 2)
                    filled.push_back(VoxelCell{static_cast<int32>(x), static_cast<int32>(y), static_cast<int32>(z), c});
            }
        }
    }

    if (filled.size() < settings.MinVoxelsPerPart)
    {
        ConvexHullPart part;
        part.HullMesh = singleHull;
        part.Volume = singleHullVol;
        part.Vertices = std::move(meshPts);
        result.push_back(std::move(part));
        return result;
    }

    std::vector<PartCandidate> active;
    active.push_back(BuildPartCandidate(std::move(filled), bounds.min, step, voxelVol, 0u));

    while (active.size() < settings.MaxHulls)
    {
        size_t worstIdx = active.size();
        float32 worstScore = settings.ConcavityThreshold;
        for (size_t i = 0; i < active.size(); ++i)
        {
            if (active[i].depth < settings.MaxDepth &&
                active[i].cells.size() >= settings.MinVoxelsPerPart * 2u &&
                active[i].concavity > worstScore)
            {
                worstScore = active[i].concavity;
                worstIdx = i;
            }
        }
        if (worstIdx >= active.size())
            break;

        PartCandidate target = std::move(active[worstIdx]);
        active.erase(active.begin() + static_cast<ptrdiff_t>(worstIdx));

        int32 minC[3] = {INT32_MAX, INT32_MAX, INT32_MAX};
        int32 maxC[3] = {INT32_MIN, INT32_MIN, INT32_MIN};
        for (const VoxelCell& vc : target.cells)
        {
            minC[0] = std::min(minC[0], vc.ix); maxC[0] = std::max(maxC[0], vc.ix);
            minC[1] = std::min(minC[1], vc.iy); maxC[1] = std::max(maxC[1], vc.iy);
            minC[2] = std::min(minC[2], vc.iz); maxC[2] = std::max(maxC[2], vc.iz);
        }

        // Evaluate candidate splits across all 3 axes and pick the split minimizing max child concavity.
        bool foundSplit = false;
        float32 bestMaxConcavity = std::numeric_limits<float32>::infinity();
        PartCandidate bestLeft, bestRight;

        for (int axis = 0; axis < 3; ++axis)
        {
            if (minC[axis] >= maxC[axis])
                continue;
            const int32 stepSlice = std::max(1, (maxC[axis] - minC[axis]) / 4);
            for (int32 pivot = minC[axis]; pivot < maxC[axis]; pivot += stepSlice)
            {
                std::vector<VoxelCell> leftCells, rightCells;
                for (const VoxelCell& vc : target.cells)
                {
                    const int32 coord = axis == 0 ? vc.ix : (axis == 1 ? vc.iy : vc.iz);
                    if (coord <= pivot)
                        leftCells.push_back(vc);
                    else
                        rightCells.push_back(vc);
                }
                if (leftCells.size() < settings.MinVoxelsPerPart || rightCells.size() < settings.MinVoxelsPerPart)
                    continue;
                PartCandidate lc = BuildPartCandidate(std::move(leftCells), bounds.min, step, voxelVol, target.depth + 1u);
                PartCandidate rc = BuildPartCandidate(std::move(rightCells), bounds.min, step, voxelVol, target.depth + 1u);
                const float32 score = std::max(lc.concavity, rc.concavity);
                if (score < bestMaxConcavity)
                {
                    bestMaxConcavity = score;
                    bestLeft = std::move(lc);
                    bestRight = std::move(rc);
                    foundSplit = true;
                }
            }
        }

        if (!foundSplit)
        {
            active.push_back(std::move(target));
            break;
        }
        active.push_back(std::move(bestLeft));
        active.push_back(std::move(bestRight));
    }

    result.reserve(active.size());
    for (PartCandidate& p : active)
    {
        if (p.hullMesh.Vertices.empty())
            continue;
        ConvexHullPart outPart;
        const Mesh welded = MeshGeometryUtils::WeldVertices(p.hullMesh, 1.0e-5f, true);
        for (const Vertex& v : welded.Vertices)
            outPart.Vertices.emplace_back(v.Position[0], v.Position[1], v.Position[2]);
        outPart.HullMesh = std::move(p.hullMesh);
        outPart.Volume = p.hullVolume;
        result.push_back(std::move(outPart));
    }
    return result;
}

Physics::CompoundShapeDef BuildConvexCompoundFromMesh(Physics::PhysicsWorld& physicsWorld,
                                                      const Mesh& mesh,
                                                      const ConvexDecompositionSettings& settings)
{
    Physics::CompoundShapeDef compound{};
    const std::vector<ConvexHullPart> hulls = DecomposeMeshToConvexHulls(mesh, settings);
    compound.children.reserve(hulls.size());
    for (const ConvexHullPart& part : hulls)
    {
        if (part.Vertices.size() < 4u)
            continue;
        Physics::ConvexHullShapeDef hullDef{};
        hullDef.points = part.Vertices;
        const Physics::ShapeHandle shape = physicsWorld.CreateShape(hullDef);
        if (shape.IsValid())
        {
            Physics::CompoundShapeChild child{};
            child.shape = shape;
            compound.children.push_back(child);
        }
    }
    return compound;
}

} // namespace GameEngine
