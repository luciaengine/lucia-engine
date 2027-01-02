#pragma once

#include "GlowingPlanktonComponent.h"

#include <array>
#include <cstdint>
#include <functional>
#include <unordered_map>
#include <vector>

namespace GameEngine::GlowingPlankton
{

inline constexpr std::uint32_t kSpectrumSize = 256u;
inline constexpr float kSpectrumLength = 4.6f;
inline constexpr std::size_t kMaxSegs = 10u;
inline constexpr std::size_t kMaxFingers = 4u;
inline constexpr std::size_t kMaxImpacts = 8u;
inline constexpr std::size_t kMaxRings = 4u;
inline constexpr std::size_t kMaxDrops = 160u;
inline constexpr std::size_t kMaxFish = 3u;
inline constexpr float kDomSize = 12.0f;
inline constexpr float kDomCenterX = 0.0f;
inline constexpr float kDomCenterZ = -5.2f;
inline constexpr float kRippleSleepSeconds = 9.0f;

struct QualityConfig
{
    std::uint32_t VelSize = 224u;
    std::uint32_t JacobiIters = 18u;
    std::uint32_t RipSize = 768u;
    std::uint32_t PlkSize = 640u;
    std::uint32_t PartSize = 256u;
    std::uint32_t RockTexSize = 1024u;
    std::array<float, 7> DispersionWeights{};
};

QualityConfig GetQualityConfig(QualityTier tier) noexcept;

// Generates the 256x256 RGBA32F initial Tessendorf spectrum texture (seed 7, slope RMS 0.062).
std::vector<float> BuildInitialSpectrumH0(std::uint32_t n = kSpectrumSize, float domainLen = kSpectrumLength);

struct StrokeSegment
{
    float Ax = 0.0f, Az = 0.0f, Bx = 0.0f, Bz = 0.0f;
    float Radius = 0.0f, Push = 0.0f, Vx = 0.0f, Vz = 0.0f;
    float Glow = 0.0f;
};

struct SplashDrop
{
    float x = 0.0f, y = 0.0f, z = 0.0f, r = 0.0f;
    float vx = 0.0f, vy = 0.0f, vz = 0.0f, b = 0.0f;
};

struct FishState
{
    float x = 0.0f, z = 0.0f, a = 0.0f, len = 0.35f;
    float sp = 0.3f, ph = 0.0f, tw = 0.0f, burst = 0.0f;
    float next = 1.0f, b = 0.0f, fear = 0.0f;
};

struct RippleSubstepData
{
    std::array<float, 16> Fing{};  // 4 x (ox, oz, x, z)
    std::array<float, 16> FingP{}; // 4 x (od, d, R, 0)
    std::array<float, 32> Imp{};   // 8 x (x, z, radius, depth)
};

struct PlanktonTelemetry
{
    float Time = 0.0f;
    float CalmTimer = 0.0f;
    bool WaveSleeping = false;
    std::uint32_t ActiveDrops = 0u;
    std::uint32_t ActiveRings = 0u;
    std::uint32_t ActiveSegs = 0u;
    std::uint32_t FleeingFishCount = 0u;
    float StirSpeed = 0.0f;
    bool TouchActive = false;
    float TouchX = 0.0f;
    float TouchZ = -4.6f;
    std::array<float, kMaxFish * 3u> FishXZAngle{}; // x, z, angle
};

struct PlanktonStepOutput
{
    float Time = 0.0f;
    float Dt = 1.0f / 60.0f;
    float StirSpeed = 0.0f;
    std::uint32_t PlopEvents = 0u;
    float LastPlopStrength = 0.0f;

    std::uint32_t SegCount = 0u;
    std::array<StrokeSegment, kMaxSegs> Segs{};
    std::array<float, kMaxRings * 4u> Rings{}; // x, z, age, strength
    std::array<float, kMaxFish * 4u> Fish{};   // x, z, angle, len
    std::array<float, 3u> FishBend{};
    std::array<float, 4u> Rollers{};           // z0, s0, z1, s1

