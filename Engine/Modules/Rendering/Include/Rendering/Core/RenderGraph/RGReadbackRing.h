#pragma once

#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/RenderGraph/RGFrame.h" // pending keys use RGFrame identity
#include "Types/InlineVector.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace GameEngine::Rendering::RenderGraph
{

/// Controls whether a new write may replace an unread result.
enum class RGReadbackRetention : uint8_t
{
    SupersedeUnread,
    PreserveUnread
};

// GPU->CPU readback ring: N host-readable buffers written on rotating slots by
// a copy pass or a storage-writing dispatch, read back once the writing frames'
// submissions have provably completed. Centralizes the machinery every
// hand-rolled readback re-derived (slot rotation, completion tracking, and the
// payload metadata stamped at schedule time — tile origin/size — that must
// travel WITH the data).
//
// Completion contract: each BeginWrite registers a pending keyed by the
// declaring frame's identity; the frame's post-submit stamp
// (OnFrameSubmitted) attaches the submission's timeline-semaphore token;
// JoinWrite adds a later frame as a writer, and a slot becomes readable when
// every writer's token has signaled. Any write cadence is
// valid — sparse, bursty, or quiescent-with-gaps — there is no warmup window
// and nothing to reset. Size the ring to frames-in-flight + 2 so a reused
// slot's previous write has always retired.
// The owner serializes reservation, recording, submission and mapping calls.
// Mapped data belongs to the ring and is valid until Unmap or Destroy.
//
// An owner that writes one slot per app frame also calls
// SettlePreviousAppFrame at the start of the next app frame. Only a frame that
// called BeginWrite or JoinWrite for a slot may record into that slot.
template <class Payload>
class RGReadbackRing
{
  public:
    // Slots past the frames in flight, so a reused slot's previous write has
    // always retired: Init with GetFramesInFlight() + this.
    static constexpr uint32_t kSlotsPastFramesInFlight = 2u;

    // `desc.size` is the per-slot byte size; the desc is the caller's contract
    // with how slots are WRITTEN — TransferDst for a copy-pass readback, plus
    // Storage when a compute dispatch writes slots directly. The memory class
    // is Readback either way: every slot is mapped and copied out on the CPU
    // frame path, and Readback is the class that asks for a host-cached type.
    // Upload asks for write-combined memory, which is far slower to read and
    // can resolve into BAR VRAM. The class never constrained vkUsage — that is
    // built from BufferDesc::usage — so Storage and Readback compose on the
    // native backends. WebGPU is the exception: MapRead composes with CopyDst
    // and nothing else, so a Storage slot cannot be the buffer the CPU maps.
    // Where the device reports !supportsMappableStorageBuffers the ring splits
    // each slot in two — a device-local buffer the dispatch writes, and the
    // mappable slot RecordResolve copies it into. Callers see one handle from
    // BeginWrite on every backend. The ring only owns rotation, completion,
    // and payload carriage. Creates `count` slots; false on any failure (the
    // ring is Destroyed and left uninitialized).
    bool Init(IDevice* device, const BufferDesc& desc, uint32_t count,
              RGReadbackRetention retention = RGReadbackRetention::SupersedeUnread)
    {
        Destroy(device);
        if (!device || count == 0)
            return false;
        m_Device = device;
        m_Retention = retention;

        const bool splitSlots =
            (desc.usage & static_cast<uint32_t>(BufferUsage::Storage)) != 0
            && !device->GetCapabilities().supportsMappableStorageBuffers;

        BufferDesc readDesc = desc;
        BufferDesc writeDesc = desc;
        const std::string writeName =
            std::string(desc.debugName ? desc.debugName : "RGReadbackRing") + ".Write";
        if (splitSlots)
        {
            // The mappable half only ever receives a copy.
            readDesc.usage = static_cast<uint32_t>(BufferUsage::TransferDst);
            writeDesc.usage = desc.usage | static_cast<uint32_t>(BufferUsage::TransferSrc);
            writeDesc.memoryUsage = BufferMemoryUsage::DeviceLocal;
            writeDesc.flags = BufferCreateFlags::None;
            writeDesc.debugName = writeName.c_str();
        }

        m_Buffers.resize(count);
        if (splitSlots)
            m_WriteBuffers.resize(count);
        for (uint32_t i = 0; i < count; ++i)
        {
            m_Buffers[i] = device->CreateBuffer(readDesc);
            const bool writeOk =
                !splitSlots || (m_WriteBuffers[i] = device->CreateBuffer(writeDesc)).IsValid();
            if (!m_Buffers[i].IsValid() || !writeOk)
            {
                Destroy(device);
                return false;
            }
        }
        m_Count = count;
        m_SlotBytes = desc.size;
        return true;
    }

    void Destroy(IDevice* device)
    {
        if (device)
        {
            for (auto& b : m_Buffers)
            {
                if (b.IsValid())
                    device->DestroyBuffer(b);
            }
            for (auto& b : m_WriteBuffers)
            {
                if (b.IsValid())
                    device->DestroyBuffer(b);
            }
        }
        m_Buffers.clear();
        m_WriteBuffers.clear();
        m_Pending.clear();
        m_Count = 0;
        m_SlotBytes = 0;
        m_NextSlot = 0;
        m_MappedSlot = UINT32_MAX; // a stale index must not survive re-Init
    }

    bool IsInitialized() const { return m_Count != 0; }
    // True when each slot is a written buffer plus a separate mappable one
    // (see Init). Callers never need this — RecordResolve covers both shapes —
    // but a test asserting the split happened does.
    bool SlotsAreSplit() const { return !m_WriteBuffers.empty(); }
    uint32_t Count() const { return m_Count; }
    uint64_t SlotBytes() const { return m_SlotBytes; }

    /// Registers a write that the caller guarantees will record in this frame.
    /// SupersedeUnread permits slot reuse; PreserveUnread applies backpressure.
    /// Use ReserveWrite when preparation can succeed without recording the write.
    BufferHandle BeginWrite(const RGFrame& frame, const Payload& payload)
    {
        uint64_t reservation = 0;
        const auto output = ReserveWrite(frame, payload, reservation);
        if (output.IsValid())
            MarkRecorded(output, reservation);
        return output;
    }

    /// Reserves a slot without publishing it; returns an invalid handle when full.
    /// Confirm its reservation with MarkRecorded only after the GPU write records.
    BufferHandle ReserveWrite(const RGFrame& frame, const Payload& payload, uint64_t& reservation);

    /// Confirms the matching reservation after its dispatch or copy records.
    /// Returns false for a canceled, replaced or submitted reservation.
    bool MarkRecorded(BufferHandle output, uint64_t reservation)
    {
        for (auto& pending : m_Pending)
        {
            if (pending.Reservation == reservation && WriteHandle(pending.Slot) == output)
            {
                const bool anyStamped = std::any_of(pending.Writers.begin(), pending.Writers.end(),
                                                    [](const Writer& w) { return w.Stamped; });
                if (anyStamped)
                    return false;
                for (Writer& w : pending.Writers)
                    w.Recorded = true;
                return true;
            }
        }
        return false;
    }

    /// Tests whether this frame incarnation still owns the unsubmitted reservation.
    bool HasPendingWrite(const RGFrame& frame, BufferHandle output, uint64_t reservation) const
    {
        for (const auto& pending : m_Pending)
        {
            if (pending.Reservation != reservation || !(WriteHandle(pending.Slot) == output))
                continue;
            for (const Writer& w : pending.Writers)
            {
                if (!w.Stamped && w.FrameKey == &frame && w.FrameIndex == frame.FrameIndex())
                    return true;
            }
        }
        return false;
    }

    /// Cancels this frame incarnation's reservations without discarding submitted results.
    void CancelUnsubmitted(const RGFrame& frame)
    {
        for (auto it = m_Pending.begin(); it != m_Pending.end();)
        {
            if (std::ranges::any_of(it->Writers, [&](const Writer& w)
                    { return !w.Stamped && w.FrameKey == &frame && w.FrameIndex == frame.FrameIndex(); }))
            {
                decltype(it->Writers) kept;
                for (const Writer& w : it->Writers)
                {
                    if (!(!w.Stamped && w.FrameKey == &frame && w.FrameIndex == frame.FrameIndex()))
                        kept.PushBack(w);
                }
                it->Writers = std::move(kept);
            }
            if (it->Writers.Empty())
                it = m_Pending.erase(it);
            else
                ++it;
        }
    }

    /// Adds `frame` to the writers of the slot `writeHandle` names; call it before `frame` records into
    /// that slot. The slot is readable only after every writer's submission has completed. Same thread
    /// and app frame as BeginWrite: SettlePreviousAppFrame drops the slot if a writer did not submit.
    void JoinWrite(const RGFrame& frame, BufferHandle writeHandle);

    // Record the slot's GPU-side resolve into the mappable buffer, after the
    // write and in the same pass, with the handle BeginWrite returned. A no-op
    // where that handle already IS the mappable slot — every backend but
    // WebGPU — so callers record it unconditionally.
    //
    // The slot is left in CopyDest, the state the single-buffer path also
    // leaves behind, so a writer that opens with a transfer fill needs no
    // backend-specific barrier of its own.
    void RecordResolve(CommandList* cl, BufferHandle writeHandle)
    {
        if (!cl || m_WriteBuffers.empty() || !writeHandle.IsValid())
            return;
        for (uint32_t i = 0; i < m_Count; ++i)
        {
            if (!(m_WriteBuffers[i] == writeHandle))
                continue;
            cl->Barrier(ResourceBarrier::CreateBufferBarrier(
                m_WriteBuffers[i], ResourceState::UnorderedAccess, ResourceState::CopySource));
            cl->CopyBuffer(m_WriteBuffers[i], m_Buffers[i], m_SlotBytes);
            cl->Barrier(ResourceBarrier::CreateBufferBarrier(
                m_WriteBuffers[i], ResourceState::CopySource, ResourceState::CopyDest));
            return;
        }
    }

    // Stamp this frame's writes with its submission token. A pending that this
    // stream wrote in a declare that died before submit (the frame was
    // re-begun) is dropped — that copy never recorded. Other streams' writes
    // are left for their own submit.
    void OnFrameSubmitted(const RGFrame& frame, const IDevice::GpuSyncToken& token);

    // For an owner that writes one slot per app frame, at the start of the next
    // app frame: drops a pending that one of its writers did not submit, and makes a
    // write stamped without a token complete once IsPreviousFrameGraphicsComplete.
    void SettlePreviousAppFrame();

    // Drop every pending (stamped or not) without touching the buffers: the
    // owner invalidated the data contract (retarget, settings toggle), so
    // results in flight must not resolve as fresh afterwards.
    void DropPendings() { m_Pending.clear(); }

    // A frame stream is dying (window closed): purge its UNSTAMPED pendings.
    // Left alone, a heap-recycled RGFrame at the same address whose first
    // submitted index coincides would falsely stamp them with a token for a
    // submission that never recorded the write (per-window indices restart at
    // 0 and abandoned declares burn indices, so small-integer collisions are
    // reachable). Stamped pendings keep: their token came from a real
    // submission that did record, and identity is never consulted again.
    void OnFrameStreamRetired(const RGFrame& frame)
    {
        for (auto it = m_Pending.begin(); it != m_Pending.end();)
        {
            const bool unstampedWriter =
                std::any_of(it->Writers.begin(), it->Writers.end(),
                            [&frame](const Writer& w) { return w.FrameKey == &frame && !w.Stamped; });
            if (unstampedWriter)
                it = m_Pending.erase(it);
            else
                ++it;
        }
    }

    // Map the NEWEST slot whose token has signaled; older ready slots are
    // superseded and dropped. Null when nothing is ready. The caller copies
    // out and calls Unmap before touching the ring again.
    const void* MapNewestReady(IDevice* device, Payload* outPayload)
    {
        if (!device || m_Count == 0)
            return nullptr;
        size_t readyIdx = m_Pending.size();
        for (size_t i = m_Pending.size(); i-- > 0;)
        {
            const PendingSlot& p = m_Pending[i];
            const bool newestFound = readyIdx != m_Pending.size();
            const bool mapInFlight = device->IsBufferMapBusy(m_Buffers[p.Slot]);
            // Past the newest ready slot only an in-flight map can still win.
            if (newestFound && !mapInFlight)
                continue;
            if (!IsReadable(*device, p))
                continue;
            readyIdx = i;
            if (mapInFlight)
                break;
        }
        if (readyIdx == m_Pending.size())
            return nullptr;
        return MapReadySlot(device, readyIdx, outPayload, true);
    }

    // Map the OLDEST pending when it is readable, and consume it. Null when no
    // pending exists or the oldest one is not readable yet. For an owner that
    // must apply every completed write in order, where MapNewestReady would
    // drop the older ones. The caller copies out and calls Unmap before
    // touching the ring again.
    const void* MapOldestReady(IDevice* device, Payload* outPayload)
    {
        if (!device || m_Count == 0 || m_Pending.empty() || !IsReadable(*device, m_Pending.front()))
            return nullptr;
        return MapReadySlot(device, 0, outPayload, false);
    }

    void Unmap(IDevice* device)
    {
        if (!device || m_Count == 0 || m_MappedSlot >= m_Count)
            return;
        device->UnmapBuffer(m_Buffers[m_MappedSlot]);
        m_MappedSlot = UINT32_MAX;
    }

  private:
    // One frame that records into a slot, and the submission that runs its write.
    struct Writer
    {
        const RGFrame* FrameKey = nullptr;
        uint64_t FrameIndex = 0;
        IDevice::GpuSyncToken Token{};
        bool Stamped = false;
        bool Recorded = false;
        // Stamped without a token, and the newest graphics submission has completed since.
        bool CompleteWithoutToken = false;
    };

    // The Player writes a slot from one frame stream; the editor's main window and one floating view make two.
    // A third writer moves the list to the heap.
    static constexpr std::size_t kInlineWriters = 2u;

    struct PendingSlot
    {
        uint32_t Slot = 0;
        // The frame that called BeginWrite, then each frame that called JoinWrite.
        InlineVector<Writer, kInlineWriters> Writers;
        Payload Data{};
        uint64_t Reservation = 0;
    };

    const void* MapReadySlot(IDevice* device, size_t index, Payload* outPayload,
                             bool supersedeOlder)
    {
        const PendingSlot ready = m_Pending[index];
        void* mapped = device->MapBuffer(m_Buffers[ready.Slot]);
        if (!mapped)
            return nullptr;
        if (outPayload)
            *outPayload = ready.Data;
        m_MappedSlot = ready.Slot;
        if (supersedeOlder)
            m_Pending.erase(m_Pending.begin(), m_Pending.begin() + index + 1);
        else
            m_Pending.erase(m_Pending.begin() + index);
        return mapped;
    }

    // Complete only: a write stamped with a token that carries no completion
    // information (Unknown) is not complete — mapping its slot would hand back
    // a buffer the GPU may still be writing.
    static bool IsWriteComplete(const IDevice& device, const Writer& w)
    {
        return w.Stamped && w.Recorded
               && (w.CompleteWithoutToken
                   || device.QueryGpuSyncToken(w.Token) == IDevice::GpuSyncStatus::Complete);
    }

    static bool IsReadable(const IDevice& device, const PendingSlot& p)
    {
        return !p.Writers.Empty()
               && std::all_of(p.Writers.begin(), p.Writers.end(),
                              [&device](const Writer& w) { return IsWriteComplete(device, w); });
    }

    BufferHandle WriteHandle(uint32_t slot) const
    {
        return m_WriteBuffers.empty() ? m_Buffers[slot] : m_WriteBuffers[slot];
    }

    std::vector<BufferHandle> m_Buffers;      // mapped by the CPU
    std::vector<BufferHandle> m_WriteBuffers; // empty unless slots are split
    std::vector<PendingSlot> m_Pending;       // registration order == age order
    uint32_t m_Count = 0;
    uint64_t m_SlotBytes = 0;
    uint32_t m_NextSlot = 0;
    IDevice* m_Device = nullptr;
    uint32_t m_MappedSlot = UINT32_MAX;
    RGReadbackRetention m_Retention = RGReadbackRetention::SupersedeUnread;
    uint64_t m_NextReservation = 1;
};

template <class Payload>
BufferHandle RGReadbackRing<Payload>::ReserveWrite(const RGFrame& frame, const Payload& payload,
                                                  uint64_t& reservation)
{
    reservation = 0;
    if (m_Count == 0)
        return {};
    if (m_Retention == RGReadbackRetention::PreserveUnread)
    {
        std::erase_if(m_Pending, [&frame](const PendingSlot& pending)
        {
            return std::any_of(pending.Writers.begin(), pending.Writers.end(),
                               [&frame](const Writer& w)
                               { return !w.Stamped && w.FrameKey == &frame && w.FrameIndex != frame.FrameIndex(); });
        });
        for (const auto& pending : m_Pending)
            if (pending.Slot == m_NextSlot)
                return {};
    }
    const uint32_t slot = m_NextSlot;
    // A slot whose read-map is live or still resolving (web's maps are
    // asynchronous) must not take a new copy: WebGPU fails the whole submit
    // for a mapped buffer. Skipping drops one sample, which every reader of a
    // readback ring already tolerates — that is what a ring is for.
    if (m_Device != nullptr && m_Device->IsBufferMapBusy(m_Buffers[slot]))
        return {};
    m_NextSlot = (m_NextSlot + 1) % m_Count;
    // Drop a still-unread pending on the reused slot: its data is being
    // overwritten before anyone mapped it.
    for (auto it = m_Pending.begin(); it != m_Pending.end();)
    {
        if (it->Slot == slot)
            it = m_Pending.erase(it);
        else
            ++it;
    }
    PendingSlot p{};
    p.Slot = slot;
    p.Writers.PushBack(Writer{&frame, frame.FrameIndex()});
    p.Data = payload;
    p.Reservation = m_NextReservation++;
    if (m_NextReservation == 0)
        ++m_NextReservation;
    reservation = p.Reservation;
    m_Pending.push_back(p);
    return WriteHandle(slot);
}

template <class Payload>
void RGReadbackRing<Payload>::JoinWrite(const RGFrame& frame, BufferHandle writeHandle)
{
    for (PendingSlot& p : m_Pending)
    {
        if (!(WriteHandle(p.Slot) == writeHandle))
            continue;
        for (const Writer& w : p.Writers)
        {
            if (w.FrameKey == &frame && w.FrameIndex == frame.FrameIndex())
                return;
        }
        Writer joined{&frame, frame.FrameIndex()};
        joined.Recorded = true;
        p.Writers.PushBack(joined);
        return;
    }
}

template <class Payload>
void RGReadbackRing<Payload>::OnFrameSubmitted(const RGFrame& frame,
                                               const IDevice::GpuSyncToken& token)
{
    const uint64_t frameIndex = frame.FrameIndex();
    for (auto it = m_Pending.begin(); it != m_Pending.end();)
    {
        bool writeDied = false;
        for (Writer& w : it->Writers)
        {
            // Another stream's write, or one already stamped: leave it.
            if (w.FrameKey != &frame || w.Stamped)
                continue;
            // The frame was re-begun before this incarnation's stamp, or the
            // reservation was never recorded: the declaration cannot publish data.
            // (Dead-STREAM writes don't rely on this mismatch to be purged —
            // OnFrameStreamRetired removes them at window close, before the
            // address can recycle with a colliding index.)
            if (w.FrameIndex != frameIndex || !w.Recorded)
            {
                writeDied = true;
                break;
            }
            w.Token = token;
            w.Stamped = true;
        }
        if (writeDied)
            it = m_Pending.erase(it);
        else
            ++it;
    }
}

template <class Payload>
void RGReadbackRing<Payload>::SettlePreviousAppFrame()
{
    if (m_Device == nullptr)
        return;
    for (auto it = m_Pending.begin(); it != m_Pending.end();)
    {
        bool writerUnsubmitted = false;
        for (Writer& w : it->Writers)
        {
            // Unstamped here: its frame did not submit in its app frame, so that write never ran.
            if (!w.Stamped)
            {
                writerUnsubmitted = true;
                break;
            }
            // Its frame has submitted, so the newest graphics submission covers it.
            if (!w.Token.IsValid() && !w.CompleteWithoutToken)
                w.CompleteWithoutToken = m_Device->IsPreviousFrameGraphicsComplete();
        }
        if (writerUnsubmitted)
            it = m_Pending.erase(it);
        else
            ++it;
    }
}

} // namespace GameEngine::Rendering::RenderGraph
