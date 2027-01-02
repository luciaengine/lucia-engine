#pragma once

#include "TreadmarksTypes.h"

#include <cstdint>
#include <vector>

namespace GameEngine::Treadmarks
{

/// Native C++20 port of TreadmarksJS (MIT License, Copyright 2026-2027 Max Liebscher).
/// Simulates deformable heightfield tracks, raised rims, compaction, settling, rubber skid marks,
/// clay/mud pickup & carry-out, fallen leaf displacement, puddle concentric ripple rings,
/// ejecta particles, gait footstep detection, and procedural footstep PCM synthesis.
class TreadmarksField
{
  public:
    static constexpr std::size_t kMaxRings = 12u;
    static constexpr std::size_t kMaxParticles = 256u;

    explicit TreadmarksField(const TreadmarksConfig& config = {});

    void Reset(const TreadmarksConfig& config);
    void Clear();

    const TreadmarksConfig& GetConfig() const { return m_Config; }
    bool IsActive() const { return m_Active; }
    std::uint32_t GetStampCount() const { return m_StampCount; }

    /// Records a wheel or foot sample in a persistent contact slot (use release=true on lift-off).
    void Track(std::uint32_t slot, const ContactSample& sample, bool release = false);

    /// Directly stamps a single contact or swept segment between (fromX,fromZ) and (x,z).
    bool Stamp(const ContactSample& sample, std::uint32_t slot = 0u);

    /// Advances settling, relaxation, weathering refill, puddle rings, and ejecta particles.
    void Update(float dtSeconds);

    /// Reads deformed surface metrics at world position (x, z) in metres.
    SurfaceSample SurfaceAt(float x, float z) const;

    /// Returns the world half-extent of the primary high-detail level in metres.
    float GetHalfExtent() const;

    const std::vector<float>& GetHeights() const { return m_Offset; }
    const std::vector<float>& GetCompaction() const { return m_Compaction; }
    const std::vector<float>& GetMarks() const { return m_Marks; }
    const std::vector<float>& GetLeafCover() const { return m_LeafCover; }
    const std::vector<float>& GetMoisture() const { return m_Moisture; }
    const std::vector<RippleRing>& GetRings() const { return m_Rings; }
    const std::vector<EjectaParticle>& GetParticles() const { return m_Particles; }
    const std::vector<FootSoundEvent>& GetPendingSounds() const { return m_PendingSounds; }
    void ClearPendingSounds() { m_PendingSounds.clear(); }

    PickupState GetPickupState(std::uint32_t slot) const;
    float GetTotalDisplacedVolume() const;
    float GetMaxSinkDepth() const;

    /// Synthesizes mono PCM samples matching upstream `fillStep()` in `src/foot-sound.js`.
    static void SynthesizeFootstepPcm(std::vector<float>& outSamples,
                                       std::uint32_t sampleRate,
                                       std::string_view materialKey,
                                       std::uint32_t variant,
                                       float sinkDepth);

  private:
    struct SlotState
    {
        bool Valid = false;
        float LastX = 0.0f;
        float LastZ = 0.0f;
        float PickupCoating = 0.0f;
        float DistanceCarried = 0.0f;
        std::uint32_t LeavesStuck = 0u;
    };

    void AllocateGrid();
    bool WorldToCell(float x, float z, float& outU, float& outV) const;
    float EvalProfile(const ContactSample& s, float u, float t, float width, float length) const;
    void SpawnRing(float x, float y, float z, float energy);
    void SpawnEjecta(const ContactSample& s, float depth);
    void EmitSound(const ContactSample& s, float depth);

    TreadmarksConfig m_Config{};
    std::uint32_t m_Res = 128u;
    float m_Cell = 0.02f;
    std::vector<float> m_Offset;
    std::vector<float> m_Compaction;
    std::vector<float> m_Marks;
    std::vector<float> m_LeafCover;
    std::vector<float> m_Moisture;
    std::vector<float> m_Damage;
    std::vector<SlotState> m_Slots;
    std::vector<RippleRing> m_Rings;
    std::vector<EjectaParticle> m_Particles;
    std::vector<FootSoundEvent> m_PendingSounds;
    std::size_t m_NextRing = 0u;
    std::size_t m_NextParticle = 0u;
    std::uint32_t m_SeedState = 17u;
    std::uint32_t m_StampCount = 0u;
    std::uint32_t m_Serial = 0u;
    bool m_Active = false;
};

} // namespace GameEngine::Treadmarks
