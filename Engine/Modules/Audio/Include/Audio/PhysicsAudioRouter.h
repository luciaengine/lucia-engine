// Physics contact audio router adapted from Falcon (MIT, Copyright (c) 2026 Tebarem,
// https://github.com/Tebarem/falcon).

#pragma once

#include "Audio/SurfaceAudioProfile.h"
#include "Mathematics/Vector3.h"
#include "Types/FlatMap.h"
#include "Types/Types.h"

#include <span>
#include <vector>

namespace GameEngine::Audio
{

struct PhysicsImpactEvent
{
    uint64 ContactPairId = 0;
    Mathematics::Vector3 Position{};
    float32 RelativeSpeed = 0.0f;
    float32 MassA = 1.0f;
    float32 MassB = 1.0f;
    SurfaceAudioProfile SurfaceA{};
    SurfaceAudioProfile SurfaceB{};
};

struct PhysicsContactMotionEvent
{
    uint64 ContactId = 0;
    Mathematics::Vector3 Position{};
    float32 SlipSpeed = 0.0f;
    float32 RollSpeed = 0.0f;
    float32 NormalForce = 0.0f;
    float32 Mass = 1.0f;
    SurfaceAudioProfile SurfaceA{};
    SurfaceAudioProfile SurfaceB{};
};

enum class PhysicsAudioKind : uint8
{
    Impact,
    Scrape,
    Roll,
};

struct PhysicsAudioCommand
{
    PhysicsAudioKind Kind = PhysicsAudioKind::Impact;
    uint64 LoopKey = 0;
    Mathematics::Vector3 Position{};
    float32 Gain = 0.0f;
    float32 Pitch = 1.0f;
    SurfaceAudioProfile Surface{};
    bool StopLoop = false;
};

struct PhysicsAudioConfig
{
    float32 MinImpactSpeed = 0.3f;
    float32 MaxDistance = 60.0f;
    float32 PairCooldownSeconds = 0.06f;
    uint32 MaxImpactsPerFrame = 8u;
    uint32 MaxActiveLoops = 16u;
    float32 MinMotionSpeed = 0.15f;
    float32 MinScrapeNormalForce = 1.0f;
    float32 ModeCrossfadeSeconds = 0.08f;
    float32 ReleaseFadeSeconds = 0.12f;
};

// Maps physics impacts and sliding/rolling contacts onto spatialized one-shot
// and continuous-loop audio commands with cooldowns, distance culling, and budgets.
class PhysicsAudioRouter
{
  public:
    explicit PhysicsAudioRouter(const PhysicsAudioConfig& config = {});

    std::vector<PhysicsAudioCommand> Step(float32 dtSeconds,
                                          const Mathematics::Vector3& listenerPosition,
                                          std::span<const PhysicsImpactEvent> impacts,
                                          std::span<const PhysicsContactMotionEvent> motions);

    size_t ActiveLoopCount() const { return m_Loops.Size(); }
    void Reset();

  private:
    struct ActiveLoopState
    {
        PhysicsAudioKind Kind = PhysicsAudioKind::Scrape;
        float32 CurrentGain = 0.0f;
        float32 CrossfadeRemaining = 0.0f;
        float32 ReleaseRemaining = 0.0f;
        bool ActiveThisFrame = false;
        SurfaceAudioProfile Surface{};
        Mathematics::Vector3 Position{};
        float32 Pitch = 1.0f;
    };

    PhysicsAudioConfig m_Config{};
    float64 m_TimeSeconds = 0.0;
    FlatMap<uint64, float64> m_LastImpactByPair;
    FlatMap<uint64, ActiveLoopState> m_Loops;
};

} // namespace GameEngine::Audio
