#include "LevelDesign/PolyMesh.h"

#include "Mathematics/Interpolation.h"
#include "Mathematics/Octahedral.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <numbers>
#include <queue>
#include <utility>

namespace GameEngine::LevelDesign
{
namespace
{

using Mathematics::Vector3;

struct DirectedEdge
{
    uint32 From;
    uint32 To;
    uint32 Face;

    std::pair<uint32, uint32> Key() const { return std::minmax(From, To); }
};

std::vector<DirectedEdge> CollectEdges(const PolyMesh& mesh)
{
    std::vector<DirectedEdge> edges;
    edges.reserve(mesh.Corners.size());
    for (uint32 faceIndex = 0; faceIndex < mesh.Faces.size(); ++faceIndex)
    {
        const PolyFace& face = mesh.Faces[faceIndex];
        if (face.CornerCount < 3 || face.FirstCorner > mesh.Corners.size() ||
            face.CornerCount > mesh.Corners.size() - face.FirstCorner)
            continue;
        const auto corners = std::span(mesh.Corners).subspan(face.FirstCorner, face.CornerCount);
        if (std::ranges::any_of(corners, [&](uint32 vertex) { return vertex >= mesh.Positions.size(); }))
            continue;
        for (size_t corner = 0; corner < corners.size(); ++corner)
        {
            const uint32 from = corners[corner];
            const uint32 to = corners[(corner + 1) % corners.size()];
            if (from != to)
                edges.push_back({from, to, faceIndex});
        }
    }
    std::ranges::sort(edges, {}, &DirectedEdge::Key);
    return edges;
}

size_t FindEdgeGroupEnd(std::span<const DirectedEdge> edges, size_t start)
{
    size_t end = start + 1;
    while (end < edges.size() && edges[end].Key() == edges[start].Key())
        ++end;
    return end;
}

std::vector<float32> ComputeEdgeDistance(const PolyMesh& mesh, std::span<const DirectedEdge> edges,
                                         float32 radius)
{
    using Neighbor = std::pair<float32, uint32>;
    radius = std::isfinite(radius) && radius > 0.0f ? radius : 1.0f;
    std::vector<float32> distances(mesh.Positions.size(), radius);
    std::vector<std::vector<Neighbor>> neighbors(mesh.Positions.size());
    std::priority_queue<Neighbor, std::vector<Neighbor>, std::greater<>> pending;
    for (size_t start = 0; start < edges.size();)
    {
        const size_t end = FindEdgeGroupEnd(edges, start);
        const auto [a, b] = edges[start].Key();
        const float32 length = (mesh.Positions[a] - mesh.Positions[b]).Length();
        neighbors[a].emplace_back(length, b);
        neighbors[b].emplace_back(length, a);
        if (end == start + 1)
        {
            for (const uint32 vertex : {a, b})
            {
                if (distances[vertex] == 0.0f)
                    continue;
                distances[vertex] = 0.0f;
                pending.emplace(0.0f, vertex);
            }
        }
        start = end;
    }

    while (!pending.empty())
    {
        const auto [distance, vertex] = pending.top();
        pending.pop();
        if (distance > distances[vertex])
            continue;
        for (const auto& [length, target] : neighbors[vertex])
        {
            const float32 candidate = distance + length;
            if (candidate < distances[target])
            {
                distances[target] = candidate;
                pending.emplace(candidate, target);
            }
        }
    }
    for (float32& value : distances)
        value /= radius;
    return distances;
}

std::vector<float32> ComputeDihedralAttribute(const PolyMesh& mesh, std::span<const DirectedEdge> edges,
                                               GeometryAttribute attribute)
{
    std::vector<Vector3> normals(mesh.Faces.size());
    for (uint32 face = 0; face < mesh.Faces.size(); ++face)
        normals[face] = mesh.ComputeFaceNormal(face);

    std::vector<float32> values(mesh.Positions.size());
    std::vector<float32> weights(mesh.Positions.size());
    for (size_t start = 0; start < edges.size();)
    {
        const size_t end = FindEdgeGroupEnd(edges, start);
        const DirectedEdge& edge = edges[start];
        if (end == start + 2 && edge.From == edges[start + 1].To && edge.Face != edges[start + 1].Face)
        {
            const Vector3 segment = mesh.Positions[edge.To] - mesh.Positions[edge.From];
            const float32 length = segment.Length();
            if (std::isfinite(length) && length > 0.0f)
            {
                const Vector3& a = normals[edge.Face];
                const Vector3& b = normals[edges[start + 1].Face];
                const float32 angle = std::atan2(Vector3::Dot(Vector3::Cross(a, b), segment / length),
                                                 Vector3::Dot(a, b)) / std::numbers::pi_v<float32>;
                for (const uint32 vertex : {edge.From, edge.To})
                {
                    if (attribute == GeometryAttribute::Curvature)
                    {
                        values[vertex] += angle * length;
                        weights[vertex] += length;
                    }
                    else
                    {
                        const float32 strength = attribute == GeometryAttribute::Cavity ? -angle : angle;
                        values[vertex] = std::max(values[vertex], strength);
                    }
                }
            }
        }
        start = end;
    }
    if (attribute == GeometryAttribute::Curvature)
    {
        for (size_t vertex = 0; vertex < values.size(); ++vertex)
            values[vertex] = weights[vertex] > 0.0f ? values[vertex] / weights[vertex] : 0.0f;
    }
    return values;
}

std::vector<Vector3> ComputeVertexNormals(const PolyMesh& mesh)
{
    std::vector<Vector3> normals(mesh.Positions.size());
    std::vector<Vector3> faceNormals(mesh.Faces.size());
    for (uint32 face = 0; face < mesh.Faces.size(); ++face)
        faceNormals[face] = mesh.ComputeFaceNormal(face);
    for (const DirectedEdge& edge : CollectEdges(mesh))
        normals[edge.From] = normals[edge.From] + faceNormals[edge.Face];
    return normals;
}

struct GeometryTriangle
{
    Vector3 A;
    Vector3 B;
    Vector3 C;
    Vector3 Normal;
    Mathematics::AABB Bounds;
    float32 ToleranceSquared;
};

std::vector<GeometryTriangle> CollectGeometryTriangles(const PolyMesh& mesh)
{
    const BuiltLevelMesh built = BuildLevelMesh(mesh);
    std::vector<GeometryTriangle> triangles;
    triangles.reserve(built.TriangleCount());
    for (size_t i = 0; i + 2 < built.Indices.size(); i += 3)
    {
        const Vector3& a = built.Vertices[built.Indices[i]].Position;
        const Vector3& b = built.Vertices[built.Indices[i + 1]].Position;
        const Vector3& c = built.Vertices[built.Indices[i + 2]].Position;
        const Vector3 ab = b - a;
        const Vector3 ac = c - a;
        const Vector3 normal = Vector3::Cross(ab, ac).NormalizeOrZero();
        if (!(normal.LengthSquared() > 0.0f))
            continue;

        constexpr float32 relativeToleranceSquared = 1e-10f;
        const float32 toleranceSquared = std::max(ab.LengthSquared(), ac.LengthSquared()) * relativeToleranceSquared;
        const float32 tolerance = std::sqrt(toleranceSquared);
        Mathematics::AABB bounds{a, a};
        bounds.Expand(b);
        bounds.Expand(c);
        bounds.Inflate({tolerance, tolerance, tolerance});
        triangles.push_back({a, b, c, normal, bounds, toleranceSquared});
    }
    return triangles;
}

bool IntersectGeometryTriangle(const Mathematics::Ray3D& ray, const GeometryTriangle& triangle,
                               float32 maximumDistance, float32& distance)
{
    Vector3 point;
    return Mathematics::IntersectRayPlane(ray, triangle.A, triangle.Normal, distance, point) &&
           distance > 0.0f && distance <= maximumDistance &&
           (point - Mathematics::ClosestPointOnTriangle(point, triangle.A, triangle.B, triangle.C))
                   .LengthSquared() <= triangle.ToleranceSquared;
}

Vector3 UnitOr(const Vector3& value, const Vector3& fallback)
{
    const float32 squaredLength = value.LengthSquared();
    return std::isfinite(squaredLength) ? value.NormalizeOr(fallback) : fallback;
}

std::vector<float32> ComputeThickness(const PolyMesh& mesh, float32 radius)
{
    std::vector<float32> values(mesh.Positions.size());
    if (!std::isfinite(radius) || radius <= 0.0f)
        return values;

    const auto normals = ComputeVertexNormals(mesh);
    const auto triangles = CollectGeometryTriangles(mesh);
    for (size_t vertex = 0; vertex < values.size(); ++vertex)
    {
        const Vector3 inward = UnitOr(normals[vertex], {}) * -1.0f;
        const Mathematics::Ray3D ray{mesh.Positions[vertex], inward};
        float32 nearest = radius;
        bool hit = false;
        for (const GeometryTriangle& triangle : triangles)
        {
            float32 distance = 0.0f;
            if (Vector3::Dot(inward, triangle.Normal) > 0.0f &&
                IntersectGeometryTriangle(ray, triangle, nearest, distance))
            {
                nearest = distance;
                hit = true;
            }
        }
        if (hit)
            values[vertex] = nearest / radius;
    }
    return values;
}

Vector3 SampleVisibleHemisphere(const Vector3& origin, const Vector3& normal, float32 radius,
                                std::span<const GeometryTriangle* const> nearby)
{
    constexpr float32 diagonal = 0.7071067812f;
    static const std::array<Mathematics::Vector2, 8> azimuths{{
        {1.0f, 0.0f}, {diagonal, diagonal}, {0.0f, 1.0f}, {-diagonal, diagonal},
        {-1.0f, 0.0f}, {-diagonal, -diagonal}, {0.0f, -1.0f}, {diagonal, -diagonal}}};
    const Vector3 reference = std::abs(normal.y) < 0.9f ? Vector3(0, 1, 0) : Vector3(1, 0, 0);
    const Vector3 tangent = Vector3::Cross(reference, normal).NormalizeOrZero();
    const Vector3 bitangent = Vector3::Cross(normal, tangent);
    Vector3 visibleSum{};
    for (float32 vertical : {0.25f, 0.75f})
    {
        const float32 ringRadius = std::sqrt(1.0f - vertical * vertical);
        for (const auto& azimuth : azimuths)
        {
            const Vector3 direction =
                (tangent * azimuth.x + bitangent * azimuth.y) * ringRadius + normal * vertical;
            const Mathematics::Ray3D ray{origin, direction};
            const bool blocked = std::ranges::any_of(nearby, [&](const GeometryTriangle* triangle) {
                float32 distance = 0.0f;
                return IntersectGeometryTriangle(ray, *triangle, radius, distance);
            });
            if (!blocked)
                visibleSum = visibleSum + direction;
        }
    }
    return UnitOr(visibleSum, normal);
}

std::vector<float32> ComputeHeightAttribute(const PolyMesh& mesh, GeometryAttribute attribute,
                                             const GeometryAttributeOptions& options)
{
    const Vector3 up = UnitOr(options.Up, {0.0f, 1.0f, 0.0f});
    std::vector<float32> heights;
    heights.reserve(mesh.Positions.size());
    for (const Vector3& position : mesh.Positions)
    {
        const float32 height = Vector3::Dot(position, up);
        heights.push_back(std::isfinite(height) ? height : 0.0f);
    }

    float32 start = options.WindHeightStart;
    float32 end = options.WindHeightEnd;
    if (attribute == GeometryAttribute::Height && !heights.empty())
    {
        const auto [minimum, maximum] = std::ranges::minmax_element(heights);
        start = *minimum;
        end = *maximum;
    }
    if (attribute == GeometryAttribute::GroundProximity)
    {
        if (!std::isfinite(options.GroundHeight) || !std::isfinite(options.GroundFadeDistance) ||
            options.GroundFadeDistance <= 0.0f)
            return std::vector<float32>(heights.size());
        for (float32& height : heights)
            height = 1.0f - Math::Clamp01((height - options.GroundHeight) / options.GroundFadeDistance);
        return heights;
    }
    const float32 range = end - start;
    for (float32& height : heights)
        height = std::isfinite(range) && range > 0.0f ? Math::Clamp01((height - start) / range) : 0.0f;
    return heights;
}

uint32 PackColorChannel(uint32 color, uint8 channel, float32 value)
{
    const uint32 shift = channel * 8u;
    const uint32 byte = static_cast<uint32>(std::lround(Math::Clamp01(value) * 255.0f));
    return (color & ~(0xFFu << shift)) | (byte << shift);
}

} // namespace

std::vector<float32> ComputeGeometryAttribute(const PolyMesh& mesh, GeometryAttribute attribute,
                                              const GeometryAttributeOptions& options)
{
    switch (attribute)
    {
    case GeometryAttribute::Height:
    case GeometryAttribute::WindWeight:
    case GeometryAttribute::GroundProximity:
        return ComputeHeightAttribute(mesh, attribute, options);
    case GeometryAttribute::Thickness:
        return ComputeThickness(mesh, options.ThicknessRadius);
    case GeometryAttribute::EdgeDistance:
        return ComputeEdgeDistance(mesh, CollectEdges(mesh), options.EdgeRadius);
    case GeometryAttribute::Curvature:
    case GeometryAttribute::Cavity:
    case GeometryAttribute::Convexity:
        return ComputeDihedralAttribute(mesh, CollectEdges(mesh), attribute);
    case GeometryAttribute::BentNormal:
        break;
    }
    return {};
}

std::vector<Vector3> ComputeBentNormals(const PolyMesh& mesh, const GeometryAttributeOptions& options)
{
    auto normals = ComputeVertexNormals(mesh);
    const Vector3 up = UnitOr(options.Up, {0.0f, 1.0f, 0.0f});
    for (Vector3& normal : normals)
        normal = UnitOr(normal, up);

    const float32 radius = options.BentNormalRadius;
    if (!std::isfinite(radius) || radius <= 0.0f)
        return normals;
    const auto triangles = CollectGeometryTriangles(mesh);
    const Vector3 extent{radius, radius, radius};
    std::vector<const GeometryTriangle*> nearby;
    for (size_t vertex = 0; vertex < normals.size(); ++vertex)
    {
        const Vector3& origin = mesh.Positions[vertex];
        const Mathematics::AABB region{origin - extent, origin + extent};
        nearby.clear();
        for (const GeometryTriangle& triangle : triangles)
        {
            if (Mathematics::AABB::Intersection(region, triangle.Bounds).IsEmpty())
                continue;
            // Triangles incident to this vertex cannot occlude its hemisphere.
            if ((triangle.A - origin).LengthSquared() == 0.0f ||
                (triangle.B - origin).LengthSquared() == 0.0f ||
                (triangle.C - origin).LengthSquared() == 0.0f)
                continue;
            nearby.push_back(&triangle);
        }
        if (!nearby.empty())
            normals[vertex] = SampleVisibleHemisphere(origin, normals[vertex], radius, nearby);
    }
    return normals;
}

bool WriteGeometryAttribute(PolyMesh& mesh, GeometryAttribute attribute, uint8 channel,
                            const GeometryAttributeOptions& options)
{
    if (channel >= 4u || (attribute == GeometryAttribute::BentNormal && channel >= 3u))
        return false;
    if (attribute == GeometryAttribute::BentNormal)
    {
        const auto normals = ComputeBentNormals(mesh, options);
        mesh.VertexColors.resize(mesh.Positions.size(), 0xFFFFFFFFu);
        for (size_t i = 0; i < normals.size(); ++i)
        {
            const auto encoded = Mathematics::OctahedralEncode(normals[i]);
            uint32& color = mesh.VertexColors[i];
            color = PackColorChannel(color, channel, encoded.x);
            color = PackColorChannel(color, static_cast<uint8>(channel + 1u), encoded.y);
        }
        return true;
    }

    const auto values = ComputeGeometryAttribute(mesh, attribute, options);
    if (values.size() != mesh.Positions.size())
        return false;
    mesh.VertexColors.resize(mesh.Positions.size(), 0xFFFFFFFFu);
    for (size_t i = 0; i < values.size(); ++i)
    {
        const float32 value = attribute == GeometryAttribute::Curvature ? values[i] * 0.5f + 0.5f : values[i];
        mesh.VertexColors[i] = PackColorChannel(mesh.VertexColors[i], channel, value);
    }
    return true;
}

BuiltLevelMesh BuildLevelMesh(const PolyMesh& mesh, std::span<const GeometryAttributeChannel> channels)
{
    if (channels.empty())
        return BuildLevelMesh(mesh);
    PolyMesh colored = mesh;
    for (const GeometryAttributeChannel& channel : channels)
        WriteGeometryAttribute(colored, channel.Attribute, channel.Channel, channel.Options);
    return BuildLevelMesh(colored);
}

} // namespace GameEngine::LevelDesign
