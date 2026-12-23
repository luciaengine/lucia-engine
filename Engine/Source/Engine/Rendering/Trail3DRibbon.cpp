#include "Engine/Rendering/Trail3DRibbon.h"

#include "Mathematics/Vector3F64.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace GameEngine::Engine::Renderer
{
namespace
{
using Components::Trail3D;
using Components::Trail3DAlignment;
using Components::Trail3DLimitMode;
using Components::Trail3DTextureMode;
using Mathematics::Vector3;
using Mathematics::Vector3F64;
using Mathematics::WorldPosition;

constexpr float kEpsilonSq = 1.0e-10f;

Vector3 SafeNormalize(const Vector3& v, const Vector3& fallback)
{
    const float lenSq = v.LengthSquared();
    if (!std::isfinite(lenSq) || lenSq <= kEpsilonSq)
        return fallback;
    return v * (1.0f / std::sqrt(lenSq));
}

float LerpScalar(float a, float b, float t)
{
    return a + (b - a) * t;
}

Trail3DSample LerpSample(const Trail3DSample& a, const Trail3DSample& b, float t)
{
    Trail3DSample out{};
    const Vector3 delta = b.Position - a.Position;
    out.Position = a.Position + Vector3F64(delta) * static_cast<double>(t);
    out.Axis = SafeNormalize(a.Axis * (1.0f - t) + b.Axis * t, Vector3(0.0f, 1.0f, 0.0f));
    out.Timestamp = a.Timestamp + (b.Timestamp - a.Timestamp) * static_cast<double>(t);
    out.CumulativeDistance = LerpScalar(a.CumulativeDistance, b.CumulativeDistance, t);
    return out;
}

float SegmentDistance(const WorldPosition& a, const WorldPosition& b)
{
    const Vector3 d = b - a;
    return std::sqrt(d.LengthSquared());
}

Vector3 ComputeJointSide(const Vector3& posRel,
                         const Vector3& tangent,
                         const Vector3& sampleAxis,
                         const Vector3& cameraPosRel,
                         const Vector3& cameraForward,
                         Trail3DAlignment alignment)
{
    if (alignment == Trail3DAlignment::View)
    {
        const Vector3 toCamera = SafeNormalize(cameraPosRel - posRel, cameraForward * -1.0f);
        const Vector3 crossDir = Vector3::Cross(toCamera, tangent);
        if (crossDir.LengthSquared() > kEpsilonSq)
            return SafeNormalize(crossDir, Vector3(1.0f, 0.0f, 0.0f));
        const Vector3 fallbackRef = (std::fabs(tangent.y) < 0.9f) ? Vector3(0.0f, 1.0f, 0.0f) : Vector3(1.0f, 0.0f, 0.0f);
        return SafeNormalize(Vector3::Cross(fallbackRef, tangent), Vector3(1.0f, 0.0f, 0.0f));
    }

    // TransformY / TransformZ: project the captured entity axis orthogonal to the ribbon tangent
    // so sword slashes and flat surface tracks maintain their authored plane cleanly around turns.
    const Vector3 projected = sampleAxis - tangent * Vector3::Dot(sampleAxis, tangent);
    if (projected.LengthSquared() > kEpsilonSq)
        return SafeNormalize(projected, Vector3(0.0f, 1.0f, 0.0f));

    const Vector3 fallbackRef = (std::fabs(tangent.y) < 0.9f) ? Vector3(0.0f, 1.0f, 0.0f) : Vector3(1.0f, 0.0f, 0.0f);
    return SafeNormalize(Vector3::Cross(fallbackRef, tangent), Vector3(1.0f, 0.0f, 0.0f));
}

} // namespace

void Trail3DHistory::Clear()
{
    m_Samples.clear();
}

void Trail3DHistory::Record(const WorldPosition& position,
                            const Vector3& axis,
                            double now,
                            const Trail3D& config)
{
    const uint32 maxPoints = std::clamp(config.MaxPoints, 2u, 512u);
    const float minSection = std::max(config.MinSectionLength, 1.0e-4f);
    const Vector3 cleanAxis = SafeNormalize(axis, Vector3(0.0f, 1.0f, 0.0f));

    if (m_Samples.empty())
    {
        m_Samples.push_back(Trail3DSample{position, cleanAxis, now, 0.0f});
        return;
    }

    if (m_Samples.size() == 1u)
    {
        const float dist = SegmentDistance(m_Samples.front().Position, position);
        if (dist <= 1.0e-6f)
        {
            m_Samples.front().Timestamp = now;
            m_Samples.front().Axis = cleanAxis;
            return;
        }
        m_Samples.push_back(Trail3DSample{position, cleanAxis, now, m_Samples.front().CumulativeDistance + dist});
        return;
    }

    // Stationary frame: keep the live head's timestamp/axis current without inserting duplicate
    // zero-length samples (which would split tangents across the corner).
    const float stepFromHead = SegmentDistance(m_Samples.back().Position, position);
    if (stepFromHead <= 1.0e-5f)
    {
        m_Samples.back().Timestamp = now;
        m_Samples.back().Axis = cleanAxis;
        return;
    }

    // Keep the moving head updated continuously; lock it into a new segment once it separates
    // from the previous locked sample by at least MinSectionLength.
    const Trail3DSample& prevLocked = m_Samples[m_Samples.size() - 2u];
    const float distFromLocked = SegmentDistance(prevLocked.Position, position);
    if (distFromLocked < minSection)
    {
        Trail3DSample& head = m_Samples.back();
        head.Position = position;
        head.Axis = cleanAxis;
        head.Timestamp = now;
        head.CumulativeDistance = prevLocked.CumulativeDistance + distFromLocked;
    }
    else
    {
        m_Samples.push_back(Trail3DSample{position, cleanAxis, now, m_Samples.back().CumulativeDistance + stepFromHead});
        while (m_Samples.size() > maxPoints)
            m_Samples.pop_front();
    }
}

void Trail3DHistory::Prune(double now, const Trail3D& config)
{
    if (m_Samples.empty())
        return;

    const uint32 maxPoints = std::clamp(config.MaxPoints, 2u, 512u);
    while (m_Samples.size() > maxPoints)
        m_Samples.pop_front();

    if (config.LimitMode == Trail3DLimitMode::Lifetime)
    {
        const double lifetime = std::max(static_cast<double>(config.Lifetime), 0.001);
        const double cutoff = now - lifetime;

        if (m_Samples.back().Timestamp <= cutoff)
        {
            m_Samples.clear();
            return;
        }

        while (m_Samples.size() >= 2u && m_Samples[1].Timestamp <= cutoff)
            m_Samples.pop_front();

        if (m_Samples.size() >= 2u && m_Samples.front().Timestamp < cutoff)
        {
            const double span = m_Samples[1].Timestamp - m_Samples[0].Timestamp;
            if (span > 1.0e-9)
            {
                const float t = static_cast<float>(std::clamp((cutoff - m_Samples[0].Timestamp) / span, 0.0, 1.0));
                m_Samples[0] = LerpSample(m_Samples[0], m_Samples[1], t);
            }
        }
    }
    else
    {
        const float maxLength = std::max(config.MaxLength, 0.001f);
        const float headDist = m_Samples.back().CumulativeDistance;
        const float minDist = headDist - maxLength;

        while (m_Samples.size() >= 2u && m_Samples[1].CumulativeDistance <= minDist)
            m_Samples.pop_front();

        if (m_Samples.size() >= 2u && m_Samples.front().CumulativeDistance < minDist)
        {
            const float span = m_Samples[1].CumulativeDistance - m_Samples[0].CumulativeDistance;
            if (span > 1.0e-6f)
            {
                const float t = std::clamp((minDist - m_Samples[0].CumulativeDistance) / span, 0.0f, 1.0f);
                m_Samples[0] = LerpSample(m_Samples[0], m_Samples[1], t);
            }
        }
    }
}

uint32 BuildTrail3DSegments(const Trail3DHistory& history,
                            const Trail3D& config,
                            const WorldPosition& renderOrigin,
                            const Vector3& cameraPosRel,
                            const Vector3& cameraForward,
                            double now,
                            std::vector<Trail3DSegmentGpu>& outSegments,
                            Vector3* outMinRel,
                            Vector3* outMaxRel)
{
    const std::size_t count = history.SampleCount();
    if (count < 2u || !config.Enabled)
        return 0u;

    const float baseWidth = std::max(config.Width, 0.0001f);
    const float endScale = std::clamp(config.EndWidthScale, 0.0f, 2.0f);
    const float emissive = std::max(config.EmissiveIntensity, 0.0f);
    const float repeatLength = std::max(config.TextureRepeatLength, 0.001f);

    const float tailDist = history.Sample(0).CumulativeDistance;
    const float headDist = history.Sample(count - 1u).CumulativeDistance;
    const float totalLength = std::max(headDist - tailDist, 1.0e-5f);
    const double lifetime = std::max(static_cast<double>(config.Lifetime), 0.001);

    std::vector<Vector3> positions(count);
    std::vector<Vector3> sides(count);
    std::vector<float> halfWidths(count);
    std::vector<float> uCoords(count);
    std::vector<ColorLinear> colors(count);

    for (std::size_t i = 0; i < count; ++i)
        positions[i] = history.Sample(i).Position - renderOrigin;

    Vector3 minRel(std::numeric_limits<float>::infinity(),
                   std::numeric_limits<float>::infinity(),
                   std::numeric_limits<float>::infinity());
    Vector3 maxRel(-std::numeric_limits<float>::infinity(),
                   -std::numeric_limits<float>::infinity(),
                   -std::numeric_limits<float>::infinity());

    for (std::size_t i = 0; i < count; ++i)
    {
        const Trail3DSample& s = history.Sample(i);

        // Normalized progress t: 0 at head (newest), 1 at tail (oldest).
        float t = 0.0f;
        if (config.LimitMode == Trail3DLimitMode::Lifetime)
        {
            t = static_cast<float>(std::clamp((now - s.Timestamp) / lifetime, 0.0, 1.0));
        }
        else
        {
            t = std::clamp((headDist - s.CumulativeDistance) / totalLength, 0.0f, 1.0f);
        }

        const Vector3 prevPos = positions[i > 0u ? i - 1u : i];
        const Vector3 nextPos = positions[i + 1u < count ? i + 1u : i];
        const Vector3 tangent = SafeNormalize(nextPos - prevPos, Vector3(0.0f, 0.0f, 1.0f));

        sides[i] = ComputeJointSide(positions[i], tangent, s.Axis, cameraPosRel, cameraForward, config.Alignment);
        halfWidths[i] = 0.5f * baseWidth * LerpScalar(1.0f, endScale, t);

        if (config.TextureMode == Trail3DTextureMode::Tile)
            uCoords[i] = (headDist - s.CumulativeDistance) / repeatLength;
        else
            uCoords[i] = t;

        colors[i].r = LerpScalar(config.StartColor.r, config.EndColor.r, t) * emissive;
        colors[i].g = LerpScalar(config.StartColor.g, config.EndColor.g, t) * emissive;
        colors[i].b = LerpScalar(config.StartColor.b, config.EndColor.b, t) * emissive;
        colors[i].a = std::clamp(LerpScalar(config.StartColor.a, config.EndColor.a, t), 0.0f, 1.0f);

        const Vector3 extent = Vector3(std::fabs(sides[i].x), std::fabs(sides[i].y), std::fabs(sides[i].z)) * halfWidths[i];
        minRel.x = std::min(minRel.x, positions[i].x - extent.x);
        minRel.y = std::min(minRel.y, positions[i].y - extent.y);
        minRel.z = std::min(minRel.z, positions[i].z - extent.z);
        maxRel.x = std::max(maxRel.x, positions[i].x + extent.x);
        maxRel.y = std::max(maxRel.y, positions[i].y + extent.y);
        maxRel.z = std::max(maxRel.z, positions[i].z + extent.z);
    }

    uint32 appended = 0u;
    outSegments.reserve(outSegments.size() + (count - 1u));
    for (std::size_t i = 0; i + 1u < count; ++i)
    {
        const Vector3 seg = positions[i + 1u] - positions[i];
        if (seg.LengthSquared() <= kEpsilonSq)
            continue;

        // Flip side[i+1] if it inverted > 90 degrees across a sharp corner to avoid ribbon twist pinches.
        Vector3 endSide = sides[i + 1u];
        if (Vector3::Dot(sides[i], endSide) < 0.0f)
            endSide = endSide * -1.0f;

        Trail3DSegmentGpu gpu{};
        gpu.PosStartWidth[0] = positions[i].x;
        gpu.PosStartWidth[1] = positions[i].y;
        gpu.PosStartWidth[2] = positions[i].z;
        gpu.PosStartWidth[3] = halfWidths[i];

        gpu.PosEndWidth[0] = positions[i + 1u].x;
        gpu.PosEndWidth[1] = positions[i + 1u].y;
        gpu.PosEndWidth[2] = positions[i + 1u].z;
        gpu.PosEndWidth[3] = halfWidths[i + 1u];

        gpu.SideStartU[0] = sides[i].x;
        gpu.SideStartU[1] = sides[i].y;
        gpu.SideStartU[2] = sides[i].z;
        gpu.SideStartU[3] = uCoords[i];

        gpu.SideEndU[0] = endSide.x;
        gpu.SideEndU[1] = endSide.y;
        gpu.SideEndU[2] = endSide.z;
        gpu.SideEndU[3] = uCoords[i + 1u];

        gpu.ColorStart[0] = colors[i].r;
        gpu.ColorStart[1] = colors[i].g;
        gpu.ColorStart[2] = colors[i].b;
        gpu.ColorStart[3] = colors[i].a;

        gpu.ColorEnd[0] = colors[i + 1u].r;
        gpu.ColorEnd[1] = colors[i + 1u].g;
        gpu.ColorEnd[2] = colors[i + 1u].b;
        gpu.ColorEnd[3] = colors[i + 1u].a;

        outSegments.push_back(gpu);
        ++appended;
    }

    if (appended > 0u)
    {
        if (outMinRel)
            *outMinRel = minRel;
        if (outMaxRel)
            *outMaxRel = maxRel;
    }
    return appended;
}

} // namespace GameEngine::Engine::Renderer
