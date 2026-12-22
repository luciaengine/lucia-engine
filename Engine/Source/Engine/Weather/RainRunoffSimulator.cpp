// Adapted from maxliebscher/AllWeatherJS (MIT License, Copyright (c) 2026 Max Liebscher and AllWeatherJS contributors).
// Source: https://github.com/maxliebscher/AllWeatherJS/tree/4876307de96e7be156c8932195aa4bba9bb71f4f/src/runoff.js
#include "Engine/Weather/RainRunoffSimulator.h"
#include "Mathematics/Interpolation.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace GameEngine::Engine::Weather
{
namespace
{
using Mathematics::Vector3;

constexpr int32 kGridCols = 4;
constexpr int32 kGridRows = 6;
constexpr float kSurfaceLift = 0.58f;
constexpr float kTangentEps = 0.004f;

inline float ClampMax(float v, float hi) { return std::clamp(v, 0.0f, hi); }
inline float Dot3(const Vector3& a, const Vector3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vector3 Cross3(const Vector3& a, const Vector3& b)
{
    return Vector3{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline bool IsFinite3(const Vector3& v)
{
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}
} // namespace

float ComputeRainOpticalDefocusPx(float viewDepthM,
                                  float focusDistM,
                                  float apertureM,
                                  float maxRadiusPx,
                                  float focalPixels)
{
    if (viewDepthM <= 0.025f || focusDistM <= 0.01f || apertureM <= 0.0f ||
        maxRadiusPx <= 0.0f || focalPixels <= 0.0f)
        return 0.0f;
    const float limitWorld = 2.0f * maxRadiusPx * viewDepthM / focalPixels;
    const float blurWorld = std::min(limitWorld, apertureM * std::abs(1.0f - viewDepthM / focusDistM));
    return blurWorld * focalPixels / viewDepthM;
}

SurfaceRunoffSimulator::SurfaceRunoffSimulator(std::vector<RunoffSurfacePatch> surfaces, RunoffConfig config)
    : m_Config(std::move(config))
{
    m_Config.Capacity = std::max(m_Config.Capacity, 1u);
    if (!m_Config.GroundAt)
        m_Config.GroundAt = [](float, float) -> std::optional<float> { return 0.0f; };

    m_Blades.reserve(surfaces.size());
    for (auto& patch : surfaces)
    {
        Blade blade;
        blade.Patch = std::move(patch);
        blade.Vertices.reserve(static_cast<size_t>((kGridCols + 1) * (kGridRows + 1)));
        blade.Faces.reserve(static_cast<size_t>(kGridCols * kGridRows * 2));
        for (int32 j = 0; j <= kGridRows; ++j)
        {
            for (int32 i = 0; i <= kGridCols; ++i)
            {
                const uint32 k = static_cast<uint32>(blade.Vertices.size());
                Vertex v{};
                v.U = static_cast<float>(i) / static_cast<float>(kGridCols);
                v.V = static_cast<float>(j) / static_cast<float>(kGridRows);
                blade.Vertices.push_back(v);
                if (i == 0 || j == 0)
                    continue;
                const uint32 stride = static_cast<uint32>(kGridCols + 1);
                const uint32 a = k - stride - 1u;
                const uint32 b = k - 1u;
                const uint32 c = k - stride;
                const uint32 d = k;
                blade.Faces.push_back(Face{a, b, c, 0.0f});
                blade.Faces.push_back(Face{d, c, b, 0.0f});
            }
        }
        m_Blades.push_back(std::move(blade));
    }

    m_Drops.resize(m_Config.Capacity);
    m_NextInSurface.assign(m_Config.Capacity, -1);
    Reset();
}

float SurfaceRunoffSimulator::NextRandom()
{
    const uint64 h = Hashing::Fnv1a64Value(
        Hashing::Fnv1a64Value(Hashing::kFnv1a64OffsetBasis, m_Config.Seed), ++m_RngStep);
    return static_cast<float>(h & 0xFFFFFFu) / 16777216.0f;
}

void SurfaceRunoffSimulator::Reset()
{
    m_Stats = {};
    m_RngStep = 0u;
    m_Frame = 0;
    m_PatchFrame = -1;
    for (auto& blade : m_Blades)
    {
        blade.Frame = -2;
        blade.Head = -1;
        blade.Credit = NextRandom();
        blade.Area = 0.0f;
        blade.Projected = 0.0f;
    }
}

void SurfaceRunoffSimulator::SetSurfaceVisibility(int32 surfaceIndex, float visibility)
{
    if (surfaceIndex >= 0 && surfaceIndex < static_cast<int32>(m_Blades.size()))
        m_Blades[static_cast<size_t>(surfaceIndex)].Patch.Visibility = Math::Clamp01(visibility);
}

float SurfaceRunoffSimulator::EvaluateTangents(const RunoffSurfacePatch& patch, float u, float v,
                                               Vector3& uAxis, Vector3& vAxis, Vector3& normal) const
{
    if (!patch.Surface)
    {
        uAxis = {1.0f, 0.0f, 0.0f};
        vAxis = {0.0f, 0.0f, 1.0f};
        normal = {0.0f, 1.0f, 0.0f};
        return 1.0f;
    }
    const float vi = std::clamp(v, kTangentEps, 1.0f - kTangentEps);
    const float l = Math::Clamp01(u - kTangentEps);
    const float r = Math::Clamp01(u + kTangentEps);
    const float s = Math::Clamp01(v - kTangentEps);
    const float t = Math::Clamp01(v + kTangentEps);
    const Vector3 ur = patch.Surface(r, vi);
    const Vector3 ul = patch.Surface(l, vi);
    const Vector3 vt = patch.Surface(u, t);
    const Vector3 vs = patch.Surface(u, s);
    const float invDu = (r - l) > 1e-6f ? 1.0f / (r - l) : 0.0f;
    const float invDv = (t - s) > 1e-6f ? 1.0f / (t - s) : 0.0f;
    uAxis = (ur - ul) * invDu;
    vAxis = (vt - vs) * invDv;
    normal = Cross3(uAxis, vAxis);
    return Dot3(normal, normal);
}

float SurfaceRunoffSimulator::RimCost(const RunoffSurfacePatch& patch, const Vector3& origin,
                                      float u, float v, float spread) const
{
    const Vector3 p = patch.Surface(u, v);
    const Vector3 d = p - origin;
    return spread * std::sqrt(Dot3(d, d)) + d.y;
}

void SurfaceRunoffSimulator::Place(RunoffDrop& drop) const
{
    const auto& patch = m_Blades[static_cast<size_t>(drop.SurfaceIndex)].Patch;
    if (!patch.Surface)
        return;

    Vector3 uAxis{}, vAxis{}, normal{};
    const float det = EvaluateTangents(patch, drop.U, drop.V, uAxis, vAxis, normal);
    if (det > 1e-18f)
    {
        const float inv = (normal.y < 0.0f ? -1.0f : 1.0f) / std::sqrt(det);
        drop.Normal = normal * inv;
        drop.Slope = std::sqrt(drop.Normal.x * drop.Normal.x + drop.Normal.z * drop.Normal.z);
        const float k = drop.Slope > 1e-8f ? 1.0f / (det * drop.Slope) : 0.0f;
        const float uv = Dot3(uAxis, vAxis);
        drop.Du = (uv * vAxis.y - Dot3(vAxis, vAxis) * uAxis.y) * k;
        drop.Dv = (uv * uAxis.y - Dot3(uAxis, uAxis) * vAxis.y) * k;

        // Above the capillary scale, a pool on a shallow surface chooses a low rim outlet.
        const float spread = Math::Clamp01((drop.Radius - 0.0026f) * 210.0f);
        if (spread > drop.Slope)
        {
            const float width = std::max(std::sqrt(Dot3(uAxis, uAxis)), 1e-5f);
            const float length = std::max(std::sqrt(Dot3(vAxis, vAxis)), 1e-5f);
            if (drop.Outlet == 0)
            {
                const Vector3 origin = patch.Surface(drop.U, drop.V);
                const float left = RimCost(patch, origin, 0.0f, drop.V, spread);
                const float right = RimCost(patch, origin, 1.0f, drop.V, spread);
                const float base = RimCost(patch, origin, drop.U, 0.0f, spread);
                const float tip = RimCost(patch, origin, drop.U, 1.0f, spread);
                if (std::min(left, right) < std::min(base, tip))
                    drop.Outlet = (left < right) ? -1 : 1;
                else
                    drop.Outlet = (base < tip) ? -2 : 2;
            }
            drop.Slope = spread;
            drop.Du = (std::abs(drop.Outlet) == 1) ? static_cast<float>(drop.Outlet) / width : 0.0f;
            drop.Dv = (std::abs(drop.Outlet) == 2) ? static_cast<float>(drop.Outlet) / (2.0f * length) : 0.0f;
        }
    }
    else
    {
        drop.Normal = {0.0f, 1.0f, 0.0f};
        drop.Du = drop.Dv = drop.Slope = 0.0f;
    }

    const Vector3 surfacePos = patch.Surface(drop.U, drop.V);
    drop.Position = surfacePos + drop.Normal * (kSurfaceLift * drop.Radius);
}

bool SurfaceRunoffSimulator::IsSheltered(float x, float y, float z) const
{
    if (!m_Config.RoofAt)
        return false;
    const auto roof = m_Config.RoofAt(x, z);
    return roof.has_value() && *roof > y;
}

RunoffDrop* SurfaceRunoffSimulator::AddDrop(int32 surfaceIndex, float u, float v, float radius)
{
    if (surfaceIndex < 0 || surfaceIndex >= static_cast<int32>(m_Blades.size()) ||
        !std::isfinite(radius) || radius <= 0.0f ||
        !std::isfinite(u) || !std::isfinite(v) || u < 0.0f || u > 1.0f || v < 0.0f || v > 1.0f)
        return nullptr;

    if (m_Stats.Count >= m_Config.Capacity)
    {
        ++m_Stats.Overflow;
        return nullptr;
    }

    RunoffDrop& drop = m_Drops[m_Stats.Count];
    drop = {};
    drop.SurfaceIndex = surfaceIndex;
    drop.U = u;
    drop.V = v;
    drop.Radius = radius;
    Place(drop);
    drop.SourceSurface = -1;
    drop.Flying = false;
    drop.Pin = 0.78f + 0.44f * NextRandom();
    drop.Id = ++m_Stats.Spawned;
    ++m_Stats.Count;
    ++m_Stats.Attached;
    return &drop;
}

void SurfaceRunoffSimulator::RefreshMesh(Blade& blade)
{
    if (blade.Frame == m_Frame || !blade.Patch.Surface)
        return;

    const bool moved = (blade.Frame == m_Frame - 1);
    blade.Frame = m_Frame;
    const float inf = std::numeric_limits<float>::infinity();
    blade.MinBound = {inf, inf, inf};
    blade.MaxBound = {-inf, -inf, -inf};

    for (auto& vert : blade.Vertices)
    {
        const Vector3 prev = vert.Pos;
        const Vector3 cur = blade.Patch.Surface(vert.U, vert.V);
        if (!IsFinite3(cur))
            continue;
        vert.Pos = cur;
        vert.Delta = moved ? (cur - prev) : Vector3{};
        const Vector3 oldPos = cur - vert.Delta;
        blade.MinBound.x = std::min({blade.MinBound.x, cur.x, oldPos.x});
        blade.MinBound.y = std::min({blade.MinBound.y, cur.y, oldPos.y});
        blade.MinBound.z = std::min({blade.MinBound.z, cur.z, oldPos.z});
        blade.MaxBound.x = std::max({blade.MaxBound.x, cur.x, oldPos.x});
        blade.MaxBound.y = std::max({blade.MaxBound.y, cur.y, oldPos.y});
        blade.MaxBound.z = std::max({blade.MaxBound.z, cur.z, oldPos.z});
    }

    float area = 0.0f;
    float projected = 0.0f;
    for (auto& face : blade.Faces)
    {
        const Vector3& a = blade.Vertices[face.A].Pos;
        const Vector3& b = blade.Vertices[face.B].Pos;
        const Vector3& c = blade.Vertices[face.C].Pos;
        const Vector3 n = Cross3(b - a, c - a);
        const float len = std::sqrt(Dot3(n, n));
        area += 0.5f * len;
        const float vertical = std::abs(n.y);
        const float wind = (n.x * m_WindX + n.z * m_WindZ) / 6.0f;
        projected += 0.5f * ClampMax(vertical - (n.y < 0.0f ? -wind : wind), 1.6f * len);
        face.CumulativeArea = projected;
    }
    blade.Area = area;
    blade.Projected = projected;
}

void SurfaceRunoffSimulator::Feed(Blade& blade, int32 index, float dt)
{
    if (blade.Rain <= 0.0f || blade.Projected <= 0.0f || blade.Area <= 0.0f)
        return;

    const float collectArea = (blade.Patch.Area > 0.0f) ? blade.Patch.Area : blade.Area;
    const float rate = 480.0f * collectArea * blade.Rain * blade.Projected / blade.Area;
    blade.Credit += std::min(4.0f, rate * dt);
    while (blade.Credit >= 1.0f)
    {
        blade.Credit -= 1.0f;
        const float target = NextRandom() * blade.Projected;
        size_t i = 0;
        while (i + 1 < blade.Faces.size() && blade.Faces[i].CumulativeArea <= target)
            ++i;
        const Face& f = blade.Faces[i];
        const Vertex& a = blade.Vertices[f.A];
        const Vertex& b = blade.Vertices[f.B];
        const Vertex& c = blade.Vertices[f.C];
        const float r = std::sqrt(NextRandom());
        const float s = r * NextRandom();
        const float w0 = 1.0f - r;
        const float w1 = r - s;
        const float w2 = s;
        const Vector3 samplePos = a.Pos * w0 + b.Pos * w1 + c.Pos * w2;
        if (IsSheltered(samplePos.x, samplePos.y, samplePos.z))
            continue;
        const float u = Math::Clamp01(a.U * w0 + b.U * w1 + c.U * w2);
        const float v = Math::Clamp01(a.V * w0 + b.V * w1 + c.V * w2);
        const float rn = NextRandom();
        const float radius = 0.00046f + 0.00116f * rn * rn;
        (void)AddDrop(index, u, v, radius);
    }
}

bool SurfaceRunoffSimulator::Slide(RunoffDrop& drop, float dt, float elapsed)
{
    if (elapsed > 0.0f)
    {
        const Vector3 before = drop.Position;
        Place(drop);
        drop.SupportVelocity = (drop.Position - before) * (1.0f / elapsed);
    }
    const float exposure = m_Blades[static_cast<size_t>(drop.SurfaceIndex)].Rain;
    const float incidence = ClampMax(drop.Normal.y - (m_WindX * drop.Normal.x + m_WindZ * drop.Normal.z) / 6.0f, 1.6f);
    const float radius = drop.Radius + 0.00019f * exposure * incidence * dt;
    const float area = radius * radius - m_Drying * dt;
    if (area <= 0.0f)
    {
        ++m_Stats.Evaporated;
        return false;
    }

    const float oldRadius = drop.Radius;
    drop.Radius = std::sqrt(area);

    // Weight grows as r^3, contact-line pinning as r, with stick-slip hysteresis.
    const float rRatio = 0.00082f / std::max(drop.Radius, 1e-6f);
    const float pin = drop.Pin * (rRatio * rRatio) * (1.0f - 0.38f * m_Water);
    const float drive = drop.Slope - pin * (drop.Speed > 0.0001f ? 0.57f : 1.0f);
    drop.Speed = ClampMax((drop.Speed + dt * 5.4f * drive) / (1.0f + dt * 19.0f), 0.35f);

    const Vector3 before = drop.Position;
    if (drop.Speed > 0.0f)
    {
        drop.U = Math::Clamp01(drop.U + drop.Du * drop.Speed * dt);
        drop.V = Math::Clamp01(drop.V + drop.Dv * drop.Speed * dt);
        Place(drop);
    }
    else
    {
        drop.Position = drop.Position + drop.Normal * (kSurfaceLift * (drop.Radius - oldRadius));
    }

    drop.Velocity = drop.SupportVelocity + (drop.Position - before) * (1.0f / dt);
    if (drop.U > 0.0f && drop.U < 1.0f && drop.V > 0.0f && drop.V < 1.0f)
    {
        drop.Age = 0.0f;
        return true;
    }

    // Drop reached a side/tip edge: swell during rim loading, then detach and drip.
    const float rLoad = drop.Radius / 0.0011f;
    const float load = (rLoad * rLoad) / std::max(drop.Pin * (1.0f - 0.24f * m_Water), 1e-4f);
    drop.Age = std::max(0.0f, drop.Age + dt * (load - 1.0f));
    if (drop.Age >= 0.064f)
    {
        drop.SourceSurface = drop.SurfaceIndex;
        drop.SurfaceIndex = -1;
        drop.Flying = true;
        drop.Age = 0.0f;
        drop.Velocity.y -= 0.025f;
        ++m_Stats.Flying;
        ++m_Stats.Dripped;
    }
    return true;
}

void SurfaceRunoffSimulator::Absorb(RunoffDrop& dst, const RunoffDrop& src)
{
    const float m = dst.Radius * dst.Radius * dst.Radius;
    const float n = src.Radius * src.Radius * src.Radius;
    const float t = n / std::max(m + n, 1e-18f);
    dst.U += (src.U - dst.U) * t;
    dst.V += (src.V - dst.V) * t;
    dst.Speed += (src.Speed - dst.Speed) * t;
    dst.Velocity = dst.Velocity + (src.Velocity - dst.Velocity) * t;
    dst.Radius = std::cbrt(m + n);
    Place(dst);
    ++m_Stats.Merged;
}

std::optional<float> SurfaceRunoffSimulator::SampleGround(float x, float z) const
{
    if (!m_Config.GroundAt)
        return std::nullopt;
    const auto y = m_Config.GroundAt(x, z);
    if (y.has_value() && !std::isfinite(*y))
        return std::nullopt;
    return y;
}

void SurfaceRunoffSimulator::RefineContact(Contact& contact, const Vector3& origin,
                                           const Vector3& delta, float radius) const
{
    const auto& patch = m_Blades[static_cast<size_t>(contact.Surface)].Patch;
    if (!patch.Surface)
        return;

    for (int32 iter = 0; iter < 2; ++iter)
    {
        Vector3 uAxis{}, vAxis{}, normal{};
        const float det = EvaluateTangents(patch, contact.U, contact.V, uAxis, vAxis, normal);
        const float approach = Dot3(normal, delta);
        if (det < 1e-18f || std::abs(approach) < 1e-12f)
            return;
        const Vector3 p = patch.Surface(contact.U, contact.V);
        const float offset = (normal.y < 0.0f ? -1.0f : 1.0f) * kSurfaceLift * radius * std::sqrt(det);
        const float t = (Dot3(p - origin, normal) + offset) / approach;
        if (t < 0.0f || t > 1.0f)
            return;
        const Vector3 res = origin + delta * t - p;
        const float uv = Dot3(uAxis, vAxis);
        const float au = Dot3(res, uAxis);
        const float av = Dot3(res, vAxis);
        const float du = (au * Dot3(vAxis, vAxis) - av * uv) / det;
        const float dv = (av * Dot3(uAxis, uAxis) - au * uv) / det;
        if (std::abs(du) > 1.0f / static_cast<float>(kGridCols) ||
            std::abs(dv) > 1.0f / static_cast<float>(kGridRows))
            return;
        contact.U = Math::Clamp01(contact.U + du);
        contact.V = Math::Clamp01(contact.V + dv);
        if (du * du + dv * dv < 1e-12f)
            return;
    }
}

bool SurfaceRunoffSimulator::Sweep(const Vector3& from, const Vector3& to, float radius,
                                   int32 sourceSurface, float start, float end, float maxFraction,
                                   Contact& outContact)
{
    if (m_PatchFrame != m_Frame)
    {
        const float inf = std::numeric_limits<float>::infinity();
        m_PatchMin = {inf, inf, inf};
        m_PatchMax = {-inf, -inf, -inf};
        for (auto& blade : m_Blades)
        {
            RefreshMesh(blade);
            m_PatchMin.x = std::min(m_PatchMin.x, blade.MinBound.x);
            m_PatchMin.y = std::min(m_PatchMin.y, blade.MinBound.y);
            m_PatchMin.z = std::min(m_PatchMin.z, blade.MinBound.z);
            m_PatchMax.x = std::max(m_PatchMax.x, blade.MaxBound.x);
            m_PatchMax.y = std::max(m_PatchMax.y, blade.MaxBound.y);
            m_PatchMax.z = std::max(m_PatchMax.z, blade.MaxBound.z);
        }
        m_PatchFrame = m_Frame;
    }

    const float minX = std::min(from.x, to.x) - radius;
    const float maxX = std::max(from.x, to.x) + radius;
    const float minY = std::min(from.y, to.y) - radius;
    const float maxY = std::max(from.y, to.y) + radius;
    const float minZ = std::min(from.z, to.z) - radius;
    const float maxZ = std::max(from.z, to.z) + radius;
    if (maxY < m_PatchMin.y || minY > m_PatchMax.y ||
        maxX < m_PatchMin.x || minX > m_PatchMax.x ||
        maxZ < m_PatchMin.z || minZ > m_PatchMax.z)
        return false;

    const Vector3 delta = to - from;
    float bestFraction = maxFraction;
    outContact = {};

    for (int32 i = 0; i < static_cast<int32>(m_Blades.size()); ++i)
    {
        if (i == sourceSurface)
            continue;
        const Blade& blade = m_Blades[static_cast<size_t>(i)];
        if (maxY < blade.MinBound.y || minY > blade.MaxBound.y ||
            maxX < blade.MinBound.x || minX > blade.MaxBound.x ||
            maxZ < blade.MinBound.z || minZ > blade.MaxBound.z)
            continue;

        for (const Face& f : blade.Faces)
        {
            const Vertex& origin = blade.Vertices[f.A];
            const Vertex& left = blade.Vertices[f.B];
            const Vertex& right = blade.Vertices[f.C];
            const Vector3 uAxis = left.Pos - origin.Pos;
            const Vector3 vAxis = right.Pos - origin.Pos;
            const Vector3 normal = Cross3(uAxis, vAxis);
            const float det = Dot3(normal, normal);
            if (det < 1e-18f)
                continue;

            const Vector3 meanDelta = (origin.Delta + left.Delta + right.Delta) * (1.0f / 3.0f);
            Vector3 a = from - origin.Pos + meanDelta * (1.0f - start);
            const Vector3 b = delta - meanDelta * (end - start);
            const float scale = (normal.y < 0.0f ? -1.0f : 1.0f) / std::sqrt(det);
            const float at = Dot3(a, normal) * scale - kSurfaceLift * radius;
            const float approach = -Dot3(b, normal) * scale;
            if (at < 0.0f || approach <= 0.0f || at > approach)
                continue;

            const float k = at / approach;
            if (k >= bestFraction)
                continue;

            a = a + b * k;
            const float uv = Dot3(uAxis, vAxis);
            const float au = Dot3(a, uAxis);
            const float av = Dot3(a, vAxis);
            const float j = (au * Dot3(vAxis, vAxis) - av * uv) / det;
            const float l = (av * Dot3(uAxis, uAxis) - au * uv) / det;
            if (j < -1e-6f || l < -1e-6f || j + l > 1.0f + 1e-6f)
                continue;

            bestFraction = k;
            outContact.Surface = i;
            outContact.SupportDelta = meanDelta;
            outContact.U = Math::Clamp01(origin.U + j * (left.U - origin.U) + l * (right.U - origin.U));
            outContact.V = Math::Clamp01(origin.V + j * (left.V - origin.V) + l * (right.V - origin.V));
        }
    }

    if (outContact.Surface < 0)
        return false;

    const float span = end - start;
    RefineContact(outContact,
                  from + outContact.SupportDelta * (1.0f - start),
                  delta - outContact.SupportDelta * span,
                  radius);
    return true;
}

bool SurfaceRunoffSimulator::Intercept(const Vector3& from, const Vector3& to, float radius, float end)
{
    if (!IsFinite3(from) || !IsFinite3(to) || !std::isfinite(radius) || radius <= 0.0f)
        return false;
    Contact contact{};
    if (!Sweep(from, to, 0.0f, -1, 0.0f, Math::Clamp01(end), 2.0f, contact))
        return false;
    (void)AddDrop(contact.Surface, contact.U, contact.V, radius);
    return true;
}

bool SurfaceRunoffSimulator::Fly(RunoffDrop& drop, float dt, float start, float end)
{
    drop.Age += dt;
    const float drag = dt * ClampMax(0.0011f / std::max(drop.Radius, 1e-6f), 2.0f);
    drop.Velocity.x += (m_WindX - drop.Velocity.x) * drag;
    drop.Velocity.y -= 9.81f * dt + drop.Velocity.y * drag;
    drop.Velocity.z += (m_WindZ - drop.Velocity.z) * drag;

    const Vector3 step = drop.Velocity * dt;
    const Vector3 nextPos = drop.Position + step;
    const float r = drop.Radius;
    const std::optional<float> floor = SampleGround(nextPos.x, nextPos.z);
    float fraction = 2.0f;
    if (floor.has_value() && nextPos.y - r <= *floor)
    {
        const std::optional<float> prevFloor = SampleGround(drop.Position.x, drop.Position.z);
        const float above = std::max(0.0f, drop.Position.y - r - prevFloor.value_or(*floor));
        fraction = above > 0.0f ? above / (above + (*floor + r - nextPos.y)) : 0.0f;
    }

    Contact hit{};
    const bool caught = Sweep(drop.Position, nextPos, r, drop.SourceSurface, start, end, fraction, hit);
    if (caught || fraction <= 1.0f)
    {
        if (m_Stats.Flying > 0u)
            --m_Stats.Flying;
        if (!caught)
        {
            drop.Position.x += fraction * step.x;
            drop.Position.z += fraction * step.z;
            drop.Position.y = SampleGround(drop.Position.x, drop.Position.z).value_or(*floor) + r;
            ++m_Stats.Landed;
            if (m_Config.OnImpact)
                m_Config.OnImpact(drop, -1);
            return false;
        }
        drop.SurfaceIndex = hit.Surface;
        drop.U = hit.U;
        drop.V = hit.V;
        drop.Flying = false;
        drop.Speed = 0.0f;
        drop.Age = 0.0f;
        drop.Outlet = 0;
        drop.SupportVelocity = {};
        Place(drop);
        ++m_Stats.Caught;
        if (m_Config.OnImpact)
            m_Config.OnImpact(drop, hit.Surface);
        return true;
    }

    drop.Position = nextPos;
    if (drop.Age > 4.0f)
    {
        if (m_Stats.Flying > 0u)
            --m_Stats.Flying;
        ++m_Stats.Escaped;
        return false;
    }
    return true;
}

const RunoffStats& SurfaceRunoffSimulator::Update(const RunoffWeatherInput& weather, float deltaTime)
{
    if (!std::isfinite(deltaTime) || deltaTime <= 0.0f)
        return m_Stats;

    m_Rain = Math::Clamp01(weather.Rain);
    m_Water = Math::Clamp01(weather.SurfaceWater);
    m_WindX = weather.WindX;
    m_WindZ = weather.WindZ;
    m_Drying = 2.4e-8f * (1.0f - m_Water) * (1.0f - m_Rain) *
               (1.0f + 0.08f * std::hypot(m_WindX, m_WindZ));

    ++m_Frame;
    for (auto& blade : m_Blades)
    {
        blade.Rain = m_Rain * Math::Clamp01(blade.Patch.Visibility);
        if (blade.Rain > 0.0f || (!m_Config.DirectRain && m_Rain > 0.0f))
            RefreshMesh(blade);
    }

    const float elapsed = std::min(deltaTime, 0.1f);
    const int32 steps = std::max(1, static_cast<int32>(std::ceil(60.0f * elapsed)));
    const float h = elapsed / static_cast<float>(steps);

    for (int32 k = 0; k < steps; ++k)
    {
        for (int32 i = 0; i < static_cast<int32>(m_Blades.size()); ++i)
        {
            m_Blades[static_cast<size_t>(i)].Head = -1;
            if (m_Config.DirectRain)
                Feed(m_Blades[static_cast<size_t>(i)], i, h);
        }

        uint32 i = 0u;
        while (i < m_Stats.Count)
        {
            RunoffDrop& drop = m_Drops[i];
            const float start = static_cast<float>(k) / static_cast<float>(steps);
            const float end = static_cast<float>(k + 1) / static_cast<float>(steps);
            bool keep = drop.Flying ? Fly(drop, h, start, end) : Slide(drop, h, k == 0 ? elapsed : 0.0f);
            if (keep && !drop.Flying)
            {
                Blade& blade = m_Blades[static_cast<size_t>(drop.SurfaceIndex)];
                for (int32 j = blade.Head; j >= 0; j = m_NextInSurface[static_cast<size_t>(j)])
                {
                    RunoffDrop& other = m_Drops[static_cast<size_t>(j)];
                    const Vector3 diff = drop.Position - other.Position;
                    const float sumR = drop.Radius + other.Radius;
                    if (Dot3(diff, diff) > sumR * sumR)
                        continue;
                    Absorb(other, drop);
                    keep = false;
                    break;
                }
                if (keep)
                {
                    m_NextInSurface[i] = blade.Head;
                    blade.Head = static_cast<int32>(i);
                }
            }
            if (keep)
                ++i;
            else
                m_Drops[i] = m_Drops[--m_Stats.Count];
        }
        m_Stats.Time += static_cast<double>(h);
    }

    if (m_Stats.Flying > 0u)
    {
        for (auto& blade : m_Blades)
            RefreshMesh(blade);
    }
    m_Stats.Attached = m_Stats.Count - m_Stats.Flying;
    return m_Stats;
}

RunoffRenderInstance SurfaceRunoffSimulator::ComputeRenderInstance(const RunoffDrop& drop) const
{
    RunoffRenderInstance inst{};
    const float r = drop.Radius;
    const bool rim = !drop.Flying && (drop.U == 0.0f || drop.U == 1.0f || drop.V == 0.0f || drop.V == 1.0f);
    inst.Flying = drop.Flying;
    inst.RimHanging = rim;

    if (drop.Flying)
    {
        const float speed = std::max(drop.Velocity.Length(), 1.0f);
        const float tail = std::max(0.0f, 1.0f - drop.Age / 0.032f);
        const float stretch = 1.0f + std::min(0.9f, 0.06f * speed * speed) + 0.34f * tail;
        const float offset = kSurfaceLift * r * tail;
        inst.Center = drop.Position - drop.Normal * offset - Vector3{0.0f, 1.39f * r * tail, 0.0f};
        inst.Radius = r / std::cbrt(stretch);
        inst.Stretch = stretch;
        if (tail > 0.5f)
        {
            inst.Axis = {0.0f, 1.0f, 0.0f};
            inst.Taper = 0.48f * tail;
        }
        else
        {
            inst.Axis = drop.Velocity * (1.0f / speed);
            inst.Taper = 0.0f;
        }
    }
    else if (rim && drop.SurfaceIndex >= 0 && drop.SurfaceIndex < static_cast<int32>(m_Blades.size()) &&
             m_Blades[static_cast<size_t>(drop.SurfaceIndex)].Patch.Surface)
    {
        const float stretch = 1.27f + std::min(0.61f, drop.Age * 9.5f);
        const Vector3 contact = m_Blades[static_cast<size_t>(drop.SurfaceIndex)].Patch.Surface(drop.U, drop.V);
        const float size = r / std::cbrt(stretch);
        inst.Center = {contact.x, contact.y + 0.14f * r - size * stretch, contact.z};
        inst.Radius = size;
        inst.Axis = {0.0f, 1.0f, 0.0f};
        inst.Stretch = stretch;
        inst.Taper = 1.0f;
    }
    else
    {
        inst.Center = drop.Position;
        inst.Radius = r * 1.14f;
        inst.Axis = drop.Normal;
        inst.Stretch = 0.76f;
        inst.Taper = 0.0f;
    }
    return inst;
}

} // namespace GameEngine::Engine::Weather
