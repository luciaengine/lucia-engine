#pragma once

#include "Rendering/Core/Handle.h"
#include "Types/Types.h"

#include <optional>
#include <span>

namespace GameEngine::PageStreaming
{
class VirtualMaterialPageTableRing;
}

namespace GameEngine::Rendering
{
class CommandList;
class IDevice;
} // namespace GameEngine::Rendering

namespace GameEngine::Engine::Renderer
{

enum class VirtualMaterialGpuFormat : uint8
{
    Rgba8 = 0,
    Bc7Bc5 = 1,
};

struct VirtualMaterialGpuPoolDesc
{
    uint32 PhysicalLayers = 0;
    uint32 FramesInFlight = 3u;
    VirtualMaterialGpuFormat Format = VirtualMaterialGpuFormat::Rgba8;
};

struct VirtualMaterialGpuTableSlice
{
    Rendering::BufferHandle Buffer{};
    uint64 ByteOffset = 0;
    uint64 ByteSize = 0;
    uint32 FirstWord = 0;
    uint32 WordCount = 0;
};

/// Owns the physical Texture2DArray pools (Color, Normal, ORM) and host-visible page-table
/// ring buffer consumed by shaders via `virtual_material_lookup.glsl`.
class VirtualMaterialGpuPool
{
  public:
    bool Initialize(Rendering::IDevice& device, const VirtualMaterialGpuPoolDesc& desc);
    void Release(Rendering::IDevice* device);

    /// Uploads all three planes (Color, Normal, ORM) for one physical layer before any page table
    /// mapping is published. Caller owns `outStagingBuffer` and destroys it once the submit retires.
    bool UploadPage(Rendering::IDevice& device, Rendering::CommandList& cl, uint32 physicalLayer,
                    std::span<const uint8> pagePayload,
                    Rendering::BufferHandle& outStagingBuffer) const;

    /// Uploads the packed page-table snapshot for `bundleId` into `frameSlot`'s ring slice.
    bool SyncBundleTable(Rendering::IDevice& device, uint32 frameSlot,
                         const PageStreaming::VirtualMaterialPageTableRing& ring, uint32 bundleId,
                         VirtualMaterialGpuTableSlice& outSlice,
                         std::optional<uint64> versionFrame = std::nullopt);

    bool IsInitialized() const { return m_Initialized; }
    uint32 PhysicalLayers() const { return m_PhysicalLayers; }
    VirtualMaterialGpuFormat Format() const { return m_Format; }

    Rendering::TextureHandle ColorTexture() const { return m_ColorTexture; }
    Rendering::TextureHandle NormalTexture() const { return m_NormalTexture; }
    Rendering::TextureHandle OrmTexture() const { return m_OrmTexture; }

    Rendering::TextureViewHandle ColorView() const { return m_ColorView; }
    Rendering::TextureViewHandle NormalView() const { return m_NormalView; }
    Rendering::TextureViewHandle OrmView() const { return m_OrmView; }

    Rendering::SamplerHandle LinearClampSampler() const { return m_Sampler; }
    Rendering::BufferHandle TableRingBuffer() const { return m_TableBuffer; }

  private:
    bool EnsureTableRingCapacity(Rendering::IDevice& device, uint32 requiredWords);

    bool m_Initialized = false;
    uint32 m_PhysicalLayers = 0;
    uint32 m_FramesInFlight = 3u;
    uint32 m_RingSlotCount = 4u;
    uint32 m_SlotWords = 0;
    VirtualMaterialGpuFormat m_Format = VirtualMaterialGpuFormat::Rgba8;

    Rendering::TextureHandle m_ColorTexture{};
    Rendering::TextureHandle m_NormalTexture{};
    Rendering::TextureHandle m_OrmTexture{};

    Rendering::TextureViewHandle m_ColorView{};
    Rendering::TextureViewHandle m_NormalView{};
    Rendering::TextureViewHandle m_OrmView{};

    Rendering::SamplerHandle m_Sampler{};
    Rendering::BufferHandle m_TableBuffer{};
};

} // namespace GameEngine::Engine::Renderer
