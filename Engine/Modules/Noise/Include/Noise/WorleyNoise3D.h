#pragma once

#include "Mathematics/Interpolation.h"
#include "Mathematics/Vector3.h"
#include "Types/Fnv1a.h"
#include "Types/Types.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Noise
{

/// @brief Wraps an integer cell coordinate into [0, @p period) for tileable noise lattices.
inline uint32 WrapLatticeCell(int32 value, int32 period) noexcept
{
    const int32 modValue = value % period;
    return static_cast<uint32>(modValue < 0 ? modValue + period : modValue);
}

/// @brief Tileable 3D cellular (Worley) F1 field in [0, 1], wrapping modulo @p period on every axis.
/// Returns 1 at cell feature points and decays toward 0 at unit cell distance.
inline float32 TileableWorley3D(const Mathematics::Vector3& p, int32 period) noexcept
{
    if (period <= 0)
        return 0.0f;

    const float32 fPeriod = static_cast<float32>(period);
    const float32 px = p.x * fPeriod;
    const float32 py = p.y * fPeriod;
    const float32 pz = p.z * fPeriod;
    const int32 cellX = static_cast<int32>(std::floor(px));
    const int32 cellY = static_cast<int32>(std::floor(py));
    const int32 cellZ = static_cast<int32>(std::floor(pz));
    const float32 insideX = px - static_cast<float32>(cellX);
    const float32 insideY = py - static_cast<float32>(cellY);
    const float32 insideZ = pz - static_cast<float32>(cellZ);

    float32 nearestSq = 9.0f;
    for (int32 ox = -1; ox <= 1; ++ox)
    {
        for (int32 oy = -1; oy <= 1; ++oy)
        {
            for (int32 oz = -1; oz <= 1; ++oz)
            {
                const uint32 h0 = Hashing::PcgHash32(WrapLatticeCell(cellX + ox, period) + static_cast<uint32>(period) * 131u);
                const uint32 h1 = Hashing::PcgHash32(h0 ^ (WrapLatticeCell(cellY + oy, period) + 17u));
                const uint32 h2 = Hashing::PcgHash32(h1 ^ (WrapLatticeCell(cellZ + oz, period) + 59u));
                const uint32 h3 = Hashing::PcgHash32(h2);
                const uint32 h4 = Hashing::PcgHash32(h3);

                const float32 jx = static_cast<float32>(h2 >> 8u) * Hashing::kUnitDrawScale;
                const float32 jy = static_cast<float32>(h3 >> 8u) * Hashing::kUnitDrawScale;
                const float32 jz = static_cast<float32>(h4 >> 8u) * Hashing::kUnitDrawScale;

                const float32 dx = static_cast<float32>(ox) + jx - insideX;
                const float32 dy = static_cast<float32>(oy) + jy - insideY;
                const float32 dz = static_cast<float32>(oz) + jz - insideZ;
                nearestSq = std::min(nearestSq, dx * dx + dy * dy + dz * dz);
            }
        }
    }
    return 1.0f - Math::Clamp01(std::sqrt(nearestSq));
}

} // namespace GameEngine::Noise
