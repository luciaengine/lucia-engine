#include "SurfaceAging/GeometryAnalysis.h"

#include "SurfaceAging/SurfaceMaskEvaluator.h"
#include "LevelDesign/PolyMesh.h"
#include "Mathematics/Interpolation.h"
#include "Types/FlatMap.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <utility>

namespace GameEngine::SurfaceAging
{
namespace
{

using Mathematics::Vector3;

struct QuantizedKey
{
    int64 x = 0;
    int64 y = 0;
    int64 z = 0;

    auto operator<=>(const QuantizedKey&) const = default;
};

Vector3 SafeUnit(const Vector3& v, const Vector3& fallback)
{
    const float32 lenSq = v.LengthSquared();
    return std::isfinite(lenSq) && lenSq > 1.0e-12f ? v / std::sqrt(lenSq) : fallback;
}

/// Computes multi-scale Laplacian mean curvature on welded vertices over `radiusMeters`.
/// Positive values indicate convex crests/edges; negative values indicate concave valleys/crevices.
std::vector<float32> ComputeMultiScaleLaplacianCurvature(
    const LevelDesign::PolyMesh& polyMesh,
    const std::vector<Vector3>& smoothNormals,
    float32 radiusMeters)
{
    const size_t n = polyMesh.Positions.size();
    std::vector<float32> result(n, 0.0f);
    if (n == 0u || polyMesh.Faces.empty())
        return result;

    const float32 radius = std::clamp(std::isfinite(radiusMeters) ? radiusMeters : 0.25f, 0.01f, 32.0f);

    // Build 1-ring adjacency.
    std::vector<std::vector<uint32>> adjacency(n);
    for (const LevelDesign::PolyFace& face : polyMesh.Faces)
    {
        if (face.CornerCount < 3u || face.FirstCorner > polyMesh.Corners.size() ||
            face.CornerCount > polyMesh.Corners.size() - face.FirstCorner)
            continue;
        for (uint32 c = 0u; c < face.CornerCount; ++c)
        {
            const uint32 a = polyMesh.Corners[face.FirstCorner + c];
            const uint32 b = polyMesh.Corners[face.FirstCorner + ((c + 1u) % face.CornerCount)];
            if (a < n && b < n && a != b)
            {
                adjacency[a].push_back(b);
                adjacency[b].push_back(a);
            }
        }
    }
    for (auto& ring : adjacency)
    {
        std::sort(ring.begin(), ring.end());
        ring.erase(std::unique(ring.begin(), ring.end()), ring.end());
    }

    // BFS up to 3 rings or within radiusMeters to gather multi-scale surface neighbors.
    std::vector<uint32> visitStamp(n, 0u);
    std::vector<uint32> frontier;
    std::vector<uint32> nextFrontier;
    uint32 stamp = 0u;

    for (size_t i = 0u; i < n; ++i)
    {
        if (adjacency[i].empty())
            continue;
        ++stamp;
        visitStamp[i] = stamp;
        frontier.clear();
        frontier.push_back(static_cast<uint32>(i));

        const Vector3& center = polyMesh.Positions[i];
        const Vector3& normal = smoothNormals[i];
        Vector3 weightedOffset{};
        float32 totalWeight = 0.0f;

        for (uint32 ring = 0u; ring < 3u && !frontier.empty(); ++ring)
        {
            nextFrontier.clear();
            for (const uint32 u : frontier)
            {
                for (const uint32 v : adjacency[u])
                {
                    if (visitStamp[v] == stamp)
                        continue;
                    visitStamp[v] = stamp;
                    const Vector3 delta = polyMesh.Positions[v] - center;
                    const float32 dist = delta.Length();
                    if (dist <= 1.0e-6f)
                        continue;
                    // Always include 1-ring so coarse meshes still register curvature.
                    if (ring == 0u || dist <= radius)
                    {
                        const float32 w = 1.0f / std::max(dist, radius * 0.1f);
                        weightedOffset = weightedOffset + delta * w;
                        totalWeight += w;
                        if (dist < radius)
                            nextFrontier.push_back(v);
                    }
                }
            }
            frontier.swap(nextFrontier);
        }

        if (totalWeight > 0.0f)
        {
            const Vector3 meanDelta = weightedOffset / totalWeight;
            // On a convex corner/sphere, neighbors sit behind the outward normal (dot < 0),
            // so negating makes convex positive and concave negative.
            const float32 projected = -Vector3::Dot(meanDelta, normal);
            const float32 normalized = projected / std::max(radius * 0.25f, 1.0e-3f);
            result[i] = std::tanh(normalized * 1.4f);
        }
    }
    return result;
}

std::vector<Vector3> ComputeWeldedSmoothNormals(const LevelDesign::PolyMesh& polyMesh, const Vector3& fallbackUp)
{
    const size_t n = polyMesh.Positions.size();
    std::vector<Vector3> normals(n, Vector3{0.0f, 0.0f, 0.0f});
    for (uint32 fi = 0u; fi < static_cast<uint32>(polyMesh.Faces.size()); ++fi)
    {
        const LevelDesign::PolyFace& face = polyMesh.Faces[fi];
        if (face.CornerCount < 3u || face.FirstCorner > polyMesh.Corners.size() ||
            face.CornerCount > polyMesh.Corners.size() - face.FirstCorner)
            continue;
        const Vector3 fn = polyMesh.ComputeFaceNormal(fi);
        for (uint32 c = 0u; c < face.CornerCount; ++c)
        {
            const uint32 v = polyMesh.Corners[face.FirstCorner + c];
            if (v < n)
                normals[v] = normals[v] + fn;
        }
    }
    for (Vector3& normal : normals)
        normal = SafeUnit(normal, fallbackUp);
    return normals;
}

AnalyzedMeshAttributes AnalyzeWeldedPolyMeshAndRemap(
    const LevelDesign::PolyMesh& polyMesh,
    const std::vector<uint32>& vertexToWelded,
    uint32 outputVertexCount,
    uint32 outputTriangleCount,
    const SurfaceGeometryAnalysisOptions& options)
{
    AnalyzedMeshAttributes out;
    out.VertexCount = outputVertexCount;
    out.TriangleCount = outputTriangleCount;
    if (polyMesh.Empty() || outputVertexCount == 0u)
        return out;

    const Vector3 up = SafeUnit(options.Up, Vector3{0.0f, 1.0f, 0.0f});
    out.Bounds = polyMesh.ComputeBounds();

    LevelDesign::GeometryAttributeOptions attrOpts;
    attrOpts.Up = up;
    attrOpts.EdgeRadius = std::max(options.CurvatureRadiusMeters, 0.05f);
    attrOpts.GroundHeight = options.GroundHeight;
    attrOpts.GroundFadeDistance = std::max(options.GroundFadeDistance, 0.05f);

    const auto dihedralCurvature =
        LevelDesign::ComputeGeometryAttribute(polyMesh, LevelDesign::GeometryAttribute::Curvature, attrOpts);
    const auto dihedralConvexity =
        LevelDesign::ComputeGeometryAttribute(polyMesh, LevelDesign::GeometryAttribute::Convexity, attrOpts);
    const auto dihedralCavity =
        LevelDesign::ComputeGeometryAttribute(polyMesh, LevelDesign::GeometryAttribute::Cavity, attrOpts);
    const auto edgeDistance =
        LevelDesign::ComputeGeometryAttribute(polyMesh, LevelDesign::GeometryAttribute::EdgeDistance, attrOpts);
    const auto localHeight =
        LevelDesign::ComputeGeometryAttribute(polyMesh, LevelDesign::GeometryAttribute::Height, attrOpts);
    const auto groundProximity =
        LevelDesign::ComputeGeometryAttribute(polyMesh, LevelDesign::GeometryAttribute::GroundProximity, attrOpts);

    const auto weldedNormals = ComputeWeldedSmoothNormals(polyMesh, up);
    const auto laplacianCurvature =
        ComputeMultiScaleLaplacianCurvature(polyMesh, weldedNormals, options.CurvatureRadiusMeters);

    out.SignedCurvature.resize(outputVertexCount, 0.0f);
    out.Convexity.resize(outputVertexCount, 0.0f);
    out.Cavity.resize(outputVertexCount, 0.0f);
    out.EdgeDistance.resize(outputVertexCount, 1.0f);
    out.LocalHeight.resize(outputVertexCount, 0.5f);
    out.GroundProximity.resize(outputVertexCount, 0.0f);
    out.SmoothNormals.resize(outputVertexCount, up);

    for (uint32 i = 0u; i < outputVertexCount; ++i)
    {
        const uint32 w = vertexToWelded[i];
        if (w >= polyMesh.Positions.size())
            continue;

        // Combine sharp dihedral curvature (hard-surface bevels/corners) with multi-scale Laplacian
        // curvature (organic curves/spheres/hills) while preserving sign and [-1, 1] bounds.
        const float32 dCurv = std::clamp(dihedralCurvature[w] * 2.0f, -1.0f, 1.0f);
        const float32 lCurv = laplacianCurvature[w];
        const float32 combined =
            std::fabs(dCurv) >= std::fabs(lCurv)
                ? std::clamp(dCurv * 0.75f + lCurv * 0.25f, -1.0f, 1.0f)
                : std::clamp(lCurv * 0.75f + dCurv * 0.25f, -1.0f, 1.0f);

        out.SignedCurvature[i] = combined;
        out.Convexity[i] = Math::Clamp01(std::max(dihedralConvexity[w] * 2.0f, std::max(0.0f, combined)));
        out.Cavity[i] = Math::Clamp01(std::max(dihedralCavity[w] * 2.0f, std::max(0.0f, -combined)));
        out.EdgeDistance[i] = Math::Clamp01(edgeDistance[w]);
        out.LocalHeight[i] = Math::Clamp01(localHeight[w]);
        out.GroundProximity[i] = Math::Clamp01(groundProximity[w]);
        out.SmoothNormals[i] = weldedNormals[w];
    }

    return out;
}

float32 SampleHeightMeters(const Terrain::HeightfieldData& hf,
                           const TerrainHeightfieldFrame& frame,
                           float32 worldX, float32 worldZ)
{
    const float32 u = frame.SizeX > 1.0e-4f ? Math::Clamp01((worldX - frame.Origin.x) / frame.SizeX) : 0.0f;
    const float32 v = frame.SizeZ > 1.0e-4f ? Math::Clamp01((worldZ - frame.Origin.z) / frame.SizeZ) : 0.0f;
    return frame.Origin.y + hf.SampleBilinear(u, v) * frame.HeightScale;
}

} // namespace

AnalyzedMeshAttributes AnalyzeMeshSurface(const Mesh& mesh, const SurfaceGeometryAnalysisOptions& options)
{
    if (mesh.Vertices.empty() || mesh.Indices.size() < 3u)
        return {};

    const float32 eps = std::max(options.WeldEpsilon, 1.0e-6f);
    const float32 invEps = 1.0f / eps;

    LevelDesign::PolyMesh poly;
    poly.Positions.reserve(mesh.Vertices.size());

    FlatMap<QuantizedKey, uint32> weldedLookup;
    std::vector<uint32> vertexToWelded(mesh.Vertices.size(), 0u);

    for (size_t i = 0u; i < mesh.Vertices.size(); ++i)
    {
        const Vertex& v = mesh.Vertices[i];
        const QuantizedKey key{
            static_cast<int64>(std::llround(static_cast<double>(v.Position[0]) * invEps)),
            static_cast<int64>(std::llround(static_cast<double>(v.Position[1]) * invEps)),
            static_cast<int64>(std::llround(static_cast<double>(v.Position[2]) * invEps)),
        };
        if (const uint32* existing = weldedLookup.Find(key))
        {
            vertexToWelded[i] = *existing;
        }
        else
        {
            const uint32 newIndex = static_cast<uint32>(poly.Positions.size());
            poly.Positions.emplace_back(v.Position[0], v.Position[1], v.Position[2]);
            weldedLookup.InsertOrAssign(key, newIndex);
            vertexToWelded[i] = newIndex;
        }
    }

    const uint32 triangleCount = static_cast<uint32>(mesh.Indices.size() / 3u);
    poly.Corners.reserve(mesh.Indices.size());
    poly.Faces.reserve(triangleCount);

    for (uint32 t = 0u; t < triangleCount; ++t)
    {
        const uint32 i0 = mesh.Indices[t * 3u + 0u];
        const uint32 i1 = mesh.Indices[t * 3u + 1u];
        const uint32 i2 = mesh.Indices[t * 3u + 2u];
        if (i0 >= mesh.Vertices.size() || i1 >= mesh.Vertices.size() || i2 >= mesh.Vertices.size())
            continue;
        const uint32 w0 = vertexToWelded[i0];
        const uint32 w1 = vertexToWelded[i1];
        const uint32 w2 = vertexToWelded[i2];
        if (w0 == w1 || w1 == w2 || w2 == w0)
            continue;
        LevelDesign::PolyFace face;
        face.FirstCorner = static_cast<uint32>(poly.Corners.size());
        face.CornerCount = 3u;
        poly.Corners.push_back(w0);
        poly.Corners.push_back(w1);
        poly.Corners.push_back(w2);
        poly.Faces.push_back(face);
    }

    return AnalyzeWeldedPolyMeshAndRemap(poly, vertexToWelded,
                                         static_cast<uint32>(mesh.Vertices.size()),
                                         triangleCount, options);
}

AnalyzedMeshAttributes AnalyzePolyMeshSurface(const LevelDesign::PolyMesh& polyMesh,
                                              const SurfaceGeometryAnalysisOptions& options)
{
    if (polyMesh.Empty())
        return {};
    const LevelDesign::BuiltLevelMesh built = LevelDesign::BuildLevelMesh(polyMesh);
    Mesh temp;
    temp.Vertices.resize(built.Vertices.size());
    for (size_t i = 0u; i < built.Vertices.size(); ++i)
    {
        const auto& src = built.Vertices[i];
        Vertex& dst = temp.Vertices[i];
        dst.Position[0] = src.Position.x;
        dst.Position[1] = src.Position.y;
        dst.Position[2] = src.Position.z;
        dst.Normal[0] = src.Normal.x;
        dst.Normal[1] = src.Normal.y;
        dst.Normal[2] = src.Normal.z;
        dst.TexCoords[0] = src.Uv0.x;
        dst.TexCoords[1] = src.Uv0.y;
        dst.Tangent[0] = src.Tangent.x;
        dst.Tangent[1] = src.Tangent.y;
        dst.Tangent[2] = src.Tangent.z;
        dst.Tangent[3] = src.Tangent.w;
    }
    temp.Indices.assign(built.Indices.begin(), built.Indices.end());
    return AnalyzeMeshSurface(temp, options);
}

Mesh BuildAnalyzedOverlayMesh(const Mesh& sourceMesh, const AnalyzedMeshAttributes& attributes,
                              const Components::SurfaceAgingBrushMask* brushMask)
{
    Mesh overlay = sourceMesh;
    const size_t n = overlay.Vertices.size();
    overlay.Color0.resize(n * 4u, 1.0f);

    for (size_t i = 0u; i < n; ++i)
    {
        const float32 curv = i < attributes.SignedCurvature.size() ? attributes.SignedCurvature[i] : 0.0f;
        const float32 cav = i < attributes.Cavity.size() ? attributes.Cavity[i] : 0.0f;
        const float32 h01 = i < attributes.LocalHeight.size() ? attributes.LocalHeight[i] : 0.5f;

        float32 brush01 = 0.5f;
        if (brushMask && brushMask->StrokeCount > 0u)
        {
            const Vertex& v = overlay.Vertices[i];
            const Vector3 localPos(v.Position[0], v.Position[1], v.Position[2]);
            const float32 delta =
                EvaluateLocalBrushDelta(localPos, brushMask, Components::SurfaceAgingMaskLayer::Global);
            brush01 = Math::Clamp01(0.5f + 0.5f * delta);
        }

        overlay.Color0[i * 4u + 0u] = Math::Clamp01(curv * 0.5f + 0.5f);
        overlay.Color0[i * 4u + 1u] = Math::Clamp01(cav);
        overlay.Color0[i * 4u + 2u] = Math::Clamp01(h01);
        overlay.Color0[i * 4u + 3u] = brush01;
    }

    return overlay;
}

TerrainCurvatureSample SampleHeightfieldCurvature(const Terrain::HeightfieldData& heightfield,
                                                  const TerrainHeightfieldFrame& frame,
                                                  float32 worldX, float32 worldZ,
                                                  float32 radiusMeters)
{
    TerrainCurvatureSample out{};
    if (heightfield.IsEmpty() || heightfield.GetWidth() < 2u || heightfield.GetHeight() < 2u)
        return out;

    const float32 cellX = frame.SizeX / static_cast<float32>(heightfield.GetWidth() - 1u);
    const float32 cellZ = frame.SizeZ / static_cast<float32>(heightfield.GetHeight() - 1u);
    const float32 step = std::max({cellX, cellZ, std::clamp(radiusMeters, 0.05f, 256.0f)});

    const float32 hC = SampleHeightMeters(heightfield, frame, worldX, worldZ);
    const float32 hL = SampleHeightMeters(heightfield, frame, worldX - step, worldZ);
    const float32 hR = SampleHeightMeters(heightfield, frame, worldX + step, worldZ);
    const float32 hD = SampleHeightMeters(heightfield, frame, worldX, worldZ - step);
    const float32 hU = SampleHeightMeters(heightfield, frame, worldX, worldZ + step);
    const float32 hLD = SampleHeightMeters(heightfield, frame, worldX - step, worldZ - step);
    const float32 hRD = SampleHeightMeters(heightfield, frame, worldX + step, worldZ - step);
    const float32 hLU = SampleHeightMeters(heightfield, frame, worldX - step, worldZ + step);
    const float32 hRU = SampleHeightMeters(heightfield, frame, worldX + step, worldZ + step);

    const float32 dhdx = (hR - hL) / (2.0f * step);
    const float32 dhdz = (hU - hD) / (2.0f * step);
    out.WorldNormal = SafeUnit(Vector3(-dhdx, 1.0f, -dhdz), Vector3(0.0f, 1.0f, 0.0f));
    out.WorldHeight = hC;
    out.NormalizedHeight =
        frame.HeightScale > 1.0e-4f ? Math::Clamp01((hC - frame.Origin.y) / frame.HeightScale) : 0.0f;

    const float32 invStepSq = 1.0f / (step * step);
    const float32 hxx = (hL - 2.0f * hC + hR) * invStepSq;
    const float32 hzz = (hD - 2.0f * hC + hU) * invStepSq;
    const float32 hxz = (hRU - hLU - hRD + hLD) / (4.0f * step * step);

    // Negative Laplacian: a ridge/peak has hC > neighbors -> hxx+hzz < 0 -> positive convex curvature.
    // A valley/gully has hC < neighbors -> hxx+hzz > 0 -> negative concave curvature.
    const float32 meanRaw = -0.5f * (hxx + hzz) * step;
    const float32 gaussianRaw = (hxx * hzz - hxz * hxz) * step * step;

    out.SignedCurvature = std::tanh(meanRaw * 2.5f);
    out.GaussianCurvature = std::tanh(gaussianRaw * 4.0f);
    out.Convexity = Math::Clamp01(std::max(0.0f, out.SignedCurvature));
    out.Cavity = Math::Clamp01(std::max(0.0f, -out.SignedCurvature));
    return out;
}

AnalyzedTerrainGrid AnalyzeHeightfieldSurface(const Terrain::HeightfieldData& heightfield,
                                              const TerrainHeightfieldFrame& frame,
                                              float32 radiusMeters,
                                              uint32 maxResolution)
{
    AnalyzedTerrainGrid grid;
    if (heightfield.IsEmpty() || heightfield.GetWidth() < 2u || heightfield.GetHeight() < 2u)
        return grid;

    const uint32 limit = std::clamp(maxResolution, 4u, 512u);
    grid.Width = std::min(heightfield.GetWidth(), limit);
    grid.Height = std::min(heightfield.GetHeight(), limit);
    grid.Frame = frame;

    const size_t total = static_cast<size_t>(grid.Width) * grid.Height;
    grid.SignedCurvature.resize(total, 0.0f);
    grid.GaussianCurvature.resize(total, 0.0f);
    grid.Cavity.resize(total, 0.0f);
    grid.NormalizedHeight.resize(total, 0.0f);
    grid.WorldNormals.resize(total, Vector3(0.0f, 1.0f, 0.0f));

    for (uint32 z = 0u; z < grid.Height; ++z)
    {
        const float32 v = static_cast<float32>(z) / static_cast<float32>(grid.Height - 1u);
        const float32 worldZ = frame.Origin.z + v * frame.SizeZ;
        for (uint32 x = 0u; x < grid.Width; ++x)
        {
            const float32 u = static_cast<float32>(x) / static_cast<float32>(grid.Width - 1u);
            const float32 worldX = frame.Origin.x + u * frame.SizeX;
            const TerrainCurvatureSample s =
                SampleHeightfieldCurvature(heightfield, frame, worldX, worldZ, radiusMeters);
            const size_t idx = static_cast<size_t>(z) * grid.Width + x;
            grid.SignedCurvature[idx] = s.SignedCurvature;
            grid.GaussianCurvature[idx] = s.GaussianCurvature;
            grid.Cavity[idx] = s.Cavity;
            grid.NormalizedHeight[idx] = s.NormalizedHeight;
            grid.WorldNormals[idx] = s.WorldNormal;
        }
    }

    return grid;
}

} // namespace GameEngine::SurfaceAging
