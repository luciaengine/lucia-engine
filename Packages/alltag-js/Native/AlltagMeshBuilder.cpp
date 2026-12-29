#include "AlltagMeshBuilder.h"

#include "AlltagCatalog.h"
#include "AlltagMath.h"
#include "Assets/ModelAsset.h"
#include "Engine/Rendering/ProceduralMeshInstanceService.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <string_view>

namespace GameEngine::AlltagJs
{
namespace
{

uint64_t HashFloatBits(uint64_t h, float v) noexcept
{
    uint32_t bits = 0u;
    std::memcpy(&bits, &v, sizeof(bits));
    return Hashing::HashCombine(h, bits);
}

struct MeshWriter
{
    Mesh& Out;
    AlltagRigidFrame CurrentRig = AlltagRigidFrame::Identity();
    uint32_t PartCount = 0u;
    int RadialSegments = 16;

    void SetRig(const AlltagObjectPose& pose, const char* name) noexcept
    {
        if (const AlltagRigidFrame* f = pose.FindRig(name))
            CurrentRig = *f;
        else
            CurrentRig = AlltagRigidFrame::Identity();
    }

    void PushVertex(const Mathematics::Vector3& localPos,
                    const Mathematics::Vector3& localNormal,
                    const Mathematics::Vector3& localTangent,
                    float u,
                    float v)
    {
        const Mathematics::Vector3 wp = Math::TransformPoint(CurrentRig, localPos);
        const Mathematics::Vector3 wn = Math::SafeNormalize(Math::TransformDir(CurrentRig, localNormal));
        const Mathematics::Vector3 wt = Math::SafeNormalize(Math::TransformDir(CurrentRig, localTangent), Math::kAxisX);
        Vertex vert{};
        vert.Position[0] = wp.x;
        vert.Position[1] = wp.y;
        vert.Position[2] = wp.z;
        vert.Normal[0] = wn.x;
        vert.Normal[1] = wn.y;
        vert.Normal[2] = wn.z;
        vert.TexCoords[0] = u;
        vert.TexCoords[1] = v;
        vert.Tangent[0] = wt.x;
        vert.Tangent[1] = wt.y;
        vert.Tangent[2] = wt.z;
        vert.Tangent[3] = 1.0f;
        Out.Vertices.push_back(vert);
    }

    void AddQuad(const Mathematics::Vector3& p0,
                 const Mathematics::Vector3& p1,
                 const Mathematics::Vector3& p2,
                 const Mathematics::Vector3& p3,
                 const Mathematics::Vector3& normal,
                 float uScale = 1.0f,
                 float vScale = 1.0f)
    {
        const Mathematics::Vector3 tang = Math::SafeNormalize(p1 - p0, Math::kAxisX);
        const uint32_t base = static_cast<uint32_t>(Out.Vertices.size());
        PushVertex(p0, normal, tang, 0.0f, 0.0f);
        PushVertex(p1, normal, tang, uScale, 0.0f);
        PushVertex(p2, normal, tang, uScale, vScale);
        PushVertex(p3, normal, tang, 0.0f, vScale);
        Out.Indices.push_back(base + 0u);
        Out.Indices.push_back(base + 1u);
        Out.Indices.push_back(base + 2u);
        Out.Indices.push_back(base + 0u);
        Out.Indices.push_back(base + 2u);
        Out.Indices.push_back(base + 3u);
    }

    void AddBox(const Mathematics::Vector3& center, const Mathematics::Vector3& size)
    {
        const float hx = size.x * 0.5f;
        const float hy = size.y * 0.5f;
        const float hz = size.z * 0.5f;
        if (!(hx > 1e-5f && hy > 1e-5f && hz > 1e-5f))
            return;

        const Mathematics::Vector3 c000(center.x - hx, center.y - hy, center.z - hz);
        const Mathematics::Vector3 c100(center.x + hx, center.y - hy, center.z - hz);
        const Mathematics::Vector3 c110(center.x + hx, center.y + hy, center.z - hz);
        const Mathematics::Vector3 c010(center.x - hx, center.y + hy, center.z - hz);
        const Mathematics::Vector3 c001(center.x - hx, center.y - hy, center.z + hz);
        const Mathematics::Vector3 c101(center.x + hx, center.y - hy, center.z + hz);
        const Mathematics::Vector3 c111(center.x + hx, center.y + hy, center.z + hz);
        const Mathematics::Vector3 c011(center.x - hx, center.y + hy, center.z + hz);

        // +Z front, -Z back, +X right, -X left, +Y top, -Y bottom
        AddQuad(c001, c101, c111, c011, Math::kAxisZ, size.x, size.y);
        AddQuad(c100, c000, c010, c110, Mathematics::Vector3(0.0f, 0.0f, -1.0f), size.x, size.y);
        AddQuad(c101, c100, c110, c111, Math::kAxisX, size.z, size.y);
        AddQuad(c000, c001, c011, c010, Mathematics::Vector3(-1.0f, 0.0f, 0.0f), size.z, size.y);
        AddQuad(c011, c111, c110, c010, Math::kAxisY, size.x, size.z);
        AddQuad(c000, c100, c101, c001, Mathematics::Vector3(0.0f, -1.0f, 0.0f), size.x, size.z);
        ++PartCount;
    }

    void AddBoxMinMax(const Mathematics::Vector3& mn, const Mathematics::Vector3& mx)
    {
        AddBox((mn + mx) * 0.5f, mx - mn);
    }

    void AddCylinderAlongY(const Mathematics::Vector3& baseCenter,
                           float rBottom,
                           float rTop,
                           float height,
                           bool capBottom = true,
                           bool capTop = true)
    {
        if (!(height > 1e-5f) || (rBottom <= 1e-5f && rTop <= 1e-5f))
            return;
        const int segs = std::max(6, RadialSegments);
        const float slope = (rBottom - rTop) / height;
        const float invLen = 1.0f / std::sqrt(1.0f + slope * slope);

        const uint32_t sideBase = static_cast<uint32_t>(Out.Vertices.size());
        for (int i = 0; i <= segs; ++i)
        {
            const float u = static_cast<float>(i) / static_cast<float>(segs);
            const float a = u * Math::kTwoPi;
            const float ca = std::cos(a);
            const float sa = std::sin(a);
            const Mathematics::Vector3 n(ca * invLen, slope * invLen, sa * invLen);
            const Mathematics::Vector3 t(-sa, 0.0f, ca);
            PushVertex(Mathematics::Vector3(baseCenter.x + ca * rBottom, baseCenter.y, baseCenter.z + sa * rBottom), n, t, u, 0.0f);
            PushVertex(Mathematics::Vector3(baseCenter.x + ca * rTop, baseCenter.y + height, baseCenter.z + sa * rTop), n, t, u, 1.0f);
        }
        for (int i = 0; i < segs; ++i)
        {
            const uint32_t i0 = sideBase + static_cast<uint32_t>(i * 2);
            Out.Indices.push_back(i0 + 0u);
            Out.Indices.push_back(i0 + 1u);
            Out.Indices.push_back(i0 + 3u);
            Out.Indices.push_back(i0 + 0u);
            Out.Indices.push_back(i0 + 3u);
            Out.Indices.push_back(i0 + 2u);
        }

        if (capTop && rTop > 1e-5f)
        {
            const uint32_t centerIdx = static_cast<uint32_t>(Out.Vertices.size());
            PushVertex(Mathematics::Vector3(baseCenter.x, baseCenter.y + height, baseCenter.z), Math::kAxisY, Math::kAxisX, 0.5f, 0.5f);
            for (int i = 0; i <= segs; ++i)
            {
                const float a = (static_cast<float>(i) / static_cast<float>(segs)) * Math::kTwoPi;
                const float ca = std::cos(a);
                const float sa = std::sin(a);
                PushVertex(Mathematics::Vector3(baseCenter.x + ca * rTop, baseCenter.y + height, baseCenter.z + sa * rTop),
                           Math::kAxisY, Math::kAxisX, 0.5f + 0.5f * ca, 0.5f + 0.5f * sa);
            }
            for (int i = 0; i < segs; ++i)
            {
                Out.Indices.push_back(centerIdx);
                Out.Indices.push_back(centerIdx + 1u + static_cast<uint32_t>(i + 1));
                Out.Indices.push_back(centerIdx + 1u + static_cast<uint32_t>(i));
            }
        }
        if (capBottom && rBottom > 1e-5f)
        {
            const Mathematics::Vector3 down(0.0f, -1.0f, 0.0f);
            const uint32_t centerIdx = static_cast<uint32_t>(Out.Vertices.size());
            PushVertex(baseCenter, down, Math::kAxisX, 0.5f, 0.5f);
            for (int i = 0; i <= segs; ++i)
            {
                const float a = (static_cast<float>(i) / static_cast<float>(segs)) * Math::kTwoPi;
                const float ca = std::cos(a);
                const float sa = std::sin(a);
                PushVertex(Mathematics::Vector3(baseCenter.x + ca * rBottom, baseCenter.y, baseCenter.z + sa * rBottom),
                           down, Math::kAxisX, 0.5f + 0.5f * ca, 0.5f + 0.5f * sa);
            }
            for (int i = 0; i < segs; ++i)
            {
                Out.Indices.push_back(centerIdx);
                Out.Indices.push_back(centerIdx + 1u + static_cast<uint32_t>(i));
                Out.Indices.push_back(centerIdx + 1u + static_cast<uint32_t>(i + 1));
            }
        }
        ++PartCount;
    }

