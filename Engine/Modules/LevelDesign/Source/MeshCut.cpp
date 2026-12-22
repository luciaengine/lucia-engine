// Boolean / CSG mesh cutter adapted from Falcon (MIT, Copyright (c) 2026 Tebarem,
// https://github.com/Tebarem/falcon).

#include "LevelDesign/MeshCut.h"

#include "LevelDesign/MeshOps.h"
#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>
#include <memory>

namespace GameEngine::LevelDesign
{
namespace
{

constexpr float32 kPlaneEps = 1.0e-5f;

struct PolyVert
{
    Mathematics::Vector3 Pos{};
    Mathematics::Vector2 Uv0{};
    Mathematics::Vector2 Uv1{};
};

struct PolyFrag
{
    std::vector<PolyVert> Verts;
    uint32 MaterialSlot = 0u;
    uint32 SmoothingGroup = 0u;
    FaceUv Uv{};
};

struct Plane
{
    Mathematics::Vector3 Normal{};
    float32 D = 0.0f; // dot(Normal, x) - D == 0
};

float32 ValueNoise3D(const Mathematics::Vector3& p, uint32 seed)
{
    auto hash3 = [seed](int32 x, int32 y, int32 z) -> float32 {
        uint32 h = static_cast<uint32>(x) * 374761393u + static_cast<uint32>(y) * 668265263u +
                   static_cast<uint32>(z) * 2147483647u + seed * 1274126177u;
        h ^= h >> 16u;
        h *= 0x7FEB352Du;
        h ^= h >> 15u;
        return static_cast<float32>(h >> 8u) / static_cast<float32>(1u << 24u);
    };
    const int32 ix = static_cast<int32>(std::floor(p.x));
    const int32 iy = static_cast<int32>(std::floor(p.y));
    const int32 iz = static_cast<int32>(std::floor(p.z));
    const float32 fx = p.x - std::floor(p.x);
    const float32 fy = p.y - std::floor(p.y);
    const float32 fz = p.z - std::floor(p.z);
    const float32 ux = Math::SmoothStep(0.0f, 1.0f, fx);
    const float32 uy = Math::SmoothStep(0.0f, 1.0f, fy);
    const float32 uz = Math::SmoothStep(0.0f, 1.0f, fz);

    const float32 x00 = Math::Lerp(hash3(ix, iy, iz), hash3(ix + 1, iy, iz), ux);
    const float32 x10 = Math::Lerp(hash3(ix, iy + 1, iz), hash3(ix + 1, iy + 1, iz), ux);
    const float32 x01 = Math::Lerp(hash3(ix, iy, iz + 1), hash3(ix + 1, iy, iz + 1), ux);
    const float32 x11 = Math::Lerp(hash3(ix, iy + 1, iz + 1), hash3(ix + 1, iy + 1, iz + 1), ux);
    const float32 y0 = Math::Lerp(x00, x10, uy);
    const float32 y1 = Math::Lerp(x01, x11, uy);
    return Math::Lerp(y0, y1, uz);
}

float32 FragArea(const std::vector<PolyVert>& verts)
{
    if (verts.size() < 3u)
        return 0.0f;
    Mathematics::Vector3 sum{};
    const Mathematics::Vector3& o = verts[0].Pos;
    for (size_t i = 1u; i + 1u < verts.size(); ++i)
        sum = sum + Mathematics::Vector3::Cross(verts[i].Pos - o, verts[i + 1u].Pos - o);
    return sum.Length() * 0.5f;
}

enum class CoplanarPolicy : uint8
{
    Discard = 0,
    ToFront,
    ToBack,
    SameFacingBack,
};

Plane FragPlane(const PolyFrag& frag);

void SplitFragByPlane(const PolyFrag& frag, const Plane& plane,
                      std::vector<PolyVert>& outFront, std::vector<PolyVert>& outBack,
                      CoplanarPolicy coplanar = CoplanarPolicy::ToFront)
{
    outFront.clear();
    outBack.clear();
    const size_t n = frag.Verts.size();
    if (n < 3u)
        return;

    std::vector<float32> dists(n);
    bool allOnPlane = true;
    for (size_t i = 0u; i < n; ++i)
    {
        dists[i] = Mathematics::Vector3::Dot(plane.Normal, frag.Verts[i].Pos) - plane.D;
        if (std::fabs(dists[i]) > kPlaneEps)
            allOnPlane = false;
    }

    if (allOnPlane)
    {
        switch (coplanar)
        {
        case CoplanarPolicy::Discard:
            return;
        case CoplanarPolicy::ToFront:
            outFront = frag.Verts;
            return;
        case CoplanarPolicy::ToBack:
            outBack = frag.Verts;
            return;
        case CoplanarPolicy::SameFacingBack:
        {
            const Plane fp = FragPlane(frag);
            if (Mathematics::Vector3::Dot(fp.Normal, plane.Normal) >= 0.0f)
                outBack = frag.Verts;
            else
                outFront = frag.Verts;
            return;
        }
        }
    }

    for (size_t i = 0u; i < n; ++i)
    {
        const size_t j = (i + 1u) % n;
        const PolyVert& a = frag.Verts[i];
        const PolyVert& b = frag.Verts[j];
        const float32 da = dists[i];
        const float32 db = dists[j];
        const bool aFront = da >= -kPlaneEps;
        const bool aBack = da <= kPlaneEps;

        if (aFront)
            outFront.push_back(a);
        if (aBack)
            outBack.push_back(a);

        if ((da > kPlaneEps && db < -kPlaneEps) || (da < -kPlaneEps && db > kPlaneEps))
        {
            const float32 t = da / (da - db);
            PolyVert mid;
            mid.Pos = a.Pos + (b.Pos - a.Pos) * t;
            mid.Uv0 = a.Uv0 + (b.Uv0 - a.Uv0) * t;
            mid.Uv1 = a.Uv1 + (b.Uv1 - a.Uv1) * t;
            outFront.push_back(mid);
            outBack.push_back(mid);
        }
    }
}

std::vector<PolyFrag> ExtractFrags(const PolyMesh& mesh)
{
    std::vector<PolyFrag> frags;
    const bool hasUv0 = mesh.CornerUvs.size() == mesh.Corners.size();
    const bool hasUv1 = mesh.CornerUv1.size() == mesh.Corners.size();
    frags.reserve(mesh.Faces.size());
    for (const PolyFace& f : mesh.Faces)
    {
        if (f.CornerCount < 3u || f.FirstCorner + f.CornerCount > mesh.Corners.size())
            continue;
        PolyFrag frag;
        frag.MaterialSlot = f.MaterialSlot;
        frag.SmoothingGroup = f.SmoothingGroup;
        frag.Uv = f.Uv;
        frag.Verts.reserve(f.CornerCount);
        for (uint32 c = 0u; c < f.CornerCount; ++c)
        {
            const uint32 ci = f.FirstCorner + c;
            PolyVert v;
            v.Pos = mesh.Positions[mesh.Corners[ci]];
            v.Uv0 = hasUv0 ? mesh.CornerUvs[ci] : Mathematics::Vector2{};
            v.Uv1 = hasUv1 ? mesh.CornerUv1[ci] : Mathematics::Vector2{};
            frag.Verts.push_back(v);
        }
        if (FragArea(frag.Verts) > 1.0e-7f)
            frags.push_back(std::move(frag));
    }
    return frags;
}

Plane FragPlane(const PolyFrag& frag)
{
    Mathematics::Vector3 n{};
    for (size_t i = 0u; i < frag.Verts.size(); ++i)
    {
        const Mathematics::Vector3& a = frag.Verts[i].Pos;
        const Mathematics::Vector3& b = frag.Verts[(i + 1u) % frag.Verts.size()].Pos;
        n.x += (a.y - b.y) * (a.z + b.z);
        n.y += (a.z - b.z) * (a.x + b.x);
        n.z += (a.x - b.x) * (a.y + b.y);
    }
    n = n.NormalizeOr(Mathematics::Vector3(0.0f, 1.0f, 0.0f));
    return Plane{n, Mathematics::Vector3::Dot(n, frag.Verts[0].Pos)};
}

struct BspNode
{
    Plane Split{};
    std::unique_ptr<BspNode> Front;
    std::unique_ptr<BspNode> Back;
    bool SolidLeaf = false;
};

std::unique_ptr<BspNode> BuildBsp(std::vector<PolyFrag> frags, bool leafValue, uint32 depth = 0u)
{
    if (frags.empty() || depth > 64u)
    {
        auto leaf = std::make_unique<BspNode>();
        leaf->SolidLeaf = leafValue;
        return leaf;
    }

    auto node = std::make_unique<BspNode>();
    node->Split = FragPlane(frags[0]);
    std::vector<PolyFrag> frontList;
    std::vector<PolyFrag> backList;

    for (size_t i = 1u; i < frags.size(); ++i)
    {
        std::vector<PolyVert> fVerts;
        std::vector<PolyVert> bVerts;
        SplitFragByPlane(frags[i], node->Split, fVerts, bVerts, CoplanarPolicy::Discard);
        if (FragArea(fVerts) > 1.0e-7f)
        {
            PolyFrag pf = frags[i];
            pf.Verts = std::move(fVerts);
            frontList.push_back(std::move(pf));
        }
        if (FragArea(bVerts) > 1.0e-7f)
        {
            PolyFrag pb = frags[i];
            pb.Verts = std::move(bVerts);
            backList.push_back(std::move(pb));
        }
    }

    node->Front = BuildBsp(std::move(frontList), false, depth + 1u);
    node->Back = BuildBsp(std::move(backList), true, depth + 1u);
    return node;
}

void FilterFragAgainstBsp(const BspNode* node, const PolyFrag& frag, bool keepInside,
                          std::vector<PolyFrag>& out)
{
    if (FragArea(frag.Verts) <= 1.0e-7f)
        return;
    if (node->Front == nullptr && node->Back == nullptr)
    {
        if (node->SolidLeaf == keepInside)
            out.push_back(frag);
        return;
    }

    std::vector<PolyVert> fVerts;
    std::vector<PolyVert> bVerts;
    SplitFragByPlane(frag, node->Split, fVerts, bVerts, CoplanarPolicy::ToFront);
    if (FragArea(fVerts) > 1.0e-7f)
    {
        PolyFrag pf = frag;
        pf.Verts = std::move(fVerts);
        FilterFragAgainstBsp(node->Front.get(), pf, keepInside, out);
    }
    if (FragArea(bVerts) > 1.0e-7f)
    {
        PolyFrag pb = frag;
        pb.Verts = std::move(bVerts);
        FilterFragAgainstBsp(node->Back.get(), pb, keepInside, out);
    }
}

PolyMesh FragsToPolyMesh(const std::vector<PolyFrag>& frags, const PolyMesh& proto)
{
    PolyMesh out;
    out.Materials = proto.Materials;
    out.LayerMaterials = proto.LayerMaterials;
    out.LayerBlend = proto.LayerBlend;
    const bool preserveUvs = proto.CornerUvs.size() == proto.Corners.size();

    for (const PolyFrag& frag : frags)
    {
        if (frag.Verts.size() < 3u || FragArea(frag.Verts) <= 1.0e-7f)
            continue;
        PolyFace f;
        f.FirstCorner = static_cast<uint32>(out.Corners.size());
        f.CornerCount = static_cast<uint32>(frag.Verts.size());
        f.MaterialSlot = frag.MaterialSlot;
        f.SmoothingGroup = frag.SmoothingGroup;
        f.Uv = frag.Uv;
        for (const PolyVert& v : frag.Verts)
        {
            const uint32 vi = static_cast<uint32>(out.Positions.size());
            out.Positions.push_back(v.Pos);
            out.Corners.push_back(vi);
            if (preserveUvs)
                out.CornerUvs.push_back(v.Uv0);
        }
        out.Faces.push_back(f);
    }
    return WeldVertices(out, 1.0e-5f);
}

} // namespace

PolyMesh BuildCutterMesh(const CutVolume& volume)
{
    PolyMesh local;
    switch (volume.Shape)
    {
    case CutShape::Box:
        local = MakeBox(volume.HalfExtents * 2.0f);
        break;
    case CutShape::Cylinder:
        local = MakeCylinder(std::max(volume.HalfExtents.x, volume.HalfExtents.z),
                             volume.HalfExtents.y * 2.0f, volume.Segments);
        break;
    case CutShape::Sphere:
        local = MakeSphere(1.0f, std::max(4u, volume.Segments / 2u), volume.Segments);
        for (auto& p : local.Positions)
            p = Mathematics::Vector3(p.x * volume.HalfExtents.x, p.y * volume.HalfExtents.y,
                                     p.z * volume.HalfExtents.z);
        break;
    case CutShape::Damage:
        local = MakeSphere(1.0f, std::max(5u, volume.Segments / 2u), volume.Segments);
        for (auto& p : local.Positions)
        {
            const float32 n1 = ValueNoise3D(p * 2.3f, volume.Seed);
            const float32 n2 = ValueNoise3D(p * 5.1f, volume.Seed + 37u) * 0.5f;
            const float32 disp = 1.0f + ((n1 + n2) / 1.5f - 0.5f) * volume.DamageRoughness * 2.0f;
            p = Mathematics::Vector3(p.x * volume.HalfExtents.x * disp,
                                     p.y * volume.HalfExtents.y * disp,
                                     p.z * volume.HalfExtents.z * disp);
        }
        break;
    case CutShape::ConvexMesh:
        local = volume.CustomCutter;
        break;
    }

    for (auto& p : local.Positions)
        p = volume.Rotation.Rotate(p) + volume.Center;
    return local;
}

PolyMesh ApplyMeshCut(const PolyMesh& target, const CutVolume& volume)
{
    if (target.Empty())
        return target;

#ifdef GE_HAS_MANIFOLD
    // Future optional Manifold exact-CSG fast path attaches here.
#endif

    const PolyMesh cutter = BuildCutterMesh(volume);
    const std::vector<PolyFrag> targetFrags = ExtractFrags(target);
    const std::vector<PolyFrag> cutterFrags = ExtractFrags(cutter);
    if (targetFrags.empty() || cutterFrags.empty())
        return target;

    // Deduplicate outward cutter half-space planes.
    std::vector<Plane> cutterPlanes;
    cutterPlanes.reserve(cutterFrags.size());
    for (const PolyFrag& cf : cutterFrags)
    {
        const Plane p = FragPlane(cf);
        bool dup = false;
        for (const Plane& existing : cutterPlanes)
        {
            if (Mathematics::Vector3::Dot(p.Normal, existing.Normal) > 0.9999f &&
                std::fabs(p.D - existing.D) < 1.0e-4f)
            {
                dup = true;
                break;
            }
        }
        if (!dup)
            cutterPlanes.push_back(p);
    }

    std::vector<PolyFrag> result;

    // 1. Partition target faces against convex cutter planes.
    for (const PolyFrag& tf : targetFrags)
    {
        PolyFrag rem = tf;
        bool hasInside = true;
        for (const Plane& p : cutterPlanes)
        {
            std::vector<PolyVert> front;
            std::vector<PolyVert> back;
            SplitFragByPlane(rem, p, front, back, CoplanarPolicy::SameFacingBack);
            if (volume.Op == CutOp::Subtract && FragArea(front) > 1.0e-7f)
            {
                PolyFrag outFrag = rem;
                outFrag.Verts = std::move(front);
                result.push_back(std::move(outFrag));
            }
            if (FragArea(back) <= 1.0e-7f)
            {
                hasInside = false;
                break;
            }
            rem.Verts = std::move(back);
        }
        if (volume.Op == CutOp::Intersect && hasInside && FragArea(rem.Verts) > 1.0e-7f)
            result.push_back(std::move(rem));
    }

    // 2. Partition cutter cap faces against target BSP (keep pieces inside target).
    const std::unique_ptr<BspNode> targetBsp = BuildBsp(targetFrags, false);
    for (PolyFrag cf : cutterFrags)
    {
        std::vector<PolyFrag> insidePieces;
        FilterFragAgainstBsp(targetBsp.get(), cf, true, insidePieces);
        for (PolyFrag& cap : insidePieces)
        {
            cap.MaterialSlot = volume.CapMaterialSlot;
            cap.Uv.Mode = UvMode::World;
            if (volume.Op == CutOp::Subtract)
                std::reverse(cap.Verts.begin(), cap.Verts.end());
            result.push_back(std::move(cap));
        }
    }

    return FragsToPolyMesh(result, target);
}

} // namespace GameEngine::LevelDesign
