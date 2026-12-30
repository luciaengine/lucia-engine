#include "Rendering/PostProcess/CortaoConfig.h"
#include "Rendering/PostProcess/CortaoLut.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Rendering::Cortao
{

std::vector<uint8> BuildPackedOccluderLutRg8()
{
    std::vector<uint8> bytes(kLutTotalEntries * 2u, 0u);
    for (size_t i = 0; i < kLutTotalEntries; ++i)
    {
        const uint16 mask = OCCLUDER_MASKS[i];
        bytes[i * 2u + 0u] = static_cast<uint8>(mask & 0xFFu);
        bytes[i * 2u + 1u] = static_cast<uint8>((mask >> 8u) & 0xFFu);
    }
    return bytes;
}

uint16 SampleOccluderBitmask(float32 sphereU, float32 sphereV, float32 normRadius)
{
    const uint32 ix = std::min(kLutSphereDim - 1u,
                               static_cast<uint32>(std::clamp(sphereU, 0.0f, 1.0f) * (kLutSphereDim - 1u) + 0.5f));
    const uint32 iy = std::min(kLutSphereDim - 1u,
                               static_cast<uint32>(std::clamp(sphereV, 0.0f, 1.0f) * (kLutSphereDim - 1u) + 0.5f));
    const uint32 ir = std::min(kLutRadiusDim - 1u,
                               static_cast<uint32>(std::clamp(normRadius, 0.0f, 1.0f) * (kLutRadiusDim - 1u) + 0.5f));
    const size_t idx = (static_cast<size_t>(ir) * kLutSphereDim + iy) * kLutSphereDim + ix;
    return OCCLUDER_MASKS[idx];
}

float32 ComposeVisibility(float32 screenAo, float32 materialAo, AoComposeMode mode)
{
    const float32 s = std::clamp(screenAo, 0.0f, 1.0f);
    const float32 m = std::clamp(materialAo, 0.0f, 1.0f);
    return (mode == AoComposeMode::Minimum) ? std::min(s, m) : (s * m);
}

CortaoUniformBlock PackUniforms(const CortaoSettings& settings, uint8 deviceTierIndex)
{
    CortaoSettings eff = settings;
    eff.Quality = settings.EffectiveQualityForTier(deviceTierIndex);
    CortaoUniformBlock u{};
    u.Radius = std::max(0.01f, eff.Radius);
    u.Intensity = std::clamp(eff.Intensity, 0.0f, 4.0f);
    u.Bias = std::clamp(eff.Bias, 0.0f, 0.5f);
    u.DiskCount = eff.SampleDiskCount();
    u.BentNormals = eff.BentNormals ? 1u : 0u;
    u.ComposeMode = static_cast<uint32>(eff.ComposeMode);
    u.ClearFar = ReverseZ::kClearFar;
    return u;
}

} // namespace GameEngine::Rendering::Cortao