    void AddTubeSegment(const Mathematics::Vector3& a, const Mathematics::Vector3& b, float radius)
    {
        const Mathematics::Vector3 d = b - a;
        const float len = Math::Length(d);
        if (len < 1e-5f || radius <= 1e-5f)
            return;
        const Mathematics::Vector3 dir = d * (1.0f / len);
        const Mathematics::Vector3 ref = std::fabs(dir.y) > 0.9f ? Math::kAxisX : Math::kAxisY;
        const Mathematics::Vector3 u = Math::SafeNormalize(Math::Cross(ref, dir), Math::kAxisX);
        const Mathematics::Vector3 v = Math::SafeNormalize(Math::Cross(dir, u), Math::kAxisZ);
        const int segs = std::max(6, RadialSegments / 2 + 4);
        const uint32_t base = static_cast<uint32_t>(Out.Vertices.size());
        for (int i = 0; i <= segs; ++i)
        {
            const float t = static_cast<float>(i) / static_cast<float>(segs);
            const float ang = t * Math::kTwoPi;
            const Mathematics::Vector3 n = u * std::cos(ang) + v * std::sin(ang);
            PushVertex(a + n * radius, n, dir, 0.0f, t);
            PushVertex(b + n * radius, n, dir, len, t);
        }
        for (int i = 0; i < segs; ++i)
        {
            const uint32_t i0 = base + static_cast<uint32_t>(i * 2);
            Out.Indices.push_back(i0 + 0u);
            Out.Indices.push_back(i0 + 2u);
            Out.Indices.push_back(i0 + 3u);
            Out.Indices.push_back(i0 + 0u);
            Out.Indices.push_back(i0 + 3u);
            Out.Indices.push_back(i0 + 1u);
        }
        ++PartCount;
    }

    void AddWheelAlongX(const Mathematics::Vector3& center, float radius, float width)
    {
        const int segs = std::max(10, RadialSegments);
        const float hw = width * 0.5f;
        const uint32_t base = static_cast<uint32_t>(Out.Vertices.size());
        for (int i = 0; i <= segs; ++i)
        {
            const float u = static_cast<float>(i) / static_cast<float>(segs);
            const float a = u * Math::kTwoPi;
            const float ca = std::cos(a);
            const float sa = std::sin(a);
            const Mathematics::Vector3 n(0.0f, ca, sa);
            PushVertex(Mathematics::Vector3(center.x - hw, center.y + ca * radius, center.z + sa * radius), n, Math::kAxisX, u, 0.0f);
            PushVertex(Mathematics::Vector3(center.x + hw, center.y + ca * radius, center.z + sa * radius), n, Math::kAxisX, u, 1.0f);
        }
        for (int i = 0; i < segs; ++i)
        {
            const uint32_t i0 = base + static_cast<uint32_t>(i * 2);
            Out.Indices.push_back(i0 + 0u);
            Out.Indices.push_back(i0 + 1u);
            Out.Indices.push_back(i0 + 3u);
            Out.Indices.push_back(i0 + 0u);
            Out.Indices.push_back(i0 + 3u);
            Out.Indices.push_back(i0 + 2u);
        }
        // Caps
        for (int side : {-1, 1})
        {
            const float sx = static_cast<float>(side);
            const Mathematics::Vector3 nx(sx, 0.0f, 0.0f);
            const uint32_t cIdx = static_cast<uint32_t>(Out.Vertices.size());
            PushVertex(Mathematics::Vector3(center.x + sx * hw, center.y, center.z), nx, Math::kAxisZ, 0.5f, 0.5f);
            for (int i = 0; i <= segs; ++i)
            {
                const float a = (static_cast<float>(i) / static_cast<float>(segs)) * Math::kTwoPi;
                const float ca = std::cos(a);
                const float sa = std::sin(a);
                PushVertex(Mathematics::Vector3(center.x + sx * hw, center.y + ca * radius, center.z + sa * radius),
                           nx, Math::kAxisZ, 0.5f + 0.5f * ca, 0.5f + 0.5f * sa);
            }
            for (int i = 0; i < segs; ++i)
            {
                Out.Indices.push_back(cIdx);
                if (side > 0)
                {
                    Out.Indices.push_back(cIdx + 1u + static_cast<uint32_t>(i));
                    Out.Indices.push_back(cIdx + 1u + static_cast<uint32_t>(i + 1));
                }
                else
                {
                    Out.Indices.push_back(cIdx + 1u + static_cast<uint32_t>(i + 1));
                    Out.Indices.push_back(cIdx + 1u + static_cast<uint32_t>(i));
                }
            }
        }
        ++PartCount;
    }

