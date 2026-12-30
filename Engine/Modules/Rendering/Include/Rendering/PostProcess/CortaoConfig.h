// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT
// CORTAO circular occluder ray-traced AO adapted for reverse-Z left-handed coordinates
// from Daniel Isheden's CORTAO (MIT) and Arakuma-Studio/JasperEngine.

#pragma once

#include "Rendering/Core/ReverseZ.h"
#include "Types/Types.h"

#include <cstdint>
#include <vector>

namespace GameEngine::Rendering::Cortao
{

inline constexpr uint32 kLutSphereDim = 24u;
inline constexpr uint32 kLutRadiusDim = 16u;
inline constexpr uint32 kLutTotalEntries = kLutSphereDim * kLutSphereDim * kLutRadiusDim;

enum class CortaoQuality : uint8
{
    Low = 0,    // 8 disks
    Medium = 1, // 12 disks
    High = 2,   // 16 disks
};

enum class AoComposeMode : uint8
{
    Multiply = 0,
    Minimum = 1,
};

struct CortaoSettings
{
    bool Enabled = false;
    CortaoQuality Quality = CortaoQuality::Medium;
    float32 Radius = 0.5f;
    float32 Intensity = 1.0f;
    float32 Bias = 0.025f;
    bool BentNormals = false;
    bool HalfResolution = false;
    AoComposeMode ComposeMode = AoComposeMode::Multiply;

    uint32 SampleDiskCount() const
    {
        switch (Quality)
        {
            case CortaoQuality::Low: return 8u;
            case CortaoQuality::Medium: return 12u;
            case CortaoQuality::High: return 16u;
        }
        return 12u;
    }

    /// Clamps quality downward for a device tier (0=Low, 1=Medium, 2+=High). Never raises authored quality.
    CortaoQuality EffectiveQualityForTier(uint8 tierIndex) const
    {
        if (tierIndex == 0)
            return CortaoQuality::Low;
        if (tierIndex == 1 && Quality == CortaoQuality::High)
            return CortaoQuality::Medium;
        return Quality;
    }
};

struct CortaoUniformBlock
{
    float32 Radius = 0.5f;
    float32 Intensity = 1.0f;
    float32 Bias = 0.025f;
    uint32 DiskCount = 12u;
    uint32 BentNormals = 0u;
    uint32 ComposeMode = 0u;
    float32 ClearFar = ReverseZ::kClearFar;
    float32 Padding = 0.0f;
};

/// Returns the precomputed R16_UINT occluder bitmask table packed as low/high bytes in RG8 for upload.
std::vector<uint8> BuildPackedOccluderLutRg8();

/// Looks up the 16-ray occlusion bitmask from sphere-map coordinates in [0, 1]^2 and normalized disk radius.
uint16 SampleOccluderBitmask(float32 sphereU, float32 sphereV, float32 normRadius);

/// Computes combined visibility from screen-space AO and baked/material AO.
float32 ComposeVisibility(float32 screenAo, float32 materialAo, AoComposeMode mode);

/// Builds the GPU uniform block matching `Shaders/AmbientOcclusion/cortao.comp`.
CortaoUniformBlock PackUniforms(const CortaoSettings& settings, uint8 deviceTierIndex = 2);

} // namespace GameEngine::Rendering::Cortao
