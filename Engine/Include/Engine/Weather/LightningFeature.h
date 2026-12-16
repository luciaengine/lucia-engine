#pragma once

// Adapted from SamG-Coder/solstice (MIT License, Copyright (c) 2026 SamG-Coder).
// Per-world runtime registry driving LightningSystem state from WeatherSystem and exposing
// active flash/bolt/exposure-hold/thunder data to RenderGraph nodes and audio sinks.

#include "Engine/Weather/LightningSystem.h"
#include "Mathematics/Vector3.h"
#include "Types/FlatMap.h"
#include "Types/Types.h"

#include <cstdint>
#include <functional>
#include <mutex>
#include <vector>

namespace GameEngine::Engine
{

struct ActiveWorldLightning
{
    LightningFlashState Flash{};
    std::vector<LightningSegment> Segments;
};

struct ActiveWorldLightningGpu
{
    LightningFlashState Flash{};
    std::vector<LightningSegmentGPU> Segments;
};

using ThunderCueSink = std::function<void(uint64 worldId, const ThunderCue& cue)>;

class LightningFeature
{
  public:
    static LightningFeature& Get();

    void UpdateWorld(uint64 worldId, float dtSeconds, float stormIntensity01,
                     const Mathematics::Vector3& cameraPosWS, float cloudBaseAltitudeY,
                     float groundAltitudeY);

    void TriggerStrike(uint64 worldId, LightningKind kind,
                       const Mathematics::Vector3& cameraPosWS, float cloudBaseAltitudeY,
                       float groundAltitudeY);

    ActiveWorldLightning GetActiveState(uint64 worldId) const;
    ActiveWorldLightningGpu PackActiveSegmentsForGpu(uint64 worldId,
                                                     const Mathematics::Vector3& renderOriginOffsetWS) const;
    bool IsExposureHoldActive(uint64 worldId) const;
    std::vector<ThunderCue> ConsumeReadyThunderCues(uint64 worldId);
    void SetThunderCueSink(ThunderCueSink sink);
    void ClearWorld(uint64 worldId);
    void ClearAll();

  private:
    LightningFeature() = default;
    LightningSystem& EnsureWorldLocked(uint64 worldId);

    mutable std::mutex m_Mutex;
    FlatMap<uint64, LightningSystem> m_Worlds;
    ThunderCueSink m_ThunderSink;
};

} // namespace GameEngine::Engine