    std::vector<RippleSubstepData> RippleSubsteps;
    std::vector<SplashDrop> Drops;
    PlanktonTelemetry Telemetry{};
};

class GlowingPlanktonSim
{
public:
    using ShoreSampler = std::function<float(float, float)>;

    explicit GlowingPlanktonSim(std::uint32_t seed = 1337u);

    void SetShoreSampler(ShoreSampler sampler) { m_ShoreSampler = std::move(sampler); }
    void Reset(bool queueWelcomeSwirl = true);

    void SetPointer(std::uint64_t id, float x, float z, float camDist, bool down);
    void ReleasePointer(std::uint64_t id);
    void ClearPointers();

    void Plop(float x, float z, float strength = 1.0f);
    void TriggerRandomSplash();
    void QueueDemoSwirl();

    PlanktonStepOutput Step(float dt, const Components::GlowingPlankton& settings);

    const std::array<FishState, kMaxFish>& GetFishes() const noexcept { return m_Fishes; }
    float GetTime() const noexcept { return m_Time; }
    float GetCalmTimer() const noexcept { return m_Calm; }
    bool IsWaveSleeping() const noexcept { return m_Calm > kRippleSleepSeconds; }
    std::size_t GetPendingImpactCount() const noexcept { return m_Impacts.size(); }
    std::size_t GetPendingJetCount() const noexcept { return m_Jets.size(); }
    std::size_t GetDropCount() const noexcept { return m_Drops.size(); }
    std::size_t GetRingCount() const noexcept { return m_Rings.size(); }
    std::size_t GetPendingLaterCount() const noexcept { return m_Later.size(); }

private:
    struct PointerState
    {
        bool On = false;
        float x = 0.0f, z = 0.0f;
        float tx = 0.0f, tz = 0.0f;
        float Dist = 4.5f;
    };

    struct FingerState
    {
        float x = 0.0f, z = 0.0f;
        float d = 0.0f;
        float R = 0.0f;
    };

    struct Impact
    {
        float x = 0.0f, z = 0.0f, r = 0.0f, depth = 0.0f;
    };

    struct Jet
    {
        float x = 0.0f, z = 0.0f, timer = 0.0f, strength = 1.0f;
    };

    struct Ring
    {
        float x = 0.0f, z = 0.0f, age = 0.0f, strength = 1.0f;
    };

    struct LaterSeg
    {
        float x = 0.0f, z = 0.0f, r = 0.0f, f = 0.0f, g = 0.0f;
    };

    float Rand01() noexcept;
    float SampleShore(float x, float z) const noexcept;
    void PushSeg(std::vector<StrokeSegment>& segs,
                 float ax, float az, float bx, float bz,
                 float r, float f, float vx, float vz, float g) const;
    void StepSwirl(float dt);
    void StepFish(float dt, float t, const Components::GlowingPlankton& settings,
                  std::vector<StrokeSegment>& segs);
    void StepDrops(float dt);
    static std::pair<float, float> EvalRoller(float t, float offset) noexcept;

    std::uint32_t m_Rng = 1337u;
    ShoreSampler m_ShoreSampler;

    float m_Time = 0.0f;
    float m_RipAcc = 0.0f;
    float m_Calm = 99.0f;
    float m_AmbientTimer = 3.0f;

    bool m_SwirlActive = false;
    float m_SwirlElapsed = 0.0f;
    float m_SwirlDuration = 2.6f;

    std::uint32_t m_PendingPlopEvents = 0u;
    float m_LastPlopStrength = 0.0f;

    std::unordered_map<std::uint64_t, PointerState> m_Pointers;
    std::unordered_map<std::uint64_t, FingerState> m_Fingers;
    std::vector<Impact> m_Impacts;
    std::vector<Jet> m_Jets;
    std::vector<Ring> m_Rings;
    std::vector<LaterSeg> m_Later;
    std::vector<SplashDrop> m_Drops;
    std::array<FishState, kMaxFish> m_Fishes{};
};

} // namespace GameEngine::GlowingPlankton
