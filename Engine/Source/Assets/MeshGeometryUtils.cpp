#include "Assets/MeshGeometryUtils.h"

#include "Mathematics/Angle.h"
#include "Mathematics/Geometry.h"
#include "Mathematics/Interpolation.h"
#include "Types/FlatMap.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numeric>

namespace GameEngine
{
namespace
{
using Mathematics::AABB;
using Mathematics::Matrix4x4;
using Mathematics::Vector2;
using Mathematics::Vector3;

void UpdateMeshBounds(Mesh& mesh)
{
    if (mesh.Vertices.empty())
    {
        for (int i = 0; i < 3; ++i)
        {
            mesh.MinBounds[i] = 0.0f;
            mesh.MaxBounds[i] = 0.0f;
        }
        return;
    }
    AABB box = AABB::Empty();
    for (const Vertex& v : mesh.Vertices)
        box.Expand(Vector3{v.Position[0], v.Position[1], v.Position[2]});
    mesh.MinBounds[0] = box.min.x;
    mesh.MinBounds[1] = box.min.y;
    mesh.MinBounds[2] = box.min.z;
    mesh.MaxBounds[0] = box.max.x;
    mesh.MaxBounds[1] = box.max.y;
    mesh.MaxBounds[2] = box.max.z;
}

Vector3 VertexPos(const Vertex& v)
{
    return Vector3{v.Position[0], v.Position[1], v.Position[2]};
}

Vector3 VertexNorm(const Vertex& v)
{
    return Vector3{v.Normal[0], v.Normal[1], v.Normal[2]};
}

Vertex MakeMeshVertex(const Vector3& pos, const Vector3& norm, const Vector2& uv)
{
    Vertex v{};
    v.Position[0] = pos.x;
    v.Position[1] = pos.y;
    v.Position[2] = pos.z;
    v.Normal[0] = norm.x;
    v.Normal[1] = norm.y;
    v.Normal[2] = norm.z;
    v.TexCoords[0] = uv.x;
    v.TexCoords[1] = uv.y;
    return v;
}

float32 SignedArea2D(std::span<const Vector2> ring)
{
    double area = 0.0;
    const size_t n = ring.size();
    for (size_t i = 0; i < n; ++i)
    {
        const Vector2& a = ring[i];
        const Vector2& b = ring[(i + 1) % n];
        area += static_cast<double>(a.x) * b.y - static_cast<double>(b.x) * a.y;
    }
    return static_cast<float32>(0.5 * area);
}

float32 Cross2D(const Vector2& a, const Vector2& b, const Vector2& c)
{
    return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
}

bool PointInTriangle2D(const Vector2& p, const Vector2& a, const Vector2& b, const Vector2& c)
{
    const float32 c1 = Cross2D(a, b, p);
    const float32 c2 = Cross2D(b, c, p);
    const float32 c3 = Cross2D(c, a, p);
    const bool allPos = c1 >= -1.0e-6f && c2 >= -1.0e-6f && c3 >= -1.0e-6f;
    const bool allNeg = c1 <= 1.0e-6f && c2 <= 1.0e-6f && c3 <= 1.0e-6f;
    return allPos || allNeg;
}

bool SegmentsIntersect2D(const Vector2& p1, const Vector2& p2, const Vector2& q1, const Vector2& q2)
{
    auto orient = [](const Vector2& a, const Vector2& b, const Vector2& c)
    {
        return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
    };
    const float32 o1 = orient(p1, p2, q1);
    const float32 o2 = orient(p1, p2, q2);
    const float32 o3 = orient(q1, q2, p1);
    const float32 o4 = orient(q1, q2, p2);
    return (o1 * o2 < -1.0e-9f) && (o3 * o4 < -1.0e-9f);
}

struct QuantizedCellVertex
{
    int64_t x = 0;
    int64_t y = 0;
    int64_t z = 0;
    uint32 index = 0;
};

// Closest squared distance from point `p` to triangle `(a, b, c)`.
float32 PointTriangleDistSq(const Vector3& p, const Vector3& a, const Vector3& b, const Vector3& c)
{
    const Vector3 ab = b - a;
    const Vector3 ac = c - a;
    const Vector3 ap = p - a;

    const float32 d1 = Vector3::Dot(ab, ap);
    const float32 d2 = Vector3::Dot(ac, ap);
    if (d1 <= 0.0f && d2 <= 0.0f)
        return (p - a).LengthSquared();

    const Vector3 bp = p - b;
    const float32 d3 = Vector3::Dot(ab, bp);
    const float32 d4 = Vector3::Dot(ac, bp);
    if (d3 >= 0.0f && d4 <= d3)
        return (p - b).LengthSquared();

    const float32 vc = d1 * d4 - d3 * d2;
    if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f)
    {
        const float32 v = d1 / (d1 - d3);
        return (p - (a + ab * v)).LengthSquared();
    }

    const Vector3 cp = p - c;
    const float32 d5 = Vector3::Dot(ab, cp);
    const float32 d6 = Vector3::Dot(ac, cp);
    if (d6 >= 0.0f && d5 <= d6)
        return (p - c).LengthSquared();

    const float32 vb = d5 * d2 - d1 * d6;
    if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f)
    {
        const float32 w = d2 / (d2 - d6);
        return (p - (a + ac * w)).LengthSquared();
    }

    const float32 va = d3 * d6 - d5 * d4;
    if (va <= 0.0f && (d4 - d3) >= 0.0f && (d5 - d6) >= 0.0f)
    {
        const float32 w = (d4 - d3) / ((d4 - d3) + (d5 - d6));
        return (p - Mathematics::Lerp(b, c, w)).LengthSquared();
    }

    const float32 denom = 1.0f / (va + vb + vc);
    const float32 v = vb * denom;
    const float32 w = vc * denom;
    return (p - (a + ab * v + ac * w)).LengthSquared();
}

bool RayIntersectsTriangle(const Vector3& orig, const Vector3& dir,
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
    const float32 t = f * Vector3::Dot(e2, q);
    return t > 1.0e-6f;
}

// Paul Bourke Marching Cubes lookup tables (public domain).
constexpr int kEdgeTable[256] = {
    0x0, 0x109, 0x203, 0x30a, 0x406, 0x50f, 0x605, 0x70c, 0x80c, 0x905, 0xa0f, 0xb06, 0xc0a, 0xd03, 0xe09, 0xf00,
    0x190, 0x99, 0x393, 0x29a, 0x596, 0x49f, 0x795, 0x69c, 0x99c, 0x895, 0xb9f, 0xa96, 0xd9a, 0xc93, 0xf99, 0xe90,
    0x230, 0x339, 0x33, 0x13a, 0x636, 0x73f, 0x435, 0x53c, 0xa3c, 0xb35, 0x83f, 0x936, 0xe3a, 0xf33, 0xc39, 0xd30,
    0x3a0, 0x2a9, 0x1a3, 0xaa, 0x7a6, 0x6af, 0x5a5, 0x4ac, 0xbac, 0xaa5, 0x9af, 0x8a6, 0xfaa, 0xea3, 0xda9, 0xca0,
    0x460, 0x569, 0x663, 0x76a, 0x66, 0x16f, 0x265, 0x36c, 0xc6c, 0xd65, 0xe6f, 0xf66, 0x86a, 0x963, 0xa69, 0xb60,
    0x5f0, 0x4f9, 0x7f3, 0x6fa, 0x1f6, 0xff, 0x3f5, 0x2fc, 0xdfc, 0xcf5, 0xfff, 0xef6, 0x9fa, 0x8f3, 0xbf9, 0xaf0,
    0x650, 0x759, 0x453, 0x55a, 0x256, 0x35f, 0x55, 0x15c, 0xe5c, 0xf55, 0xc5f, 0xd56, 0xa5a, 0xb53, 0x859, 0x950,
    0x7c0, 0x6c9, 0x5c3, 0x4ca, 0x3c6, 0x2cf, 0x1c5, 0xcc, 0xfcc, 0xec5, 0xdcf, 0xcc6, 0xbca, 0xac3, 0x9c9, 0x8c0,
    0x8c0, 0x9c9, 0xac3, 0xbca, 0xcc6, 0xdcf, 0xec5, 0xfcc, 0xcc, 0x1c5, 0x2cf, 0x3c6, 0x4ca, 0x5c3, 0x6c9, 0x7c0,
    0x950, 0x859, 0xb53, 0xa5a, 0xd56, 0xc5f, 0xf55, 0xe5c, 0x15c, 0x55, 0x35f, 0x256, 0x55a, 0x453, 0x759, 0x650,
    0xaf0, 0xbf9, 0x8f3, 0x9fa, 0xef6, 0xfff, 0xcf5, 0xdfc, 0x2fc, 0x3f5, 0xff, 0x1f6, 0x6fa, 0x7f3, 0x4f9, 0x5f0,
    0xb60, 0xa69, 0x963, 0x86a, 0xf66, 0xe6f, 0xd65, 0xc6c, 0x36c, 0x265, 0x16f, 0x66, 0x76a, 0x663, 0x569, 0x460,
    0xca0, 0xda9, 0xea3, 0xfaa, 0x8a6, 0x9af, 0xaa5, 0xbac, 0x4ac, 0x5a5, 0x6af, 0x7a6, 0xaa, 0x1a3, 0x2a9, 0x3a0,
    0xd30, 0xc39, 0xf33, 0xe3a, 0x936, 0x83f, 0xb35, 0xa3c, 0x53c, 0x435, 0x73f, 0x636, 0x13a, 0x33, 0x339, 0x230,
    0xe90, 0xf99, 0xc93, 0xd9a, 0xa96, 0xb9f, 0x895, 0x99c, 0x69c, 0x795, 0x49f, 0x596, 0x29a, 0x393, 0x99, 0x190,
    0xf00, 0xe09, 0xd03, 0xc0a, 0xb06, 0xa0f, 0x905, 0x80c, 0x70c, 0x605, 0x50f, 0x406, 0x30a, 0x203, 0x109, 0x0};

