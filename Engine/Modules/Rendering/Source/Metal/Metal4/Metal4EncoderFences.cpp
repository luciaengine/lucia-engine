#include "Metal4EncoderFences.h"

#include "Metal4Context.h"
#include "Metal4Recording.h"
#include "Metal4Support.h"

#include "Rendering/Core/BarrierMapping.h"
#include "Rendering/Core/CommandList.h"
#include "Platform/Environment.h"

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
    if (std::find(encoders.begin(), encoders.end(), encoder) == encoders.end())
        encoders.push_back(encoder);
}
} // namespace

Metal4EncoderFences::Metal4EncoderFences(Metal4Context& context)
    : m_Context(context)
    , m_DisableFences(Platform::EnvironmentSwitchEnabled("GE_METAL_DISABLE_ENCODER_FENCES", false))
{
}

void Metal4EncoderFences::Begin(Metal4Recording& recording)
{
    m_Recording = &recording;
    m_OpenEncoder = kNoEncoder;
    m_Users.Clear();
    m_ActiveUses.clear();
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
}

uint64_t Metal4EncoderFences::KeyOf(const ResourceBarrier& barrier)
{
    return barrier.type == ResourceBarrier::Texture ? TextureKey(barrier.textureHandle) : BufferKey(barrier.bufferHandle);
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

bool Metal4EncoderFences::Order(const ResourceBarrier& barrier, MTL::Stages destinationStages)
{
    if (m_Recording == nullptr || barrier.type == ResourceBarrier::Memory)
        return false;
    if (m_DisableFences)
        // No fence orders a barrier; only a queue barrier covers a write whose
        // encoder overlap the implicit order of the command buffer does not fix.
        return !Metal4BarrierSourceWrites(barrier);
    // The first barrier after commands begins the next pass: the phases of the earlier pass end.
    if (m_CommandsSinceBarrier)
    {
        m_ActiveUses.clear();
        m_CommandsSinceBarrier = false;
    }
    const uint64_t key = KeyOf(barrier);
    std::erase_if(m_ActiveUses, [key](const ActiveUse& use) { return use.Key == key; });

    const bool writes = Metal4BarrierDestinationWrites(barrier);
    ActiveUse use{key, destinationStages, writes, {}, kNoEncoder};
    Users* users = m_Users.Find(key);
    // A writer that this list did not record: only a queue barrier is sure to cover it.
    const bool unrecordedWriter =
        m_CommandsInList && Metal4BarrierSourceWrites(barrier) && (users == nullptr || users->Writers.empty());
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
    m_ActiveUses.push_back(std::move(use));

    return !unrecordedWriter;
}

void Metal4EncoderFences::BeginEncoder()
{
    if (m_Recording == nullptr || m_DisableFences)
        return;
    m_OpenEncoder = static_cast<uint32_t>(m_Recording->EncoderFences.size());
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
    m_CommandsSinceBarrier = true;
    m_CommandsInList = true;
    MTL::Stages sameEncoderStages = 0;
    m_WaitedFences.clear();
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
            MTL::Fence* fence = m_Recording->EncoderFences[waitOn];
            auto waited = std::find_if(m_WaitedFences.begin(), m_WaitedFences.end(),
                                       [fence](const WaitedFence& entry) { return entry.Fence == fence; });
            if (waited == m_WaitedFences.end())
                m_WaitedFences.push_back({fence, before});
            else
                waited->Stages |= before;
        }
    }
    for (const WaitedFence& waited : m_WaitedFences)
        encoder->waitForFence(waited.Fence, waited.Stages);
    // An earlier command of this encoder used the resource: its own fence does not cover it.
    if (sameEncoderStages != 0)
        encoder->barrierAfterEncoderStages(encoderStages, sameEncoderStages, MTL4::VisibilityOptionNone);
}

} // namespace GameEngine::Rendering
