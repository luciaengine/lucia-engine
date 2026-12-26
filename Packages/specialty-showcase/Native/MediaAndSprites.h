#pragma once

#include "Types/Color.h"
#include "Types/FlatMap.h"

#include <cstdint>
#include <vector>

namespace GameEngine::SpecialtyShowcase
{

struct SimpleImage
{
    int Width = 0;
    int Height = 0;
    std::vector<ColorLinear> Pixels;

    SimpleImage() = default;
    SimpleImage(int width, int height, const ColorLinear& fill = ColorLinear(0.0f, 0.0f, 0.0f, 0.0f));

    bool IsValid() const;
    ColorLinear& At(int x, int y);
    const ColorLinear& At(int x, int y) const;
    ColorLinear SampleClamped(int x, int y) const;
};

// 11. /analog-tape-dub-emulation: Wow/flutter pitch wobble, soft tape saturation, bandwidth smear, hiss.
struct TapeDubParams
{
    float SampleRateHz = 48000.0f;
    float WowRateHz = 0.65f;
    float WowDepthMs = 1.8f;
    float FlutterRateHz = 6.2f;
    float FlutterDepthMs = 0.35f;
    float SaturationDrive = 2.2f;
    float CutoffHz = 4200.0f;
    float HissLevel = 0.004f;
    std::uint32_t Seed = 42u;
};

struct TapeDubResult
{
    std::vector<float> Samples;
    float InputRms = 0.0f;
    float OutputRms = 0.0f;
    float PeakMagnitude = 0.0f;
    float MaxDelaySamples = 0.0f;
};

TapeDubResult ProcessAnalogTapeDub(const std::vector<float>& inputSamples, const TapeDubParams& params);

// 12. /video-scan-processor: CRT scanline mask, phosphor persistence decay, horizontal jitter pass.
struct VideoScanParams
{
    float ScanlineDepth = 0.35f;
    float PhosphorPersistence = 0.45f;
    float JitterPixels = 1.25f;
    float GrilleStrength = 0.15f;
    std::uint32_t FrameIndex = 1u;
};

struct VideoScanResult
{
    SimpleImage Output;
    float MeanLuminance = 0.0f;
    float MaxChannel = 0.0f;
    float MeanPersistenceContribution = 0.0f;
};

VideoScanResult ProcessVideoScanlinePass(const SimpleImage& currentFrame,
                                         const SimpleImage& previousFrame,
                                         const VideoScanParams& params);

// 13. /sprite-stacking-renderer: Rotated slice-layer offset projection & depth-sorted compositing.
struct SpriteStackParams
{
    int OutputWidth = 32;
    int OutputHeight = 32;
    float YawRadians = 0.65f;
    float LayerStepPixels = 1.0f;
    float LayerShadeFloor = 0.55f;
};

struct SpriteStackResult
{
    SimpleImage Output;
    int RenderedSlices = 0;
    int OpaquePixels = 0;
    float MeanHeightShade = 0.0f;
};

SpriteStackResult RenderSpriteStack(const std::vector<SimpleImage>& slices, const SpriteStackParams& params);

// 14. /sprite-geometry-reconstruction: Alpha contour tracing + RDP simplify + ear-clipped hull mesh.
struct Point2D
{
    float X = 0.0f;
    float Y = 0.0f;
};

struct SpriteHullMesh
{
    std::vector<Point2D> Contour;
    std::vector<std::uint32_t> Indices; // triangle list (multiple of 3)
    float SignedArea = 0.0f;
    int TriangleCount = 0;
};

SpriteHullMesh ReconstructSpriteHull(const SimpleImage& sprite,
                                     float alphaThreshold = 0.5f,
                                     float simplifyEpsilon = 0.5f);

// 15. /turntable-sprite-caching: LRU quantized yaw-angle sprite cache with hit/miss telemetry.
struct TurntableCacheEntry
{
    int BucketIndex = 0;
    std::uint64_t LastUseStamp = 0;
    std::uint64_t SpriteHash = 0;
};

class TurntableSpriteCache
{
public:
    TurntableSpriteCache(int capacity, int angleBuckets);

    int QuantizeYaw(float yawRadians) const;
    bool FetchOrInsert(float yawRadians, std::uint64_t renderedHash, std::uint64_t& outHash);

    int GetCapacity() const { return m_Capacity; }
    int GetBucketCount() const { return m_BucketCount; }
    int GetEntryCount() const { return static_cast<int>(m_Entries.Size()); }
    std::uint64_t GetHits() const { return m_Hits; }
    std::uint64_t GetMisses() const { return m_Misses; }
    std::uint64_t GetEvictions() const { return m_Evictions; }
    float GetHitRate() const;

private:
    int m_Capacity = 16;
    int m_BucketCount = 16;
    std::uint64_t m_Stamp = 0;
    std::uint64_t m_Hits = 0;
    std::uint64_t m_Misses = 0;
    std::uint64_t m_Evictions = 0;
    FlatMap<int, TurntableCacheEntry> m_Entries;
};

// 16. /duplicate-frame-suppression: Perceptual difference hash (dHash) & SAD delta frame skipping.
struct DuplicateFrameParams
{
    float SadThreshold = 0.008f;
    int MaxHashHammingDistance = 2;
};

struct DuplicateFrameResult
{
    bool Suppressed = false;
    std::uint64_t CurrentHash = 0;
    std::uint64_t PreviousHash = 0;
    int HammingDistance = 64;
    float NormalizedSad = 0.0f;
};

std::uint64_t ComputePerceptualDHash(const SimpleImage& frame);
DuplicateFrameResult EvaluateDuplicateFrame(const SimpleImage& previousFrame,
                                            const SimpleImage& currentFrame,
                                            const DuplicateFrameParams& params);

} // namespace GameEngine::SpecialtyShowcase
