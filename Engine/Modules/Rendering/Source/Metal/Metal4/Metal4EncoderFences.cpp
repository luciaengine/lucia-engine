#include "Metal4EncoderFences.h"

#include "Metal4Context.h"
#include "Metal4Recording.h"
#include "Metal4Support.h"

#include "Rendering/Core/BarrierMapping.h"
#include "Rendering/Core/CommandList.h"

#include <algorithm>

namespace GameEngine::Rendering
{

namespace
{
// Buffers and textures come from separate handle pools; the low bit keeps their keys apart.
constexpr uint32_t kIndexShift = 9;
constexpr uint32_t kGenerationShift = 1;
constexpr uint64_t kTextureBit = 1;

uint64_t BufferKey(BufferHandle buffer)
{
    return (buffer.Index() << kIndexShift) | (static_cast<uint64_t>(buffer.Generation()) << kGenerationShift);
}

uint64_t TextureKey(TextureHandle texture)
{
    return (texture.Index() << kIndexShift) | (static_cast<uint64_t>(texture.Generation()) << kGenerationShift) |
           kTextureBit;
}

void AppendEncoder(std::vector<uint32_t>& encoders, uint32_t encoder)
{
    if (!encoders.empty() && encoders.back() == encoder)
        return;
    if (std::find(encoders.begin(), encoders.end(), encoder) == encoders.end())
        encoders.push_back(encoder);
}
} // namespace

Metal4EncoderFences::Metal4EncoderFences(Metal4Context& context) : m_Context(context) {}

void Metal4EncoderFences::Begin(Metal4Recording& recording)
{
    m_Recording = &recording;
    m_OpenEncoder = kNoEncoder;
    m_Users.Clear();
    m_ActiveUses.clear();
    m_WaitedIndices.clear();
    m_FlushSeq = 0;
    std::fill(m_WaitedStamp.begin(), m_WaitedStamp.end(), 0u);
    m_CurrentEncoderWaitCount = 0;
    m_TotalFenceWaits = 0;
    m_PassScoped = false;
    m_CommandsSinceBarrier = false;
    m_CommandsInList = false;
}

void Metal4EncoderFences::EndList(MTL4::CommandBuffer* commandBuffer)
{
    if (m_Recording != nullptr && commandBuffer != nullptr)
    {
        if (MTL4::ComputeCommandEncoder* encoder = commandBuffer->computeCommandEncoder())
        {
            // A producer barrier holds every later encoder of the queue, of any list, until the
            // encoders of this list complete.
            encoder->barrierAfterStages(MTL::StageAll, MTL::StageAll, MTL4::VisibilityOptionDevice);
            encoder->endEncoding();
        }
    }
    m_Recording = nullptr;
    m_OpenEncoder = kNoEncoder;
    m_ActiveUses.clear();
    m_PassScoped = false;
    m_CommandsSinceBarrier = false;
}

uint64_t Metal4EncoderFences::KeyOf(const ResourceBarrier& barrier)
{
    return barrier.type == ResourceBarrier::Texture ? TextureKey(barrier.textureHandle) : BufferKey(barrier.bufferHandle);
}

uint64_t Metal4EncoderFences::KeyOf(const CommandList::PassResourceUse& use)
{
    return use.IsTexture ? TextureKey(use.Texture) : BufferKey(use.Buffer);
}

void Metal4EncoderFences::RecordWrite(BufferHandle buffer)
{
    RecordWrite(BufferKey(buffer));
}

void Metal4EncoderFences::RecordWrite(TextureHandle texture)
{
    RecordWrite(TextureKey(texture));
}

void Metal4EncoderFences::RecordWrite(uint64_t key)
{
    if (m_Recording == nullptr || m_OpenEncoder == kNoEncoder)
        return;
    AppendEncoder(m_Users.GetOrInsert(key).Writers, m_OpenEncoder);
}

Metal4EncoderFences::ActiveUse Metal4EncoderFences::MakeActiveUse(uint64_t key, MTL::Stages stages, bool writes,
                                                                      bool& outHasRecordedWriter)
{
    ActiveUse use{key, stages, writes, false, {}, kNoEncoder};
    Users* users = m_Users.Find(key);
    outHasRecordedWriter = users != nullptr && !users->Writers.empty();
    use.HasRecordedWriter = outHasRecordedWriter;
    if (users != nullptr)
    {
        use.WaitOn = users->Writers;
        if (writes)
        {
            // Every writer of the new phase waits for all earlier users, so later work needs only
            // the new writers.
            use.WaitOn.insert(use.WaitOn.end(), users->Readers.begin(), users->Readers.end());
            users->Writers.clear();
            users->Readers.clear();
        }
    }
    return use;
}

void Metal4EncoderFences::BeginPassUses(const CommandList::PassResourceUse* uses, size_t count)
{
    if (m_Recording == nullptr)
        return;
    m_PassScoped = true;
    m_CommandsSinceBarrier = false;
    m_ActiveUses.clear();
    if (uses == nullptr || count == 0)
        return;

    // Deduplicate multi-access declarations for one resource within the pass before consuming Users.
    for (size_t i = 0; i < count; ++i)
    {
        const CommandList::PassResourceUse& u = uses[i];
        const MTL::Stages stages = Metal4StagesForEngineMask(u.DstStageMask);
        if (stages == 0)
            continue;
        const uint64_t key = KeyOf(u);
        auto existing = std::find_if(m_ActiveUses.begin(), m_ActiveUses.end(),
                                     [key](const ActiveUse& entry) { return entry.Key == key; });
        if (existing != m_ActiveUses.end())
        {
            existing->Stages |= stages;
            existing->Writes |= u.Writes;
        }
        else
        {
            m_ActiveUses.push_back({key, stages, u.Writes, false, {}, kNoEncoder});
        }
    }

    for (ActiveUse& use : m_ActiveUses)
    {
        bool hasRecordedWriter = false;
        ActiveUse resolved = MakeActiveUse(use.Key, use.Stages, use.Writes, hasRecordedWriter);
        use.HasRecordedWriter = hasRecordedWriter;
        use.WaitOn = std::move(resolved.WaitOn);
    }
}

void Metal4EncoderFences::EndPassUses()
{
    m_ActiveUses.clear();
    m_PassScoped = false;
    m_CommandsSinceBarrier = false;
}

bool Metal4EncoderFences::Order(const ResourceBarrier& barrier, MTL::Stages destinationStages)
{
    if (m_Recording == nullptr || barrier.type == ResourceBarrier::Memory)
        return false;
    const uint64_t key = KeyOf(barrier);
    const bool writes = Metal4BarrierDestinationWrites(barrier);

    if (m_PassScoped)
    {
        auto existing = std::find_if(m_ActiveUses.begin(), m_ActiveUses.end(),
                                     [key](const ActiveUse& entry) { return entry.Key == key; });
        if (existing != m_ActiveUses.end() && existing->LastEncoder == kNoEncoder)
        {
            existing->Stages |= destinationStages;
            if (writes && !existing->Writes)
            {
                existing->Writes = true;
                if (Users* users = m_Users.Find(key))
                {
                    existing->WaitOn.insert(existing->WaitOn.end(), users->Readers.begin(), users->Readers.end());
                    users->Writers.clear();
                    users->Readers.clear();
                }
            }
            const bool unrecordedWriter =
                m_CommandsInList && Metal4BarrierSourceWrites(barrier) && !existing->HasRecordedWriter;
            return !unrecordedWriter;
        }
    }
    else if (m_CommandsSinceBarrier)
    {
        m_ActiveUses.clear();
        m_CommandsSinceBarrier = false;
    }

    std::erase_if(m_ActiveUses, [key](const ActiveUse& use) { return use.Key == key; });
    bool hasRecordedWriter = false;
    ActiveUse use = MakeActiveUse(key, destinationStages, writes, hasRecordedWriter);
    const bool unrecordedWriter = m_CommandsInList && Metal4BarrierSourceWrites(barrier) && !hasRecordedWriter;
    m_ActiveUses.push_back(std::move(use));
    return !unrecordedWriter;
}

void Metal4EncoderFences::BeginEncoder()
{
    if (m_Recording == nullptr)
        return;
    m_OpenEncoder = static_cast<uint32_t>(m_Recording->EncoderFences.size());
    m_CurrentEncoderWaitCount = 0;
    m_Recording->EncoderFences.push_back(m_Context.AcquireFence());
}

void Metal4EncoderFences::EndEncoder(MTL4::CommandEncoder* encoder, MTL::Stages encoderStages)
{
    if (m_Recording == nullptr || m_OpenEncoder == kNoEncoder)
        return;
    if (MTL::Fence* fence = m_Recording->EncoderFences[m_OpenEncoder])
        encoder->updateFence(fence, encoderStages);
    m_OpenEncoder = kNoEncoder;
}

void Metal4EncoderFences::AddUser(const ActiveUse& use)
{
    Users& users = m_Users.GetOrInsert(use.Key);
    AppendEncoder(use.Writes ? users.Writers : users.Readers, m_OpenEncoder);
}

void Metal4EncoderFences::Flush(MTL4::CommandEncoder* encoder, MTL::Stages encoderStages)
{
    if (m_Recording == nullptr || m_OpenEncoder == kNoEncoder)
        return;
    if (!m_PassScoped)
        m_CommandsSinceBarrier = true;
    m_CommandsInList = true;
    MTL::Stages sameEncoderStages = 0;
    const size_t encoderCount = m_Recording->EncoderFences.size();
    if (m_WaitedStamp.size() < encoderCount)
    {
        m_WaitedStamp.resize(encoderCount, 0u);
        m_WaitedStages.resize(encoderCount, 0);
    }
    ++m_FlushSeq;
    if (m_FlushSeq == 0)
    {
        std::fill(m_WaitedStamp.begin(), m_WaitedStamp.end(), 0u);
        m_FlushSeq = 1;
    }
    m_WaitedIndices.clear();
    for (ActiveUse& use : m_ActiveUses)
    {
        const MTL::Stages before = use.Stages & encoderStages;
        if (before == 0 || use.LastEncoder == m_OpenEncoder)
            continue;
        use.LastEncoder = m_OpenEncoder;
        AddUser(use);
        for (uint32_t waitOn : use.WaitOn)
        {
            if (waitOn == m_OpenEncoder)
            {
                sameEncoderStages |= before;
                continue;
            }
            if (m_WaitedStamp[waitOn] != m_FlushSeq)
            {
                m_WaitedStamp[waitOn] = m_FlushSeq;
                m_WaitedStages[waitOn] = before;
                m_WaitedIndices.push_back(waitOn);
            }
            else
            {
                m_WaitedStages[waitOn] |= before;
            }
        }
    }
    uint32_t waits = 0;
    for (uint32_t waitOn : m_WaitedIndices)
    {
        if (MTL::Fence* fence = m_Recording->EncoderFences[waitOn])
        {
            encoder->waitForFence(fence, m_WaitedStages[waitOn]);
            ++waits;
        }
    }
    m_CurrentEncoderWaitCount += waits;
    m_TotalFenceWaits += waits;
    // An earlier command of this encoder used the resource: its own fence does not cover it.
    if (sameEncoderStages != 0)
        encoder->barrierAfterEncoderStages(encoderStages, sameEncoderStages, MTL4::VisibilityOptionDevice);
}

} // namespace GameEngine::Rendering
