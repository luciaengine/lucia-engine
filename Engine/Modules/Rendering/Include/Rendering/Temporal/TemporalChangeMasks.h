// SPDX-License-Identifier: MIT
// Clean-room C++20 reference implementations of:
//   1. Half-res 4x4/8x8 shading change detection with flicker history discounting
//      (design reference: /shading-change-detection).
//   2. Two-pass depth/motion dilation, minimum-depth atomic backward scatter, and
//      gather-based temporal disocclusion detection
//      (design reference: /temporal-disocclusion-detection).
// No external code, shaders, or assets were copied.

#pragma once

#include "Mathematics/Vector2.h"
#include "Types/Color.h"
#include "Types/Types.h"

#include <cstdint>
#include <span>
#include <vector>

namespace GameEngine::Rendering
{

// Converts a linear RGB color to sanitized non-negative Rec.709 luminance.
float32 ComputeRec709Luminance(const ColorLinear& color);

// Encodes a positive linear depth value into an order-preserving IEEE-754 uint32 bit key
// suitable for GPU/CPU minimum-depth atomic scatter. Non-positive or NaN values map to +infinity.
uint32 EncodeOrderedPositiveDepth(float32 linearDepth);

// Decodes an order-preserving uint32 depth key back into a linear float depth.
float32 DecodeOrderedPositiveDepth(uint32 orderedKey);

// ---------------------------------------------------------------------------
// 1. Shading Change Detection (half-res 4x4 + 8x8 blocks with flicker history)
// ---------------------------------------------------------------------------

struct ShadingChangeConfig
{
    // Minimum denominator floor used in relative block mean luminance comparison.
    float32 LuminanceFloor = 0.02f;
    // Relative block luminance difference where raw change ramps from 0.
    float32 ChangeThresholdLow = 0.05f;
    // Relative block luminance difference where raw change saturates at 1.
    float32 ChangeThresholdHigh = 0.25f;
    // Weight applied to the coarser 8x8 block change mask when combined with 4x4 blocks.
    float32 CoarseBlockWeight = 0.85f;
    // Number of recent frames retained in per-block flicker history [1, 16].
    uint32 FlickerHistoryLength = 6u;
    // Raw change score threshold that marks a block as triggered in flicker history.
    float32 FlickerTriggerThreshold = 0.25f;
    // Maximum discount fraction [0, 1] applied to recurring alternating alias flicker.
    float32 MaxFlickerDiscount = 0.85f;
    // Minimum number of recent sign reversals before full alternating flicker discounting ramps in.
    uint32 FlickerFlipThreshold = 2u;
};

struct ShadingChangeResult
{
    uint32 HalfWidth = 0u;
    uint32 HalfHeight = 0u;
    uint32 Blocks4x4X = 0u;
    uint32 Blocks4x4Y = 0u;
    uint32 Blocks8x8X = 0u;
    uint32 Blocks8x8Y = 0u;
    // Combined half-resolution [0, 1] shading change mask (size = HalfWidth * HalfHeight).
    std::vector<float32> Mask;
    // Per-block effective change scores after flicker discounting (optional diagnostics).
    std::vector<float32> Block4x4Scores;
    std::vector<float32> Block8x8Scores;
    // Fraction of half-resolution pixels exceeding 0.5 change mask.
    float32 ChangedPixelRatio = 0.0f;
};

// Detects meaningful shading/lighting changes between frames at half resolution using
// 4x4 and 8x8 block mean luminance comparisons, discounted by short per-block flicker
// history so recurring sub-pixel alias flicker is suppressed while real changes pass through.
class ShadingChangeDetector
{
public:
    explicit ShadingChangeDetector(const ShadingChangeConfig& config = {});

    void SetConfig(const ShadingChangeConfig& config);
    const ShadingChangeConfig& GetConfig() const { return m_Config; }

    // Clears per-block flicker history (e.g., on camera cut or scene reset).
    void ResetHistory();

    // Evaluates the shading change mask from full-resolution linear luminance buffers.
    // Optional motionVectors are pixel-space offsets such that prevPixel = currPixel + motion.
    ShadingChangeResult Evaluate(uint32 fullWidth,
                                 uint32 fullHeight,
                                 std::span<const float32> currentLuminance,
                                 std::span<const float32> previousLuminance,
                                 std::span<const Mathematics::Vector2> motionVectors = {});