    void AddCrate(float w, float h, float d, bool slatted)
    {
        constexpr float t = 0.016f;
        // Floor
        AddBox(Mathematics::Vector3(0.0f, t * 0.5f, 0.0f), Mathematics::Vector3(w, t, d));
        // Corner posts
        for (int sx : {-1, 1})
            for (int sz : {-1, 1})
                AddBox(Mathematics::Vector3(static_cast<float>(sx) * (w * 0.5f - t), h * 0.5f,
                                            static_cast<float>(sz) * (d * 0.5f - t)),
                       Mathematics::Vector3(t * 1.8f, h, t * 1.8f));
        const int slats = slatted ? 3 : 2;
        const float slatH = (h - t) / static_cast<float>(slats) * 0.78f;
        for (int i = 0; i < slats; ++i)
        {
            const float y = t + (static_cast<float>(i) + 0.5f) * ((h - t) / static_cast<float>(slats));
            for (int sz : {-1, 1})
                AddBox(Mathematics::Vector3(0.0f, y, static_cast<float>(sz) * (d * 0.5f - t * 0.5f)),
                       Mathematics::Vector3(w, slatH, t));
            for (int sx : {-1, 1})
                AddBox(Mathematics::Vector3(static_cast<float>(sx) * (w * 0.5f - t * 0.5f), y, 0.0f),
                       Mathematics::Vector3(t, slatH, d));
        }
    }
};

void BuildWheelbarrow(MeshWriter& mw, const AlltagObjectPose& pose)
{
    mw.SetRig(pose, "frame");
    // Flared basin tray shell built from two tapered box walls + floor
    mw.AddBox(Mathematics::Vector3(0.0f, 0.34f, 0.04f), Mathematics::Vector3(0.42f, 0.03f, 0.58f));
    for (int s : {-1, 1})
    {
        const float fs = static_cast<float>(s);
        // Side walls
        mw.AddBox(Mathematics::Vector3(fs * 0.27f, 0.49f, 0.06f), Mathematics::Vector3(0.025f, 0.28f, 0.78f));
        // Long handle shafts and grips
        mw.AddTubeSegment(Mathematics::Vector3(fs * 0.266f, 0.55f, -0.754f),
                          Mathematics::Vector3(fs * 0.12f, 0.19f, 0.56f), 0.018f);
        // Legs & skids
        mw.AddTubeSegment(Mathematics::Vector3(fs * 0.224f, 0.36f, -0.331f),
                          Mathematics::Vector3(fs * 0.224f, 0.012f, -0.331f), 0.016f);
        mw.AddBox(Mathematics::Vector3(fs * 0.224f, 0.012f, -0.331f), Mathematics::Vector3(0.05f, 0.024f, 0.16f));
    }
    // Front & rear tray walls
    mw.AddBox(Mathematics::Vector3(0.0f, 0.49f, 0.45f), Mathematics::Vector3(0.56f, 0.30f, 0.025f));
    mw.AddBox(Mathematics::Vector3(0.0f, 0.46f, -0.28f), Mathematics::Vector3(0.46f, 0.24f, 0.025f));

    // Soil heap when loaded
    if (pose.Cargo.Liters > 0.01f)
    {
        mw.SetRig(pose, "cargo");
        const float topY = 0.34f + pose.Cargo.Depth;
        mw.AddCylinderAlongY(Mathematics::Vector3(0.0f, 0.34f, 0.06f), 0.22f, 0.25f, std::max(0.02f, pose.Cargo.Depth));
        if (pose.Cargo.Heap > 0.005f)
            mw.AddCylinderAlongY(Mathematics::Vector3(0.0f, topY, 0.06f), 0.24f, 0.04f, pose.Cargo.Heap);
    }

    // Rotating wheel
    mw.SetRig(pose, "wheel");
    mw.AddWheelAlongX(Mathematics::Vector3(0.0f, 0.19f, 0.56f), 0.19f, 0.088f);
    mw.AddCylinderAlongY(Mathematics::Vector3(0.0f, 0.16f, 0.56f), 0.025f, 0.025f, 0.06f);
}

void BuildTool(MeshWriter& mw, const AlltagPlan& plan, const AlltagObjectPose& pose)
{
    mw.SetRig(pose, "fixed");
    const std::string_view kind(plan.Kind);
    const AlltagCatalogEntry& e = GetCatalogEntry(plan.KindIndex);
    const float h = plan.Size.y;
    const float r = e.ShaftRadius > 0.0f ? e.ShaftRadius : 0.016f;
    const float sock = e.SocketHeight > 0.0f ? e.SocketHeight : 0.16f;

    // Shaft
    mw.AddCylinderAlongY(Mathematics::Vector3(0.0f, sock * 0.7f, 0.0f), r, r * 0.96f, h - sock * 0.7f);
    // Socket collar
    mw.AddCylinderAlongY(Mathematics::Vector3(0.0f, sock * 0.5f, 0.0f), r * 1.4f, r * 1.15f, sock * 0.55f);

    if (kind == "spade" || kind == "shovel")
    {
        mw.AddBox(Mathematics::Vector3(0.0f, sock * 0.42f, 0.014f), Mathematics::Vector3(plan.Size.x, sock * 0.85f, 0.012f));
        // D-grip handle at top
        mw.AddBox(Mathematics::Vector3(0.0f, h - 0.015f, 0.0f), Mathematics::Vector3(0.11f, 0.024f, 0.024f));
    }
    else if (kind == "rake")
    {
        mw.AddBox(Mathematics::Vector3(0.0f, 0.075f, 0.01f), Mathematics::Vector3(plan.Size.x, 0.022f, 0.022f));
        const int tines = mw.RadialSegments >= 12 ? 10 : 6;
        for (int i = 0; i < tines; ++i)
        {
            const float u = static_cast<float>(i) / static_cast<float>(tines - 1) - 0.5f;
            mw.AddBox(Mathematics::Vector3(u * (plan.Size.x - 0.02f), 0.038f, 0.048f),
                      Mathematics::Vector3(0.008f, 0.076f, 0.076f));
        }
    }
    else if (kind == "hoe")
    {
        mw.AddBox(Mathematics::Vector3(0.0f, 0.05f, 0.078f), Mathematics::Vector3(plan.Size.x, 0.10f, 0.012f));
    }
    else if (kind == "broom")
    {
        mw.AddBox(Mathematics::Vector3(0.0f, 0.09f, 0.0f), Mathematics::Vector3(plan.Size.x, 0.05f, 0.06f));
        mw.AddBox(Mathematics::Vector3(0.0f, 0.036f, 0.0f), Mathematics::Vector3(plan.Size.x * 1.04f, 0.072f, 0.085f));
    }
}

void BuildCoreMesh(MeshWriter& mw, const AlltagPlan& plan, const AlltagObjectPose& pose)
{
    const std::string_view kind(plan.Kind);
    const AlltagCatalogEntry& e = GetCatalogEntry(plan.KindIndex);

    if (kind == "wheelbarrow") { BuildWheelbarrow(mw, pose); return; }
    if (e.IsTool) { BuildTool(mw, plan, pose); return; }

    if (kind == "wateringCan")
    {
        mw.SetRig(pose, "vessel");
        mw.AddCylinderAlongY(Mathematics::Vector3(0.0f, 0.0f, 0.0f), 0.121f, 0.121f, 0.286f);
        // Spout + rose head
        mw.AddTubeSegment(Mathematics::Vector3(0.11f, 0.05f, 0.0f), Mathematics::Vector3(0.41f, 0.295f, 0.0f), 0.020f);
        mw.AddTubeSegment(Mathematics::Vector3(0.405f, 0.29f, 0.0f), Mathematics::Vector3(0.445f, 0.313f, 0.0f), 0.048f);
        // Bail handle & rear grip
        mw.AddTubeSegment(Mathematics::Vector3(-0.08f, 0.286f, 0.0f), Mathematics::Vector3(0.0f, 0.405f, 0.0f), 0.011f);
        mw.AddTubeSegment(Mathematics::Vector3(0.0f, 0.405f, 0.0f), Mathematics::Vector3(0.08f, 0.286f, 0.0f), 0.011f);
        mw.AddTubeSegment(Mathematics::Vector3(-0.12f, 0.26f, 0.0f), Mathematics::Vector3(-0.21f, 0.16f, 0.0f), 0.012f);
        mw.AddTubeSegment(Mathematics::Vector3(-0.21f, 0.16f, 0.0f), Mathematics::Vector3(-0.12f, 0.06f, 0.0f), 0.012f);
        if (pose.Water.Valid && pose.Water.Liters > 0.01f)
            mw.AddCylinderAlongY(Mathematics::Vector3(0.0f, 0.014f + std::min(0.26f, std::max(0.0f, pose.Water.Level)), 0.0f),
                                 0.116f, 0.116f, 0.008f);
        return;
    }
    if (kind == "bucket")
    {
        mw.SetRig(pose, "fixed");
        mw.AddCylinderAlongY(Mathematics::Vector3(0.0f, 0.0f, 0.0f), 0.114f, 0.146f, 0.289f, true, false);
        mw.AddCylinderAlongY(Mathematics::Vector3(0.0f, 0.0f, 0.0f), 0.114f, 0.114f, 0.014f);
        if (pose.Water.Valid && pose.Water.Liters > 0.01f)
            mw.AddCylinderAlongY(Mathematics::Vector3(0.0f, 0.014f + std::min(0.26f, std::max(0.0f, pose.Water.Level)), 0.0f),
                                 0.112f, 0.135f, 0.008f);
        mw.SetRig(pose, "handle");
        mw.AddTubeSegment(Mathematics::Vector3(-0.146f, 0.247f, 0.0f), Mathematics::Vector3(-0.08f, 0.42f, 0.0f), 0.007f);
        mw.AddTubeSegment(Mathematics::Vector3(-0.08f, 0.42f, 0.0f), Mathematics::Vector3(0.08f, 0.42f, 0.0f), 0.011f);
        mw.AddTubeSegment(Mathematics::Vector3(0.08f, 0.42f, 0.0f), Mathematics::Vector3(0.146f, 0.247f, 0.0f), 0.007f);
        return;
    }
    if (kind == "crate" || kind == "fruitCrate")
    {
        mw.SetRig(pose, "fixed");
        mw.AddCrate(plan.Size.x, plan.Size.y, plan.Size.z, true);
        if (kind == "crate")
        {
            const int bottles = static_cast<int>(std::round(std::clamp(plan.Control0, 0.0f, 15.0f)));
            for (int i = 0; i < bottles; ++i)
            {
                const float bx = (static_cast<float>(i % 5) - 2.0f) * 0.09f;
                const float bz = (static_cast<float>(i / 5) - 1.0f) * 0.094f;
                mw.AddCylinderAlongY(Mathematics::Vector3(bx, 0.033f, bz), 0.034f, 0.034f, 0.19f);
                mw.AddCylinderAlongY(Mathematics::Vector3(bx, 0.223f, bz), 0.034f, 0.013f, 0.08f);
            }
        }
        return;
    }
    if (kind == "foldingChair")
    {
        for (int side : {-1, 1})
        {
            const float sx = static_cast<float>(side);
            mw.SetRig(pose, "outer");
            mw.AddBox(Mathematics::Vector3(sx * 0.236f, 0.0f, 0.0f), Mathematics::Vector3(0.024f, 0.612f, 0.026f));
            mw.SetRig(pose, "inner");
            mw.AddBox(Mathematics::Vector3(sx * 0.207f, 0.0f, 0.0f), Mathematics::Vector3(0.024f, 0.612f, 0.026f));
        }
        mw.SetRig(pose, "seat");
        for (int i = 0; i < 4; ++i)
            mw.AddBox(Mathematics::Vector3(0.0f, 0.024f, 0.06f + static_cast<float>(i) * 0.105f),
                      Mathematics::Vector3(0.395f, 0.022f, 0.085f));
        mw.SetRig(pose, "back");
        for (int side : {-1, 1})
            mw.AddBox(Mathematics::Vector3(static_cast<float>(side) * 0.23f, 0.20f, 0.0f), Mathematics::Vector3(0.026f, 0.40f, 0.028f));
        mw.AddBox(Mathematics::Vector3(0.0f, 0.34f, 0.0f), Mathematics::Vector3(0.46f, 0.09f, 0.022f));
        mw.AddBox(Mathematics::Vector3(0.0f, 0.21f, 0.0f), Mathematics::Vector3(0.46f, 0.075f, 0.022f));
        return;
    }
    if (kind == "foldingTable")
    {
        mw.SetRig(pose, "fixed");
        mw.AddBox(Mathematics::Vector3(0.0f, 0.728f, 0.0f), Mathematics::Vector3(1.2f, 0.024f, 0.68f));
        for (int side : {-1, 1})
        {
            const float sx = static_cast<float>(side);
            mw.SetRig(pose, side < 0 ? "tableLeft" : "tableRight");
            const float zOff = sx * 0.035f;
            for (int f : {-1, 1})
                mw.AddBox(Mathematics::Vector3(sx * 0.43f, 0.35f, static_cast<float>(f) * 0.265f + zOff),
                          Mathematics::Vector3(0.028f, 0.70f, 0.028f));
            mw.AddBox(Mathematics::Vector3(sx * 0.43f, 0.18f, zOff), Mathematics::Vector3(0.026f, 0.026f, 0.56f));
        }
        return;
    }
    if (kind == "stepLadder")
    {
        mw.SetRig(pose, "stairs");
        for (int t : {-1, 1})
            mw.AddBox(Mathematics::Vector3(static_cast<float>(t) * 0.232f, -0.775f, 0.0f), Mathematics::Vector3(0.032f, 1.55f, 0.048f));
        for (int i = 1; i <= 5; ++i)
            mw.AddBox(Mathematics::Vector3(0.0f, -static_cast<float>(i) * 0.262f, 0.0f), Mathematics::Vector3(0.45f, 0.024f, 0.084f));
        mw.SetRig(pose, "prop");
        for (int t : {-1, 1})
            mw.AddBox(Mathematics::Vector3(static_cast<float>(t) * 0.187f, -0.775f, 0.0f), Mathematics::Vector3(0.028f, 1.55f, 0.040f));
        mw.AddBox(Mathematics::Vector3(0.0f, -0.55f, 0.0f), Mathematics::Vector3(0.37f, 0.022f, 0.022f));
        mw.AddBox(Mathematics::Vector3(0.0f, -1.10f, 0.0f), Mathematics::Vector3(0.37f, 0.022f, 0.022f));
        return;
    }
    if (kind == "hose")
    {
        mw.SetRig(pose, "fixed");
        const std::array<Mathematics::Vector3, 7> path = {{
            {-0.6f, 0.02f, -0.26f}, {-0.35f, 0.012f, -0.19f}, {0.11f, 0.012f, -0.23f},
            {0.46f, 0.012f, -0.16f}, {0.576f, 0.012f, 0.09f}, {0.374f, 0.012f, 0.264f}, {0.091f, 0.02f, 0.162f}
        }};
        for (std::size_t i = 1; i < path.size(); ++i)
            mw.AddTubeSegment(path[i - 1], path[i], 0.014f);
        return;
    }
    if (kind == "hoseReel")
    {
        mw.SetRig(pose, "fixed");
        for (int s : {-1, 1})
        {
            mw.AddBox(Mathematics::Vector3(static_cast<float>(s) * 0.19f, 0.018f, 0.0f), Mathematics::Vector3(0.028f, 0.036f, 0.36f));
            mw.AddBox(Mathematics::Vector3(static_cast<float>(s) * 0.19f, 0.26f, 0.0f), Mathematics::Vector3(0.028f, 0.50f, 0.028f));
        }
        mw.AddBox(Mathematics::Vector3(0.0f, 0.53f, -0.13f), Mathematics::Vector3(0.38f, 0.026f, 0.026f));
        mw.SetRig(pose, "drum");
        mw.AddWheelAlongX(Mathematics::Vector3(0.0f, 0.279f, 0.0f), 0.181f, 0.28f);
        mw.AddTubeSegment(Mathematics::Vector3(0.18f, 0.279f, 0.0f), Mathematics::Vector3(0.26f, 0.396f, 0.0f), 0.014f);
        return;
    }
    if (kind == "toolRack")
    {
        mw.SetRig(pose, "fixed");
        mw.AddBox(Mathematics::Vector3(0.0f, 0.052f, 0.022f), Mathematics::Vector3(plan.Size.x, 0.095f, 0.028f));
        for (int i = -1; i <= 1; ++i)
        {
            const float x = static_cast<float>(i) * 0.37f;
            mw.AddTubeSegment(Mathematics::Vector3(x, 0.052f, 0.036f), Mathematics::Vector3(x, 0.052f, 0.14f), 0.010f);
        }
        return;
    }
    if (kind == "stool")
    {
        mw.SetRig(pose, "fixed");
        mw.AddCylinderAlongY(Mathematics::Vector3(0.0f, 0.432f, 0.0f), 0.145f, 0.145f, 0.030f);
        for (int i = 0; i < 3; ++i)
        {
            const float a = static_cast<float>(i) * Math::kTwoPi / 3.0f;
            mw.AddTubeSegment(Mathematics::Vector3(std::cos(a) * 0.207f, 0.0f, std::sin(a) * 0.207f),
                              Mathematics::Vector3(std::cos(a) * 0.11f, 0.432f, std::sin(a) * 0.11f), 0.016f);
        }
        mw.AddCylinderAlongY(Mathematics::Vector3(0.0f, 0.21f, 0.0f), 0.165f, 0.165f, 0.014f, false, false);
        return;
    }
    if (kind == "mug")
    {
        mw.SetRig(pose, "fixed");
        mw.AddCylinderAlongY(Mathematics::Vector3(0.0f, 0.0f, 0.0f), 0.047f, 0.047f, 0.105f);
        mw.AddTubeSegment(Mathematics::Vector3(-0.047f, 0.08f, 0.0f), Mathematics::Vector3(-0.091f, 0.055f, 0.0f), 0.009f);
        mw.AddTubeSegment(Mathematics::Vector3(-0.091f, 0.055f, 0.0f), Mathematics::Vector3(-0.047f, 0.03f, 0.0f), 0.009f);
        return;
    }
    if (kind == "basket")
    {
        mw.SetRig(pose, "fixed");
        mw.AddCylinderAlongY(Mathematics::Vector3(0.0f, 0.0f, 0.0f), 0.12f, 0.16f, 0.305f);
        mw.AddTubeSegment(Mathematics::Vector3(-0.15f, 0.30f, 0.0f), Mathematics::Vector3(-0.08f, 0.56f, 0.0f), 0.014f);
        mw.AddTubeSegment(Mathematics::Vector3(-0.08f, 0.56f, 0.0f), Mathematics::Vector3(0.08f, 0.56f, 0.0f), 0.016f);
        mw.AddTubeSegment(Mathematics::Vector3(0.08f, 0.56f, 0.0f), Mathematics::Vector3(0.15f, 0.30f, 0.0f), 0.014f);
        return;
    }
    if (kind == "sack")
    {
        mw.SetRig(pose, "fixed");
        mw.AddCylinderAlongY(Mathematics::Vector3(0.0f, 0.0f, 0.0f), 0.14f, 0.21f, 0.24f);
        mw.AddCylinderAlongY(Mathematics::Vector3(0.0f, 0.24f, 0.0f), 0.21f, 0.085f, 0.24f);
        mw.AddCylinderAlongY(Mathematics::Vector3(0.0f, 0.48f, 0.0f), 0.065f, 0.11f, 0.085f);
        return;
    }
    if (kind == "scale")
    {
        mw.SetRig(pose, "fixed");
        mw.AddBox(Mathematics::Vector3(0.0f, 0.085f, -0.025f), Mathematics::Vector3(0.28f, 0.17f, 0.26f));
        mw.AddBox(Mathematics::Vector3(0.0f, 0.215f, -0.025f), Mathematics::Vector3(0.24f, 0.024f, 0.22f));
        mw.AddBox(Mathematics::Vector3(0.0f, 0.30f, -0.126f), Mathematics::Vector3(0.06f, 0.18f, 0.04f));
        mw.AddWheelAlongX(Mathematics::Vector3(0.0f, 0.429f, -0.126f), 0.10f, 0.036f);
        mw.SetRig(pose, "needle");
        mw.AddBox(Mathematics::Vector3(0.0f, 0.456f, -0.106f), Mathematics::Vector3(0.008f, 0.065f, 0.008f));
        return;
    }
    if (kind == "handcart")
    {
        mw.SetRig(pose, "travel");
        mw.AddCrate(0.58f, 0.31f, 0.76f, true);
        for (int s : {-1, 1})
        {
            const float fs = static_cast<float>(s);
            mw.SetRig(pose, s < 0 ? "rearWheel.-1" : "rearWheel.1");
            mw.AddWheelAlongX(Mathematics::Vector3(fs * 0.335f, 0.159f, -0.235f), 0.155f, 0.055f);
            mw.SetRig(pose, s < 0 ? "frontWheel.-1" : "frontWheel.1");
            mw.AddWheelAlongX(Mathematics::Vector3(fs * 0.335f, 0.159f, 0.303f), 0.155f, 0.055f);
        }
        mw.SetRig(pose, "frontSteer");
        mw.AddTubeSegment(Mathematics::Vector3(0.0f, 0.159f, 0.303f), Mathematics::Vector3(0.0f, 0.74f, 0.78f), 0.016f);
        mw.AddTubeSegment(Mathematics::Vector3(-0.18f, 0.74f, 0.78f), Mathematics::Vector3(0.18f, 0.74f, 0.78f), 0.018f);
        return;
    }
    if (kind == "gloves")
    {
        mw.SetRig(pose, "fixed");
        for (int s : {-1, 1})
        {
            const float x = static_cast<float>(s) * 0.101f;
            mw.AddBox(Mathematics::Vector3(x, 0.02f, -0.04f), Mathematics::Vector3(0.13f, 0.04f, 0.16f));
            for (int f = 0; f < 4; ++f)
                mw.AddBox(Mathematics::Vector3(x + (static_cast<float>(f) - 1.5f) * 0.028f, 0.018f, 0.08f),
                          Mathematics::Vector3(0.022f, 0.026f, 0.11f));
        }
        return;
    }
    if (kind == "milkCan")
    {
        mw.SetRig(pose, "fixed");
        mw.AddCylinderAlongY(Mathematics::Vector3(0.0f, 0.0f, 0.0f), 0.143f, 0.143f, 0.42f);
        mw.AddCylinderAlongY(Mathematics::Vector3(0.0f, 0.42f, 0.0f), 0.143f, 0.095f, 0.11f);
        mw.AddCylinderAlongY(Mathematics::Vector3(0.0f, 0.53f, 0.0f), 0.095f, 0.108f, 0.09f);
        for (int s : {-1, 1})
            mw.AddBox(Mathematics::Vector3(static_cast<float>(s) * 0.165f, 0.478f, 0.0f), Mathematics::Vector3(0.03f, 0.11f, 0.032f));
        return;
    }
    if (kind == "bottle")
    {
        mw.SetRig(pose, "fixed");
        mw.AddCylinderAlongY(Mathematics::Vector3(0.0f, 0.0f, 0.0f), 0.036f, 0.036f, 0.18f);
        mw.AddCylinderAlongY(Mathematics::Vector3(0.0f, 0.18f, 0.0f), 0.036f, 0.014f, 0.055f);
        mw.AddCylinderAlongY(Mathematics::Vector3(0.0f, 0.235f, 0.0f), 0.014f, 0.015f, 0.065f);
        return;
    }
    if (kind == "chalkboard")
    {
        mw.SetRig(pose, "board");
        mw.AddBox(Mathematics::Vector3(0.0f, 0.654f, 0.0f), Mathematics::Vector3(0.50f, 0.72f, 0.038f));
        for (int s : {-1, 1})
            mw.AddBox(Mathematics::Vector3(static_cast<float>(s) * 0.24f, 0.537f, 0.0f), Mathematics::Vector3(0.035f, 1.074f, 0.042f));
        mw.SetRig(pose, "brace");
        for (int s : {-1, 1})
            mw.AddBox(Mathematics::Vector3(static_cast<float>(s) * 0.20f, 0.537f, 0.0f), Mathematics::Vector3(0.032f, 1.074f, 0.036f));
        return;
    }
    if (kind == "marketStall")
    {
        mw.SetRig(pose, "fixed");
        for (int s : {-1, 1})
            for (int t : {-1, 1})
                mw.AddBox(Mathematics::Vector3(static_cast<float>(s) * 0.879f, 1.03f, static_cast<float>(t) * 0.348f),
                          Mathematics::Vector3(0.055f, 2.06f, 0.055f));
        mw.AddBox(Mathematics::Vector3(0.0f, 0.418f, 0.0f), Mathematics::Vector3(1.97f, 0.82f, 0.78f));
        mw.AddBox(Mathematics::Vector3(0.0f, 0.836f, 0.0f), Mathematics::Vector3(2.04f, 0.04f, 0.84f));
        mw.AddBox(Mathematics::Vector3(0.0f, 2.16f, 0.0f), Mathematics::Vector3(2.24f, 0.28f, 1.68f));
        return;
    }
    if (kind == "wireBin")
    {
        mw.SetRig(pose, "fixed");
        mw.AddCrate(0.54f, 0.84f, 0.54f, true);
        mw.SetRig(pose, "insert");
        mw.AddBox(Mathematics::Vector3(0.0f, 0.39f, 0.0f), Mathematics::Vector3(0.40f, 0.68f, 0.38f));
        return;
    }
    if (kind == "ashBin")
    {
        mw.SetRig(pose, "fixed");
        mw.AddCylinderAlongY(Mathematics::Vector3(0.0f, 0.0f, 0.0f), 0.11f, 0.11f, 0.04f);
        mw.AddCylinderAlongY(Mathematics::Vector3(0.0f, 0.04f, 0.0f), 0.045f, 0.045f, 0.60f);
        mw.AddCylinderAlongY(Mathematics::Vector3(0.0f, 0.64f, 0.0f), 0.15f, 0.15f, 0.44f);
        mw.SetRig(pose, "lid");
        mw.AddCylinderAlongY(Mathematics::Vector3(0.0f, 1.08f, 0.0f), 0.16f, 0.14f, 0.07f);
        return;
    }
    if (kind == "dustbin")
    {
        mw.SetRig(pose, "fixed");
        mw.AddCylinderAlongY(Mathematics::Vector3(0.0f, 0.0f, 0.0f), 0.25f, 0.28f, 0.68f);
        for (int s : {-1, 1})
            mw.AddBox(Mathematics::Vector3(static_cast<float>(s) * 0.30f, 0.58f, 0.0f), Mathematics::Vector3(0.05f, 0.14f, 0.06f));
        mw.SetRig(pose, "lid");
        mw.AddCylinderAlongY(Mathematics::Vector3(0.0f, 0.68f, 0.0f), 0.295f, 0.24f, 0.09f);
        mw.AddBox(Mathematics::Vector3(0.0f, 0.79f, 0.0f), Mathematics::Vector3(0.08f, 0.04f, 0.04f));
        return;
    }
    if (kind == "mailbox")
    {
        mw.SetRig(pose, "fixed");
        mw.AddCylinderAlongY(Mathematics::Vector3(0.0f, 0.0f, 0.0f), 0.045f, 0.045f, 0.54f);
        mw.AddBox(Mathematics::Vector3(0.0f, 0.96f, 0.0f), Mathematics::Vector3(0.46f, 0.84f, 0.44f));
        mw.AddBox(Mathematics::Vector3(0.0f, 1.40f, 0.0f), Mathematics::Vector3(0.48f, 0.06f, 0.46f));
        mw.SetRig(pose, "flap");
        mw.AddBox(Mathematics::Vector3(0.0f, 1.07f, 0.228f), Mathematics::Vector3(0.30f, 0.065f, 0.018f));
        return;
    }
    if (kind == "bikeRack")
    {
        mw.SetRig(pose, "fixed");
        mw.AddBox(Mathematics::Vector3(0.0f, 0.022f, -0.43f), Mathematics::Vector3(1.44f, 0.034f, 0.034f));
        for (int s : {-1, 1})
        {
            const float x = static_cast<float>(s) * 0.43f;
            mw.AddBox(Mathematics::Vector3(x - 0.048f, 0.012f, 0.0f), Mathematics::Vector3(0.022f, 0.024f, 0.86f));
            mw.AddBox(Mathematics::Vector3(x + 0.048f, 0.012f, 0.0f), Mathematics::Vector3(0.022f, 0.024f, 0.86f));
            mw.AddBox(Mathematics::Vector3(x, 0.14f, -0.42f), Mathematics::Vector3(0.11f, 0.28f, 0.028f));
            mw.AddBox(Mathematics::Vector3(static_cast<float>(s) * 0.70f, 0.018f, 0.0f), Mathematics::Vector3(0.032f, 0.036f, 0.86f));
        }
        mw.AddTubeSegment(Mathematics::Vector3(-0.20f, 0.02f, -0.18f), Mathematics::Vector3(-0.20f, 0.78f, -0.18f), 0.022f);
        mw.AddTubeSegment(Mathematics::Vector3(0.20f, 0.02f, -0.18f), Mathematics::Vector3(0.20f, 0.78f, -0.18f), 0.022f);
        mw.AddTubeSegment(Mathematics::Vector3(-0.20f, 0.78f, -0.18f), Mathematics::Vector3(0.20f, 0.78f, -0.18f), 0.022f);
        return;
    }
    if (kind == "bikeHoop")
    {
        mw.SetRig(pose, "fixed");
        mw.AddTubeSegment(Mathematics::Vector3(-0.36f, 0.0f, 0.0f), Mathematics::Vector3(-0.36f, 0.82f, 0.0f), 0.022f);
        mw.AddTubeSegment(Mathematics::Vector3(0.36f, 0.0f, 0.0f), Mathematics::Vector3(0.36f, 0.82f, 0.0f), 0.022f);
        mw.AddTubeSegment(Mathematics::Vector3(-0.36f, 0.82f, 0.0f), Mathematics::Vector3(0.36f, 0.82f, 0.0f), 0.022f);
        return;
    }
    if (kind == "bollard")
    {
        mw.SetRig(pose, "fixed");
        mw.AddCylinderAlongY(Mathematics::Vector3(0.0f, 0.0f, 0.0f), 0.13f, 0.095f, 0.14f);
        mw.AddCylinderAlongY(Mathematics::Vector3(0.0f, 0.14f, 0.0f), 0.082f, 0.072f, 0.58f);
        mw.AddCylinderAlongY(Mathematics::Vector3(0.0f, 0.72f, 0.0f), 0.09f, 0.04f, 0.10f);
        return;
    }
    if (kind == "posterStand")
    {
        mw.SetRig(pose, "fixed");
        for (int s : {-1, 1})
        {
            const float x = static_cast<float>(s) * 0.36f;
            mw.AddBox(Mathematics::Vector3(x, 0.02f, -0.02f), Mathematics::Vector3(0.06f, 0.04f, 0.44f));
            mw.AddBox(Mathematics::Vector3(x, 0.90f, 0.16f), Mathematics::Vector3(0.05f, 1.80f, 0.05f));
        }
        mw.AddBox(Mathematics::Vector3(0.0f, 1.31f, 0.18f), Mathematics::Vector3(0.78f, 1.12f, 0.08f));
        return;
    }
    if (kind == "posterColumn")
    {
        mw.SetRig(pose, "fixed");
        mw.AddCylinderAlongY(Mathematics::Vector3(0.0f, 0.0f, 0.0f), 0.53f, 0.51f, 0.34f);
        mw.AddCylinderAlongY(Mathematics::Vector3(0.0f, 0.34f, 0.0f), 0.49f, 0.49f, 1.86f);
        mw.AddCylinderAlongY(Mathematics::Vector3(0.0f, 2.20f, 0.0f), 0.53f, 0.34f, 0.30f);
        return;
    }
    if (kind == "timetable")
    {
        mw.SetRig(pose, "fixed");
        mw.AddBox(Mathematics::Vector3(0.0f, 0.035f, 0.0f), Mathematics::Vector3(0.19f, 0.07f, 0.19f));
        mw.AddBox(Mathematics::Vector3(0.0f, 0.62f, 0.0f), Mathematics::Vector3(0.094f, 1.16f, 0.094f));
        mw.AddBox(Mathematics::Vector3(0.0f, 1.57f, 0.12f), Mathematics::Vector3(0.52f, 0.98f, 0.18f));
        mw.AddBox(Mathematics::Vector3(0.0f, 2.11f, 0.12f), Mathematics::Vector3(0.64f, 0.06f, 0.44f));
        return;
    }
    if (kind == "stopSign")
    {
        mw.SetRig(pose, "fixed");
        mw.AddCylinderAlongY(Mathematics::Vector3(0.0f, 0.0f, 0.0f), 0.032f, 0.028f, 2.12f);
        mw.AddBox(Mathematics::Vector3(0.0f, 1.23f, 0.07f), Mathematics::Vector3(0.44f, 0.16f, 0.035f));
        mw.SetRig(pose, "fixed");
        const int prev = mw.RadialSegments;
        mw.RadialSegments = 8;
        mw.AddBox(Mathematics::Vector3(0.0f, 1.63f, 0.065f), Mathematics::Vector3(0.50f, 0.50f, 0.045f));
        mw.RadialSegments = prev;
        return;
    }
    if (kind == "newsBox")
    {
        mw.SetRig(pose, "fixed");
        mw.AddBox(Mathematics::Vector3(0.0f, 0.025f, 0.0f), Mathematics::Vector3(0.32f, 0.05f, 0.27f));
        mw.AddBox(Mathematics::Vector3(0.0f, 0.155f, 0.0f), Mathematics::Vector3(0.126f, 0.21f, 0.126f));
        mw.AddBox(Mathematics::Vector3(0.0f, 0.77f, 0.0f), Mathematics::Vector3(0.54f, 1.22f, 0.42f));
        mw.AddBox(Mathematics::Vector3(0.0f, 1.46f, 0.0f), Mathematics::Vector3(0.58f, 0.07f, 0.46f));
        mw.SetRig(pose, "hatch");
        mw.AddBox(Mathematics::Vector3(0.0f, 0.345f, 0.232f), Mathematics::Vector3(0.39f, 0.19f, 0.024f));
        return;
    }
    if (kind == "phoneBooth")
    {
        mw.SetRig(pose, "fixed");
        mw.AddBox(Mathematics::Vector3(0.0f, 0.06f, 0.0f), Mathematics::Vector3(1.10f, 0.12f, 1.02f));
        mw.AddBox(Mathematics::Vector3(0.0f, 2.30f, 0.0f), Mathematics::Vector3(1.12f, 0.20f, 1.06f));
        for (int s : {-1, 1})
            mw.AddBox(Mathematics::Vector3(static_cast<float>(s) * 0.50f, 1.18f, 0.0f), Mathematics::Vector3(0.10f, 2.12f, 1.00f));
        mw.AddBox(Mathematics::Vector3(0.0f, 1.18f, -0.46f), Mathematics::Vector3(0.94f, 2.12f, 0.10f));
        mw.SetRig(pose, "door");
        mw.AddBox(Mathematics::Vector3(0.0f, 1.15f, 0.46f), Mathematics::Vector3(0.90f, 2.04f, 0.06f));
        return;
    }
    if (kind == "handPump")
    {
        mw.SetRig(pose, "fixed");
        mw.AddBox(Mathematics::Vector3(0.0f, 0.025f, 0.0f), Mathematics::Vector3(0.44f, 0.05f, 0.44f));
        mw.AddCylinderAlongY(Mathematics::Vector3(0.0f, 0.05f, 0.0f), 0.135f, 0.105f, 1.50f);
        mw.AddCylinderAlongY(Mathematics::Vector3(0.0f, 1.55f, 0.0f), 0.13f, 0.05f, 0.18f);
        mw.AddTubeSegment(Mathematics::Vector3(0.0f, 1.18f, 0.08f), Mathematics::Vector3(0.0f, 1.10f, 0.43f), 0.036f);
        mw.SetRig(pose, "lever");
        mw.AddTubeSegment(Mathematics::Vector3(0.0f, 1.58f, 0.04f), Mathematics::Vector3(0.0f, 1.58f, -0.79f), 0.024f);
        mw.AddCylinderAlongY(Mathematics::Vector3(0.0f, 1.52f, -0.79f), 0.032f, 0.032f, 0.12f);
        return;
    }

    // Fallback (should not happen for core items)
    mw.SetRig(pose, "fixed");
    mw.AddBox(Mathematics::Vector3(0.0f, plan.Size.y * 0.5f, 0.0f), plan.Size);
}

void BuildCollectionMesh(MeshWriter& mw, const AlltagPlan& plan, const AlltagObjectPose& pose)
{
    const AlltagCatalogEntry& e = GetCatalogEntry(plan.KindIndex);
    const auto& s = plan.Size;
    mw.SetRig(pose, "fixed");

    // Base silhouette guided by catalog metrics (cylindrical vessels, crates, or multi-part frames).
    if (e.Radius > 0.0f && s.y > s.x * 0.45f)
    {
        const float r = std::min(e.Radius, std::max(s.x, s.z) * 0.5f);
        const float rt = e.TopRadius > 0.0f ? std::min(e.TopRadius, std::max(s.x, s.z) * 0.5f) : r;
        mw.AddCylinderAlongY(Mathematics::Vector3(0.0f, 0.0f, 0.0f), r, rt, s.y * 0.85f);
        if (s.y > 0.15f)
            mw.AddCylinderAlongY(Mathematics::Vector3(0.0f, s.y * 0.85f, 0.0f), rt * 1.05f, rt * 0.90f, s.y * 0.15f);
    }
    else if (e.StackPitch > 0.0f)
    {
        mw.AddCrate(s.x, s.y, s.z, true);
    }
    else if (plan.Family == AlltagFamily::Street && s.y > std::max(s.x, s.z) * 1.6f)
    {
        // Post / fixture silhouette
        mw.AddCylinderAlongY(Mathematics::Vector3(0.0f, 0.0f, 0.0f), std::min(s.x, s.z) * 0.48f, std::min(s.x, s.z) * 0.40f, 0.08f);
        mw.AddCylinderAlongY(Mathematics::Vector3(0.0f, 0.08f, 0.0f), std::min(s.x, s.z) * 0.16f, std::min(s.x, s.z) * 0.14f, s.y * 0.62f);
        mw.AddBox(Mathematics::Vector3(0.0f, s.y * 0.78f, 0.0f), Mathematics::Vector3(s.x, s.y * 0.36f, s.z));
    }
    else
    {
        // Plinth / body + trim collar
        const float baseH = std::max(0.015f, s.y * 0.16f);
        mw.AddBox(Mathematics::Vector3(0.0f, baseH * 0.5f, 0.0f), Mathematics::Vector3(s.x * 0.92f, baseH, s.z * 0.92f));
        mw.AddBox(Mathematics::Vector3(0.0f, baseH + (s.y - baseH) * 0.46f, 0.0f),
                  Mathematics::Vector3(s.x, (s.y - baseH) * 0.92f, s.z));
    }

    if (pose.FindRig("active"))
    {
        mw.SetRig(pose, "active");
        mw.AddBox(Mathematics::Vector3(0.0f, s.y * 0.55f, s.z * 0.45f),
                  Mathematics::Vector3(std::max(0.04f, s.x * 0.5f), std::max(0.03f, s.y * 0.18f), std::max(0.02f, s.z * 0.16f)));
    }
}

void ComputeFinishMaterial(const AlltagPlan& plan,
                           float wetness,
                           Mathematics::Vector4& outColor,
                           float& outRoughness,
                           float& outMetallic) noexcept
{
    float r = 0.255f, g = 0.408f, b = 0.353f;
    if (plan.Style.Finish == AlltagFinish::Custom)
    {
        r = plan.Style.CustomRgb[0];
        g = plan.Style.CustomRgb[1];
        b = plan.Style.CustomRgb[2];
    }
    else
    {
        const auto idx = static_cast<std::size_t>(plan.Style.Finish);
        if (idx < kAlltagFinishPresets.size())
        {
            r = kAlltagFinishPresets[idx].R;
            g = kAlltagFinishPresets[idx].G;
            b = kAlltagFinishPresets[idx].B;
        }
    }

    // Blend slightly toward weathered grey/earth based on wear.
    const float wear = Math::Clamp(plan.Style.Wear, 0.0f, 1.0f);
    r = r * (1.0f - wear * 0.28f) + 0.48f * (wear * 0.28f);
    g = g * (1.0f - wear * 0.28f) + 0.45f * (wear * 0.28f);
    b = b * (1.0f - wear * 0.28f) + 0.41f * (wear * 0.28f);

    // Wetting darkening & roughness drop matching upstream materials.js.
    const float w = Math::Clamp(wetness, 0.0f, 1.0f);
    const float darken = 1.0f - w * 0.26f;
    outColor = Mathematics::Vector4(r * darken, g * darken, b * darken, 1.0f);
    outRoughness = std::clamp((0.56f + wear * 0.22f) * (1.0f - w * 0.65f), 0.12f, 0.96f);
    outMetallic = plan.Family == AlltagFamily::Street ? 0.35f : (plan.Family == AlltagFamily::Garden ? 0.18f : 0.08f);
}

} // namespace

uint64_t HashAlltagObject(const Components::AlltagObject& comp) noexcept
{
    uint64_t h = Hashing::kFnv1a64OffsetBasis;
    h = Hashing::HashCombine(h, comp.Seed);
    h = Hashing::HashCombine(h, comp.KindIndex);
    h = Hashing::HashCombine(h, comp.Year);
    h = Hashing::HashCombine(h, comp.Finish);
    h = Hashing::HashCombine(h, comp.Construction);
    h = Hashing::HashCombine(h, comp.Lod);
    h = Hashing::HashCombine(h, comp.AttachmentMode);
    h = Hashing::HashCombine(h, comp.Repaired ? 1u : 0u);
    h = Hashing::HashCombine(h, comp.UseCustomColor ? 1u : 0u);
    h = HashFloatBits(h, comp.Wear);
    h = HashFloatBits(h, comp.PrimaryControl);
    h = HashFloatBits(h, comp.SecondaryControl);
    h = HashFloatBits(h, comp.TertiaryControl);
    h = HashFloatBits(h, comp.Wetness);
    h = HashFloatBits(h, comp.GroundSlopeDeg);
    h = HashFloatBits(h, comp.CustomColorRgb[0]);
    h = HashFloatBits(h, comp.CustomColorRgb[1]);
    h = HashFloatBits(h, comp.CustomColorRgb[2]);
    h = HashFloatBits(h, comp.UpX);
    h = HashFloatBits(h, comp.UpY);
    h = HashFloatBits(h, comp.UpZ);
    return h;
}

AlltagCpuMesh BuildAlltagMeshFromPlan(const AlltagPlan& plan,
                                      AlltagLod lod,
                                      float wetness,
                                      float groundSlopeDeg)
{
    AlltagCpuMesh out{};
    out.CpuMesh = std::make_shared<Mesh>();

    const AlltagRigidFrame worldFrame = std::fabs(groundSlopeDeg) > 1e-4f
        ? Math::Hinge(Math::kAxisX, groundSlopeDeg * Math::kDegToRad)
        : AlltagRigidFrame::Identity();
    out.Pose = DescribeObject(plan, worldFrame);

    MeshWriter mw{*out.CpuMesh};
    mw.RadialSegments = lod == AlltagLod::Far ? 8 : (lod == AlltagLod::Mid ? 12 : 18);

    const AlltagCatalogEntry& entry = GetCatalogEntry(plan.KindIndex);
    if (entry.IsCore)
        BuildCoreMesh(mw, plan, out.Pose);
    else
        BuildCollectionMesh(mw, plan, out.Pose);

    // Apply ground slope transform if non-zero (rig frames already incorporate worldFrame for DescribeObject,
    // while local vertex emission uses Pose.Rigs directly).
    if (std::fabs(groundSlopeDeg) > 1e-4f)
    {
        for (auto& v : out.CpuMesh->Vertices)
        {
            const Mathematics::Vector3 p = Math::TransformPoint(worldFrame, Mathematics::Vector3(v.Position[0], v.Position[1], v.Position[2]));
            const Mathematics::Vector3 n = Math::SafeNormalize(Math::TransformDir(worldFrame, Mathematics::Vector3(v.Normal[0], v.Normal[1], v.Normal[2])));
            v.Position[0] = p.x; v.Position[1] = p.y; v.Position[2] = p.z;
            v.Normal[0] = n.x; v.Normal[1] = n.y; v.Normal[2] = n.z;
        }
    }

    out.PartCount = mw.PartCount;
    out.LocalBounds = Engine::Renderer::ProceduralMeshInstanceService::ComputeBoundingBox(*out.CpuMesh);
    ComputeFinishMaterial(plan, wetness, out.BaseColor, out.Roughness, out.Metallic);
    return out;
}

AlltagCpuMesh BuildAlltagMesh(const Components::AlltagObject& comp)
{
    Components::AlltagObject clean = comp;
    SanitizeAlltagObject(clean);
    const AlltagPlan plan = ToAlltagPlan(clean);
    AlltagCpuMesh built = BuildAlltagMeshFromPlan(
        plan,
        static_cast<AlltagLod>(clean.Lod),
        clean.Wetness,
        clean.GroundSlopeDeg);
    built.Revision = HashAlltagObject(clean);
    return built;
}

} // namespace GameEngine::AlltagJs