constexpr int kTriTable[256][16] = {
    {-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {0, 8, 3, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {0, 1, 9, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {1, 8, 3, 9, 8, 1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {1, 2, 10, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {0, 8, 3, 1, 2, 10, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {9, 2, 10, 0, 2, 9, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {2, 8, 3, 2, 10, 8, 10, 9, 8, -1, -1, -1, -1, -1, -1, -1},
    {3, 11, 2, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {0, 11, 2, 8, 11, 0, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {1, 9, 0, 2, 3, 11, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {1, 11, 2, 1, 9, 11, 9, 8, 11, -1, -1, -1, -1, -1, -1, -1},
    {3, 10, 1, 11, 10, 3, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {0, 10, 1, 0, 8, 10, 8, 11, 10, -1, -1, -1, -1, -1, -1, -1},
    {3, 9, 0, 3, 11, 9, 11, 10, 9, -1, -1, -1, -1, -1, -1, -1},
    {9, 8, 10, 10, 8, 11, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {4, 7, 8, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {4, 3, 0, 7, 3, 4, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {0, 1, 9, 8, 4, 7, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {4, 1, 9, 4, 7, 1, 7, 3, 1, -1, -1, -1, -1, -1, -1, -1},
    {1, 2, 10, 8, 4, 7, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {3, 4, 7, 3, 0, 4, 1, 2, 10, -1, -1, -1, -1, -1, -1, -1},
    {9, 2, 10, 9, 0, 2, 8, 4, 7, -1, -1, -1, -1, -1, -1, -1},
    {2, 10, 9, 2, 9, 7, 2, 7, 3, 7, 9, 4, -1, -1, -1, -1},
    {8, 4, 7, 3, 11, 2, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {11, 4, 7, 11, 2, 4, 2, 0, 4, -1, -1, -1, -1, -1, -1, -1},
    {9, 0, 1, 8, 4, 7, 2, 3, 11, -1, -1, -1, -1, -1, -1, -1},
    {4, 7, 11, 9, 4, 11, 9, 11, 2, 9, 2, 1, -1, -1, -1, -1},
    {3, 10, 1, 3, 11, 10, 7, 8, 4, -1, -1, -1, -1, -1, -1, -1},
    {1, 11, 10, 1, 4, 11, 1, 0, 4, 7, 11, 4, -1, -1, -1, -1},
    {4, 7, 8, 9, 0, 11, 9, 11, 10, 11, 0, 3, -1, -1, -1, -1},
    {4, 7, 11, 4, 11, 9, 9, 11, 10, -1, -1, -1, -1, -1, -1, -1},
    {9, 5, 4, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {9, 5, 4, 0, 8, 3, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {0, 5, 4, 1, 5, 0, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {8, 5, 4, 8, 3, 5, 3, 1, 5, -1, -1, -1, -1, -1, -1, -1},
    {1, 2, 10, 9, 5, 4, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {3, 0, 8, 1, 2, 10, 4, 9, 5, -1, -1, -1, -1, -1, -1, -1},
    {5, 2, 10, 5, 4, 2, 4, 0, 2, -1, -1, -1, -1, -1, -1, -1},
    {2, 10, 5, 3, 2, 5, 3, 5, 4, 3, 4, 8, -1, -1, -1, -1},
    {9, 5, 4, 2, 3, 11, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {0, 11, 2, 0, 8, 11, 4, 9, 5, -1, -1, -1, -1, -1, -1, -1},
    {0, 5, 4, 0, 1, 5, 2, 3, 11, -1, -1, -1, -1, -1, -1, -1},
    {2, 1, 5, 2, 5, 8, 2, 8, 11, 4, 8, 5, -1, -1, -1, -1},
    {10, 3, 11, 10, 1, 3, 9, 5, 4, -1, -1, -1, -1, -1, -1, -1},
    {4, 9, 5, 0, 8, 1, 8, 10, 1, 8, 11, 10, -1, -1, -1, -1},
    {5, 4, 0, 5, 0, 11, 5, 11, 10, 11, 0, 3, -1, -1, -1, -1},
    {5, 4, 8, 5, 8, 10, 10, 8, 11, -1, -1, -1, -1, -1, -1, -1},
    {9, 7, 8, 5, 7, 9, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {9, 3, 0, 9, 5, 3, 5, 7, 3, -1, -1, -1, -1, -1, -1, -1},
    {0, 7, 8, 0, 1, 7, 1, 5, 7, -1, -1, -1, -1, -1, -1, -1},
    {1, 5, 3, 3, 5, 7, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {9, 7, 8, 9, 5, 7, 10, 1, 2, -1, -1, -1, -1, -1, -1, -1},
    {10, 1, 2, 9, 5, 0, 5, 3, 0, 5, 7, 3, -1, -1, -1, -1},
    {8, 0, 2, 8, 2, 5, 8, 5, 7, 10, 5, 2, -1, -1, -1, -1},
    {2, 10, 5, 2, 5, 3, 3, 5, 7, -1, -1, -1, -1, -1, -1, -1},
    {7, 9, 5, 7, 8, 9, 3, 11, 2, -1, -1, -1, -1, -1, -1, -1},
    {9, 5, 7, 9, 7, 2, 9, 2, 0, 2, 7, 11, -1, -1, -1, -1},
    {2, 3, 11, 0, 1, 8, 1, 7, 8, 1, 5, 7, -1, -1, -1, -1},
    {11, 2, 1, 11, 1, 7, 7, 1, 5, -1, -1, -1, -1, -1, -1, -1},
    {9, 5, 8, 8, 5, 7, 10, 1, 3, 10, 3, 11, -1, -1, -1, -1},
    {5, 7, 0, 5, 0, 9, 7, 11, 0, 1, 0, 10, 11, 10, 0, -1},
    {11, 10, 0, 11, 0, 3, 10, 5, 0, 8, 0, 7, 5, 7, 0, -1},
    {11, 10, 5, 7, 11, 5, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {10, 6, 5, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {0, 8, 3, 5, 10, 6, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {9, 0, 1, 5, 10, 6, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {1, 8, 3, 1, 9, 8, 5, 10, 6, -1, -1, -1, -1, -1, -1, -1},
    {1, 6, 5, 2, 6, 1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {1, 6, 5, 1, 2, 6, 3, 0, 8, -1, -1, -1, -1, -1, -1, -1},
    {9, 6, 5, 9, 0, 6, 0, 2, 6, -1, -1, -1, -1, -1, -1, -1},
    {5, 9, 8, 5, 8, 2, 5, 2, 6, 3, 2, 8, -1, -1, -1, -1},
    {2, 3, 11, 10, 6, 5, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {11, 0, 8, 11, 2, 0, 10, 6, 5, -1, -1, -1, -1, -1, -1, -1},
    {0, 1, 9, 2, 3, 11, 5, 10, 6, -1, -1, -1, -1, -1, -1, -1},
    {5, 10, 6, 1, 9, 2, 9, 11, 2, 9, 8, 11, -1, -1, -1, -1},
    {6, 3, 11, 6, 5, 3, 5, 1, 3, -1, -1, -1, -1, -1, -1, -1},
    {0, 8, 11, 0, 11, 5, 0, 5, 1, 5, 11, 6, -1, -1, -1, -1},
    {3, 11, 6, 0, 3, 6, 0, 6, 5, 0, 5, 9, -1, -1, -1, -1},
    {6, 5, 9, 6, 9, 11, 11, 9, 8, -1, -1, -1, -1, -1, -1, -1},
    {5, 10, 6, 4, 7, 8, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {4, 3, 0, 4, 7, 3, 6, 5, 10, -1, -1, -1, -1, -1, -1, -1},
    {1, 9, 0, 5, 10, 6, 8, 4, 7, -1, -1, -1, -1, -1, -1, -1},
    {10, 6, 5, 1, 9, 7, 1, 7, 3, 7, 9, 4, -1, -1, -1, -1},
    {6, 1, 2, 6, 5, 1, 4, 7, 8, -1, -1, -1, -1, -1, -1, -1},
    {1, 2, 5, 5, 2, 6, 3, 0, 4, 3, 4, 7, -1, -1, -1, -1},
    {8, 4, 7, 9, 0, 5, 0, 6, 5, 0, 2, 6, -1, -1, -1, -1},
    {7, 3, 9, 7, 9, 4, 3, 2, 9, 5, 9, 6, 2, 6, 9, -1},
    {3, 11, 2, 7, 8, 4, 10, 6, 5, -1, -1, -1, -1, -1, -1, -1},
    {5, 10, 6, 4, 7, 2, 4, 2, 0, 2, 7, 11, -1, -1, -1, -1},
    {0, 1, 9, 4, 7, 8, 2, 3, 11, 5, 10, 6, -1, -1, -1, -1},
    {9, 2, 1, 9, 11, 2, 9, 4, 11, 7, 11, 4, 5, 10, 6, -1},
    {8, 4, 7, 3, 11, 5, 3, 5, 1, 5, 11, 6, -1, -1, -1, -1},
    {5, 1, 11, 5, 11, 6, 1, 0, 11, 7, 11, 4, 0, 4, 11, -1},
    {0, 5, 9, 0, 6, 5, 0, 3, 6, 11, 6, 3, 8, 4, 7, -1},
    {6, 5, 9, 6, 9, 11, 4, 7, 9, 7, 11, 9, -1, -1, -1, -1},
    {10, 4, 9, 6, 4, 10, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {4, 10, 6, 4, 9, 10, 0, 8, 3, -1, -1, -1, -1, -1, -1, -1},
    {10, 0, 1, 10, 6, 0, 6, 4, 0, -1, -1, -1, -1, -1, -1, -1},
    {8, 3, 1, 8, 1, 6, 8, 6, 4, 6, 1, 10, -1, -1, -1, -1},
    {1, 4, 9, 1, 2, 4, 2, 6, 4, -1, -1, -1, -1, -1, -1, -1},
    {3, 0, 8, 1, 2, 9, 2, 4, 9, 2, 6, 4, -1, -1, -1, -1},
    {0, 2, 4, 4, 2, 6, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {8, 3, 2, 8, 2, 4, 4, 2, 6, -1, -1, -1, -1, -1, -1, -1},
    {10, 4, 9, 10, 6, 4, 11, 2, 3, -1, -1, -1, -1, -1, -1, -1},
    {0, 8, 2, 2, 8, 11, 4, 9, 10, 4, 10, 6, -1, -1, -1, -1},
    {3, 11, 2, 0, 1, 6, 0, 6, 4, 6, 1, 10, -1, -1, -1, -1},
    {6, 4, 1, 6, 1, 10, 4, 8, 1, 2, 1, 11, 8, 11, 1, -1},
    {9, 6, 4, 9, 3, 6, 9, 1, 3, 11, 6, 3, -1, -1, -1, -1},
    {8, 11, 1, 8, 1, 0, 11, 6, 1, 9, 1, 4, 6, 4, 1, -1},
    {3, 11, 6, 3, 6, 0, 0, 6, 4, -1, -1, -1, -1, -1, -1, -1},
    {6, 4, 8, 11, 6, 8, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {7, 10, 6, 7, 8, 10, 8, 9, 10, -1, -1, -1, -1, -1, -1, -1},
    {0, 7, 3, 0, 10, 7, 0, 9, 10, 6, 7, 10, -1, -1, -1, -1},
    {10, 6, 7, 1, 10, 7, 1, 7, 8, 1, 8, 0, -1, -1, -1, -1},
    {10, 6, 7, 10, 7, 1, 1, 7, 3, -1, -1, -1, -1, -1, -1, -1},
    {1, 2, 6, 1, 6, 8, 1, 8, 9, 8, 6, 7, -1, -1, -1, -1},
    {2, 6, 9, 2, 9, 1, 6, 7, 9, 0, 9, 3, 7, 3, 9, -1},
    {7, 8, 0, 7, 0, 6, 6, 0, 2, -1, -1, -1, -1, -1, -1, -1},
    {7, 3, 2, 6, 7, 2, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {2, 3, 11, 10, 6, 8, 10, 8, 9, 8, 6, 7, -1, -1, -1, -1},
    {2, 0, 7, 2, 7, 11, 0, 9, 7, 6, 7, 10, 9, 10, 7, -1},
    {1, 8, 0, 1, 7, 8, 1, 10, 7, 6, 7, 10, 2, 3, 11, -1},
    {11, 2, 1, 11, 1, 7, 10, 6, 1, 6, 7, 1, -1, -1, -1, -1},
    {8, 9, 6, 8, 6, 7, 9, 1, 6, 11, 6, 3, 1, 3, 6, -1},
    {0, 9, 1, 11, 6, 7, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {7, 8, 0, 7, 0, 6, 3, 11, 0, 11, 6, 0, -1, -1, -1, -1},
    {7, 11, 6, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {7, 6, 11, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {3, 0, 8, 11, 7, 6, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {0, 1, 9, 11, 7, 6, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {8, 1, 9, 8, 3, 1, 11, 7, 6, -1, -1, -1, -1, -1, -1, -1},
    {10, 1, 2, 6, 11, 7, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {1, 2, 10, 3, 0, 8, 6, 11, 7, -1, -1, -1, -1, -1, -1, -1},
    {2, 9, 0, 2, 10, 9, 6, 11, 7, -1, -1, -1, -1, -1, -1, -1},
    {6, 11, 7, 2, 10, 3, 10, 8, 3, 10, 9, 8, -1, -1, -1, -1},
    {7, 2, 3, 6, 2, 7, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {7, 0, 8, 7, 6, 0, 6, 2, 0, -1, -1, -1, -1, -1, -1, -1},
    {2, 7, 6, 2, 3, 7, 0, 1, 9, -1, -1, -1, -1, -1, -1, -1},
    {1, 6, 2, 1, 8, 6, 1, 9, 8, 8, 7, 6, -1, -1, -1, -1},
    {10, 7, 6, 10, 1, 7, 1, 3, 7, -1, -1, -1, -1, -1, -1, -1},
    {10, 7, 6, 1, 7, 10, 1, 8, 7, 1, 0, 8, -1, -1, -1, -1},
    {0, 3, 7, 0, 7, 10, 0, 10, 9, 6, 10, 7, -1, -1, -1, -1},
    {7, 6, 10, 7, 10, 8, 8, 10, 9, -1, -1, -1, -1, -1, -1, -1},
    {6, 8, 4, 11, 8, 6, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {3, 6, 11, 3, 0, 6, 0, 4, 6, -1, -1, -1, -1, -1, -1, -1},
    {8, 6, 11, 8, 4, 6, 9, 0, 1, -1, -1, -1, -1, -1, -1, -1},
    {9, 4, 6, 9, 6, 3, 9, 3, 1, 11, 3, 6, -1, -1, -1, -1},
    {6, 8, 4, 6, 11, 8, 2, 10, 1, -1, -1, -1, -1, -1, -1, -1},
    {1, 2, 10, 3, 0, 11, 0, 6, 11, 0, 4, 6, -1, -1, -1, -1},
    {4, 11, 8, 4, 6, 11, 0, 2, 9, 2, 10, 9, -1, -1, -1, -1},
    {10, 9, 3, 10, 3, 2, 9, 4, 3, 11, 3, 6, 4, 6, 3, -1},
    {8, 2, 3, 8, 4, 2, 4, 6, 2, -1, -1, -1, -1, -1, -1, -1},
    {0, 4, 2, 4, 6, 2, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {1, 9, 0, 2, 3, 4, 2, 4, 6, 4, 3, 8, -1, -1, -1, -1},
    {1, 9, 4, 1, 4, 2, 2, 4, 6, -1, -1, -1, -1, -1, -1, -1},
    {8, 1, 3, 8, 6, 1, 8, 4, 6, 6, 10, 1, -1, -1, -1, -1},
    {10, 1, 0, 10, 0, 6, 6, 0, 4, -1, -1, -1, -1, -1, -1, -1},
    {4, 6, 3, 4, 3, 8, 6, 10, 3, 0, 3, 9, 10, 9, 3, -1},
    {10, 9, 4, 6, 10, 4, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {4, 9, 5, 7, 6, 11, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {0, 8, 3, 4, 9, 5, 11, 7, 6, -1, -1, -1, -1, -1, -1, -1},
    {5, 0, 1, 5, 4, 0, 7, 6, 11, -1, -1, -1, -1, -1, -1, -1},
    {11, 7, 6, 8, 3, 4, 3, 5, 4, 3, 1, 5, -1, -1, -1, -1},
    {9, 5, 4, 10, 1, 2, 7, 6, 11, -1, -1, -1, -1, -1, -1, -1},
    {6, 11, 7, 1, 2, 10, 0, 8, 3, 4, 9, 5, -1, -1, -1, -1},
    {7, 6, 11, 5, 4, 10, 4, 2, 10, 4, 0, 2, -1, -1, -1, -1},
    {3, 4, 8, 3, 5, 4, 3, 2, 5, 10, 5, 2, 11, 7, 6, -1},
    {7, 2, 3, 7, 6, 2, 5, 4, 9, -1, -1, -1, -1, -1, -1, -1},
    {9, 5, 4, 0, 8, 6, 0, 6, 2, 6, 8, 7, -1, -1, -1, -1},
    {3, 6, 2, 3, 7, 6, 1, 5, 0, 5, 4, 0, -1, -1, -1, -1},
    {6, 2, 8, 6, 8, 7, 2, 1, 8, 4, 8, 5, 1, 5, 8, -1},
    {9, 5, 4, 10, 1, 6, 1, 7, 6, 1, 3, 7, -1, -1, -1, -1},
    {1, 6, 10, 1, 7, 6, 1, 0, 7, 8, 7, 0, 9, 5, 4, -1},
    {4, 0, 10, 4, 10, 5, 0, 3, 10, 6, 10, 7, 3, 7, 10, -1},
    {7, 6, 10, 7, 10, 8, 5, 4, 10, 4, 8, 10, -1, -1, -1, -1},
    {6, 9, 5, 6, 11, 9, 11, 8, 9, -1, -1, -1, -1, -1, -1, -1},
    {3, 6, 11, 0, 6, 3, 0, 5, 6, 0, 9, 5, -1, -1, -1, -1},
    {0, 11, 8, 0, 5, 11, 0, 1, 5, 5, 6, 11, -1, -1, -1, -1},
    {6, 11, 3, 6, 3, 5, 5, 3, 1, -1, -1, -1, -1, -1, -1, -1},
    {1, 2, 10, 9, 5, 11, 9, 11, 8, 11, 5, 6, -1, -1, -1, -1},
    {0, 11, 3, 0, 6, 11, 0, 9, 6, 5, 6, 9, 1, 2, 10, -1},
    {11, 8, 5, 11, 5, 6, 8, 0, 5, 10, 5, 2, 0, 2, 5, -1},
    {6, 11, 3, 6, 3, 5, 2, 10, 3, 10, 5, 3, -1, -1, -1, -1},
    {5, 8, 9, 5, 2, 8, 5, 6, 2, 3, 8, 2, -1, -1, -1, -1},
    {9, 5, 6, 9, 6, 0, 0, 6, 2, -1, -1, -1, -1, -1, -1, -1},
    {1, 5, 8, 1, 8, 0, 5, 6, 8, 3, 8, 2, 6, 2, 8, -1},
    {1, 5, 6, 2, 1, 6, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {1, 3, 6, 1, 6, 10, 3, 8, 6, 5, 6, 9, 8, 9, 6, -1},
    {10, 1, 0, 10, 0, 6, 9, 5, 0, 5, 6, 0, -1, -1, -1, -1},
    {0, 3, 8, 5, 6, 10, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {10, 5, 6, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {11, 5, 10, 7, 5, 11, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {11, 5, 10, 11, 7, 5, 8, 3, 0, -1, -1, -1, -1, -1, -1, -1},
    {5, 11, 7, 5, 10, 11, 1, 9, 0, -1, -1, -1, -1, -1, -1, -1},
    {10, 7, 5, 10, 11, 7, 9, 8, 1, 8, 3, 1, -1, -1, -1, -1},
    {11, 1, 2, 11, 7, 1, 7, 5, 1, -1, -1, -1, -1, -1, -1, -1},
    {0, 8, 3, 1, 2, 7, 1, 7, 5, 7, 2, 11, -1, -1, -1, -1},
    {9, 7, 5, 9, 2, 7, 9, 0, 2, 2, 11, 7, -1, -1, -1, -1},
    {7, 5, 2, 7, 2, 11, 5, 9, 2, 3, 2, 8, 9, 8, 2, -1},
    {2, 5, 10, 2, 3, 5, 3, 7, 5, -1, -1, -1, -1, -1, -1, -1},
    {8, 2, 0, 8, 5, 2, 8, 7, 5, 10, 2, 5, -1, -1, -1, -1},
    {9, 0, 1, 5, 10, 3, 5, 3, 7, 3, 10, 2, -1, -1, -1, -1},
    {9, 8, 2, 9, 2, 1, 8, 7, 2, 10, 2, 5, 7, 5, 2, -1},
    {1, 3, 5, 3, 7, 5, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {0, 8, 7, 0, 7, 1, 1, 7, 5, -1, -1, -1, -1, -1, -1, -1},
    {9, 0, 3, 9, 3, 5, 5, 3, 7, -1, -1, -1, -1, -1, -1, -1},
    {9, 8, 7, 5, 9, 7, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {5, 8, 4, 5, 10, 8, 10, 11, 8, -1, -1, -1, -1, -1, -1, -1},
    {5, 0, 4, 5, 11, 0, 5, 10, 11, 11, 3, 0, -1, -1, -1, -1},
    {0, 1, 9, 8, 4, 10, 8, 10, 11, 10, 4, 5, -1, -1, -1, -1},
    {10, 11, 4, 10, 4, 5, 11, 3, 4, 9, 4, 1, 3, 1, 4, -1},
    {2, 5, 1, 2, 8, 5, 2, 11, 8, 4, 5, 8, -1, -1, -1, -1},
    {0, 4, 11, 0, 11, 3, 4, 5, 11, 2, 11, 1, 5, 1, 11, -1},
    {0, 2, 5, 0, 5, 9, 2, 11, 5, 4, 5, 8, 11, 8, 5, -1},
    {9, 4, 5, 2, 11, 3, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {2, 5, 10, 3, 5, 2, 3, 4, 5, 3, 8, 4, -1, -1, -1, -1},
    {5, 10, 2, 5, 2, 4, 4, 2, 0, -1, -1, -1, -1, -1, -1, -1},
    {3, 10, 2, 3, 5, 10, 3, 8, 5, 4, 5, 8, 0, 1, 9, -1},
    {5, 10, 2, 5, 2, 4, 1, 9, 2, 9, 4, 2, -1, -1, -1, -1},
    {8, 4, 5, 8, 5, 3, 3, 5, 1, -1, -1, -1, -1, -1, -1, -1},
    {0, 4, 5, 1, 0, 5, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {8, 4, 5, 8, 5, 3, 9, 0, 5, 0, 3, 5, -1, -1, -1, -1},
    {9, 4, 5, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {4, 11, 7, 4, 9, 11, 9, 10, 11, -1, -1, -1, -1, -1, -1, -1},
    {0, 8, 3, 4, 9, 7, 9, 11, 7, 9, 10, 11, -1, -1, -1, -1},
    {1, 10, 11, 1, 11, 4, 1, 4, 0, 7, 4, 11, -1, -1, -1, -1},
    {3, 1, 4, 3, 4, 8, 1, 10, 4, 7, 4, 11, 10, 11, 4, -1},
    {4, 11, 7, 9, 11, 4, 9, 2, 11, 9, 1, 2, -1, -1, -1, -1},
    {9, 7, 4, 9, 11, 7, 9, 1, 11, 2, 11, 1, 0, 8, 3, -1},
    {11, 7, 4, 11, 4, 2, 2, 4, 0, -1, -1, -1, -1, -1, -1, -1},
    {11, 7, 4, 11, 4, 2, 8, 3, 4, 3, 2, 4, -1, -1, -1, -1},
    {2, 9, 10, 2, 7, 9, 2, 3, 7, 7, 4, 9, -1, -1, -1, -1},
    {9, 10, 7, 9, 7, 4, 10, 2, 7, 8, 7, 0, 2, 0, 7, -1},
    {3, 7, 10, 3, 10, 2, 7, 4, 10, 1, 10, 0, 4, 0, 10, -1},
    {1, 10, 2, 8, 7, 4, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {4, 9, 1, 4, 1, 7, 7, 1, 3, -1, -1, -1, -1, -1, -1, -1},
    {4, 9, 1, 4, 1, 7, 0, 8, 1, 8, 7, 1, -1, -1, -1, -1},
    {4, 0, 3, 7, 4, 3, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {4, 8, 7, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {9, 10, 8, 10, 11, 8, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {3, 0, 9, 3, 9, 11, 11, 9, 10, -1, -1, -1, -1, -1, -1, -1},
    {0, 1, 10, 0, 10, 8, 8, 10, 11, -1, -1, -1, -1, -1, -1, -1},
    {3, 1, 10, 11, 3, 10, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {1, 2, 11, 1, 11, 9, 9, 11, 8, -1, -1, -1, -1, -1, -1, -1},
    {3, 0, 9, 3, 9, 11, 1, 2, 9, 2, 11, 9, -1, -1, -1, -1},
    {0, 2, 11, 8, 0, 11, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {3, 2, 11, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {2, 3, 8, 2, 8, 10, 10, 8, 9, -1, -1, -1, -1, -1, -1, -1},
    {9, 10, 2, 0, 9, 2, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {2, 3, 8, 2, 8, 10, 0, 1, 8, 1, 10, 8, -1, -1, -1, -1},
    {1, 10, 2, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {1, 3, 8, 9, 1, 8, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {0, 9, 1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {0, 3, 8, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
    {-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1}};
} // namespace

float32 MeshDistanceFieldGrid::Sample(const Vector3& position) const
{
    if (DimX < 2 || DimY < 2 || DimZ < 2 || Distances.empty())
        return 0.0f;

    const Vector3 extent = MaxBounds - MinBounds;
    const float32 fx = Math::Clamp01((position.x - MinBounds.x) / std::max(extent.x, 1.0e-6f)) *
                       static_cast<float32>(DimX - 1u);
    const float32 fy = Math::Clamp01((position.y - MinBounds.y) / std::max(extent.y, 1.0e-6f)) *
                       static_cast<float32>(DimY - 1u);
    const float32 fz = Math::Clamp01((position.z - MinBounds.z) / std::max(extent.z, 1.0e-6f)) *
                       static_cast<float32>(DimZ - 1u);

    const uint32 x0 = std::min(static_cast<uint32>(fx), DimX - 2u);
    const uint32 y0 = std::min(static_cast<uint32>(fy), DimY - 2u);
    const uint32 z0 = std::min(static_cast<uint32>(fz), DimZ - 2u);
    const float32 tx = fx - static_cast<float32>(x0);
    const float32 ty = fy - static_cast<float32>(y0);
    const float32 tz = fz - static_cast<float32>(z0);

    auto at = [&](uint32 x, uint32 y, uint32 z) -> float32
    {
        return Distances[(static_cast<size_t>(z) * DimY + y) * DimX + x];
    };

    const float32 c00 = at(x0, y0, z0) * (1.0f - tx) + at(x0 + 1u, y0, z0) * tx;
    const float32 c10 = at(x0, y0 + 1u, z0) * (1.0f - tx) + at(x0 + 1u, y0 + 1u, z0) * tx;
    const float32 c01 = at(x0, y0, z0 + 1u) * (1.0f - tx) + at(x0 + 1u, y0, z0 + 1u) * tx;
    const float32 c11 = at(x0, y0 + 1u, z0 + 1u) * (1.0f - tx) + at(x0 + 1u, y0 + 1u, z0 + 1u) * tx;
    const float32 c0 = c00 * (1.0f - ty) + c10 * ty;
    const float32 c1 = c01 * (1.0f - ty) + c11 * ty;
    return c0 * (1.0f - tz) + c1 * tz;
}

namespace MeshGeometryUtils
{

Mesh MergeMeshes(std::span<const Mesh> meshes)
{
    Mesh out{};
    out.Name = "Merged";
    for (const Mesh& m : meshes)
    {
        const uint32 baseVertex = static_cast<uint32>(out.Vertices.size());
        out.Vertices.insert(out.Vertices.end(), m.Vertices.begin(), m.Vertices.end());
        for (uint32 idx : m.Indices)
        {
            if (idx < m.Vertices.size())
                out.Indices.push_back(baseVertex + idx);
        }
    }
    UpdateMeshBounds(out);
    return out;
}

Mesh WeldVertices(const Mesh& mesh, float32 positionEpsilon, bool ignoreAttributes)
{
    Mesh out{};
    out.Name = mesh.Name;
    out.MaterialIndex = mesh.MaterialIndex;
    if (mesh.Vertices.empty())
        return out;

    const float32 invEps = 1.0f / std::max(positionEpsilon, 1.0e-7f);
    const float32 epsSq = positionEpsilon * positionEpsilon;
    std::vector<QuantizedCellVertex> sortedVerts(mesh.Vertices.size());
    for (size_t i = 0; i < mesh.Vertices.size(); ++i)
    {
        const Vertex& v = mesh.Vertices[i];
        sortedVerts[i] = {
            static_cast<int64_t>(std::llround(v.Position[0] * invEps)),
            static_cast<int64_t>(std::llround(v.Position[1] * invEps)),
            static_cast<int64_t>(std::llround(v.Position[2] * invEps)),
            static_cast<uint32>(i)};
    }
    std::sort(sortedVerts.begin(), sortedVerts.end(),
              [](const QuantizedCellVertex& a, const QuantizedCellVertex& b)
              {
                  if (a.x != b.x) return a.x < b.x;
                  if (a.y != b.y) return a.y < b.y;
                  if (a.z != b.z) return a.z < b.z;
                  return a.index < b.index;
              });

    struct CellCoord
    {
        int64_t x = 0;
        int64_t y = 0;
        int64_t z = 0;
        bool operator<(const CellCoord& o) const
        {
            if (x != o.x) return x < o.x;
            if (y != o.y) return y < o.y;
            return z < o.z;
        }
    };

    std::vector<CellCoord> uniqueCells;
    uniqueCells.reserve(sortedVerts.size());
    std::vector<uint32> vertToCell(mesh.Vertices.size());
    for (size_t idx = 0; idx < sortedVerts.size(); ++idx)
    {
        const QuantizedCellVertex& cur = sortedVerts[idx];
        const CellCoord coord{cur.x, cur.y, cur.z};
        if (uniqueCells.empty() || uniqueCells.back() < coord)
            uniqueCells.push_back(coord);
        vertToCell[cur.index] = static_cast<uint32>(uniqueCells.size() - 1u);
    }

    std::vector<std::vector<uint32>> buckets(uniqueCells.size());
    std::vector<uint32> remap(mesh.Vertices.size());

    for (size_t i = 0; i < mesh.Vertices.size(); ++i)
    {
        const Vertex& v = mesh.Vertices[i];
        const CellCoord home = uniqueCells[vertToCell[i]];
        uint32 found = UINT32_MAX;
        for (int64_t dz = -1; dz <= 1 && found == UINT32_MAX; ++dz)
        {
            for (int64_t dy = -1; dy <= 1 && found == UINT32_MAX; ++dy)
            {
                for (int64_t dx = -1; dx <= 1 && found == UINT32_MAX; ++dx)
                {
                    const CellCoord probe{home.x + dx, home.y + dy, home.z + dz};
                    const auto it = std::lower_bound(uniqueCells.begin(), uniqueCells.end(), probe);
                    if (it == uniqueCells.end() || probe < *it)
                        continue;
                    const size_t cellIdx = static_cast<size_t>(it - uniqueCells.begin());
                    for (uint32 candidate : buckets[cellIdx])
                    {
                        const Vertex& c = out.Vertices[candidate];
                        const float32 dpx = v.Position[0] - c.Position[0];
                        const float32 dpy = v.Position[1] - c.Position[1];
                        const float32 dpz = v.Position[2] - c.Position[2];
                        if (dpx * dpx + dpy * dpy + dpz * dpz > epsSq)
                            continue;
                        if (!ignoreAttributes)
                        {
                            const float32 ndot = Vector3::Dot(VertexNorm(v), VertexNorm(c));
                            const float32 du = v.TexCoords[0] - c.TexCoords[0];
                            const float32 dv = v.TexCoords[1] - c.TexCoords[1];
                            if (ndot < 0.99f || (du * du + dv * dv) > 1.0e-6f)
                                continue;
                        }
                        found = candidate;
                        break;
                    }
                }
            }
        }
        if (found == UINT32_MAX)
        {
            found = static_cast<uint32>(out.Vertices.size());
            out.Vertices.push_back(v);
            buckets[vertToCell[i]].push_back(found);
        }
        remap[i] = found;
    }

    for (size_t i = 0; i + 2 < mesh.Indices.size(); i += 3)
    {
        const uint32 i0 = mesh.Indices[i];
        const uint32 i1 = mesh.Indices[i + 1];
        const uint32 i2 = mesh.Indices[i + 2];
        if (i0 >= remap.size() || i1 >= remap.size() || i2 >= remap.size())
            continue;
        const uint32 a = remap[i0];
        const uint32 b = remap[i1];
        const uint32 c = remap[i2];
        if (a != b && b != c && a != c)
        {
            out.Indices.push_back(a);
            out.Indices.push_back(b);
            out.Indices.push_back(c);
        }
    }
    UpdateMeshBounds(out);
    return out;
}

void RecomputeNormals(Mesh& mesh)
{
    std::vector<Vector3> accum(mesh.Vertices.size(), Vector3{});
    for (size_t i = 0; i + 2 < mesh.Indices.size(); i += 3)
    {
        const uint32 i0 = mesh.Indices[i];
        const uint32 i1 = mesh.Indices[i + 1];
        const uint32 i2 = mesh.Indices[i + 2];
        if (i0 >= mesh.Vertices.size() || i1 >= mesh.Vertices.size() || i2 >= mesh.Vertices.size())
            continue;
        const Vector3 p0 = VertexPos(mesh.Vertices[i0]);
        const Vector3 p1 = VertexPos(mesh.Vertices[i1]);
        const Vector3 p2 = VertexPos(mesh.Vertices[i2]);
        const Vector3 fn = Vector3::Cross(p1 - p0, p2 - p0);
        accum[i0] = accum[i0] + fn;
        accum[i1] = accum[i1] + fn;
        accum[i2] = accum[i2] + fn;
    }
    for (size_t i = 0; i < mesh.Vertices.size(); ++i)
    {
        const Vector3 n = accum[i].NormalizeOr(Vector3{0.0f, 1.0f, 0.0f});
        mesh.Vertices[i].Normal[0] = n.x;
        mesh.Vertices[i].Normal[1] = n.y;
        mesh.Vertices[i].Normal[2] = n.z;
    }
    UpdateMeshBounds(mesh);
}

void ComputeTangents(Mesh& mesh)
{
    GenerateMeshTangents(mesh, true);
}

std::vector<uint32> TriangulatePolygon2D(std::span<const Vector2> outerRing,
                                         std::span<const std::vector<Vector2>> holes)
{
    std::vector<uint32> result;
    if (outerRing.size() < 3)
        return result;

    // Build unified CCW outer ring + CW hole vertices with original indices.
    std::vector<Vector2> allPts(outerRing.begin(), outerRing.end());
    std::vector<uint32> outerIdx(outerRing.size());
    std::iota(outerIdx.begin(), outerIdx.end(), 0u);
    if (SignedArea2D(outerRing) < 0.0f)
        std::reverse(outerIdx.begin(), outerIdx.end());

    struct HoleInfo
    {
        std::vector<uint32> indices;
        float32 maxX = -std::numeric_limits<float32>::infinity();
        size_t rightPos = 0;
    };
    std::vector<HoleInfo> holeInfos;
    for (const auto& hole : holes)
    {
        if (hole.size() < 3)
            continue;
        const uint32 base = static_cast<uint32>(allPts.size());
        allPts.insert(allPts.end(), hole.begin(), hole.end());
        HoleInfo info;
        info.indices.resize(hole.size());
        std::iota(info.indices.begin(), info.indices.end(), base);
        if (SignedArea2D(hole) > 0.0f)
            std::reverse(info.indices.begin(), info.indices.end());
        for (size_t i = 0; i < info.indices.size(); ++i)
        {
            const float32 x = allPts[info.indices[i]].x;
            if (x > info.maxX)
            {
                info.maxX = x;
                info.rightPos = i;
            }
        }
        holeInfos.push_back(std::move(info));
    }

    // Bridge holes from rightmost to leftmost into the outer ring.
    std::sort(holeInfos.begin(), holeInfos.end(),
              [](const HoleInfo& a, const HoleInfo& b) { return a.maxX > b.maxX; });

    for (const HoleInfo& hole : holeInfos)
    {
        const uint32 mIdx = hole.indices[hole.rightPos];
        const Vector2 M = allPts[mIdx];

        // Find rightmost intersection with ray (M -> +X) along outer ring.
        float32 bestX = std::numeric_limits<float32>::infinity();
        size_t bestEdge = outerIdx.size();
        for (size_t i = 0; i < outerIdx.size(); ++i)
        {
            const Vector2 a = allPts[outerIdx[i]];
            const Vector2 b = allPts[outerIdx[(i + 1) % outerIdx.size()]];
            if ((a.y <= M.y && b.y > M.y) || (b.y <= M.y && a.y > M.y))
            {
                const float32 t = (M.y - a.y) / (b.y - a.y);
                const float32 ix = a.x + t * (b.x - a.x);
                if (ix >= M.x - 1.0e-6f && ix < bestX)
                {
                    bestX = ix;
                    bestEdge = i;
                }
            }
        }
        if (bestEdge >= outerIdx.size())
            continue;

        const size_t nextEdge = (bestEdge + 1) % outerIdx.size();
        size_t pPos = (allPts[outerIdx[bestEdge]].x >= allPts[outerIdx[nextEdge]].x) ? bestEdge : nextEdge;
        const Vector2 I{bestX, M.y};
        const Vector2 P = allPts[outerIdx[pPos]];

        // Check if any reflex outer vertex inside triangle (M, I, P) is closer in angle.
        float32 bestScore = std::numeric_limits<float32>::infinity();
        for (size_t i = 0; i < outerIdx.size(); ++i)
        {
            if (i == pPos)
                continue;
            const Vector2 R = allPts[outerIdx[i]];
            if (R.x >= M.x && PointInTriangle2D(R, M, I, P))
            {
                const float32 angle = std::abs(std::atan2(R.y - M.y, R.x - M.x));
                if (angle < bestScore)
                {
                    bestScore = angle;
                    pPos = i;
                }
            }
        }

        // Splice hole loop at `pPos`.
        std::vector<uint32> merged;
        merged.reserve(outerIdx.size() + hole.indices.size() + 2);
        for (size_t i = 0; i <= pPos; ++i)
            merged.push_back(outerIdx[i]);
        for (size_t k = 0; k < hole.indices.size(); ++k)
            merged.push_back(hole.indices[(hole.rightPos + k) % hole.indices.size()]);
        merged.push_back(mIdx);
        merged.push_back(outerIdx[pPos]);
        for (size_t i = pPos + 1; i < outerIdx.size(); ++i)
            merged.push_back(outerIdx[i]);
        outerIdx = std::move(merged);
    }

    // Ear clipping on merged simple polygon `outerIdx`.
    std::vector<uint32> poly = std::move(outerIdx);
    size_t guard = poly.size() * poly.size() + 16;
    while (poly.size() >= 3 && guard-- > 0)
    {
        if (poly.size() == 3)
        {
            result.push_back(poly[0]);
            result.push_back(poly[1]);
            result.push_back(poly[2]);
            break;
        }
        bool clipped = false;
        const size_t n = poly.size();
        for (size_t i = 0; i < n; ++i)
        {
            const uint32 prev = poly[(i + n - 1) % n];
            const uint32 curr = poly[i];
            const uint32 next = poly[(i + 1) % n];
            const Vector2& a = allPts[prev];
            const Vector2& b = allPts[curr];
            const Vector2& c = allPts[next];
            if (Cross2D(a, b, c) <= 1.0e-7f)
                continue;

            bool containsOther = false;
            for (size_t j = 0; j < n; ++j)
            {
                const uint32 testIdx = poly[j];
                if (testIdx == prev || testIdx == curr || testIdx == next)
                    continue;
                const Vector2& p = allPts[testIdx];
                if (std::abs(p.x - a.x) < 1.0e-6f && std::abs(p.y - a.y) < 1.0e-6f)
                    continue;
                if (std::abs(p.x - b.x) < 1.0e-6f && std::abs(p.y - b.y) < 1.0e-6f)
                    continue;
                if (std::abs(p.x - c.x) < 1.0e-6f && std::abs(p.y - c.y) < 1.0e-6f)
                    continue;
                if (PointInTriangle2D(p, a, b, c))
                {
                    containsOther = true;
                    break;
                }
            }
            if (containsOther)
                continue;

            result.push_back(prev);
            result.push_back(curr);
            result.push_back(next);
            poly.erase(poly.begin() + static_cast<ptrdiff_t>(i));
            clipped = true;
            break;
        }
        if (!clipped)
            break;
    }
    return result;
}

Mesh BuildConvexHull3D(std::span<const Vector3> inputPoints)
{
    Mesh out{};
    out.Name = "ConvexHull";
    if (inputPoints.size() < 4)
        return out;

    // Deduplicate near-identical points.
    std::vector<Vector3> pts;
    pts.reserve(inputPoints.size());
    for (const Vector3& p : inputPoints)
    {
        bool dup = false;
        for (const Vector3& q : pts)
        {
            if ((p - q).LengthSquared() < 1.0e-10f)
            {
                dup = true;
                break;
            }
        }
        if (!dup)
            pts.push_back(p);
    }
    if (pts.size() < 4)
        return out;

    // Pick initial non-coplanar tetrahedron.
    size_t i0 = 0, i1 = 0;
    for (size_t i = 1; i < pts.size(); ++i)
    {
        if (pts[i].x < pts[i0].x)
            i0 = i;
    }
    float32 bestDist = 0.0f;
    for (size_t i = 0; i < pts.size(); ++i)
    {
        const float32 d = (pts[i] - pts[i0]).LengthSquared();
        if (d > bestDist)
        {
            bestDist = d;
            i1 = i;
        }
    }
    if (bestDist < 1.0e-10f)
        return out;

    size_t i2 = 0;
    float32 bestArea = 0.0f;
    const Vector3 e01 = pts[i1] - pts[i0];
    for (size_t i = 0; i < pts.size(); ++i)
    {
        const float32 a = Vector3::Cross(e01, pts[i] - pts[i0]).LengthSquared();
        if (a > bestArea)
        {
            bestArea = a;
            i2 = i;
        }
    }
    if (bestArea < 1.0e-10f)
        return out;

    const Vector3 baseNormal = Vector3::Cross(e01, pts[i2] - pts[i0]).Normalize();
    size_t i3 = 0;
    float32 bestVol = 0.0f;
    for (size_t i = 0; i < pts.size(); ++i)
    {
        const float32 v = std::abs(Vector3::Dot(pts[i] - pts[i0], baseNormal));
        if (v > bestVol)
        {
            bestVol = v;
            i3 = i;
        }
    }
    if (bestVol < 1.0e-6f)
        return out;

    struct HullFace
    {
        uint32 a, b, c;
        Vector3 normal;
        float32 offset;
        bool alive = true;
    };
    const Vector3 center = (pts[i0] + pts[i1] + pts[i2] + pts[i3]) * 0.25f;
    auto makeFace = [&](uint32 a, uint32 b, uint32 c) -> HullFace
    {
        Vector3 n = Vector3::Cross(pts[b] - pts[a], pts[c] - pts[a]).Normalize();
        if (Vector3::Dot(n, pts[a] - center) < 0.0f)
        {
            std::swap(b, c);
            n = n * -1.0f;
        }
        return HullFace{a, b, c, n, Vector3::Dot(n, pts[a]), true};
    };

    std::vector<HullFace> faces = {
        makeFace(static_cast<uint32>(i0), static_cast<uint32>(i1), static_cast<uint32>(i2)),
        makeFace(static_cast<uint32>(i0), static_cast<uint32>(i1), static_cast<uint32>(i3)),
        makeFace(static_cast<uint32>(i1), static_cast<uint32>(i2), static_cast<uint32>(i3)),
        makeFace(static_cast<uint32>(i2), static_cast<uint32>(i0), static_cast<uint32>(i3)),
    };

    for (size_t pIdx = 0; pIdx < pts.size(); ++pIdx)
    {
        if (pIdx == i0 || pIdx == i1 || pIdx == i2 || pIdx == i3)
            continue;
        const Vector3& p = pts[pIdx];
        std::vector<size_t> visible;
        for (size_t fi = 0; fi < faces.size(); ++fi)
        {
            if (faces[fi].alive && Vector3::Dot(faces[fi].normal, p) - faces[fi].offset > 1.0e-5f)
                visible.push_back(fi);
        }
        if (visible.empty())
            continue;

        for (size_t fi : visible)
            faces[fi].alive = false;

        // Collect directed boundary edges of the visible region (edges whose twin belongs to an alive face).
        auto hasAliveEdge = [&](uint32 u, uint32 v)
        {
            for (const HullFace& f : faces)
            {
                if (!f.alive)
                    continue;
                if ((f.a == u && f.b == v) || (f.b == u && f.c == v) || (f.c == u && f.a == v))
                    return true;
            }
            return false;
        };

        std::vector<std::pair<uint32, uint32>> horizon;
        for (size_t fi : visible)
        {
            const HullFace& f = faces[fi];
            const uint32 edges[3][2] = {{f.a, f.b}, {f.b, f.c}, {f.c, f.a}};
            for (const auto& e : edges)
            {
                if (hasAliveEdge(e[1], e[0]))
                    horizon.emplace_back(e[0], e[1]);
            }
        }
        for (const auto& [ha, hb] : horizon)
            faces.push_back(makeFace(ha, hb, static_cast<uint32>(pIdx)));
    }

    for (const HullFace& f : faces)
    {
        if (!f.alive)
            continue;
        const uint32 base = static_cast<uint32>(out.Vertices.size());
        out.Vertices.push_back(MakeMeshVertex(pts[f.a], f.normal, {0.0f, 0.0f}));
        out.Vertices.push_back(MakeMeshVertex(pts[f.b], f.normal, {1.0f, 0.0f}));
        out.Vertices.push_back(MakeMeshVertex(pts[f.c], f.normal, {0.5f, 1.0f}));
        out.Indices.push_back(base);
        out.Indices.push_back(base + 1u);
        out.Indices.push_back(base + 2u);
    }

    ComputeTangents(out);
    UpdateMeshBounds(out);
    return out;
}

Mesh ClipMeshDecal(const Mesh& target, const Matrix4x4& projectorWorldToLocal, const Vector3& halfExtents)
{
    Mesh out{};
    out.Name = "Decal";
    if (target.Vertices.empty() || target.Indices.size() < 3)
        return out;
    if (!std::isfinite(halfExtents.x) || !std::isfinite(halfExtents.y) || !std::isfinite(halfExtents.z) ||
        halfExtents.x <= 0.0f || halfExtents.y <= 0.0f || halfExtents.z <= 0.0f)
        return out;
    const float32 determinant = glm::determinant(projectorWorldToLocal.GetGLM());
    if (!std::isfinite(determinant) || std::abs(determinant) <= 1.0e-12f)
        return out;

    const glm::mat4 invMat = glm::inverse(projectorWorldToLocal.GetGLM());
    const Matrix4x4 localToWorld(invMat);

    struct PlaneClip
    {
        int axis;
        float32 sign;
        float32 limit;
    };
    const PlaneClip planes[6] = {
        {0, 1.0f, halfExtents.x},  {0, -1.0f, halfExtents.x},
        {1, 1.0f, halfExtents.y},  {1, -1.0f, halfExtents.y},
        {2, 1.0f, halfExtents.z},  {2, -1.0f, halfExtents.z},
    };

    // Every clipped vertex keeps its source-triangle barycentrics so normals,
    // tangents and skin influences interpolate with the clipped position.
    struct ClipVertex
    {
        Vector3 local;
        Vector3 bary;
    };

    auto clipPolyAgainstPlane = [](const std::vector<ClipVertex>& poly, const PlaneClip& pl)
    {
        std::vector<ClipVertex> clipped;
        if (poly.empty())
            return clipped;
        auto eval = [&](const ClipVertex& p)
        {
            const float32 coord = pl.axis == 0 ? p.local.x : (pl.axis == 1 ? p.local.y : p.local.z);
            return pl.limit - pl.sign * coord;
        };
        auto interpolate = [&](const ClipVertex& a, const ClipVertex& b, float32 t)
        {
            ClipVertex result{};
            result.local = Mathematics::Lerp(a.local, b.local, t);
            result.bary = a.bary + (b.bary - a.bary) * t;
            return result;
        };
        for (size_t i = 0; i < poly.size(); ++i)
        {
            const ClipVertex& cur = poly[i];
            const ClipVertex& nxt = poly[(i + 1) % poly.size()];
            const float32 dc = eval(cur);
            const float32 dn = eval(nxt);
            if (dc >= 0.0f)
                clipped.push_back(cur);
            if ((dc >= 0.0f) != (dn >= 0.0f))
            {
                const float32 t = dc / (dc - dn);
                clipped.push_back(interpolate(cur, nxt, t));
            }
        }
        return clipped;
    };

    const float32 invW = 0.5f / std::max(halfExtents.x, 1.0e-5f);
    const float32 invH = 0.5f / std::max(halfExtents.z, 1.0e-5f);
    const bool sourceSkinned = target.IsSkinned();
    const bool sourceSkin1 = target.HasSkinning1();

    auto pushZeroSkin = [&]()
    {
        if (!sourceSkinned)
            return;
        for (int k = 0; k < 4; ++k)
        {
            out.Joints0.push_back(0u);
            out.Weights0.push_back(0.0f);
            out.Joints1.push_back(0u);
            out.Weights1.push_back(0.0f);
        }
    };

    for (size_t i = 0; i + 2 < target.Indices.size(); i += 3)
    {
        const uint32 i0 = target.Indices[i];
        const uint32 i1 = target.Indices[i + 1];
        const uint32 i2 = target.Indices[i + 2];
        if (i0 >= target.Vertices.size() || i1 >= target.Vertices.size() || i2 >= target.Vertices.size())
            continue;

        const Vector3 local0 = projectorWorldToLocal.TransformPoint(VertexPos(target.Vertices[i0]));
        const Vector3 local1 = projectorWorldToLocal.TransformPoint(VertexPos(target.Vertices[i1]));
        const Vector3 local2 = projectorWorldToLocal.TransformPoint(VertexPos(target.Vertices[i2]));
        if (!std::isfinite(local0.x) || !std::isfinite(local0.y) || !std::isfinite(local0.z) ||
            !std::isfinite(local1.x) || !std::isfinite(local1.y) || !std::isfinite(local1.z) ||
            !std::isfinite(local2.x) || !std::isfinite(local2.y) || !std::isfinite(local2.z))
            continue;
        std::vector<ClipVertex> poly = {
            ClipVertex{local0, {1.0f, 0.0f, 0.0f}},
            ClipVertex{local1, {0.0f, 1.0f, 0.0f}},
            ClipVertex{local2, {0.0f, 0.0f, 1.0f}},
        };

        for (const PlaneClip& pl : planes)
        {
            poly = clipPolyAgainstPlane(poly, pl);
            if (poly.size() < 3)
                break;
        }
        if (poly.size() < 3)
            continue;

        const Vector3 worldA = localToWorld.TransformPoint(poly[0].local);
        const Vector3 worldB = localToWorld.TransformPoint(poly[1].local);
        const Vector3 worldC = localToWorld.TransformPoint(poly[2].local);
        const Vector3 faceNorm = Vector3::Cross(worldB - worldA, worldC - worldA).NormalizeOr(Vector3{0.0f, 1.0f, 0.0f});

        const uint32 sourceIndices[3] = {i0, i1, i2};
        const uint32 base = static_cast<uint32>(out.Vertices.size());
        for (const ClipVertex& cv : poly)
        {
            const uint32 vertexIndex = static_cast<uint32>(out.Vertices.size());
            const Vector3 wp = localToWorld.TransformPoint(cv.local);
            const Vector2 uv{cv.local.x * invW + 0.5f, -cv.local.z * invH + 0.5f};

            Vector3 normal{0.0f, 0.0f, 0.0f};
            Vector3 tangent{0.0f, 0.0f, 0.0f};
            float32 tangentHandedness = 0.0f;
            for (int k = 0; k < 3; ++k)
            {
                const Vertex& source = target.Vertices[sourceIndices[k]];
                normal = normal + VertexNorm(source) * cv.bary[k];
                const Vector3 sourceTangent{source.Tangent[0], source.Tangent[1], source.Tangent[2]};
                if (sourceTangent.Length() > 1.0e-8f && cv.bary[k] > 1.0e-6f)
                    tangentHandedness = source.Tangent[3];
                tangent = tangent + sourceTangent * cv.bary[k];
            }
            normal = normal.NormalizeOr(faceNorm);
            if (tangent.Length() > 1.0e-8f)
                tangent = tangent.NormalizeOr(Vector3{0.0f, 0.0f, 0.0f});

            Vertex vertex = MakeMeshVertex(wp, normal, uv);
            vertex.Tangent[0] = tangent.x;
            vertex.Tangent[1] = tangent.y;
            vertex.Tangent[2] = tangent.z;
            vertex.Tangent[3] = tangentHandedness;
            out.Vertices.push_back(vertex);
            pushZeroSkin();

            if (!sourceSkinned)
                continue;
            struct Influence
            {
                uint32 joint;
                float32 weight;
            };
            std::array<Influence, 24> influences{};
            size_t influenceCount = 0;
            auto addInfluence = [&](uint32 joint, float32 weight)
            {
                if (weight <= 1.0e-7f)
                    return;
                for (size_t existing = 0; existing < influenceCount; ++existing)
                {
                    if (influences[existing].joint == joint)
                    {
                        influences[existing].weight += weight;
                        return;
                    }
                }
                if (influenceCount < influences.size())
                    influences[influenceCount++] = Influence{joint, weight};
            };
            for (int k = 0; k < 3; ++k)
            {
                const uint32 sourceIndex = sourceIndices[k] * 4u;
                for (uint32 influence = 0; influence < 4u; ++influence)
                {
                    addInfluence(target.Joints0[sourceIndex + influence],
                                 target.Weights0[sourceIndex + influence] * cv.bary[k]);
                    if (sourceSkin1)
                        addInfluence(target.Joints1[sourceIndex + influence],
                                     target.Weights1[sourceIndex + influence] * cv.bary[k]);
                }
            }
            std::sort(influences.begin(), influences.begin() + static_cast<std::ptrdiff_t>(influenceCount),
                      [](const Influence& a, const Influence& b) { return a.weight > b.weight; });
            float32 totalWeight = 0.0f;
            for (size_t k = 0; k < influenceCount && k < 8; ++k)
                totalWeight += influences[k].weight;
            if (totalWeight <= 1.0e-7f)
            {
                // An unweighted source vertex has no bone to interpolate; keep
                // it at bone 0 with full weight instead of collapsing to zero.
                out.Joints0[vertexIndex * 4u] = 0u;
                out.Weights0[vertexIndex * 4u] = 1.0f;
                continue;
            }
            const float32 inverseTotal = 1.0f / totalWeight;
            for (size_t k = 0; k < influenceCount && k < 8; ++k)
            {
                const uint32 slot = vertexIndex * 4u + static_cast<uint32>(k < 4 ? k : k - 4);
                if (k < 4)
                {
                    out.Joints0[slot] = influences[k].joint;
                    out.Weights0[slot] = influences[k].weight * inverseTotal;
                }
                else
                {
                    out.Joints1[slot] = influences[k].joint;
                    out.Weights1[slot] = influences[k].weight * inverseTotal;
                }
            }
        }
        for (size_t k = 1; k + 1 < poly.size(); ++k)
        {
            out.Indices.push_back(base);
            out.Indices.push_back(base + static_cast<uint32>(k));
            out.Indices.push_back(base + static_cast<uint32>(k + 1));
        }
    }

    if (sourceSkinned && !out.Vertices.empty())
    {
        out.Skinned = true;
        if (out.Joints0.size() != out.Vertices.size() * 4u || out.Weights0.size() != out.Vertices.size() * 4u ||
            out.Joints1.size() != out.Vertices.size() * 4u || out.Weights1.size() != out.Vertices.size() * 4u)
            return Mesh{};
    }
    UpdateMeshBounds(out);
    return out;
}

std::vector<Vector3> ExtractCreaseEdges(const Mesh& mesh, float32 thresholdDegrees)
{
    std::vector<Vector3> lines;
    if (mesh.Vertices.empty() || mesh.Indices.size() < 3)
        return lines;

    // Weld spatially so shared geometric edges across split-normal faces match.
    const Mesh welded = WeldVertices(mesh, 1.0e-5f, true);
    const float32 cosThreshold = std::cos(Mathematics::ToRadians(thresholdDegrees));

    struct EdgeFace
    {
        uint32 a = 0;
        uint32 b = 0;
        Vector3 normal{};
    };
    std::vector<EdgeFace> edgeFaces;
    edgeFaces.reserve(welded.Indices.size());
    for (size_t i = 0; i + 2 < welded.Indices.size(); i += 3)
    {
        const uint32 idx[3] = {welded.Indices[i], welded.Indices[i + 1], welded.Indices[i + 2]};
        const Vector3 p0 = VertexPos(welded.Vertices[idx[0]]);
        const Vector3 p1 = VertexPos(welded.Vertices[idx[1]]);
        const Vector3 p2 = VertexPos(welded.Vertices[idx[2]]);
        const Vector3 n = Vector3::Cross(p1 - p0, p2 - p0).NormalizeOrZero();
        if (n.LengthSquared() < 1.0e-6f)
            continue;
        for (int e = 0; e < 3; ++e)
        {
            const uint32 u = idx[e];
            const uint32 v = idx[(e + 1) % 3];
            edgeFaces.push_back({std::min(u, v), std::max(u, v), n});
        }
    }

    std::sort(edgeFaces.begin(), edgeFaces.end(), [](const EdgeFace& lhs, const EdgeFace& rhs)
    {
        return (lhs.a != rhs.a) ? (lhs.a < rhs.a) : (lhs.b < rhs.b);
    });

    for (size_t start = 0; start < edgeFaces.size();)
    {
        const uint32 keyA = edgeFaces[start].a;
        const uint32 keyB = edgeFaces[start].b;
        size_t end = start + 1;
        while (end < edgeFaces.size() && edgeFaces[end].a == keyA && edgeFaces[end].b == keyB)
            ++end;

        bool emit = (end - start) == 1;
        for (size_t a = start; a < end && !emit; ++a)
        {
            for (size_t b = a + 1; b < end; ++b)
            {
                if (Vector3::Dot(edgeFaces[a].normal, edgeFaces[b].normal) <= cosThreshold)
                {
                    emit = true;
                    break;
                }
            }
        }
        if (emit)
        {
            lines.push_back(VertexPos(welded.Vertices[keyA]));
            lines.push_back(VertexPos(welded.Vertices[keyB]));
        }
        start = end;
    }
    return lines;
}

std::vector<Vector3> ExtractWireframeEdges(const Mesh& mesh)
{
    std::vector<Vector3> lines;
    if (mesh.Vertices.empty() || mesh.Indices.size() < 3)
        return lines;

    std::vector<uint64> packedEdges;
    packedEdges.reserve(mesh.Indices.size());
    for (size_t i = 0; i + 2 < mesh.Indices.size(); i += 3)
    {
        const uint32 idx[3] = {mesh.Indices[i], mesh.Indices[i + 1], mesh.Indices[i + 2]};
        if (idx[0] >= mesh.Vertices.size() || idx[1] >= mesh.Vertices.size() || idx[2] >= mesh.Vertices.size())
            continue;
        for (int e = 0; e < 3; ++e)
        {
            const uint32 u = idx[e];
            const uint32 v = idx[(e + 1) % 3];
            const uint32 lo = std::min(u, v);
            const uint32 hi = std::max(u, v);
            packedEdges.push_back((static_cast<uint64>(lo) << 32u) | static_cast<uint64>(hi));
        }
    }
    std::sort(packedEdges.begin(), packedEdges.end());
    packedEdges.erase(std::unique(packedEdges.begin(), packedEdges.end()), packedEdges.end());
    lines.reserve(packedEdges.size() * 2u);
    for (uint64 packed : packedEdges)
    {
        const uint32 a = static_cast<uint32>(packed >> 32u);
        const uint32 b = static_cast<uint32>(packed & 0xFFFFFFFFu);
        lines.push_back(VertexPos(mesh.Vertices[a]));
        lines.push_back(VertexPos(mesh.Vertices[b]));
    }
    return lines;
}

MeshDistanceFieldGrid BakeMeshDistanceField(const Mesh& mesh, uint32 resolution, float32 padding)
{
    MeshDistanceFieldGrid grid;
    if (mesh.Vertices.empty() || mesh.Indices.size() < 3 || resolution < 2)
        return grid;

    AABB box = AABB::Empty();
    for (const Vertex& v : mesh.Vertices)
        box.Expand(VertexPos(v));

    const Vector3 pad{padding, padding, padding};
    grid.MinBounds = box.min - pad;
    grid.MaxBounds = box.max + pad;
    grid.DimX = resolution;
    grid.DimY = resolution;
    grid.DimZ = resolution;
    grid.Distances.resize(static_cast<size_t>(resolution) * resolution * resolution);

    const Vector3 extent = grid.MaxBounds - grid.MinBounds;
    const Vector3 step = extent * (1.0f / static_cast<float32>(resolution - 1u));
    // Skewed ray directions avoid hitting shared quad diagonals on axis-aligned meshes.
    const Vector3 dirs[3] = {
        Vector3{0.57735f, 0.71311f, 0.39765f}.Normalize(),
        Vector3{-0.3127f, 0.8413f, -0.4411f}.Normalize(),
        Vector3{0.7813f, -0.2537f, 0.5702f}.Normalize()};

    for (uint32 z = 0; z < resolution; ++z)
    {
        for (uint32 y = 0; y < resolution; ++y)
        {
            for (uint32 x = 0; x < resolution; ++x)
            {
                const Vector3 p{
                    grid.MinBounds.x + static_cast<float32>(x) * step.x,
                    grid.MinBounds.y + static_cast<float32>(y) * step.y,
                    grid.MinBounds.z + static_cast<float32>(z) * step.z};

                float32 minDistSq = std::numeric_limits<float32>::infinity();
                int insideVotes = 0;
                int hits[3] = {0, 0, 0};

                for (size_t t = 0; t + 2 < mesh.Indices.size(); t += 3)
                {
                    const uint32 i0 = mesh.Indices[t];
                    const uint32 i1 = mesh.Indices[t + 1];
                    const uint32 i2 = mesh.Indices[t + 2];
                    if (i0 >= mesh.Vertices.size() || i1 >= mesh.Vertices.size() || i2 >= mesh.Vertices.size())
                        continue;
                    const Vector3& a = VertexPos(mesh.Vertices[i0]);
                    const Vector3& b = VertexPos(mesh.Vertices[i1]);
                    const Vector3& c = VertexPos(mesh.Vertices[i2]);
                    minDistSq = std::min(minDistSq, PointTriangleDistSq(p, a, b, c));
                    for (int d = 0; d < 3; ++d)
                    {
                        if (RayIntersectsTriangle(p, dirs[d], a, b, c))
                            ++hits[d];
                    }
                }
                for (int d = 0; d < 3; ++d)
                {
                    if ((hits[d] & 1) != 0)
                        ++insideVotes;
                }
                const float32 sign = (insideVotes >= 2) ? -1.0f : 1.0f;
                grid.Distances[(static_cast<size_t>(z) * resolution + y) * resolution + x] =
                    sign * std::sqrt(std::max(0.0f, minDistSq));
            }
        }
    }
    return grid;
}

Mesh ExtractMarchingCubesMesh(const VoxelGrid& grid, float32 isoLevel)
{
    Mesh out{};
    out.Name = "MarchingCubes";
    if (grid.DimX < 2 || grid.DimY < 2 || grid.DimZ < 2 ||
        grid.Values.size() < static_cast<size_t>(grid.DimX) * grid.DimY * grid.DimZ)
        return out;

    const float32 h = std::max(grid.VoxelSize, 1.0e-5f);
    auto sampleGrad = [&](uint32 x, uint32 y, uint32 z) -> Vector3
    {
        const uint32 xm = x > 0 ? x - 1u : x;
        const uint32 xp = x + 1u < grid.DimX ? x + 1u : x;
        const uint32 ym = y > 0 ? y - 1u : y;
        const uint32 yp = y + 1u < grid.DimY ? y + 1u : y;
        const uint32 zm = z > 0 ? z - 1u : z;
        const uint32 zp = z + 1u < grid.DimZ ? z + 1u : z;
        return Vector3{
            grid.At(xp, y, z) - grid.At(xm, y, z),
            grid.At(x, yp, z) - grid.At(x, ym, z),
            grid.At(x, y, zp) - grid.At(x, y, zm)};
    };

    constexpr uint32 cornerOffsets[8][3] = {
        {0, 0, 0}, {1, 0, 0}, {1, 1, 0}, {0, 1, 0},
        {0, 0, 1}, {1, 0, 1}, {1, 1, 1}, {0, 1, 1},
    };
    constexpr uint32 edgeCorners[12][2] = {
        {0, 1}, {1, 2}, {2, 3}, {3, 0},
        {4, 5}, {5, 6}, {6, 7}, {7, 4},
        {0, 4}, {1, 5}, {2, 6}, {3, 7},
    };

    for (uint32 z = 0; z + 1u < grid.DimZ; ++z)
    {
        for (uint32 y = 0; y + 1u < grid.DimY; ++y)
        {
            for (uint32 x = 0; x + 1u < grid.DimX; ++x)
            {
                Vector3 cornerPos[8];
                Vector3 cornerGrad[8];
                float32 cornerVal[8];
                int cubeIndex = 0;
                for (int c = 0; c < 8; ++c)
                {
                    const uint32 cx = x + cornerOffsets[c][0];
                    const uint32 cy = y + cornerOffsets[c][1];
                    const uint32 cz = z + cornerOffsets[c][2];
                    cornerPos[c] = grid.Origin + Vector3{static_cast<float32>(cx) * h,
                                                         static_cast<float32>(cy) * h,
                                                         static_cast<float32>(cz) * h};
                    cornerGrad[c] = sampleGrad(cx, cy, cz);
                    cornerVal[c] = grid.At(cx, cy, cz);
                    if (cornerVal[c] < isoLevel)
                        cubeIndex |= (1 << c);
                }

                const int edgeMask = kEdgeTable[cubeIndex];
                if (edgeMask == 0)
                    continue;

                Vector3 edgeVert[12];
                Vector3 edgeNorm[12];
                for (int e = 0; e < 12; ++e)
                {
                    if ((edgeMask & (1 << e)) == 0)
                        continue;
                    const uint32 c0 = edgeCorners[e][0];
                    const uint32 c1 = edgeCorners[e][1];
                    const float32 d = cornerVal[c1] - cornerVal[c0];
                    const float32 t = std::abs(d) > 1.0e-7f ? Math::Clamp01((isoLevel - cornerVal[c0]) / d) : 0.5f;
                    edgeVert[e] = cornerPos[c0] + (cornerPos[c1] - cornerPos[c0]) * t;
                    edgeNorm[e] = (cornerGrad[c0] + (cornerGrad[c1] - cornerGrad[c0]) * t)
                                      .NormalizeOr(Vector3{0.0f, 1.0f, 0.0f});
                }

                for (int t = 0; kTriTable[cubeIndex][t] != -1; t += 3)
                {
                    const int e0 = kTriTable[cubeIndex][t];
                    const int e1 = kTriTable[cubeIndex][t + 1];
                    const int e2 = kTriTable[cubeIndex][t + 2];

                    const Vector3& p0 = edgeVert[e0];
                    Vector3 p1 = edgeVert[e1];
                    Vector3 p2 = edgeVert[e2];
                    Vector3 n0 = edgeNorm[e0];
                    Vector3 n1 = edgeNorm[e1];
                    Vector3 n2 = edgeNorm[e2];
                    const Vector3 avgNorm = (n0 + n1 + n2).NormalizeOr(Vector3{0.0f, 1.0f, 0.0f});
                    const Vector3 faceCross = Vector3::Cross(p1 - p0, p2 - p0);
                    if (faceCross.LengthSquared() < 1.0e-12f)
                        continue;
                    if (Vector3::Dot(faceCross, avgNorm) < 0.0f)
                    {
                        std::swap(p1, p2);
                        std::swap(n1, n2);
                    }

                    const uint32 base = static_cast<uint32>(out.Vertices.size());
                    out.Vertices.push_back(MakeMeshVertex(p0, n0, {0.0f, 0.0f}));
                    out.Vertices.push_back(MakeMeshVertex(p1, n1, {1.0f, 0.0f}));
                    out.Vertices.push_back(MakeMeshVertex(p2, n2, {0.5f, 1.0f}));
                    out.Indices.push_back(base);
                    out.Indices.push_back(base + 1u);
                    out.Indices.push_back(base + 2u);
                }
            }
        }
    }

    if (!out.Vertices.empty())
        out = WeldVertices(out, h * 1.0e-3f, false);
    UpdateMeshBounds(out);
    return out;
}

} // namespace MeshGeometryUtils
} // namespace GameEngine
