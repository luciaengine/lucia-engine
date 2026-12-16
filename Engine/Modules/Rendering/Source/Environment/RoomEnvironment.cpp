#include "Rendering/Environment/RoomEnvironment.h"

#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace GameEngine
{
namespace Rendering
{
namespace
{

void CubemapFaceUvToDir(uint32 faceIndex, float32 u, float32 v, float32& dx, float32& dy, float32& dz)
{
    switch (faceIndex)
    {
    case 0: dx =  1.0f; dy = -v;   dz = -u;   break; // +X
    case 1: dx = -1.0f; dy = -v;   dz =  u;   break; // -X
    case 2: dx =  u;    dy =  1.0f; dz =  v;   break; // +Y
    case 3: dx =  u;    dy = -1.0f; dz = -v;   break; // -Y
    case 4: dx =  u;    dy = -v;   dz =  1.0f; break; // +Z
    default: dx = -u;   dy = -v;   dz = -1.0f; break; // -Z
    }
    const float32 invLen = 1.0f / std::sqrt(dx * dx + dy * dy + dz * dz);
    dx *= invLen;
    dy *= invLen;
    dz *= invLen;
}

float32 SmoothBoxMask(float32 a, float32 halfA, float32 b, float32 halfB, float32 edgeSoftness)
{
    auto smoothBand = [&](float32 coord, float32 halfSpan) -> float32
    {
        const float32 d = std::abs(coord) - halfSpan;
        if (d <= -edgeSoftness) return 1.0f;
        if (d >= edgeSoftness) return 0.0f;
        return Math::SmoothStep(edgeSoftness, -edgeSoftness, d);
    };
    return smoothBand(a, halfA) * smoothBand(b, halfB);
}

} // namespace

void EvaluateRoomEnvironmentRadiance(float32 dirX,
                                     float32 dirY,
                                     float32 dirZ,
                                     float32 exposure,
                                     float32& outR,
                                     float32& outG,
                                     float32& outB)
{
    const float32 len = std::sqrt(dirX * dirX + dirY * dirY + dirZ * dirZ);
    if (len <= 1.0e-6f)
    {
        outR = outG = outB = 0.0f;
        return;
    }
    const float32 dx = dirX / len;
    const float32 dy = dirY / len;
    const float32 dz = dirZ / len;

    // Intersect ray from center with normalized studio room box [-1, 1]^3
    const float32 ax = std::abs(dx);
    const float32 ay = std::abs(dy);
    const float32 az = std::abs(dz);
    const float32 maxAxis = std::max({ax, ay, az, 1.0e-6f});
    const float32 hx = dx / maxAxis;
    const float32 hy = dy / maxAxis;
    const float32 hz = dz / maxAxis;

    // Base studio bounce enclosure (warm-neutral gradient)
    float32 r = 0.36f;
    float32 g = 0.38f;
    float32 b = 0.42f;

    if (hy > 0.999f)
    {
        // Ceiling base + bright neutral-cool softbox panel
        const float32 panel = SmoothBoxMask(hx, 0.48f, hz, 0.48f, 0.08f);
        r = 0.52f + panel * 11.5f;
        g = 0.54f + panel * 11.8f;
        b = 0.58f + panel * 12.2f;
    }
    else if (hy < -0.999f)
    {
        // Darker studio floor with soft radial bounce
        const float32 centerGlow = SmoothBoxMask(hx, 0.65f, hz, 0.65f, 0.35f);
        r = 0.14f + centerGlow * 0.12f;
        g = 0.15f + centerGlow * 0.12f;
        b = 0.17f + centerGlow * 0.13f;
    }
    else if (hx > 0.999f)
    {
        // Warm key softbox on +X wall
        const float32 key = SmoothBoxMask(hz, 0.40f, hy - 0.15f, 0.35f, 0.08f);
        r = 0.38f + key * 8.5f;
        g = 0.38f + key * 7.6f;
        b = 0.40f + key * 6.4f;
    }
    else if (hx < -0.999f)
    {
        // Cool fill softbox on -X wall
        const float32 fill = SmoothBoxMask(hz, 0.45f, hy - 0.10f, 0.38f, 0.09f);
        r = 0.34f + fill * 4.2f;
        g = 0.38f + fill * 5.2f;
        b = 0.44f + fill * 7.0f;
    }
    else if (hz > 0.999f)
    {
        // Front studio wall with mild soft fill card
        const float32 card = SmoothBoxMask(hx, 0.50f, hy - 0.05f, 0.35f, 0.12f);
        r = 0.35f + card * 2.2f;
        g = 0.37f + card * 2.3f;
        b = 0.40f + card * 2.5f;
    }
    else
    {
        // Back wall (-Z) rim strip light
        const float32 rim = SmoothBoxMask(hx, 0.65f, hy - 0.35f, 0.18f, 0.06f);
        r = 0.32f + rim * 6.0f;
        g = 0.34f + rim * 6.0f;
        b = 0.38f + rim * 6.2f;
    }

    const float32 scale = std::max(exposure, 0.0f);
    outR = r * scale;
    outG = g * scale;
    outB = b * scale;
}

RoomEnvironmentCubemap GenerateRoomEnvironmentCubemap(const RoomEnvironmentDesc& desc)
{
    RoomEnvironmentCubemap cubemap;
    const uint32 size = std::clamp(desc.CubemapFaceSize, 4u, 512u);
    cubemap.FaceSize = size;

    for (uint32 face = 0; face < 6u; ++face)
    {
        auto& pixels = cubemap.Faces[face];
        pixels.resize(static_cast<size_t>(size) * size * 4u);
        for (uint32 y = 0; y < size; ++y)
        {
            const float32 v = (2.0f * (static_cast<float32>(y) + 0.5f) / static_cast<float32>(size)) - 1.0f;
            for (uint32 x = 0; x < size; ++x)
            {
                const float32 u = (2.0f * (static_cast<float32>(x) + 0.5f) / static_cast<float32>(size)) - 1.0f;
                float32 dx = 0.0f, dy = 0.0f, dz = 0.0f;
                CubemapFaceUvToDir(face, u, v, dx, dy, dz);

                float32 r = 0.0f, g = 0.0f, b = 0.0f;
                EvaluateRoomEnvironmentRadiance(dx, dy, dz, desc.StudioExposure, r, g, b);

                const size_t idx = (static_cast<size_t>(y) * size + x) * 4u;
                pixels[idx + 0u] = r;
                pixels[idx + 1u] = g;
                pixels[idx + 2u] = b;
                pixels[idx + 3u] = 1.0f;
            }
        }
    }
    return cubemap;
}

RoomEnvironmentEquirect GenerateRoomEnvironmentEquirect(const RoomEnvironmentDesc& desc)
{
    RoomEnvironmentEquirect equirect;
    const uint32 w = std::clamp(desc.EquirectWidth, 8u, 2048u);
    const uint32 h = std::clamp(desc.EquirectHeight, 4u, 1024u);
    equirect.Width = w;
    equirect.Height = h;
    equirect.Pixels.resize(static_cast<size_t>(w) * h * 4u);

    constexpr float32 kPi = std::numbers::pi_v<float32>;
    for (uint32 y = 0; y < h; ++y)
    {
        const float32 v = (static_cast<float32>(y) + 0.5f) / static_cast<float32>(h);
        const float32 theta = v * kPi; // 0 = +Y pole, pi = -Y pole
        const float32 sinTheta = std::sin(theta);
        const float32 cosTheta = std::cos(theta);

        for (uint32 x = 0; x < w; ++x)
        {
            const float32 u = (static_cast<float32>(x) + 0.5f) / static_cast<float32>(w);
            const float32 phi = (u - 0.5f) * (2.0f * kPi);
            const float32 dx = sinTheta * std::sin(phi);
            const float32 dy = cosTheta;
            const float32 dz = sinTheta * std::cos(phi);

            float32 r = 0.0f, g = 0.0f, b = 0.0f;
            EvaluateRoomEnvironmentRadiance(dx, dy, dz, desc.StudioExposure, r, g, b);

            const size_t idx = (static_cast<size_t>(y) * w + x) * 4u;
            equirect.Pixels[idx + 0u] = r;
            equirect.Pixels[idx + 1u] = g;
            equirect.Pixels[idx + 2u] = b;
            equirect.Pixels[idx + 3u] = 1.0f;
        }
    }
    return equirect;
}

} // namespace Rendering
} // namespace GameEngine
