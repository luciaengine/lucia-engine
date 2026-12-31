#pragma once
// Adapted from RayEngine Elements.hlsl and RayDenoiserElements.h, Copyright 2026
// Tyler Ray and RayEngine contributors. Apache-2.0, see Licenses/RayEngine.
// Pure CPU classifier for runtime cooperative-matrix accumulator register layout probes.

#include "Types/StringUtils.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace GameEngine::Engine::Renderer
{

enum class RayDenoiserRegisterLayout : uint8_t
{
    Spill = 0,
    LaneColumnWave32 = 1,
    PairedQuadWave32 = 2,
    LaneColumnWave64 = 3,
};

inline constexpr uint32_t kRayDenoiserProbeThreads = 128u;
inline constexpr uint32_t kRayDenoiserProbeWordsPerThread = 10u;
inline constexpr uint32_t kRayDenoiserProbeSentinel = 0x52444E4Eu; // "RDNN"
inline constexpr size_t kRayDenoiserProbeWordCount =
    size_t(kRayDenoiserProbeThreads) * kRayDenoiserProbeWordsPerThread + 1u;
inline constexpr size_t kRayDenoiserProbeBytes = kRayDenoiserProbeWordCount * sizeof(uint32_t);

struct RayDenoiserLayout
{
    [[nodiscard]] static constexpr uint32_t ExpectedElementLaneColumnWave32(uint32_t thread, uint32_t k)
    {
        const uint32_t lane = thread % 32u;
        const uint32_t row = (lane / 16u) + 2u * k;
        const uint32_t col = lane % 16u;
        return row * 16u + col;
    }

    [[nodiscard]] static constexpr uint32_t ExpectedElementPairedQuadWave32(uint32_t thread, uint32_t k)
    {
        const uint32_t lane = thread % 32u;
        const uint32_t row = (lane / 4u) + 8u * (k / 4u);
        const uint32_t col = (lane % 4u) * 2u + (k & 1u) + ((k & 2u) != 0u ? 8u : 0u);
        return row * 16u + col;
    }

    [[nodiscard]] static constexpr uint32_t ExpectedElementLaneColumnWave64(uint32_t thread, uint32_t k)
    {
        const uint32_t lane = thread % 64u;
        const uint32_t row = (lane / 16u) + 4u * k;
        const uint32_t col = lane % 16u;
        return row * 16u + col;
    }

    [[nodiscard]] static RayDenoiserRegisterLayout ClassifyRegisterLayout(const uint32_t* words, size_t wordCount)
    {
        if (!words || wordCount < kRayDenoiserProbeWordCount)
            return RayDenoiserRegisterLayout::Spill;
        if (words[kRayDenoiserProbeWordCount - 1u] != kRayDenoiserProbeSentinel)
            return RayDenoiserRegisterLayout::Spill;

        const uint32_t firstSg = words[9] & 0xFFFFu;
        const uint32_t firstHeld = words[9] >> 16u;
        if (firstSg == 32u && firstHeld == 8u)
        {
            bool matchesLaneColumn = true;
            bool matchesPairedQuad = true;
            for (uint32_t thread = 0u; thread < kRayDenoiserProbeThreads; ++thread)
            {
                const uint32_t* a = words + size_t(thread) * kRayDenoiserProbeWordsPerThread;
                if ((a[9] & 0xFFFFu) != 32u || (a[9] >> 16u) != 8u || a[8] != (thread ^ 1u))
                    return RayDenoiserRegisterLayout::Spill;
                for (uint32_t k = 0u; k < 8u; ++k)
                {
                    if (a[k] != ExpectedElementLaneColumnWave32(thread, k))
                        matchesLaneColumn = false;
                    if (a[k] != ExpectedElementPairedQuadWave32(thread, k))
                        matchesPairedQuad = false;
                }
                if (!matchesLaneColumn && !matchesPairedQuad)
                    return RayDenoiserRegisterLayout::Spill;
            }
            if (matchesLaneColumn)
                return RayDenoiserRegisterLayout::LaneColumnWave32;
            if (matchesPairedQuad)
                return RayDenoiserRegisterLayout::PairedQuadWave32;
            return RayDenoiserRegisterLayout::Spill;
        }

        if (firstSg == 64u && firstHeld == 4u)
        {
            for (uint32_t thread = 0u; thread < kRayDenoiserProbeThreads; ++thread)
            {
                const uint32_t* a = words + size_t(thread) * kRayDenoiserProbeWordsPerThread;
                if ((a[9] & 0xFFFFu) != 64u || (a[9] >> 16u) != 4u || a[8] != (thread ^ 1u))
                    return RayDenoiserRegisterLayout::Spill;
                for (uint32_t k = 0u; k < 4u; ++k)
                {
                    if (a[k] != ExpectedElementLaneColumnWave64(thread, k))
                        return RayDenoiserRegisterLayout::Spill;
                }
                for (uint32_t k = 4u; k < 8u; ++k)
                {
                    if (a[k] != 0xFFFFFFFFu)
                        return RayDenoiserRegisterLayout::Spill;
                }
            }
            return RayDenoiserRegisterLayout::LaneColumnWave64;
        }

        return RayDenoiserRegisterLayout::Spill;
    }

    [[nodiscard]] static std::string DescribeProbeLane(const uint32_t* words, uint32_t lane)
    {
        if (!words || lane >= kRayDenoiserProbeThreads)
            return std::to_string(lane) + ": <out-of-range>";
        const uint32_t* a = words + size_t(lane) * kRayDenoiserProbeWordsPerThread;
        std::vector<std::string> parts;
        parts.reserve(8u);
        for (uint32_t k = 0u; k < 8u; ++k)
        {
            const uint32_t e = a[k];
            if (e < 256u)
                parts.push_back(std::to_string(e / 16u) + "." + std::to_string(e % 16u));
            else
                parts.emplace_back("-");
        }
        return std::to_string(lane) + ": " + Join(parts, " ") + " (" + std::to_string(a[8]) +
               ", sg=" + std::to_string(a[9] & 0xFFFFu) + ", held=" + std::to_string(a[9] >> 16u) + ")";
    }
};

} // namespace GameEngine::Engine::Renderer
