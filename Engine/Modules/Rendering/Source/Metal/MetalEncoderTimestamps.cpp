#include "MetalEncoderTimestamps.h"

namespace GameEngine::Rendering
{

void MetalEncoderTimestamps::Reset()
{
    m_Pending.clear();
    m_OpenStart = UINT32_MAX;
    m_OpenEnd = UINT32_MAX;
    m_LastEnd = UINT32_MAX;
}

void MetalEncoderTimestamps::Record(MetalQueryPool& pool, uint32_t queryIndex, TimestampPoint point, bool encoderOpen)
{
    m_Pool = &pool;
    if (point == TimestampPoint::SpanBegin)
    {
        m_Pending.push_back({queryIndex, m_WorkMark});
        return;
    }
    const uint32_t endSlot = (encoderOpen && m_OpenEnd != UINT32_MAX) ? m_OpenEnd : m_LastEnd;
    if (endSlot == UINT32_MAX)
    {
        // Nothing is sampled yet: the end lands on the same boundary as its pending begin.
        m_Pending.push_back({queryIndex, m_WorkMark});
        return;
    }
    if (!m_Pending.empty())
    {
        const PendingSpanBegin begin = m_Pending.back();
        m_Pending.pop_back();
        const bool recordedWork = m_WorkMark != begin.WorkMark;
        const bool sharedOpenEncoder = recordedWork && encoderOpen && m_OpenStart != UINT32_MAX;
        pool.BindQueryToSample(begin.Query, sharedOpenEncoder ? m_OpenStart : endSlot);
    }
    pool.BindQueryToSample(queryIndex, endSlot);
}

bool MetalEncoderTimestamps::ClaimEncoderSlots(bool splitStages, MetalQueryPool::EncoderSampleSlots& outSlots)
{
    if (m_Pool == nullptr || !m_Pool->ShouldAttachSamples())
        return false;
    if (!m_Pool->AllocateEncoderSampleSlots(splitStages, outSlots))
    {
        // Out of sample budget: the pending queries stay unresolved this frame.
        m_Pending.clear();
        return false;
    }
    for (const PendingSpanBegin& pending : m_Pending)
        m_Pool->BindQueryToSample(pending.Query, outSlots.Start);
    m_Pending.clear();
    m_OpenStart = outSlots.Start;
    m_OpenEnd = outSlots.End;
    return true;
}

void MetalEncoderTimestamps::LatchEncoderEnd()
{
    if (m_OpenEnd != UINT32_MAX)
    {
        m_LastEnd = m_OpenEnd;
        m_OpenEnd = UINT32_MAX;
    }
    m_OpenStart = UINT32_MAX;
}

void MetalEncoderTimestamps::Flush()
{
    if (m_Pool == nullptr || m_Pending.empty())
        return;
    // A span left open at the end got no encoder: it measures zero, not the tail of the last encoder.
    if (m_LastEnd != UINT32_MAX)
    {
        for (const PendingSpanBegin& pending : m_Pending)
            m_Pool->BindQueryToSample(pending.Query, m_LastEnd);
    }
    m_Pending.clear();
}

} // namespace GameEngine::Rendering
