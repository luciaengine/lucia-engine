#pragma once

#include "Metal4TextureViewPool.h"
#include "Rendering/Core/Device.h"

#include <Metal/Metal.hpp>

#include <array>
#include <mutex>
#include <vector>

namespace GameEngine::Rendering
{

/// Device-wide state of the Metal 4 command path: one MTL4 command queue per engine queue, the
/// residency set that keeps every allocation of the device resident on those queues, and the pools
/// of command allocators and command buffers that recordings take and return.
///
/// Metal 4 command buffers do not track residency or hazards. Every buffer, texture and
/// acceleration structure joins the residency set when it is created and leaves it when its
/// release is due; the render graph's barriers order the work.
class Metal4Context
{
  public:
    explicit Metal4Context(MTL::Device* device);
    ~Metal4Context();

    Metal4Context(const Metal4Context&) = delete;
    Metal4Context& operator=(const Metal4Context&) = delete;

    /// Creates the queues and the residency set. False when one of them cannot be created.
    bool Initialize();
    /// Detaches every residency set from the queues. The queues must be idle.
    void Shutdown();

    MTL4::CommandQueue* GetQueue(IDevice::QueueType queue) const;
    MTL4::Compiler* GetCompiler() const { return m_Compiler; }
    Metal4TextureViewPool* GetTextureViewPool() { return m_TextureViewPool.IsValid() ? &m_TextureViewPool : nullptr; }
    const Metal4TextureViewPool* GetTextureViewPool() const
    {
        return m_TextureViewPool.IsValid() ? &m_TextureViewPool : nullptr;
    }

    /// Makes `set` resident on every queue until DetachResidencySet.
    void AttachResidencySet(MTL::ResidencySet* set);
    void DetachResidencySet(MTL::ResidencySet* set);

    /// Adds or removes one allocation of the device. The change takes effect at the next
    /// CommitResidency, which runs before each commit.
    void AddResident(const MTL::Allocation* allocation);
    void RemoveResident(const MTL::Allocation* allocation);
    void CommitResidency();

    /// An allocator that no command buffer in flight uses. Thread-safe.
    MTL4::CommandAllocator* AcquireAllocator();
    /// Resets `allocator` and returns it to the pool. Call only after the GPU completes every
    /// command buffer that encoded into it. Thread-safe.
    void ReleaseAllocator(MTL4::CommandAllocator* allocator);
    /// A command buffer object that no recording uses. Thread-safe.
    MTL4::CommandBuffer* AcquireCommandBuffer();
    void ReleaseCommandBuffer(MTL4::CommandBuffer* commandBuffer);
    /// A fence that no recording in flight uses. Thread-safe.
    MTL::Fence* AcquireFence();
    void ReleaseFence(MTL::Fence* fence);

  private:
    MTL::Device* m_Device = nullptr;                          // not owned
    MTL4::Compiler* m_Compiler = nullptr;                     // owned (+1)
    std::array<MTL4::CommandQueue*, 3> m_Queues{};            // owned (+1); graphics, compute, transfer
    MTL::ResidencySet* m_ResidencySet = nullptr;              // owned (+1)
    Metal4TextureViewPool m_TextureViewPool;
    std::vector<MTL::ResidencySet*> m_AttachedSets;           // not owned

    std::mutex m_ResidencyMutex;
    bool m_ResidencyDirty = false;

    std::mutex m_PoolMutex;
    std::vector<MTL4::CommandAllocator*> m_FreeAllocators;     // owned (+1)
    std::vector<MTL4::CommandBuffer*> m_FreeCommandBuffers;    // owned (+1)
    std::vector<MTL::Fence*> m_FreeFences;                     // owned (+1)
};

} // namespace GameEngine::Rendering
