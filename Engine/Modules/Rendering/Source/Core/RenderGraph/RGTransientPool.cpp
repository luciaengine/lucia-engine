#include "Rendering/Core/RenderGraph/RGTransientPool.h"

#include "Rendering/Core/RenderGraph/RGRealize.h"

#include <algorithm>
#include <cassert>

namespace GameEngine::Rendering::RenderGraph
{

RGTransientPool::~RGTransientPool()
{
    for (const TexEntry& e : m_Textures)
        m_Device->DestroyTexture(e.Handle);
    for (const BufEntry& e : m_Buffers)
        m_Device->DestroyBuffer(e.Handle);
}

TextureHandle RGTransientPool::AcquireTexture(const TextureDesc& desc, uint64_t frameIndex)
{
    for (TexEntry& e : m_Textures)
    {
        if (!e.InUse && DescEqual(e.Desc, desc))
        {
            e.InUse = true;
            e.LastUsedFrame = frameIndex;
            ++m_Hits;
            return e.Handle;
        }
    }
    TextureHandle h = m_Device->CreateTexture(desc);
    if (!h.IsValid())
    {
        const size_t poolSize = m_Textures.size() + m_Buffers.size();
        EvictIdle(frameIndex, 0);
        if (m_Textures.size() + m_Buffers.size() == poolSize)
            return h;
        h = m_Device->CreateTexture(desc);
        if (!h.IsValid())
            return h;
    }
    TexEntry& entry = m_Textures.emplace_back(TexEntry{h, desc, EstimateBytes(desc), frameIndex, true});
    entry.Desc.debugName = nullptr; // the name text lives only until the next frame
    ++m_Allocs;
    return h;
}

BufferHandle RGTransientPool::AcquireBuffer(const BufferDesc& desc, uint64_t frameIndex)
{
    for (BufEntry& e : m_Buffers)
    {
        if (!e.InUse && DescEqual(e.Desc, desc))
        {
            e.InUse = true;
            e.LastUsedFrame = frameIndex;
            ++m_Hits;
            return e.Handle;
        }
    }
    const BufferHandle h = m_Device->CreateBuffer(desc);
    if (!h.IsValid())
        return h;
    BufEntry& entry = m_Buffers.emplace_back(BufEntry{h, desc, EstimateBytes(desc), frameIndex, true});
    entry.Desc.debugName = nullptr; // the name text lives only until the next frame
    ++m_Allocs;
    return h;
}

void RGTransientPool::ReleaseFrame(uint64_t frameIndex, std::span<const IDevice::GpuSyncToken> submissions)
{
    const auto belongsToFrame = [frameIndex](const auto& entry)
    {
        return entry.InUse && entry.RetirementId == 0 && entry.LastUsedFrame == frameIndex;
    };
    if (m_Device->DebugFillsNewResourcesWithNaN() ||
        std::ranges::any_of(submissions, [](const auto& token) { return !token.IsValid(); }))
    {
        // Debug fill needs a fresh resource. A failed timeline also prevents reuse.
        std::erase_if(m_Textures, [this, &belongsToFrame](const TexEntry& entry)
        {
            if (!belongsToFrame(entry))
                return false;
            m_Device->DestroyTexture(entry.Handle);
            return true;
        });
        std::erase_if(m_Buffers, [this, &belongsToFrame](const BufEntry& entry)
        {
            if (!belongsToFrame(entry))
                return false;
            m_Device->DestroyBuffer(entry.Handle);
            return true;
        });
        return;
    }

    uint64_t retirementId = 0;
    const auto release = [this, &belongsToFrame, &retirementId, submissions](auto& entry)
    {
        if (!belongsToFrame(entry))
            return;
        if (submissions.empty())
        {
            entry.InUse = false;
            return;
        }
        if (retirementId == 0)
        {
            assert(submissions.size() <= kQueueCount);
            retirementId = ++m_NextRetirementId;
            RetiredFrame& retirement = m_RetiredFrames.emplace_back(RetiredFrame{retirementId});
            std::ranges::copy(submissions, retirement.Submissions.begin());
        }
        entry.RetirementId = retirementId;
    };
    std::ranges::for_each(m_Textures, release);
    std::ranges::for_each(m_Buffers, release);
}

void RGTransientPool::ReclaimCompleted()
{
    std::erase_if(m_RetiredFrames, [this](const RetiredFrame& retirement)
    {
        const auto completed = [this](const IDevice::GpuSyncToken& token)
        {
            return !token.IsValid() || m_Device->QueryGpuSyncToken(token) == IDevice::GpuSyncStatus::Complete;
        };
        if (!std::ranges::all_of(retirement.Submissions, completed))
            return false;
        const auto reclaim = [&retirement](auto& entry)
        {
            if (entry.RetirementId == retirement.Id)
            {
                entry.RetirementId = 0;
                entry.InUse = false;
            }
        };
        std::ranges::for_each(m_Textures, reclaim);
        std::ranges::for_each(m_Buffers, reclaim);
        return true;
    });
}

void RGTransientPool::SetBudgetBytes(uint64_t textureBudget, uint64_t bufferBudget)
{
    m_TextureBudget = textureBudget;
    m_BufferBudget = bufferBudget;
}

uint64_t RGTransientPool::TextureBytesInPool() const
{
    uint64_t total = 0;
    for (const TexEntry& e : m_Textures)
        total += e.Bytes;
    return total;
}

uint64_t RGTransientPool::BufferBytesInPool() const
{
    uint64_t total = 0;
    for (const BufEntry& e : m_Buffers)
        total += e.Bytes;
    return total;
}

namespace
{
// Erase free entries idle beyond maxIdleFrames, then (if budget>0) evict the
// least-recently-used free entries until total bytes <= budget. In-use entries
// are never evicted. Destroy is routed through `destroy`.
template <class Entry, class DestroyFn>
void EvictVector(std::vector<Entry>& entries, uint64_t frameIndex, uint64_t maxIdleFrames,
                 uint64_t budget, DestroyFn destroy)
{
    auto idle = [&](const Entry& e)
    { return !e.InUse && (frameIndex - e.LastUsedFrame) > maxIdleFrames; };
    for (Entry& e : entries)
        if (idle(e))
            destroy(e.Handle);
    entries.erase(std::remove_if(entries.begin(), entries.end(), idle), entries.end());

    if (budget == 0)
        return;

    uint64_t total = 0;
    for (const Entry& e : entries)
        total += e.Bytes;
    if (total <= budget)
        return;

    std::vector<size_t> freeIdx;
    for (size_t i = 0; i < entries.size(); ++i)
        if (!entries[i].InUse)
            freeIdx.push_back(i);
    std::sort(freeIdx.begin(), freeIdx.end(),
              [&](size_t a, size_t b) { return entries[a].LastUsedFrame < entries[b].LastUsedFrame; });

    std::vector<uint8_t> drop(entries.size(), 0);
    for (size_t i : freeIdx)
    {
        if (total <= budget)
            break;
        drop[i] = 1;
        total -= entries[i].Bytes;
        destroy(entries[i].Handle);
    }
    size_t w = 0;
    for (size_t i = 0; i < entries.size(); ++i)
        if (!drop[i])
            entries[w++] = entries[i];
    entries.resize(w);
}
} // namespace

void RGTransientPool::EvictIdle(uint64_t frameIndex, uint64_t maxIdleFrames)
{
    EvictVector(m_Textures, frameIndex, maxIdleFrames, m_TextureBudget,
                [this](TextureHandle h) { m_Device->DestroyTexture(h); });
    EvictVector(m_Buffers, frameIndex, maxIdleFrames, m_BufferBudget,
                [this](BufferHandle h) { m_Device->DestroyBuffer(h); });
}

} // namespace GameEngine::Rendering::RenderGraph
