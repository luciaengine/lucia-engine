#pragma once

#include "MetalQueryPool.h"

#include <cstdint>
#include <vector>

namespace GameEngine::Rendering
{

/// Binds the timestamp queries of one command list to the encoder boundaries that a MetalQueryPool
/// samples. Both Metal command paths use it; they differ only in how an encoder writes its samples.
///
/// A span's begin binds to the start of the first encoder that opens after it, because the encoder
/// that carries the work is not known when the begin is recorded. A span's end binds to the end of
/// the open encoder, else of the last closed one. A span in which no encoder opened binds its begin
/// to the start of the encoder that was already open, or to its own end when it recorded no GPU work.
class MetalEncoderTimestamps
{
  public:
    /// Starts a new command buffer. The pool stays bound.
    void Reset();
    /// Counts one command that needs a GPU encoder.
    void MarkWork() { ++m_WorkMark; }
    void Record(MetalQueryPool& pool, uint32_t queryIndex, TimestampPoint point, bool encoderOpen);
    /// Claims the boundary sample slots of an encoder that opens now and binds the pending span
    /// begins to its start. False when no timestamp is written this frame or the frame slice is full.
    bool ClaimEncoderSlots(bool splitStages, MetalQueryPool::EncoderSampleSlots& outSlots);
    /// The open encoder ended.
    void LatchEncoderEnd();
    /// Recording ended. Spans still open bind to the last boundary.
    void Flush();
    MetalQueryPool* GetPool() const { return m_Pool; }

  private:
    struct PendingSpanBegin
    {
        uint32_t Query = UINT32_MAX;
        uint32_t WorkMark = 0;
    };

    MetalQueryPool* m_Pool = nullptr;
    std::vector<PendingSpanBegin> m_Pending;
    // A span whose mark is unchanged at its end recorded no GPU work.
    uint32_t m_WorkMark = 0;
    uint32_t m_OpenStart = UINT32_MAX;
    uint32_t m_OpenEnd = UINT32_MAX;
    uint32_t m_LastEnd = UINT32_MAX;
};

} // namespace GameEngine::Rendering
