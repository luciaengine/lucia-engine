#pragma once

#include <algorithm>
#include <cmath>

namespace GameEngine::Ocean
{
// Depress the center and lift the rim by the same volume. Stamp both time
// levels so the initial displacement does not add a frame-rate dependent kick.
template<class Wet, class Stamp>
bool DisplaceRain(float cx, float cz, float dx, float dz, int width, int height,
                  float size, float strength, Wet wet, Stamp stamp)
{
    if (!(strength > 0 && size > 0))
        return false;
    const float radius = std::max(2.2f * std::max(dx, dz), 0.09f + 0.085f * size);
    const float depth = std::min(0.028f, 0.006f * size * size * strength);
    const int left = std::max(0, static_cast<int>(std::ceil(cx - radius / dx)));
    const int right = std::min(width - 1, static_cast<int>(std::floor(cx + radius / dx)));
    const int top = std::max(0, static_cast<int>(std::ceil(cz - radius / dz)));
    const int bottom = std::min(height - 1, static_cast<int>(std::floor(cz + radius / dz)));
    float total = 0, moment = 0;
    for (int pass = 0; pass < 2; ++pass)
    {
        for (int z = top; z <= bottom; ++z)
            for (int x = left; x <= right; ++x)
            {
                const float u = (x - cx) * dx / radius;
                const float v = (z - cz) * dz / radius;
                const float r2 = u * u + v * v;
                if (r2 >= 1 || !wet(x, z))
                    continue;
                const float w = (1 - r2) * (1 - r2);
                if (pass == 0)
                {
                    total += w;
                    moment += w * r2;
                }
                else
                    stamp(z * width + x, depth * 4 * w * (r2 - moment / total));
            }
        if (total <= 0)
            return false;
    }
    return true;
}
} // namespace GameEngine::Ocean
