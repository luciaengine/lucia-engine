#include "Simulation/ReplayVerifier.h"

#include "DigestEncoding.h"
#include "Types/Fnv1a.h"
#include "Types/LittleEndianReader.h"
#include "Types/LittleEndianWriter.h"

#include <algorithm>
#include <array>

namespace GameEngine::Simulation
{
namespace
{

constexpr std::array<uint8, 4> kReplayMagic = {'L', 'S', 'I', 'M'};
constexpr uint32 kMinFrameSerializedBytes = 36u;
constexpr float64 kUnitFloat53Scale = 1.0 / 9007199254740992.0; // 2^53

uint32 ClampTickRate(uint32 tickRateHz) noexcept
{
    return std::clamp(tickRateHz, 1u, TickClock::kMaxTickRateHz);
}

} // namespace

TickClock::TickClock(uint32 tickRateHz, uint64 startTick) noexcept
    : m_TickRateHz(ClampTickRate(tickRateHz)), m_Tick(startTick)
{
}

void TickClock::Reset(uint64 startTick) noexcept
{
    m_Tick = startTick;
    m_SubTickRemainder = 0u;
}

uint64 TickClock::AdvanceTicks(uint64 count) noexcept
{
    m_Tick += count;
    return m_Tick;
}

uint64 TickClock::AdvanceNanoseconds(uint64 deltaNs) noexcept
{
    const uint64 wholeSeconds = deltaNs / kNanosecondsPerSecond;
    const uint64 remainderNs = deltaNs % kNanosecondsPerSecond;
    const uint64 rate = static_cast<uint64>(m_TickRateHz);

    uint64 elapsedTicks = wholeSeconds * rate;
    const uint64 numerator = m_SubTickRemainder + remainderNs * rate;
    elapsedTicks += numerator / kNanosecondsPerSecond;
    m_SubTickRemainder = numerator % kNanosecondsPerSecond;
    m_Tick += elapsedTicks;
    return elapsedTicks;
}

DeterministicRng::DeterministicRng(uint64 seed) noexcept : m_State(seed)
{
}

void DeterministicRng::Seed(uint64 seed) noexcept
{
    m_State = seed;
}

uint64 DeterministicRng::NextU64() noexcept
{
    // Hashing::SplitMix64 adds kGoldenRatio64 internally before mixing, matching canonical SplitMix64.
    const uint64 output = Hashing::SplitMix64(m_State);
    m_State += Hashing::kGoldenRatio64;
    return output;
}

uint32 DeterministicRng::NextU32() noexcept
{
    return static_cast<uint32>(NextU64() >> 32u);
}

float64 DeterministicRng::NextUnitFloat64() noexcept
{
    return static_cast<float64>(NextU64() >> 11u) * kUnitFloat53Scale;
}

int64 DeterministicRng::NextRange(int64 minInclusive, int64 maxExclusive) noexcept
{
    if (maxExclusive <= minInclusive)
        return minInclusive;

    const uint64 range = static_cast<uint64>(maxExclusive) - static_cast<uint64>(minInclusive);
    const uint64 threshold = (0ull - range) % range;
    while (true)
    {
        const uint64 sample = NextU64();
        if (sample >= threshold)
            return static_cast<int64>(static_cast<uint64>(minInclusive) + (sample % range));
    }
}

ReplayVerifier::ReplayVerifier(uint64 seed, uint64 schemaDigest, uint32 tickRateHz)
{
    Reset(seed, schemaDigest, tickRateHz);
}

void ReplayVerifier::Reset(uint64 seed, uint64 schemaDigest, uint32 tickRateHz)
{
    m_Seed = seed;
    m_SchemaDigest = schemaDigest;
    m_TickRateHz = ClampTickRate(tickRateHz);
    m_RollingDigest = ComputeHeaderDigest(m_Seed, m_SchemaDigest, m_TickRateHz);
    m_Frames.clear();
}

uint64 ReplayVerifier::RecordFrame(uint64 tick,
                                   std::span<const uint8> inputBytes,
                                   uint64 stateDigest,
                                   uint64 rngState)
{
    const uint64 frameDigest = ComputeFrameDigest(m_RollingDigest, tick, inputBytes, stateDigest, rngState);
    ReplayFrameRecord record;
    record.Tick = tick;
    record.InputBytes.assign(inputBytes.begin(), inputBytes.end());
    record.StateDigest = stateDigest;
    record.RngState = rngState;
    record.FrameDigest = frameDigest;
    m_Frames.push_back(std::move(record));
    m_RollingDigest = frameDigest;
    return frameDigest;
}

ReplayDesyncReport ReplayVerifier::Verify(const ReplayVerifier& actual) const
{
    ReplayDesyncReport report;
    if (m_SchemaDigest != actual.m_SchemaDigest)
    {
        report.Diverged = true;
        report.SchemaMismatch = true;
        report.ExpectedDigest = m_SchemaDigest;
        report.ActualDigest = actual.m_SchemaDigest;
    }
    if (m_Seed != actual.m_Seed)
    {
        report.Diverged = true;
        report.SeedMismatch = true;
    }
    if (m_TickRateHz != actual.m_TickRateHz)
    {
        report.Diverged = true;
        report.TickRateMismatch = true;
    }
    if (report.Diverged)
        return report;

    const std::size_t sharedCount = std::min(m_Frames.size(), actual.m_Frames.size());
    for (std::size_t frameIndex = 0u; frameIndex < sharedCount; ++frameIndex)
    {
        const ReplayFrameRecord& expectedFrame = m_Frames[frameIndex];
        const ReplayFrameRecord& actualFrame = actual.m_Frames[frameIndex];
        if (expectedFrame != actualFrame)
        {
            report.Diverged = true;
            report.FirstDivergentTick = expectedFrame.Tick;
            report.ExpectedDigest = expectedFrame.FrameDigest;
            report.ActualDigest = actualFrame.FrameDigest;
            report.ExpectedRngState = expectedFrame.RngState;
            report.ActualRngState = actualFrame.RngState;
            return report;
        }
    }

    if (m_Frames.size() != actual.m_Frames.size())
    {
        report.Diverged = true;
        report.LengthMismatch = true;
        if (sharedCount < m_Frames.size())
        {
            report.FirstDivergentTick = m_Frames[sharedCount].Tick;
            report.ExpectedDigest = m_Frames[sharedCount].FrameDigest;
        }
        else if (sharedCount < actual.m_Frames.size())
        {
            report.FirstDivergentTick = actual.m_Frames[sharedCount].Tick;
            report.ActualDigest = actual.m_Frames[sharedCount].FrameDigest;
        }
    }
    return report;
}

ReplayDesyncReport ReplayVerifier::VerifyFrame(uint64 frameIndex,
                                               uint64 tick,
                                               std::span<const uint8> inputBytes,
                                               uint64 stateDigest,
                                               uint64 rngState) const
{
    ReplayDesyncReport report;
    if (frameIndex >= m_Frames.size())
    {
        report.Diverged = true;
        report.LengthMismatch = true;
        report.FirstDivergentTick = tick;
        return report;
    }

    const ReplayFrameRecord& expectedFrame = m_Frames[static_cast<std::size_t>(frameIndex)];
    const uint64 previousDigest = frameIndex == 0u
        ? ComputeHeaderDigest(m_Seed, m_SchemaDigest, m_TickRateHz)
        : m_Frames[static_cast<std::size_t>(frameIndex - 1u)].FrameDigest;
    const uint64 actualFrameDigest = ComputeFrameDigest(previousDigest, tick, inputBytes, stateDigest, rngState);

    if (expectedFrame.Tick != tick ||
        expectedFrame.StateDigest != stateDigest ||
        expectedFrame.RngState != rngState ||
        expectedFrame.FrameDigest != actualFrameDigest ||
        !std::ranges::equal(expectedFrame.InputBytes, inputBytes))
    {
        report.Diverged = true;
        report.FirstDivergentTick = expectedFrame.Tick;
        report.ExpectedDigest = expectedFrame.FrameDigest;
        report.ActualDigest = actualFrameDigest;
        report.ExpectedRngState = expectedFrame.RngState;
        report.ActualRngState = rngState;
    }
    return report;
}

std::vector<uint8> ReplayVerifier::Serialize() const
{
    std::vector<uint8> output;
    LittleEndianWriter writer(output);
    for (const uint8 magicByte : kReplayMagic)
        writer.Write<uint8>(magicByte);
    writer.Write<uint32>(kFormatVersion);
    writer.Write<uint64>(m_Seed);
    writer.Write<uint64>(m_SchemaDigest);
    writer.Write<uint32>(m_TickRateHz);
    writer.Write<uint64>(static_cast<uint64>(m_Frames.size()));
    writer.Write<uint64>(m_RollingDigest);

    for (const ReplayFrameRecord& frame : m_Frames)
    {
        writer.Write<uint64>(frame.Tick);
        writer.Write<uint32>(static_cast<uint32>(frame.InputBytes.size()));
        output.insert(output.end(), frame.InputBytes.begin(), frame.InputBytes.end());
        writer.Write<uint64>(frame.StateDigest);
        writer.Write<uint64>(frame.RngState);
        writer.Write<uint64>(frame.FrameDigest);
    }
    return output;
}

bool ReplayVerifier::Deserialize(std::span<const uint8> bytes)
{
    LittleEndianReader reader(bytes);
    for (const uint8 expectedByte : kReplayMagic)
    {
        uint8 actualByte = 0u;
        if (!reader.Read<uint8>(actualByte) || actualByte != expectedByte)
            return false;
    }

    uint32 version = 0u;
    uint64 seed = 0u;
    uint64 schemaDigest = 0u;
    uint32 tickRateHz = 0u;
    uint64 frameCount = 0u;
    uint64 storedRollingDigest = 0u;

    if (!reader.Read<uint32>(version) || version != kFormatVersion)
        return false;
    if (!reader.Read<uint64>(seed) || !reader.Read<uint64>(schemaDigest) || !reader.Read<uint32>(tickRateHz))
        return false;
    if (tickRateHz < 1u || tickRateHz > TickClock::kMaxTickRateHz)
        return false;
    if (!reader.Read<uint64>(frameCount) || !reader.Read<uint64>(storedRollingDigest))
        return false;

    const std::size_t remainingBytes = bytes.size() - reader.Offset();
    if (frameCount > remainingBytes / kMinFrameSerializedBytes)
        return false;

    std::vector<ReplayFrameRecord> decodedFrames;
    decodedFrames.reserve(static_cast<std::size_t>(frameCount));
    uint64 rollingDigest = ComputeHeaderDigest(seed, schemaDigest, tickRateHz);

    for (uint64 frameIndex = 0u; frameIndex < frameCount; ++frameIndex)
    {
        ReplayFrameRecord frame;
        uint32 inputLength = 0u;
        if (!reader.Read<uint64>(frame.Tick) || !reader.Read<uint32>(inputLength))
            return false;

        const uint8* inputBytes = nullptr;
        if (!reader.Take(inputLength, inputBytes))
            return false;
        frame.InputBytes.assign(inputBytes, inputBytes + inputLength);

        if (!reader.Read<uint64>(frame.StateDigest) ||
            !reader.Read<uint64>(frame.RngState) ||
            !reader.Read<uint64>(frame.FrameDigest))
        {
            return false;
        }

        const uint64 expectedDigest = ComputeFrameDigest(rollingDigest, frame.Tick, frame.InputBytes,
                                                         frame.StateDigest, frame.RngState);
        if (expectedDigest != frame.FrameDigest)
            return false;

        rollingDigest = expectedDigest;
        decodedFrames.push_back(std::move(frame));
    }

    if (!reader.AtEnd() || rollingDigest != storedRollingDigest)
        return false;

    m_Seed = seed;
    m_SchemaDigest = schemaDigest;
    m_TickRateHz = tickRateHz;
    m_RollingDigest = rollingDigest;
    m_Frames = std::move(decodedFrames);
    return true;
}

uint64 ReplayVerifier::ComputeHeaderDigest(uint64 seed, uint64 schemaDigest, uint32 tickRateHz) noexcept
{
    uint64 hash = Hashing::kFnv1a64OffsetBasis;
    hash = Hashing::Fnv1a64(kReplayMagic.data(), kReplayMagic.size(), hash);
    hash = Detail::FoldLittleEndianU32(hash, kFormatVersion);
    hash = Detail::FoldLittleEndianU64(hash, seed);
    hash = Detail::FoldLittleEndianU64(hash, schemaDigest);
    hash = Detail::FoldLittleEndianU32(hash, tickRateHz);
    return hash;
}

uint64 ReplayVerifier::ComputeFrameDigest(uint64 previousDigest,
                                          uint64 tick,
                                          std::span<const uint8> inputBytes,
                                          uint64 stateDigest,
                                          uint64 rngState) noexcept
{
    uint64 hash = Detail::FoldLittleEndianU64(previousDigest, tick);
    hash = Detail::FoldLengthPrefixedBytes(hash, inputBytes);
    hash = Detail::FoldLittleEndianU64(hash, stateDigest);
    hash = Detail::FoldLittleEndianU64(hash, rngState);
    return hash;
}

} // namespace GameEngine::Simulation
