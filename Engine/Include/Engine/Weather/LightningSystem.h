#pragma once

// Adapted from SamG-Coder/solstice (MIT License, Copyright (c) 2026 SamG-Coder).
// Poisson thunderstorm strike scheduler, multi-stroke return waveform, fractal branching
// bolt geometry (<= 384 segments), exposure-hold flash state, and speed-of-sound (343 m/s)
// distance-attenuated thunder cues.

#include "Mathematics/Vector3.h"
#include "Types/Fnv1a.h"
#include "Types/Types.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace GameEngine::Engine
{

inline constexpr float kSpeedOfSoundMps = 343.0f;
inline constexpr float kNearestStrikeMeters = 600.0f;
inline constexpr float kFarthestStrikeMeters = 9000.0f;
inline constexpr uint32 kMaxLightningSegments = 384u;

enum class LightningKind : uint8
{
    InCloud = 0,
    ToGround = 1,
};

struct LightningSegment
{
    Mathematics::Vector3 A{};
    Mathematics::Vector3 B{};
    float Width = 0.0f;
    float Brightness = 0.0f;
};

struct alignas(16) LightningSegmentGPU
{
    float ax = 0.0f;
    float ay = 0.0f;
    float az = 0.0f;
    float width = 0.0f;
    float bx = 0.0f;
    float by = 0.0f;
    float bz = 0.0f;
    float brightness = 0.0f;
};
static_assert(sizeof(LightningSegmentGPU) == 32, "LightningSegmentGPU must match std430 layout");

struct LightningFlashState
{
    bool Active = false;
    bool HoldExposure = false;
    LightningKind Kind = LightningKind::InCloud;
    Mathematics::Vector3 CloudOriginWS{};
    Mathematics::Vector3 GroundTargetWS{};
    float IlluminanceLux = 0.0f;
    float DistanceMeters = 0.0f;
};

struct ThunderCue
{
    float DelayRemainingSeconds = 0.0f;
    float DistanceMeters = 0.0f;
    float PeakAmplitude = 0.0f;
    float LowpassCutoffHz = 1200.0f;
};

class LightningSystem
{
  public:
    void Seed(uint64 seed);

    void Update(float dtSeconds, float stormIntensity01, const Mathematics::Vector3& cameraPosWS,
                float cloudBaseAltitudeY, float groundAltitudeY);

    void TriggerStrike(LightningKind kind, const Mathematics::Vector3& cameraPosWS,
                       float cloudBaseAltitudeY, float groundAltitudeY);

    const LightningFlashState& GetFlashState() const { return m_FlashState; }
    const std::vector<LightningSegment>& GetActiveBoltSegments() const { return m_ActiveSegments; }
    std::vector<ThunderCue> ConsumeReadyThunderCues();

    static size_t PackSegmentsForGpu(const std::vector<LightningSegment>& segments,
                                     LightningSegmentGPU* outGpu, size_t maxCount);

  private:
    struct Stroke
    {
        float StartSeconds = 0.0f;
        float PeakAmplitude = 1.0f;
    };

    struct ActiveStrike
    {
        LightningKind Kind = LightningKind::InCloud;
        Mathematics::Vector3 CloudOriginWS{};
        Mathematics::Vector3 GroundTargetWS{};
        float DistanceMeters = 0.0f;
        float AgeSeconds = 0.0f;
        float BaseIlluminanceLux = 0.0f;
        bool HasContinuingCurrent = false;
        std::vector<Stroke> Strokes;
        std::vector<LightningSegment> Bolt;
    };

    struct PendingThunder
    {
        float DelayRemainingSeconds = 0.0f;
        float DistanceMeters = 0.0f;
        float PeakAmplitude = 0.0f;
        float LowpassCutoffHz = 1200.0f;
    };

    float NextRandom01();
    float EvaluateStrikeEnvelope(const ActiveStrike& strike) const;
    void BuildBoltSegments(const Mathematics::Vector3& top, const Mathematics::Vector3& ground,
                           std::vector<LightningSegment>& outSegments);
    void EmitBoltChannel(const Mathematics::Vector3& start, const Mathematics::Vector3& end,
                         float width, float brightness, int subdivisions, int branchDepth,
                         std::vector<LightningSegment>& outSegments);

    uint64 m_RngState = Hashing::kGoldenRatio64;
    std::vector<ActiveStrike> m_Strikes;
    std::vector<PendingThunder> m_PendingThunder;
    LightningFlashState m_FlashState{};
    std::vector<LightningSegment> m_ActiveSegments;
};

} // namespace GameEngine::Engine
