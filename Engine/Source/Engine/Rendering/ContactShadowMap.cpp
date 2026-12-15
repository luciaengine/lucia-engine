#include "Engine/Rendering/ContactShadowMap.h"

#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Engine::Renderer
{
namespace
{
bool Finite(float v) { return std::isfinite(v); }
bool Finite2(const Mathematics::Vector2& v) { return Finite(v.x) && Finite(v.y); }
bool Finite3(const Mathematics::Vector3& v) { return Finite(v.x) && Finite(v.y) && Finite(v.z); }

float Smoothstep01(float x)
{
    const float t = Math::Clamp01(x);
    return t * t * (3.0f - 2.0f * t);
}

// Signed Euclidean distance in 2D to an axis-aligned box centered at the origin with half-extents (hx, hz).
// Negative inside the box, zero on the boundary, positive outside.
float SignedDistanceBox2D(float lx, float lz, float hx, float hz)
{
    const float dx = std::abs(lx) - hx;
    const float dz = std::abs(lz) - hz;
    const float ox = std::max(dx, 0.0f);
    const float oz = std::max(dz, 0.0f);
    return std::sqrt(ox * ox + oz * oz) + std::min(std::max(dx, dz), 0.0f);
}
} // namespace

bool ContactShadowMap::Configure(const ContactShadowReceiverDesc& desc)
{
    if (!Finite2(desc.BoundsMinXZ) || !Finite2(desc.BoundsMaxXZ) || !Finite(desc.ReceiverY) ||
        !Finite(desc.MaxCasterGapY) || !Finite(desc.TexelsPerMeter) || desc.TexelsPerMeter <= 0.0f ||
        desc.MaxCasterGapY <= 0.0f)
        return false;

    const float minX = std::min(desc.BoundsMinXZ.x, desc.BoundsMaxXZ.x);
    const float maxX = std::max(desc.BoundsMinXZ.x, desc.BoundsMaxXZ.x);
    const float minZ = std::min(desc.BoundsMinXZ.y, desc.BoundsMaxXZ.y);
    const float maxZ = std::max(desc.BoundsMinXZ.y, desc.BoundsMaxXZ.y);
    const float spanX = maxX - minX;
    const float spanZ = maxZ - minZ;
    if (!(spanX > 1e-4f) || !(spanZ > 1e-4f))
        return false;

    m_Desc = desc;
    m_Desc.BoundsMinXZ = {minX, minZ};
    m_Desc.BoundsMaxXZ = {maxX, maxZ};

    const uint32_t rawW = static_cast<uint32_t>(std::ceil(spanX * desc.TexelsPerMeter));
    const uint32_t rawH = static_cast<uint32_t>(std::ceil(spanZ * desc.TexelsPerMeter));
    m_Width = std::clamp(rawW, kMinResolution, kMaxResolution);
    m_Height = std::clamp(rawH, kMinResolution, kMaxResolution);

    const size_t texels = static_cast<size_t>(m_Width) * m_Height;
    m_StaticOcclusion.assign(texels, 0.0f);
    m_CompositeOcclusion.assign(texels, 0.0f);
    return true;
}

void ContactShadowMap::RasterizeInto(std::span<const ContactShadowFootprint> footprints,
                                     std::vector<float>& targetOcclusion) const
{
    if (!IsConfigured() || targetOcclusion.size() != static_cast<size_t>(m_Width) * m_Height)
        return;

    const float spanX = m_Desc.BoundsMaxXZ.x - m_Desc.BoundsMinXZ.x;
    const float spanZ = m_Desc.BoundsMaxXZ.y - m_Desc.BoundsMinXZ.y;
    const float invSpanX = 1.0f / spanX;
    const float invSpanZ = 1.0f / spanZ;
    const float stepX = spanX / static_cast<float>(m_Width);
    const float stepZ = spanZ / static_cast<float>(m_Height);

    for (const auto& fp : footprints)
    {
        if (!Finite3(fp.Center) || !Finite2(fp.HalfExtents) || !Finite(fp.YawRadians) ||
            !Finite(fp.Height) || !Finite(fp.Opacity) || !Finite(fp.Softness))
            continue;
        if (fp.HalfExtents.x <= 0.0f || fp.HalfExtents.y <= 0.0f || fp.Height <= 0.0f)
            continue;

        const float opacity = Math::Clamp01(fp.Opacity);
        if (opacity <= 1e-4f)
            continue;

        // Casters entirely below the receiver plane never darken the floor above them.
        const float casterTopY = fp.Center.y + fp.Height;
        if (casterTopY <= m_Desc.ReceiverY + 1e-3f)
            continue;

        // Casters resting on or penetrating the receiver have zero gap; floating casters fade smoothly.
        const float gapY = std::max(0.0f, fp.Center.y - m_Desc.ReceiverY);
        if (gapY >= m_Desc.MaxCasterGapY)
            continue;
        const float heightFactor = 1.0f - Smoothstep01(gapY / m_Desc.MaxCasterGapY);
        const float effectiveOpacity = opacity * heightFactor;
        if (effectiveOpacity <= 1e-4f)
            continue;

        // Penumbra broadens with caster height and vertical clearance above the receiver.
        const float penumbra = std::max(0.02f, fp.Softness) + 0.18f * std::min(fp.Height, 3.0f) + 0.35f * gapY;
        const float cosY = std::cos(fp.YawRadians);
        const float sinY = std::sin(fp.YawRadians);

        // Conservative world XZ bounding box of the rotated footprint plus penumbra.
        const float worldHalfX = std::abs(cosY) * fp.HalfExtents.x + std::abs(sinY) * fp.HalfExtents.y + penumbra;
        const float worldHalfZ = std::abs(sinY) * fp.HalfExtents.x + std::abs(cosY) * fp.HalfExtents.y + penumbra;

        const float uMin = (fp.Center.x - worldHalfX - m_Desc.BoundsMinXZ.x) * invSpanX;
        const float uMax = (fp.Center.x + worldHalfX - m_Desc.BoundsMinXZ.x) * invSpanX;
        const float vMin = (fp.Center.z - worldHalfZ - m_Desc.BoundsMinXZ.y) * invSpanZ;
        const float vMax = (fp.Center.z + worldHalfZ - m_Desc.BoundsMinXZ.y) * invSpanZ;

        const int x0 = std::max(0, static_cast<int>(std::floor(uMin * static_cast<float>(m_Width))));
        const int x1 = std::min(static_cast<int>(m_Width) - 1,
                                static_cast<int>(std::ceil(uMax * static_cast<float>(m_Width))));
        const int z0 = std::max(0, static_cast<int>(std::floor(vMin * static_cast<float>(m_Height))));
        const int z1 = std::min(static_cast<int>(m_Height) - 1,
                                static_cast<int>(std::ceil(vMax * static_cast<float>(m_Height))));
        if (x0 > x1 || z0 > z1)
            continue;

        const float invPenumbra = 1.0f / penumbra;
        for (int tz = z0; tz <= z1; ++tz)
        {
            const float wz = m_Desc.BoundsMinXZ.y + (static_cast<float>(tz) + 0.5f) * stepZ;
            const float dz = wz - fp.Center.z;
            const size_t rowBase = static_cast<size_t>(tz) * m_Width;
            for (int tx = x0; tx <= x1; ++tx)
            {
                const float wx = m_Desc.BoundsMinXZ.x + (static_cast<float>(tx) + 0.5f) * stepX;
                const float dx = wx - fp.Center.x;
                // Rotate delta into caster local XZ frame (inverse yaw).
                const float lx = dx * cosY + dz * sinY;
                const float lz = -dx * sinY + dz * cosY;
                const float sd = SignedDistanceBox2D(lx, lz, fp.HalfExtents.x, fp.HalfExtents.y);
                if (sd >= penumbra)
                    continue;
                // Smooth falloff from full effectiveOpacity inside the footprint to 0 at sd == penumbra.
                const float falloff = (sd <= 0.0f) ? 1.0f : (1.0f - Smoothstep01(sd * invPenumbra));
                const float contrib = effectiveOpacity * falloff;
                float& dst = targetOcclusion[rowBase + static_cast<size_t>(tx)];
                // Multiplicative visibility accumulation: vis_new = vis_old * (1 - contrib).
                dst = 1.0f - (1.0f - dst) * (1.0f - contrib);
            }
        }
    }
}

void ContactShadowMap::SetStaticFootprints(std::span<const ContactShadowFootprint> footprints)
{
    if (!IsConfigured())
        return;
    std::fill(m_StaticOcclusion.begin(), m_StaticOcclusion.end(), 0.0f);
    RasterizeInto(footprints, m_StaticOcclusion);
    m_CompositeOcclusion = m_StaticOcclusion;
}

void ContactShadowMap::CompositeDynamicFootprints(std::span<const ContactShadowFootprint> dynamicFootprints)
{
    if (!IsConfigured())
        return;
    m_CompositeOcclusion = m_StaticOcclusion;
    if (!dynamicFootprints.empty())
        RasterizeInto(dynamicFootprints, m_CompositeOcclusion);
}

float ContactShadowMap::SampleWorld(float worldX, float worldZ) const
{
    if (!IsConfigured() || !Finite(worldX) || !Finite(worldZ))
        return 1.0f;
    if (worldX < m_Desc.BoundsMinXZ.x || worldX > m_Desc.BoundsMaxXZ.x ||
        worldZ < m_Desc.BoundsMinXZ.y || worldZ > m_Desc.BoundsMaxXZ.y)
        return 1.0f;

    const float u = (worldX - m_Desc.BoundsMinXZ.x) / (m_Desc.BoundsMaxXZ.x - m_Desc.BoundsMinXZ.x);
    const float v = (worldZ - m_Desc.BoundsMinXZ.y) / (m_Desc.BoundsMaxXZ.y - m_Desc.BoundsMinXZ.y);
    const float fx = std::clamp(u * static_cast<float>(m_Width) - 0.5f, 0.0f, static_cast<float>(m_Width - 1u));
    const float fz = std::clamp(v * static_cast<float>(m_Height) - 0.5f, 0.0f, static_cast<float>(m_Height - 1u));

    const uint32_t x0 = static_cast<uint32_t>(fx);
    const uint32_t z0 = static_cast<uint32_t>(fz);
    const uint32_t x1 = std::min(x0 + 1u, m_Width - 1u);
    const uint32_t z1 = std::min(z0 + 1u, m_Height - 1u);
    const float tx = fx - static_cast<float>(x0);
    const float tz = fz - static_cast<float>(z0);

    const float o00 = m_CompositeOcclusion[static_cast<size_t>(z0) * m_Width + x0];
    const float o10 = m_CompositeOcclusion[static_cast<size_t>(z0) * m_Width + x1];
    const float o01 = m_CompositeOcclusion[static_cast<size_t>(z1) * m_Width + x0];
    const float o11 = m_CompositeOcclusion[static_cast<size_t>(z1) * m_Width + x1];

    const float o0 = o00 + (o10 - o00) * tx;
    const float o1 = o01 + (o11 - o01) * tx;
    const float occlusion = Math::Clamp01(o0 + (o1 - o0) * tz);
    return 1.0f - occlusion;
}

void ContactShadowMap::ExportR8Unorm(std::vector<uint8_t>& outTexels) const
{
    outTexels.resize(m_CompositeOcclusion.size());
    for (size_t i = 0; i < m_CompositeOcclusion.size(); ++i)
    {
        const float visibility = 1.0f - Math::Clamp01(m_CompositeOcclusion[i]);
        outTexels[i] = static_cast<uint8_t>(std::lround(visibility * 255.0f));
    }
}

} // namespace GameEngine::Engine::Renderer
