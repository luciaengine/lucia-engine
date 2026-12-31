#include "Metal4Context.h"

#include "Logger/Logger.h"

#include <algorithm>

namespace GameEngine::Rendering
{

namespace
{
constexpr const char* kQueueLabels[] = {"GE Graphics Queue (Metal 4)", "GE Compute Queue (Metal 4)",
                                        "GE Transfer Queue (Metal 4)"};

size_t QueueIndex(IDevice::QueueType queue)
{
    switch (queue)
    {
    case IDevice::QueueType::Compute:
        return 1;
    case IDevice::QueueType::Transfer:
        return 2;
    case IDevice::QueueType::Graphics:
    default:
        return 0;
    }
}
} // namespace

Metal4Context::Metal4Context(MTL::Device* device) : m_Device(device)
{
}

Metal4Context::~Metal4Context()
{
    Shutdown();
    for (MTL4::CommandQueue*& queue : m_Queues)
    {
        if (queue != nullptr)
        {
            queue->release();
            queue = nullptr;
        }
    }
    if (m_ResidencySet != nullptr)
    {
        m_ResidencySet->release();
        m_ResidencySet = nullptr;
    }
    if (m_Compiler != nullptr)
    {
        m_Compiler->release();
        m_Compiler = nullptr;
    }
    for (MTL4::CommandAllocator* allocator : m_FreeAllocators)
    {
        allocator->release();
    }
    for (MTL4::CommandBuffer* commandBuffer : m_FreeCommandBuffers)
    {
        commandBuffer->release();
    }
    for (MTL::Fence* fence : m_FreeFences)
    {
        fence->release();
    }
}

bool Metal4Context::Initialize()
{
    for (size_t i = 0; i < m_Queues.size(); ++i)
    {
        MTL4::CommandQueueDescriptor* desc = MTL4::CommandQueueDescriptor::alloc()->init();
        desc->setLabel(NS::String::string(kQueueLabels[i], NS::UTF8StringEncoding));
        NS::Error* error = nullptr;
        m_Queues[i] = m_Device->newMTL4CommandQueue(desc, &error);
        desc->release();
        if (m_Queues[i] == nullptr)
        {
            Logger::Log::Error("Metal4Context: command queue creation failed: {}",
                               error != nullptr ? error->localizedDescription()->utf8String() : "unknown error");
            return false;
        }
    }

    MTL::ResidencySetDescriptor* setDesc = MTL::ResidencySetDescriptor::alloc()->init();
    setDesc->setLabel(NS::String::string("GE Device Allocations", NS::UTF8StringEncoding));
    NS::Error* error = nullptr;
    m_ResidencySet = m_Device->newResidencySet(setDesc, &error);
    setDesc->release();
    if (m_ResidencySet == nullptr)
    {
        Logger::Log::Error("Metal4Context: residency set creation failed: {}",
                           error != nullptr ? error->localizedDescription()->utf8String() : "unknown error");
        return false;
    }
    AttachResidencySet(m_ResidencySet);

    MTL4::CompilerDescriptor* compilerDesc = MTL4::CompilerDescriptor::alloc()->init();
    NS::Error* compilerError = nullptr;
    m_Compiler = m_Device->newCompiler(compilerDesc, &compilerError);
    compilerDesc->release();
    if (m_Compiler == nullptr)
    {
        Logger::Log::Warning("Metal4Context: compiler creation failed ({}); MetalFX4 upscaling will be unavailable",
                             compilerError != nullptr ? compilerError->localizedDescription()->utf8String()
                                                      : "unknown error");
    }
    constexpr uint32_t kDefaultTextureViewPoolCapacity = 4096;
    if (!m_TextureViewPool.Initialize(m_Device, kDefaultTextureViewPoolCapacity))
    {
        Logger::Log::Warning("Metal4Context: MTLTextureViewPool unavailable; bindless view pool disabled");
    }
    return true;
}

void Metal4Context::Shutdown()
{
    m_TextureViewPool.Shutdown();
    for (MTL::ResidencySet* set : m_AttachedSets)
    {
        for (MTL4::CommandQueue* queue : m_Queues)
        {
            if (queue != nullptr)
            {
                queue->removeResidencySet(set);
            }
        }
    }
    m_AttachedSets.clear();
}

MTL4::CommandQueue* Metal4Context::GetQueue(IDevice::QueueType queue) const
{
    return m_Queues[QueueIndex(queue)];
}

void Metal4Context::AttachResidencySet(MTL::ResidencySet* set)
{
    if (set == nullptr || std::find(m_AttachedSets.begin(), m_AttachedSets.end(), set) != m_AttachedSets.end())
    {
        return;
    }
    for (MTL4::CommandQueue* queue : m_Queues)
    {
        queue->addResidencySet(set);
    }
    m_AttachedSets.push_back(set);
}

void Metal4Context::DetachResidencySet(MTL::ResidencySet* set)
{
    const auto it = std::find(m_AttachedSets.begin(), m_AttachedSets.end(), set);
    if (it == m_AttachedSets.end())
    {
        return;
    }
    for (MTL4::CommandQueue* queue : m_Queues)
    {
        queue->removeResidencySet(set);
    }
    m_AttachedSets.erase(it);
}

void Metal4Context::AddResident(const MTL::Allocation* allocation)
{
    if (allocation == nullptr)
    {
        return;
    }
    std::lock_guard lock(m_ResidencyMutex);
    m_ResidencySet->addAllocation(allocation);
    m_ResidencyDirty = true;
}

void Metal4Context::RemoveResident(const MTL::Allocation* allocation)
{
    if (allocation == nullptr)
    {
        return;
    }
    std::lock_guard lock(m_ResidencyMutex);
    m_ResidencySet->removeAllocation(allocation);
    m_ResidencyDirty = true;
}

void Metal4Context::CommitResidency()
{
    std::lock_guard lock(m_ResidencyMutex);
    if (!m_ResidencyDirty)
    {
        return;
    }
    m_ResidencyDirty = false;
    m_ResidencySet->commit();
    m_ResidencySet->requestResidency();
}

MTL4::CommandAllocator* Metal4Context::AcquireAllocator()
{
    {
        std::lock_guard lock(m_PoolMutex);
        if (!m_FreeAllocators.empty())
        {
            MTL4::CommandAllocator* allocator = m_FreeAllocators.back();
            m_FreeAllocators.pop_back();
            return allocator;
        }
    }
    return m_Device->newCommandAllocator();
}

void Metal4Context::ReleaseAllocator(MTL4::CommandAllocator* allocator)
{
    if (allocator == nullptr)
    {
        return;
    }
    allocator->reset();
    std::lock_guard lock(m_PoolMutex);
    m_FreeAllocators.push_back(allocator);
}

MTL4::CommandBuffer* Metal4Context::AcquireCommandBuffer()
{
    {
        std::lock_guard lock(m_PoolMutex);
        if (!m_FreeCommandBuffers.empty())
        {
            MTL4::CommandBuffer* commandBuffer = m_FreeCommandBuffers.back();
            m_FreeCommandBuffers.pop_back();
            return commandBuffer;
        }
    }
    return m_Device->newCommandBuffer();
}

void Metal4Context::ReleaseCommandBuffer(MTL4::CommandBuffer* commandBuffer)
{
    if (commandBuffer == nullptr)
    {
        return;
    }
    std::lock_guard lock(m_PoolMutex);
    m_FreeCommandBuffers.push_back(commandBuffer);
}

MTL::Fence* Metal4Context::AcquireFence()
{
    {
        std::lock_guard lock(m_PoolMutex);
        if (!m_FreeFences.empty())
        {
            MTL::Fence* fence = m_FreeFences.back();
            m_FreeFences.pop_back();
            return fence;
        }
    }
    return m_Device->newFence();
}

void Metal4Context::ReleaseFence(MTL::Fence* fence)
{
    if (fence == nullptr)
    {
        return;
    }
    std::lock_guard lock(m_PoolMutex);
    m_FreeFences.push_back(fence);
}

} // namespace GameEngine::Rendering
