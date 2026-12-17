#pragma once

#include "Mathematics/Interpolation.h"
#include "Types/Fnv1a.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <glm/glm.hpp>

namespace GameEngine::Engine::Renderer
{
    // Persistent world-space radiance cache cell matching std430 layout in gi_hashgrid_common.glsl.
    // All members are 4-byte aligned scalars so C++ and GLSL layouts are identical (80 bytes).
    struct RadianceGridCellGPU
    {
        uint32_t KeyHashLo = 0;
        uint32_t KeyHashHi = 0;
        float RadianceR = 0.0f;
        float RadianceG = 0.0f;
        float RadianceB = 0.0f;
        uint32_t SampleCount = 0;
        uint32_t AccumR = 0;
        uint32_t AccumG = 0;
        uint32_t AccumB = 0;
        uint32_t AccumCount = 0;
        uint32_t LastUsedFrame = 0;
        float Confidence = 0.0f;
        float ShortMeanR = 0.0f;
        float ShortMeanG = 0.0f;
        float ShortMeanB = 0.0f;
        float Variance = 0.0f;
        float Inconsistency = 0.0f;
        float Vbbr = 0.0f;
        float Pad0 = 0.0f;
        float Pad1 = 0.0f;
    };
    static_assert(sizeof(RadianceGridCellGPU) == 80, "RadianceGridCellGPU must stay 80 bytes for GLSL std430 parity");

    // Per-tile screen-space probe storing representative surface geometry and L1 SH irradiance (80 bytes).
    struct ScreenProbeGPU
    {
        glm::vec4 PositionAndDepth{0.0f};   // xyz = world position, w = linear depth (> 0 valid)
        glm::vec4 NormalAndValidity{0.0f};  // xyz = world normal, w = valid flag (1.0 valid, 0.0 empty)
        glm::vec4 ShR{0.0f};                // L1 SH (c0, c1_y, c2_z, c3_x) for Red channel
        glm::vec4 ShG{0.0f};                // L1 SH (c0, c1_y, c2_z, c3_x) for Green channel
        glm::vec4 ShB{0.0f};                // L1 SH (c0, c1_y, c2_z, c3_x) for Blue channel
    };
    static_assert(sizeof(ScreenProbeGPU) == 80, "ScreenProbeGPU must stay 80 bytes for GLSL std430 parity");

    // Per-tile screen-space probe trace UBO matching std140 layout in gi_screen_probes_trace.comp (144 bytes).
    struct GiScreenProbeTraceParamsGPU
    {
        glm::mat4 ViewProj{1.0f};
        glm::vec4 CameraPosAndBaseCellSize{0.0f};
        glm::vec4 SkyRadianceAndMaxDist{0.0f};
        glm::vec4 ScreenTraceParams{0.0f};   // x=enable, y=maxDist, z=thickness, w=steps
        glm::uvec4 ScreenAndProbeGrid{0u};   // xy=screenSize, zw=probeGridSize
        glm::uvec4 Counts{0u};               // x=tileSize, y=maxHashCells, z=raysPerProbe, w=frameIndex
        glm::vec4 HzbParams{0.0f};           // x=hasHzb, y=maxMip, z=hzbWidth, w=hzbHeight
        glm::mat4 InvViewProj{1.0f};
        glm::vec4 DepthFlags{0.0f};          // x>0.5 => R32_FLOAT Depth unprojection
    };
    static_assert(sizeof(GiScreenProbeTraceParamsGPU) == 240,
                  "GiScreenProbeTraceParamsGPU must stay 240 bytes for GLSL std140 parity");

    struct WorldRadianceCacheSettings
    {
        bool Enabled = true;
        uint32_t MaxHashCells = 65536u;
        float BaseCellSize = 0.25f;       // World-space cell size (meters) at LOD 0
        float TemporalAlpha = 0.25f;      // EMA blend weight for new frame radiance
        uint32_t MaxAgeFrames = 240u;     // Stale cell eviction threshold
        uint32_t TileSize = 8u;           // Screen probe tile size in pixels
        uint32_t RaysPerProbe = 64u;      // Uniform hemisphere rays per probe
        float MaxTraceDistance = 8.0f;    // World hash-grid ray march distance (meters)
        glm::vec3 SkyRadiance{0.05f, 0.08f, 0.16f};
        glm::vec3 CameraPos{0.0f, 0.0f, 0.0f};
        glm::mat4 ViewProj{1.0f};
        glm::mat4 InvViewProj{1.0f};
        bool EnableScreenSpaceTrace = false;
        bool EnableHzbTrace = true;
        bool EnableRayQuery = false;
        float ScreenTraceMaxDistance = 2.5f;
        float ScreenTraceThickness = 0.25f;
        uint32_t ScreenTraceSteps = 16u;
        uint32_t FrameIndex = 0u;
        bool ResetCache = false;
    };

