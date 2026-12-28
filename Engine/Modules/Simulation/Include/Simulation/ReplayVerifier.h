#pragma once

#include "Types/Types.h"

#include <cstdint>
#include <span>
#include <vector>

namespace GameEngine::Simulation
{

/// Deterministic fixed-step simulation clock backed by an exact rational nanosecond accumulator.
/// Avoids floating-point drift at rates such as 60 Hz across native C++ and TypeScript.
class TickClock
{
  public:
    static constexpr uint64 kNanosecondsPerSecond = 1000000000ull;
    static constexpr uint32 kDefaultTickRateHz = 60u;
    static constexpr uint32 kMaxTickRateHz = 1000000u;

    explicit TickClock(uint32 tickRateHz = kDefaultTickRateHz, uint64 startTick = 0u) noexcept;

    /// Resets the current tick and clears any fractional nanosecond remainder.
    void Reset(uint64 startTick = 0u) noexcept;

    /// Advances the clock by `count` discrete ticks and returns the new tick index.
    uint64 AdvanceTicks(uint64 count = 1u) noexcept;

    /// Advances the rational accumulator by `deltaNs` nanoseconds and returns the number of whole ticks elapsed.
    uint64 AdvanceNanoseconds(uint64 deltaNs) noexcept;

    uint64 GetTick() const noexcept { return m_Tick; }
    uint32 GetTickRateHz() const noexcept { return m_TickRateHz; }
    uint64 GetSubTickRemainder() const noexcept { return m_SubTickRemainder; }
    float64 GetFixedDeltaSeconds() const noexcept { return 1.0 / static_cast<float64>(m_TickRateHz); }

  private:
    uint32 m_TickRateHz = kDefaultTickRateHz;
    uint64 m_Tick = 0u;
    uint64 m_SubTickRemainder = 0u;
};

/// Seeded SplitMix64 generator delegating directly to Hashing::SplitMix64 (Types/Fnv1a.h).
/// Thread affinity: single simulation thread.
class DeterministicRng
{
  public:
    static constexpr uint64 kDefaultSeed = 0x5EED123456789ABCull;

    explicit DeterministicRng(uint64 seed = kDefaultSeed) noexcept;

    /// Resets internal state to `seed`.
    void Seed(uint64 seed) noexcept;

    /// Advances internal state and returns the next deterministic 64-bit value.
    uint64 NextU64() noexcept;

    /// Returns the top 32 bits of the next 64-bit draw.
    uint32 NextU32() noexcept;

    /// Returns a bit-exact IEEE-754 double in [0, 1) using the top 53 random bits.
    float64 NextUnitFloat64() noexcept;

    /// Returns an unbiased integer in [minInclusive, maxExclusive), or minInclusive when range is empty.
    int64 NextRange(int64 minInclusive, int64 maxExclusive) noexcept;

    uint64 GetState() const noexcept { return m_State; }
    void SetState(uint64 state) noexcept { m_State = state; }

  private:
    uint64 m_State = kDefaultSeed;
};

/// Single recorded tick entry audited by ReplayVerifier.
struct ReplayFrameRecord
{
    uint64 Tick = 0u;
    std::vector<uint8> InputBytes;
    uint64 StateDigest = 0u;
    uint64 RngState = 0u;
    uint64 FrameDigest = 0u;

    bool operator==(const ReplayFrameRecord& other) const = default;
};

/// Diagnostic result returned when verifying a replay stream against a reference recording.
struct ReplayDesyncReport
{
    bool Diverged = false;
    bool SchemaMismatch = false;
    bool SeedMismatch = false;
    bool TickRateMismatch = false;
    bool LengthMismatch = false;
    uint64 FirstDivergentTick = 0u;
    uint64 ExpectedDigest = 0u;
    uint64 ActualDigest = 0u;
    uint64 ExpectedRngState = 0u;
    uint64 ActualRngState = 0u;
};

/// Records deterministic fixed-tick input bytes, state digests, and SplitMix64 states
/// into a rolling little-endian FNV-1a chain, supporting binary serialization and desync audits.
class ReplayVerifier
{
  public:
    static constexpr uint32 kFormatVersion = 1u;

    explicit ReplayVerifier(uint64 seed = DeterministicRng::kDefaultSeed,
                            uint64 schemaDigest = 0u,
                            uint32 tickRateHz = TickClock::kDefaultTickRateHz);

    /// Clears recorded frames and re-initializes the rolling digest header.
    void Reset(uint64 seed, uint64 schemaDigest, uint32 tickRateHz = TickClock::kDefaultTickRateHz);

    /// Appends one tick record, advances the rolling digest chain, and returns the frame digest.
    uint64 RecordFrame(uint64 tick,
                       std::span<const uint8> inputBytes,
                       uint64 stateDigest,
                       uint64 rngState);

    /// Compares this reference recording against `actual`, stopping at the first mismatch.
    ReplayDesyncReport Verify(const ReplayVerifier& actual) const;

    /// Verifies a single frame at zero-based `frameIndex` without storing a second full recording.
    ReplayDesyncReport VerifyFrame(uint64 frameIndex,
                                   uint64 tick,
                                   std::span<const uint8> inputBytes,
                                   uint64 stateDigest,
                                   uint64 rngState) const;

    /// Returns true if `expectedSchemaDigest` matches this recording's schema digest.
    bool ValidateSchemaDigest(uint64 expectedSchemaDigest) const noexcept
    {
        return m_SchemaDigest == expectedSchemaDigest;
    }

    uint64 GetSeed() const noexcept { return m_Seed; }
    uint64 GetSchemaDigest() const noexcept { return m_SchemaDigest; }
    uint32 GetTickRateHz() const noexcept { return m_TickRateHz; }
    uint64 GetRollingDigest() const noexcept { return m_RollingDigest; }
    uint64 GetFrameCount() const noexcept { return static_cast<uint64>(m_Frames.size()); }
    std::span<const ReplayFrameRecord> GetFrames() const noexcept { return m_Frames; }

    /// Serializes header, frames, and rolling digest in deterministic little-endian "LSIM" format.
    std::vector<uint8> Serialize() const;

    /// Parses and validates a serialized "LSIM" replay, recomputing every chained frame digest.
    /// Leaves existing state unchanged when validation fails.
    bool Deserialize(std::span<const uint8> bytes);

  private:
    static uint64 ComputeHeaderDigest(uint64 seed, uint64 schemaDigest, uint32 tickRateHz) noexcept;
    static uint64 ComputeFrameDigest(uint64 previousDigest,
                                     uint64 tick,
                                     std::span<const uint8> inputBytes,
                                     uint64 stateDigest,
                                     uint64 rngState) noexcept;

    uint64 m_Seed = DeterministicRng::kDefaultSeed;
    uint64 m_SchemaDigest = 0u;
    uint32 m_TickRateHz = TickClock::kDefaultTickRateHz;
    uint64 m_RollingDigest = 0u;
    std::vector<ReplayFrameRecord> m_Frames;
};

} // namespace GameEngine::Simulation
