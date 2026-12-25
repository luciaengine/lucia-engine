#include "Networking/RewindableReplay.h"

#include <algorithm>
#include <cstddef>

namespace GameEngine::Networking
{
namespace
{

constexpr uint8 kCodecRaw = 0u;
constexpr uint8 kCodecByteRle = 1u;
constexpr size_t kMinRleRun = 3u;
constexpr size_t kMaxRleRun = 130u; // (255 - 128) + 3
constexpr size_t kMaxLiteralRun = 128u;

} // namespace

RewindableReplay::RewindableReplay(const RewindableReplayConfig& config)
    : m_Config(config)
{
}

void RewindableReplay::Reset()
{
    m_HasInitialState = false;
    m_EarliestTick = 0u;
    m_LatestTick = 0u;
    m_CurrentTick = 0u;
    m_UseCounter = 0u;
    m_Inputs.clear();
    m_BaseCheckpoints.clear();
    m_CachedCheckpoints.clear();
}

void RewindableReplay::CompressCheckpoint(std::span<const uint8> raw, std::vector<uint8>& outEncoded)
{
    outEncoded.clear();
    outEncoded.reserve(raw.size() + 1u);
    outEncoded.push_back(kCodecByteRle);

    size_t pos = 0u;
    while (pos < raw.size())
    {
        // Measure identical byte run starting at pos.
        size_t runLen = 1u;
        while (pos + runLen < raw.size() && raw[pos + runLen] == raw[pos] && runLen < kMaxRleRun)
        {
            ++runLen;
        }

        if (runLen >= kMinRleRun)
        {
            outEncoded.push_back(static_cast<uint8>(128u + (runLen - kMinRleRun)));
            outEncoded.push_back(raw[pos]);
            pos += runLen;
            continue;
        }

        // Gather literal bytes until a compressible run appears or max length reached.
        const size_t litStart = pos;
        size_t litLen = 0u;
        while (pos < raw.size() && litLen < kMaxLiteralRun)
        {
            size_t lookAhead = 1u;
            while (pos + lookAhead < raw.size() && raw[pos + lookAhead] == raw[pos] &&
                   lookAhead < kMinRleRun)
            {
                ++lookAhead;
            }
            if (lookAhead >= kMinRleRun)
            {
                break;
            }
            ++pos;
            ++litLen;
        }

        outEncoded.push_back(static_cast<uint8>(litLen - 1u));
        outEncoded.insert(outEncoded.end(),
                          raw.begin() + static_cast<std::ptrdiff_t>(litStart),
                          raw.begin() + static_cast<std::ptrdiff_t>(litStart + litLen));
    }

    // Fall back to raw storage if compression did not shrink the checkpoint.
    if (outEncoded.size() >= raw.size() + 1u)
    {
        outEncoded.clear();
        outEncoded.push_back(kCodecRaw);
        outEncoded.insert(outEncoded.end(), raw.begin(), raw.end());
    }
}

bool RewindableReplay::DecompressCheckpoint(std::span<const uint8> encoded,
                                            std::vector<uint8>& outRaw)
{
    outRaw.clear();
    if (encoded.empty())
    {
        return false;
    }

    const uint8 codec = encoded[0];
    if (codec == kCodecRaw)
    {
        outRaw.assign(encoded.begin() + 1, encoded.end());
        return true;
    }

    if (codec != kCodecByteRle)
    {
        return false;
    }

    size_t pos = 1u;
    while (pos < encoded.size())
    {
        const uint8 control = encoded[pos++];
        if (control < 128u)
        {
            const size_t litLen = static_cast<size_t>(control) + 1u;
            if (pos + litLen > encoded.size())
            {
                outRaw.clear();
                return false;
            }
            outRaw.insert(outRaw.end(),
                          encoded.begin() + static_cast<std::ptrdiff_t>(pos),
                          encoded.begin() + static_cast<std::ptrdiff_t>(pos + litLen));
            pos += litLen;
        }
        else
        {
            const size_t runLen = static_cast<size_t>(control - 128u) + kMinRleRun;
            if (pos >= encoded.size())
            {
                outRaw.clear();
                return false;
            }
            const uint8 value = encoded[pos++];
            outRaw.insert(outRaw.end(), runLen, value);
        }
    }

    return true;
}

RewindableReplay::StoredCheckpoint RewindableReplay::MakeCheckpoint(uint32 tick,
                                                                    std::span<const uint8> rawBlob)
{
    StoredCheckpoint checkpoint{};
    checkpoint.Tick = tick;
    checkpoint.RawSize = static_cast<uint32>(rawBlob.size());
    checkpoint.LastUsedStamp = ++m_UseCounter;

    if (m_Config.CompressCheckpoints)
    {
        CompressCheckpoint(rawBlob, checkpoint.EncodedData);
    }
    else
    {
        checkpoint.EncodedData.reserve(rawBlob.size() + 1u);
        checkpoint.EncodedData.push_back(kCodecRaw);
        checkpoint.EncodedData.insert(checkpoint.EncodedData.end(), rawBlob.begin(), rawBlob.end());
    }
    return checkpoint;
}

void RewindableReplay::UpsertBaseCheckpoint(uint32 tick, std::span<const uint8> rawBlob)
{
    auto it = std::lower_bound(m_BaseCheckpoints.begin(),
                               m_BaseCheckpoints.end(),
                               tick,
                               [](const StoredCheckpoint& entry, uint32 target) {
                                   return entry.Tick < target;
                               });

    StoredCheckpoint entry = MakeCheckpoint(tick, rawBlob);
    if (it != m_BaseCheckpoints.end() && it->Tick == tick)
    {
        *it = std::move(entry);
    }
    else
    {
        m_BaseCheckpoints.insert(it, std::move(entry));
    }
}

void RewindableReplay::UpsertCachedCheckpoint(uint32 tick, std::span<const uint8> rawBlob)
{
    if (m_Config.MaxCachedCheckpoints == 0u)
    {
        return;
    }

    for (StoredCheckpoint& existing : m_CachedCheckpoints)
    {
        if (existing.Tick == tick)
        {
            existing = MakeCheckpoint(tick, rawBlob);
            return;
        }
    }

    EvictCacheIfNeeded();
    m_CachedCheckpoints.push_back(MakeCheckpoint(tick, rawBlob));
}

void RewindableReplay::TouchCacheEntry(StoredCheckpoint& entry)
{
    entry.LastUsedStamp = ++m_UseCounter;
}

void RewindableReplay::EvictCacheIfNeeded()
{
    while (m_CachedCheckpoints.size() >= m_Config.MaxCachedCheckpoints &&
           !m_CachedCheckpoints.empty())
    {
        auto victim = std::min_element(m_CachedCheckpoints.begin(),
                                       m_CachedCheckpoints.end(),
                                       [](const StoredCheckpoint& lhs, const StoredCheckpoint& rhs) {
                                           return lhs.LastUsedStamp < rhs.LastUsedStamp;
                                       });
        m_CachedCheckpoints.erase(victim);
    }
}

bool RewindableReplay::RecordInitialState(uint32 startTick, std::span<const uint8> stateBlob)
{
    Reset();
    m_HasInitialState = true;
    m_EarliestTick = startTick;
    m_LatestTick = startTick;
    m_CurrentTick = startTick;
    UpsertBaseCheckpoint(startTick, stateBlob);
    return true;
}

bool RewindableReplay::RecordTickInput(uint32 tick, std::span<const uint8> inputPayload)
{
    if (!m_HasInitialState || tick != m_LatestTick)
    {
        return false;
    }

    RecordedInput entry{};
    entry.Tick = tick;
    entry.Payload.assign(inputPayload.begin(), inputPayload.end());
    m_Inputs.push_back(std::move(entry));

    ++m_LatestTick;
    EnforceRetentionWindow();
    return true;
}

bool RewindableReplay::RecordCheckpoint(uint32 tick, std::span<const uint8> stateBlob)
{
    if (!m_HasInitialState || tick < m_EarliestTick || tick > m_LatestTick)
    {
        return false;
    }

    UpsertBaseCheckpoint(tick, stateBlob);
    return true;
}

bool RewindableReplay::CaptureStep(uint32 tick,
                                   std::span<const uint8> inputPayload,
                                   IReplaySimulation& sim)
{
    if (!RecordTickInput(tick, inputPayload))
    {
        return false;
    }

    sim.AdvanceFrame(tick, inputPayload);
    m_CurrentTick = m_LatestTick;

    if (m_Config.CheckpointIntervalTicks > 0u &&
        (m_LatestTick % m_Config.CheckpointIntervalTicks) == 0u)
    {
        std::vector<uint8> snapshot;
        if (!sim.SaveState(m_LatestTick, snapshot))
        {
            return false;
        }
        UpsertBaseCheckpoint(m_LatestTick, snapshot);
    }

    return true;
}

const RewindableReplay::StoredCheckpoint* RewindableReplay::FindBestCheckpoint(uint32 targetTick,
                                                                               bool& outIsCached)
{
    const StoredCheckpoint* bestBase = nullptr;
    for (const StoredCheckpoint& entry : m_BaseCheckpoints)
    {
        if (entry.Tick <= targetTick)
        {
            bestBase = &entry;
        }
        else
        {
            break;
        }
    }

    StoredCheckpoint* bestCached = nullptr;
    for (StoredCheckpoint& entry : m_CachedCheckpoints)
    {
        if (entry.Tick <= targetTick)
        {
            if (bestCached == nullptr || entry.Tick > bestCached->Tick)
            {
                bestCached = &entry;
            }
        }
    }

    if (bestCached != nullptr && (bestBase == nullptr || bestCached->Tick > bestBase->Tick))
    {
        TouchCacheEntry(*bestCached);
        outIsCached = true;
        return bestCached;
    }

    outIsCached = false;
    return bestBase;
}

const RewindableReplay::RecordedInput* RewindableReplay::FindInput(uint32 tick) const
{
    if (m_Inputs.empty())
    {
        return nullptr;
    }

    const uint32 firstTick = m_Inputs.front().Tick;
    if (tick < firstTick)
    {
        return nullptr;
    }

    const size_t index = static_cast<size_t>(tick - firstTick);
    if (index >= m_Inputs.size() || m_Inputs[index].Tick != tick)
    {
        return nullptr;
    }
    return &m_Inputs[index];
}

void RewindableReplay::EnforceRetentionWindow()
{
    if (m_Config.MaxRetainedTicks == 0u)
    {
        return;
    }
    if (m_LatestTick - m_EarliestTick <= m_Config.MaxRetainedTicks)
    {
        return;
    }
    if (m_BaseCheckpoints.empty())
    {
        return;
    }

    const uint32 desiredEarliest = m_LatestTick - m_Config.MaxRetainedTicks;
    uint32 newEarliest = m_BaseCheckpoints.front().Tick;
    for (const StoredCheckpoint& entry : m_BaseCheckpoints)
    {
        if (entry.Tick <= desiredEarliest)
        {
            newEarliest = entry.Tick;
        }
        else
        {
            break;
        }
    }

    if (newEarliest <= m_EarliestTick)
    {
        return;
    }

    m_BaseCheckpoints.erase(
        std::remove_if(m_BaseCheckpoints.begin(),
                       m_BaseCheckpoints.end(),
                       [newEarliest](const StoredCheckpoint& entry) {
                           return entry.Tick < newEarliest;
                       }),
        m_BaseCheckpoints.end());

    m_CachedCheckpoints.erase(
        std::remove_if(m_CachedCheckpoints.begin(),
                       m_CachedCheckpoints.end(),
                       [newEarliest](const StoredCheckpoint& entry) {
                           return entry.Tick < newEarliest;
                       }),
        m_CachedCheckpoints.end());

    while (!m_Inputs.empty() && m_Inputs.front().Tick < newEarliest)
    {
        m_Inputs.pop_front();
    }

    m_EarliestTick = newEarliest;
}

bool RewindableReplay::SeekToTick(uint32 targetTick,
                                  IReplaySimulation& sim,
                                  ReplaySeekResult* outResult)
{
    ReplaySeekResult result{};
    result.TargetTick = targetTick;

    if (!m_HasInitialState || targetTick < m_EarliestTick || targetTick > m_LatestTick)
    {
        if (outResult != nullptr)
        {
            *outResult = result;
        }
        return false;
    }

    bool usedCached = false;
    const StoredCheckpoint* checkpoint = FindBestCheckpoint(targetTick, usedCached);
    if (checkpoint == nullptr)
    {
        if (outResult != nullptr)
        {
            *outResult = result;
        }
        return false;
    }

    const uint32 restoreTick = checkpoint->Tick;
    std::vector<uint8> rawState;
    if (!DecompressCheckpoint(checkpoint->EncodedData, rawState))
    {
        if (outResult != nullptr)
        {
            *outResult = result;
        }
        return false;
    }

    if (!sim.LoadState(restoreTick, rawState))
    {
        if (outResult != nullptr)
        {
            *outResult = result;
        }
        return false;
    }

    const uint32 cacheStride =
        (m_Config.CheckpointIntervalTicks > 0u) ? std::max(1u, m_Config.CheckpointIntervalTicks / 4u)
                                                : 8u;

    std::vector<uint8> scratchState;
    auto hasBaseCheckpoint = [this](uint32 tick) -> bool {
        auto it = std::lower_bound(m_BaseCheckpoints.begin(),
                                   m_BaseCheckpoints.end(),
                                   tick,
                                   [](const StoredCheckpoint& entry, uint32 t) {
                                       return entry.Tick < t;
                                   });
        return it != m_BaseCheckpoints.end() && it->Tick == tick;
    };

    for (uint32 tick = restoreTick; tick < targetTick; ++tick)
    {
        const RecordedInput* input = FindInput(tick);
        if (input == nullptr)
        {
            if (outResult != nullptr)
            {
                *outResult = result;
            }
            return false;
        }

        sim.AdvanceFrame(tick, input->Payload);

        const uint32 nextTick = tick + 1u;
        const bool isIntermediateCachePoint =
            (nextTick < targetTick) && ((nextTick % cacheStride) == 0u);
        if (m_Config.MaxCachedCheckpoints > 0u && isIntermediateCachePoint &&
            !hasBaseCheckpoint(nextTick))
        {
            scratchState.clear();
            if (sim.SaveState(nextTick, scratchState))
            {
                UpsertCachedCheckpoint(nextTick, scratchState);
            }
        }
    }

    if (m_Config.MaxCachedCheckpoints > 0u && targetTick > restoreTick &&
        !hasBaseCheckpoint(targetTick))
    {
        scratchState.clear();
        if (sim.SaveState(targetTick, scratchState))
        {
            UpsertCachedCheckpoint(targetTick, scratchState);
        }
    }

    m_CurrentTick = targetTick;
    result.Succeeded = true;
    result.RestoredCheckpointTick = restoreTick;
    result.ResimulatedTicks = targetTick - restoreTick;
    result.UsedCachedCheckpoint = usedCached;
    result.StateChecksum = sim.ComputeChecksum(targetTick);

    if (outResult != nullptr)
    {
        *outResult = result;
    }
    return true;
}

ReplayStats RewindableReplay::GetStats() const
{
    ReplayStats stats{};
    stats.EarliestTick = m_EarliestTick;
    stats.LatestTick = m_LatestTick;
    stats.CurrentTick = m_CurrentTick;
    stats.RecordedInputCount = static_cast<uint32>(m_Inputs.size());
    stats.BaseCheckpointCount = static_cast<uint32>(m_BaseCheckpoints.size());
    stats.CachedCheckpointCount = static_cast<uint32>(m_CachedCheckpoints.size());

    for (const StoredCheckpoint& entry : m_BaseCheckpoints)
    {
        stats.TotalStoredCheckpointBytes += static_cast<uint64>(entry.EncodedData.size());
        stats.TotalRawCheckpointBytes += static_cast<uint64>(entry.RawSize);
    }
    for (const StoredCheckpoint& entry : m_CachedCheckpoints)
    {
        stats.TotalStoredCheckpointBytes += static_cast<uint64>(entry.EncodedData.size());
        stats.TotalRawCheckpointBytes += static_cast<uint64>(entry.RawSize);
    }
    return stats;
}

} // namespace GameEngine::Networking