    struct RadianceCellKey
    {
        glm::ivec3 CellCoord{0};
        uint32_t NormalOctant = 0;
        uint32_t Lod = 0;
        uint32_t LoBits = 0;
        uint32_t HiBits = 0;
    };

    inline constexpr float kGiLodHysteresisBand = 0.15f;

    struct RadianceLodBand
    {
        uint32_t PrimaryLod = 0u;
        uint32_t SecondaryLod = 0u;
        float BlendToSecondary = 0.0f;
    };

    // Computes primary LOD and optional upper-cascade hysteresis overlap band (top 15% of each LOD ring).
    inline RadianceLodBand ComputeRadianceLodBand(
        const glm::vec3& worldPos,
        const glm::vec3& cameraPos,
        float baseCellSize)
    {
        const float safeBase = std::max(baseCellSize, 1e-4f);
        const glm::vec3 delta = worldPos - cameraPos;
        const float dist = std::sqrt(glm::dot(delta, delta));
        const float ratio = std::max(dist / (safeBase * 32.0f), 1.0f);
        const float fLod = std::clamp(std::log2(ratio), 0.0f, 7.0f);
        const uint32_t primary = static_cast<uint32_t>(std::floor(fLod));
        const float frac = fLod - static_cast<float>(primary);

        RadianceLodBand band{};
        band.PrimaryLod = primary;
        if (primary < 7u && frac > (1.0f - kGiLodHysteresisBand))
        {
            band.SecondaryLod = primary + 1u;
            band.BlendToSecondary = Math::Clamp01((frac - (1.0f - kGiLodHysteresisBand)) / kGiLodHysteresisBand);
        }
        else
        {
            band.SecondaryLod = primary;
            band.BlendToSecondary = 0.0f;
        }
        return band;
    }

    // Quantizes world position and normal into a distance-adaptive world radiance cell key.
    inline RadianceCellKey ComputeRadianceCellKey(
        const glm::vec3& worldPos,
        const glm::vec3& worldNormal,
        const glm::vec3& cameraPos,
        float baseCellSize)
    {
        const float safeBase = std::max(baseCellSize, 1e-4f);
        const glm::vec3 delta = worldPos - cameraPos;
        const float dist = std::sqrt(glm::dot(delta, delta));
        const float ratio = std::max(dist / (safeBase * 32.0f), 1.0f);
        const int rawLod = static_cast<int>(std::floor(std::log2(ratio)));
        const uint32_t lod = static_cast<uint32_t>(std::clamp(rawLod, 0, 7));

        const float cellSize = safeBase * static_cast<float>(1u << lod);
        const float nLenSq = glm::dot(worldNormal, worldNormal);
        const glm::vec3 biasNormal = (nLenSq > 1e-6f) ? (worldNormal / std::sqrt(nLenSq)) : glm::vec3(0.0f);
        const glm::vec3 biasedPos = worldPos + biasNormal * (0.05f * cellSize);
        const glm::ivec3 cellCoord(
            static_cast<int32_t>(std::floor(biasedPos.x / cellSize)),
            static_cast<int32_t>(std::floor(biasedPos.y / cellSize)),
            static_cast<int32_t>(std::floor(biasedPos.z / cellSize)));

        const float ax = std::abs(worldNormal.x);
        const float ay = std::abs(worldNormal.y);
        const float az = std::abs(worldNormal.z);
        uint32_t normalOctant = 0u;
        if (ax >= ay && ax >= az)
        {
            normalOctant = (worldNormal.x >= 0.0f) ? 0u : 1u;
        }
        else if (ay >= ax && ay >= az)
        {
            normalOctant = (worldNormal.y >= 0.0f) ? 2u : 3u;
        }
        else
        {
            normalOctant = (worldNormal.z >= 0.0f) ? 4u : 5u;
        }

        const uint32_t meta = (lod << 4u) | normalOctant;
        uint64_t digest = Hashing::Fnv1a64Value(Hashing::kFnv1a64OffsetBasis, cellCoord.x);
        digest = Hashing::Fnv1a64Value(digest, cellCoord.y);
        digest = Hashing::Fnv1a64Value(digest, cellCoord.z);
        digest = Hashing::Fnv1a64Value(digest, meta);
        digest = Hashing::SplitMix64(digest);

        RadianceCellKey key;
        key.CellCoord = cellCoord;
        key.NormalOctant = normalOctant;
        key.Lod = lod;
        key.LoBits = static_cast<uint32_t>(digest & 0xFFFFFFFFu) | 1u;
        key.HiBits = static_cast<uint32_t>(digest >> 32u);
        return key;
    }
} // namespace GameEngine::Engine::Renderer