    // Evaluates the shading change mask directly from half-resolution luminance buffers.
    // Optional halfResMotionVectors are in half-resolution pixel units (prev = curr + motion).
    ShadingChangeResult EvaluateHalfRes(uint32 halfWidth,
                                        uint32 halfHeight,
                                        std::span<const float32> currentHalfLuminance,
                                        std::span<const float32> previousHalfLuminance,
                                        std::span<const Mathematics::Vector2> halfResMotionVectors = {});

    // Bilinearly samples a half-res change mask at a full-resolution pixel coordinate.
    static float32 SampleMaskForFullResPixel(const ShadingChangeResult& result,
                                             uint32 fullX,
                                             uint32 fullY,
                                             uint32 fullWidth,
                                             uint32 fullHeight);

private:
    struct BlockHistory
    {
        uint16 TriggerBits = 0u;
        uint16 SignFlipBits = 0u;
        int8 LastSign = 0;
    };

    void EnsureHistoryBuffers(uint32 blocks4X, uint32 blocks4Y, uint32 blocks8X, uint32 blocks8Y);
    float32 EvaluateAndUpdateBlock(BlockHistory& history, float32 meanCurr, float32 meanPrev) const;

    ShadingChangeConfig m_Config{};
    uint32 m_LastHalfWidth = 0u;
    uint32 m_LastHalfHeight = 0u;
    uint32 m_Blocks4X = 0u;
    uint32 m_Blocks4Y = 0u;
    uint32 m_Blocks8X = 0u;
    uint32 m_Blocks8Y = 0u;
    std::vector<BlockHistory> m_History4x4;
    std::vector<BlockHistory> m_History8x8;
};

// ---------------------------------------------------------------------------
// 2. Temporal Disocclusion Detection (2-pass dilation + backward min-depth scatter + gather)
// ---------------------------------------------------------------------------

struct TemporalDisocclusionConfig
{
    // Neighborhood radius in pixels for dilation pass 1 (default 1 => 3x3).
    uint32 DilationRadiusPass1 = 1u;
    // Neighborhood radius in pixels for dilation pass 2 (default 1 => 3x3).
    uint32 DilationRadiusPass2 = 1u;
    // Absolute positive linear depth difference tolerance.
    float32 AbsoluteDepthThreshold = 0.05f;
    // Relative depth difference tolerance scaled by min(currDepth, refDepth).
    float32 RelativeDepthThreshold = 0.05f;
    // Optional soft ramp width expressed as a multiplier over the tolerance (>= 0).
    // 0 produces a hard binary [0, 1] mask; > 0 smoothly ramps across [tol, tol * (1 + band)].
    float32 SoftTransitionBand = 0.0f;
    // Enables the backward-scatter minimum-depth visibility conflict test.
    bool EnableScatterCheck = true;
    // Populates intermediate dilated depth/motion and scattered min-depth buffers when true.
    bool CaptureIntermediateBuffers = false;
};

struct TemporalDisocclusionResult
{
    uint32 Width = 0u;
    uint32 Height = 0u;
    // Per-pixel disocclusion confidence in [0, 1] (0 = valid history, 1 = disoccluded).
    std::vector<float32> Mask;
    uint64 DisoccludedPixelCount = 0u;
    // Optional intermediate buffers populated when CaptureIntermediateBuffers == true.
    std::vector<float32> DilatedDepth;
    std::vector<Mathematics::Vector2> DilatedMotion;
    std::vector<float32> ScatteredMinDepth;
};

// CPU reference implementation of 2-pass min-depth/motion dilation, backward scatter with
// minimum-depth atomic ordering semantics, and gather comparison producing a disocclusion mask.
class TemporalDisocclusionDetector
{
public:
    explicit TemporalDisocclusionDetector(const TemporalDisocclusionConfig& config = {});

    void SetConfig(const TemporalDisocclusionConfig& config);
    const TemporalDisocclusionConfig& GetConfig() const { return m_Config; }

    // Evaluates the per-pixel disocclusion mask from linear positive depths (smaller = closer)
    // and pixel-space motion vectors where prevPixel = currPixel + motion.
    TemporalDisocclusionResult Evaluate(uint32 width,
                                        uint32 height,
                                        std::span<const float32> currentDepth,
                                        std::span<const float32> previousDepth,
                                        std::span<const Mathematics::Vector2> motionVectors) const;

private:
    TemporalDisocclusionConfig m_Config{};
};

} // namespace GameEngine::Rendering
