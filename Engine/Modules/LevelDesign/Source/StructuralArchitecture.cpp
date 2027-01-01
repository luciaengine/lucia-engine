#include "LevelDesign/StructuralArchitecture.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace GameEngine::LevelDesign
{
namespace
{

using Mathematics::AABB;
using Mathematics::Vector3;

struct SpanInterval
{
    float32 U0 = 0.0f;
    float32 U1 = 0.0f;
    float32 V0 = 0.0f;
    float32 V1 = 0.0f;
};

void AppendOrientedBox(
    PolyMesh& mesh,
    std::vector<AABB>& colliders,
    const Vector3& origin,
    const Vector3& tangent,
    const Vector3& normal,
    const SpanInterval& span,
    float32 halfThickness,
    uint32 materialSlot)
{
    if (span.U1 <= span.U0 + 1e-4f || span.V1 <= span.V0 + 1e-4f)
        return;

    const Vector3 p000 = origin + tangent * span.U0 + Vector3(0.0f, span.V0, 0.0f) - normal * halfThickness;
    const Vector3 p100 = origin + tangent * span.U1 + Vector3(0.0f, span.V0, 0.0f) - normal * halfThickness;
    const Vector3 p110 = origin + tangent * span.U1 + Vector3(0.0f, span.V1, 0.0f) - normal * halfThickness;
    const Vector3 p010 = origin + tangent * span.U0 + Vector3(0.0f, span.V1, 0.0f) - normal * halfThickness;
    const Vector3 p001 = origin + tangent * span.U0 + Vector3(0.0f, span.V0, 0.0f) + normal * halfThickness;
    const Vector3 p101 = origin + tangent * span.U1 + Vector3(0.0f, span.V0, 0.0f) + normal * halfThickness;
    const Vector3 p111 = origin + tangent * span.U1 + Vector3(0.0f, span.V1, 0.0f) + normal * halfThickness;
    const Vector3 p011 = origin + tangent * span.U0 + Vector3(0.0f, span.V1, 0.0f) + normal * halfThickness;

    const uint32 base = static_cast<uint32>(mesh.Positions.size());
    const std::array<Vector3, 8> verts = {p000, p100, p110, p010, p001, p101, p111, p011};
    Vector3 center{};
    AABB bounds{verts[0], verts[0]};
    for (const Vector3& v : verts)
    {
        mesh.Positions.push_back(v);
        center = center + v;
        bounds.min = Vector3(std::min(bounds.min.x, v.x), std::min(bounds.min.y, v.y), std::min(bounds.min.z, v.z));
        bounds.max = Vector3(std::max(bounds.max.x, v.x), std::max(bounds.max.y, v.y), std::max(bounds.max.z, v.z));
    }
    center = center * (1.0f / 8.0f);
    colliders.push_back(bounds);

    const std::array<std::array<uint32, 4>, 6> faces = {{
        {0u, 1u, 2u, 3u},
        {4u, 5u, 6u, 7u},
        {0u, 4u, 7u, 3u},
        {1u, 5u, 6u, 2u},
        {0u, 1u, 5u, 4u},
        {3u, 2u, 6u, 7u},
    }};

    for (auto f : faces)
    {
        const Vector3 a = verts[f[0]];
        const Vector3 b = verts[f[1]];
        const Vector3 c = verts[f[2]];
        const Vector3 d = verts[f[3]];
        const Vector3 faceNormal = Vector3::Cross(b - a, c - a);
        const Vector3 faceCenter = (a + b + c + d) * 0.25f;
        if (Vector3::Dot(faceNormal, faceCenter - center) < 0.0f)
        {
            std::swap(f[1], f[3]);
        }
        PolyFace pf{};
        pf.FirstCorner = static_cast<uint32>(mesh.Corners.size());
        pf.CornerCount = 4u;
        pf.MaterialSlot = materialSlot;
        for (uint32 local : f)
            mesh.Corners.push_back(base + local);
        mesh.Faces.push_back(pf);
    }
}

ArchitectureOpeningQuad BuildWallQuad(
    const Vector3& origin,
    const Vector3& tangent,
    const Vector3& normal,
    const SpanInterval& span)
{
    ArchitectureOpeningQuad quad{};
    quad.Corners = {
        origin + tangent * span.U0 + Vector3(0.0f, span.V0, 0.0f),
        origin + tangent * span.U1 + Vector3(0.0f, span.V0, 0.0f),
        origin + tangent * span.U1 + Vector3(0.0f, span.V1, 0.0f),
        origin + tangent * span.U0 + Vector3(0.0f, span.V1, 0.0f),
    };
    quad.Center = (quad.Corners[0] + quad.Corners[2]) * 0.5f;
    quad.Normal = normal;
    quad.Width = span.U1 - span.U0;
    quad.Height = span.V1 - span.V0;
    return quad;
}

bool PointInsideAabbStrict(const Vector3& p, const AABB& b) noexcept
{
    constexpr float32 kEps = 1e-4f;
    return p.x > b.min.x + kEps && p.x < b.max.x - kEps &&
           p.y > b.min.y + kEps && p.y < b.max.y - kEps &&
           p.z > b.min.z + kEps && p.z < b.max.z - kEps;
}

} // namespace

CoupledArchitectureAssembly BuildCoupledWallAssembly(const StructuralWallSpec& spec)
{
    CoupledArchitectureAssembly assembly{};
    const Vector3 spanVec = Vector3(spec.End.x - spec.Start.x, 0.0f, spec.End.z - spec.Start.z);
    const float32 wallLength = spanVec.Length();
    if (wallLength <= 1e-4f || spec.Height <= 1e-4f || spec.Thickness <= 1e-4f)
        return assembly;

    const Vector3 tangent = spanVec * (1.0f / wallLength);
    const Vector3 normal = Vector3(-tangent.z, 0.0f, tangent.x).Normalize();
    const Vector3 origin(spec.Start.x, spec.BaseY, spec.Start.z);
    const float32 halfThick = spec.Thickness * 0.5f;

    std::vector<WallOpeningSpec> sortedOpenings = spec.Openings;
    std::sort(sortedOpenings.begin(), sortedOpenings.end(),
              [](const WallOpeningSpec& a, const WallOpeningSpec& b) {
                  return a.CenterDistanceAlongWall < b.CenterDistanceAlongWall;
              });

    float32 cursor = 0.0f;
    for (const WallOpeningSpec& op : sortedOpenings)
    {
        if (op.Width <= 1e-4f || op.Height <= 1e-4f)
            continue;
        const float32 u0 = std::clamp(op.CenterDistanceAlongWall - op.Width * 0.5f, cursor, wallLength);
        const float32 u1 = std::clamp(op.CenterDistanceAlongWall + op.Width * 0.5f, u0, wallLength);
        if (u1 <= u0 + 1e-4f)
            continue;

        // Solid pier to the left of the opening.
        if (u0 > cursor + 1e-4f)
        {
            const SpanInterval pier{cursor, u0, 0.0f, spec.Height};
            AppendOrientedBox(assembly.VisualMesh, assembly.Colliders, origin, tangent, normal, pier, halfThick, spec.MaterialSlot);
            assembly.OcclusionQuads.push_back(BuildWallQuad(origin, tangent, normal, pier));
        }

        const float32 v0 = std::clamp(op.SillHeight, 0.0f, spec.Height);
        const float32 v1 = std::clamp(op.SillHeight + op.Height, v0, spec.Height);

        // Sill below the opening.
        if (v0 > 1e-4f)
        {
            const SpanInterval sill{u0, u1, 0.0f, v0};
            AppendOrientedBox(assembly.VisualMesh, assembly.Colliders, origin, tangent, normal, sill, halfThick, spec.MaterialSlot);
        }

        // Lintel above the opening (plus stepped arch spandrels for arched openings).
        if (v1 < spec.Height - 1e-4f)
        {
            const SpanInterval lintel{u0, u1, v1, spec.Height};
            AppendOrientedBox(assembly.VisualMesh, assembly.Colliders, origin, tangent, normal, lintel, halfThick, spec.MaterialSlot);
        }

        if (op.Shape == OpeningShape::Arch)
        {
            const uint32 segs = std::max(4u, op.ArchSegments);
            const float32 halfW = (u1 - u0) * 0.5f;
            const float32 radius = std::min(halfW, v1 - v0);
            const float32 springY = v1 - radius;
            const float32 midU = (u0 + u1) * 0.5f;
            for (uint32 s = 0u; s < segs; ++s)
            {
                const float32 a0 = std::numbers::pi_v<float32> * (static_cast<float32>(s) / static_cast<float32>(segs));
                const float32 a1 = std::numbers::pi_v<float32> * (static_cast<float32>(s + 1u) / static_cast<float32>(segs));
                const float32 su0 = midU - std::cos(a0) * radius;
                const float32 su1 = midU - std::cos(a1) * radius;
                const float32 archY = springY + std::sin(0.5f * (a0 + a1)) * radius;
                if (su1 > su0 + 1e-4f && archY < v1 - 1e-4f)
                {
                    AppendOrientedBox(assembly.VisualMesh, assembly.Colliders, origin, tangent, normal,
                                      SpanInterval{su0, su1, archY, v1}, halfThick, spec.MaterialSlot);
                }
            }
        }

        // Opening portal quad derived from the exact same span.
        assembly.OpeningPortals.push_back(BuildWallQuad(origin, tangent, normal, SpanInterval{u0, u1, v0, v1}));
        cursor = u1;
    }

    // Trailing solid pier.
    if (cursor < wallLength - 1e-4f)
    {
        const SpanInterval tail{cursor, wallLength, 0.0f, spec.Height};
        AppendOrientedBox(assembly.VisualMesh, assembly.Colliders, origin, tangent, normal, tail, halfThick, spec.MaterialSlot);
        assembly.OcclusionQuads.push_back(BuildWallQuad(origin, tangent, normal, tail));
    }

    return assembly;
}

bool VerifyCoupledAssemblyCoherence(const CoupledArchitectureAssembly& assembly)
{
    for (const AABB& box : assembly.Colliders)
    {
        if (!std::isfinite(box.min.x) || !std::isfinite(box.min.y) || !std::isfinite(box.min.z) ||
            !std::isfinite(box.max.x) || !std::isfinite(box.max.y) || !std::isfinite(box.max.z))
            return false;
        if (box.max.x <= box.min.x || box.max.y <= box.min.y || box.max.z <= box.min.z)
            return false;
    }
    for (const ArchitectureOpeningQuad& portal : assembly.OpeningPortals)
    {
        for (const AABB& box : assembly.Colliders)
        {
            if (PointInsideAabbStrict(portal.Center, box))
                return false;
        }
    }
    return true;
}

} // namespace GameEngine::LevelDesign
