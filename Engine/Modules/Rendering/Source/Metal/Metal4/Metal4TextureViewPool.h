#pragma once

#include <Metal/Metal.hpp>

#include <cstdint>

namespace GameEngine::Rendering
{

/// Thin C++20 wrapper over Metal 4's `MTL::TextureViewPool`, providing contiguous
/// `BaseResourceID() + index` bindless texture handles without per-slot argument-buffer writes.
///
/// The caller owns slot lifetimes and keeps backing textures alive until submitted GPU work completes.
class Metal4TextureViewPool
{
  public:
    Metal4TextureViewPool() = default;
    ~Metal4TextureViewPool();

    Metal4TextureViewPool(const Metal4TextureViewPool&) = delete;
    Metal4TextureViewPool& operator=(const Metal4TextureViewPool&) = delete;

    /// Creates a pool holding `capacity` texture view slots. Returns false on older OS runtimes
    /// without `newTextureViewPoolWithDescriptor:error:`, zero capacity, or allocation failure.
    bool Initialize(MTL::Device* device, uint32_t capacity, const char* label = "Lucia.Metal4.TextureViewPool");
    void Shutdown();

    bool IsValid() const { return m_Pool != nullptr; }
    uint32_t Capacity() const { return m_Capacity; }
    uint64_t BaseResourceID() const { return m_BaseResourceID; }
    MTL::TextureViewPool* GetNativePool() const { return m_Pool; }

    /// Writes `texture` into `index` and returns its GPU `ResourceID` bits (0 on invalid/out of bounds).
    uint64_t SetTextureView(uint32_t index, const MTL::Texture* texture);
    /// Writes a view of `texture` described by `descriptor` into `index` and returns its `ResourceID` bits.
    uint64_t SetTextureView(uint32_t index, const MTL::Texture* texture, const MTL::TextureViewDescriptor* descriptor);
    /// Copies `count` contiguous view slots from `source[sourceStart..)` into `this[destStart..)`.
    bool CopyViewsFrom(const Metal4TextureViewPool& source, uint32_t sourceStart, uint32_t count, uint32_t destStart);

  private:
    MTL::TextureViewPool* m_Pool = nullptr; // owned (+1)
    uint32_t m_Capacity = 0;
    uint64_t m_BaseResourceID = 0;
};

} // namespace GameEngine::Rendering
