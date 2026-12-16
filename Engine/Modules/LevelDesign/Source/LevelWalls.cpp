// Parametric mitered walls and openings adapted from Falcon (MIT, Copyright (c) 2026 Tebarem,
// https://github.com/Tebarem/falcon).

#include "LevelDesign/LevelWalls.h"

#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::LevelDesign
{
namespace
{

Mathematics::Vector2 Normalize2(const Mathematics::Vector2& v)
{
    const float32 len = std::sqrt(v.x * v.x + v.y * v.y);
    return len > 1.0e-6f ? Mathematics::Vector2(v.x / len, v.y / len)
                         : Mathematics::Vector2(1.0f, 0.0f);
}

Mathematics::Vector2 RightNormal2(const Mathematics::Vector2& dir)
{
    return Mathematics::Vector2(-dir.y, dir.x);
}

void AddQuad(PolyMesh& mesh, uint32 a, uint32 b, uint32 c, uint32 d, uint32 mat)
{
    PolyFace f;
    f.FirstCorner = static_cast<uint32>(mesh.Corners.size());
    f.CornerCount = 4u;
    f.MaterialSlot = mat;
    f.Uv.Mode = UvMode::World;
    mesh.Corners.push_back(a);
    mesh.Corners.push_back(b);
    mesh.Corners.push_back(c);
    mesh.Corners.push_back(d);
    mesh.Faces.push_back(f);
}

void AddPolyFace(PolyMesh& mesh, std::span<const uint32> verts, uint32 mat)
{
    PolyFace f;
    f.FirstCorner = static_cast<uint32>(mesh.Corners.size());
    f.CornerCount = static_cast<uint32>(verts.size());
    f.MaterialSlot = mat;
    f.Uv.Mode = UvMode::World;
    mesh.Corners.insert(mesh.Corners.end(), verts.begin(), verts.end());
    mesh.Faces.push_back(f);
}

} // namespace

bool EvaluateWallPathAt(const LevelWallDesc& wall, const WallOpening& opening,
                        WallOpeningPlacement& outPlacement)
{
    if (wall.Points.size() < 2u)
        return false;

    const size_t segCount = wall.Closed ? wall.Points.size() : (wall.Points.size() - 1u);
    float32 remaining = std::max(0.0f, opening.Distance);

    for (size_t s = 0u; s < segCount; ++s)
    {
        const Mathematics::Vector2& a = wall.Points[s];
        const Mathematics::Vector2& b = wall.Points[(s + 1u) % wall.Points.size()];
        const Mathematics::Vector2 d(b.x - a.x, b.y - a.y);
        const float32 segLen = std::sqrt(d.x * d.x + d.y * d.y);
        if (segLen <= 1.0e-6f)
            continue;
        if (remaining <= segLen || s + 1u == segCount)
        {
            const float32 t = Math::Clamp01(remaining / segLen);
            const Mathematics::Vector2 dir(d.x / segLen, d.y / segLen);
            const Mathematics::Vector2 right = RightNormal2(dir);
            const float32 x = a.x + d.x * t;
            const float32 z = a.y + d.y * t;
            const float32 y = opening.SillHeight + opening.Height * 0.5f;
            outPlacement.Center = Mathematics::Vector3(x, y, z);
            outPlacement.Forward = Mathematics::Vector3(dir.x, 0.0f, dir.y);
            outPlacement.Right = Mathematics::Vector3(right.x, 0.0f, right.y);
            outPlacement.Width = opening.Width;
            outPlacement.Height = opening.Height;
            return true;
        }
        remaining -= segLen;
    }
    return false;
}

PolyMesh BuildWallMesh(const LevelWallDesc& wall)
{
    PolyMesh mesh;
    if (wall.Points.size() < 2u || wall.Height <= 0.0f || wall.Thickness <= 0.0f)
        return mesh;

    const size_t n = wall.Points.size();
    float32 offLeft = -wall.Thickness * 0.5f;
    float32 offRight = wall.Thickness * 0.5f;
    if (wall.Align == WallAlign::Left)
    {
        offLeft = 0.0f;
        offRight = wall.Thickness;
    }
    else if (wall.Align == WallAlign::Right)
    {
        offLeft = -wall.Thickness;
        offRight = 0.0f;
    }

    std::vector<Mathematics::Vector2> leftPts(n);
    std::vector<Mathematics::Vector2> rightPts(n);

    for (size_t i = 0u; i < n; ++i)
    {
        const bool hasPrev = wall.Closed || i > 0u;
        const bool hasNext = wall.Closed || (i + 1u) < n;
        const Mathematics::Vector2 p = wall.Points[i];

        Mathematics::Vector2 dirPrev(0.0f, 0.0f);
        Mathematics::Vector2 dirNext(0.0f, 0.0f);
        if (hasPrev)
        {
            const Mathematics::Vector2 prev = wall.Points[(i + n - 1u) % n];
            dirPrev = Normalize2({p.x - prev.x, p.y - prev.y});
        }
        if (hasNext)
        {
            const Mathematics::Vector2 next = wall.Points[(i + 1u) % n];
            dirNext = Normalize2({next.x - p.x, next.y - p.y});
        }

        Mathematics::Vector2 miterDir{};
        float32 miterScale = 1.0f;
        if (hasPrev && hasNext)
        {
            const Mathematics::Vector2 n0 = RightNormal2(dirPrev);
            const Mathematics::Vector2 n1 = RightNormal2(dirNext);
            const Mathematics::Vector2 sum(n0.x + n1.x, n0.y + n1.y);
            const float32 sumLen = std::sqrt(sum.x * sum.x + sum.y * sum.y);
            if (sumLen > 1.0e-4f)
            {
                miterDir = Mathematics::Vector2(sum.x / sumLen, sum.y / sumLen);
                const float32 dot = miterDir.x * n0.x + miterDir.y * n0.y;
                miterScale = std::min(wall.MiterLimit, 1.0f / std::max(0.15f, dot));
            }
            else
            {
                miterDir = n0;
            }
        }
        else if (hasNext)
        {
            miterDir = RightNormal2(dirNext);
        }
        else
        {
            miterDir = RightNormal2(dirPrev);
        }

        leftPts[i] = Mathematics::Vector2(p.x + miterDir.x * offLeft * miterScale,
                                          p.y + miterDir.y * offLeft * miterScale);
        rightPts[i] = Mathematics::Vector2(p.x + miterDir.x * offRight * miterScale,
                                           p.y + miterDir.y * offRight * miterScale);
    }

    // 4 vertices per path station: [0]=Lbot, [1]=Rbot, [2]=Rtop, [3]=Ltop
    for (size_t i = 0u; i < n; ++i)
    {
        mesh.Positions.push_back({leftPts[i].x, 0.0f, leftPts[i].y});
        mesh.Positions.push_back({rightPts[i].x, 0.0f, rightPts[i].y});
        mesh.Positions.push_back({rightPts[i].x, wall.Height, rightPts[i].y});
        mesh.Positions.push_back({leftPts[i].x, wall.Height, leftPts[i].y});
    }

    const size_t segCount = wall.Closed ? n : (n - 1u);
    for (size_t s = 0u; s < segCount; ++s)
    {
        const uint32 a = static_cast<uint32>(s) * 4u;
        const uint32 b = static_cast<uint32>((s + 1u) % n) * 4u;
        AddQuad(mesh, a + 1u, b + 1u, b + 2u, a + 2u, wall.OuterMaterial); // right/outer wall
        AddQuad(mesh, b + 0u, a + 0u, a + 3u, b + 3u, wall.InnerMaterial); // left/inner wall
        AddQuad(mesh, a + 3u, a + 2u, b + 2u, b + 3u, wall.TopMaterial);   // top
        AddQuad(mesh, a + 0u, b + 0u, b + 1u, a + 1u, wall.TopMaterial);   // bottom
    }

    if (!wall.Closed)
    {
        AddQuad(mesh, 0u, 3u, 2u, 1u, wall.TopMaterial);
        const uint32 last = static_cast<uint32>(n - 1u) * 4u;
        AddQuad(mesh, last + 1u, last + 2u, last + 3u, last + 0u, wall.TopMaterial);
    }
    else if ((wall.HasFloorSlab || wall.HasCeilingSlab) && n >= 3u)
    {
        auto addSlab = [&](float32 yBot, float32 yTop) {
            const uint32 base = static_cast<uint32>(mesh.Positions.size());
            std::vector<uint32> topVerts(n);
            std::vector<uint32> botVerts(n);
            for (size_t i = 0u; i < n; ++i)
            {
                mesh.Positions.push_back({wall.Points[i].x, yBot, wall.Points[i].y});
                mesh.Positions.push_back({wall.Points[i].x, yTop, wall.Points[i].y});
                botVerts[i] = base + static_cast<uint32>(i) * 2u;
                topVerts[n - 1u - i] = base + static_cast<uint32>(i) * 2u + 1u;
            }
            AddPolyFace(mesh, botVerts, wall.SlabMaterial);
            AddPolyFace(mesh, topVerts, wall.SlabMaterial);
            for (size_t i = 0u; i < n; ++i)
            {
                const uint32 a = base + static_cast<uint32>(i) * 2u;
                const uint32 b = base + static_cast<uint32>((i + 1u) % n) * 2u;
                AddQuad(mesh, a, b, b + 1u, a + 1u, wall.SlabMaterial);
            }
        };
        if (wall.HasFloorSlab)
            addSlab(-wall.SlabThickness + wall.FloorOffsetMeters, wall.FloorOffsetMeters);
        if (wall.HasCeilingSlab)
            addSlab(wall.Height, wall.Height + wall.SlabThickness);
    }

    return mesh;
}

} // namespace GameEngine::LevelDesign
