#pragma once

#include "Mathematics/Vector3.h"
#include "Types/Types.h"

#include <string>
#include <vector>

namespace GameEngine::Audio
{

struct SoundVariation
{
    std::string ClipId;
    float32 Weight = 1.0f;
    float32 GainDb = 0.0f;
};

struct SoundScatterConfig
{
    bool Enabled = false;
    float32 MinIntervalSeconds = 2.0f;
    float32 MaxIntervalSeconds = 8.0f;
    float32 MinRadius = 4.0f;
    float32 MaxRadius = 20.0f;
    bool Planar2D = false; // XY plane when true
};

struct SoundEventDef
{
    std::string Name;
    std::vector<SoundVariation> Variations;
    bool AvoidImmediateRepeat = true;
    float32 PitchMin = 0.95f;
    float32 PitchMax = 1.05f;
    float32 GainJitterDb = 1.5f;
    SoundScatterConfig Scatter{};
};

struct SoundEventTrigger
{
    std::string ClipId;
    float32 LinearGain = 1.0f;
    float32 Pitch = 1.0f;
    Mathematics::Vector3 PositionOffset{};
};

/// Deterministic weighted variation picker and ambient scatter scheduler for SoundEventDef assets.
class SoundEventPlayer
{
  public:
    explicit SoundEventPlayer(uint64 seed = 0x517CC1B727220A95ULL);

    void SetSeed(uint64 seed);
    SoundEventTrigger Pick(const SoundEventDef& def);

    /// Advances scatter timer; returns true and populates `outTrigger` when a scattered one-shot fires.
    bool UpdateScatter(const SoundEventDef& def, float32 deltaSeconds, SoundEventTrigger& outTrigger);

  private:
    uint64 NextRand();
    float32 NextFloat01();

    uint64 m_State = 0;
    int32 m_LastVariationIndex = -1;
    float32 m_ScatterTimer = 0.0f;
    bool m_ScatterArmed = false;
};

} // namespace GameEngine::Audio
