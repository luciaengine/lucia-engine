#pragma once

#include "Rendering/Core/Handle.h"
#include "Types/Types.h"

#include <optional>
#include <span>
#include <vector>

namespace GameEngine::PageStreaming
{
class VirtualMaterialPageTableRing;
}

namespace GameEngine::Rendering
{
class CommandList;
class IDevice;
enum class ResourceState : uint32_t;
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

struct VirtualMaterialGpuBundleTableRange
{
    uint32 BundleId = 0;
    uint32 LocalFirstWord = 0;
    uint32 WordCount = 0;
};

/// Owns the physical Texture2DArray pools (Color, Normal, ORM) and host-visible page-table
/// ring buffer consumed by shaders via `virtual_material_lookup.glsl`.
class VirtualMaterialGpuPool
{
  public:
    bool Initialize(Rendering::IDevice& device, const VirtualMaterialGpuPoolDesc& desc);
    void Release(Rendering::IDevice* device);
    /// Drops all GPU handle references without calling `IDevice::Destroy*` after a wholesale
    /// device rebuild has already released the underlying allocations.
    void ForgetHandlesForDeviceRebuild();

    /// Creates a transfer staging buffer populated with the three planes of one page payload.
    bool StagePagePayload(Rendering::IDevice& device, std::span<const uint8> pagePayload,
                          Rendering::BufferHandle& outStagingBuffer) const;

    /// Records the three-plane copy from `stagingBuffer` into `physicalLayer`, optionally emitting
    /// per-layer `CopyDest -> ShaderResource` barriers (set false inside RG passes with CopyDst writes).
    bool RecordStagedPageUpload(Rendering::CommandList& cl, uint32 physicalLayer,
                                Rendering::BufferHandle stagingBuffer,
                                Rendering::ResourceState currentState,
                                bool transitionToShaderResource,
                                size_t stagingBaseOffset = 0u) const;

    /// Uploads all three planes (Color, Normal, ORM) for one physical layer before any page table
    /// mapping is published. Caller owns `outStagingBuffer` and destroys it once the submit retires.
    bool UploadPage(Rendering::IDevice& device, Rendering::CommandList& cl, uint32 physicalLayer,
                    std::span<const uint8> pagePayload,
                    Rendering::BufferHandle& outStagingBuffer) const;

    /// Reserves space in `outStagingBuffer` and records uploads for a page.
    /// Returns false if not initialized or buffer creation fails.
    /// (Legacy helper above/existing StagePageUpload remains unchanged.)
    bool RecordLayerMigrationFrom(Rendering::CommandList& cmd,
                                  const VirtualMaterialGpuPool& source,
                                  std::span<const uint32> layersToCopy) const;

    /// Ensures the page-table ring buffer can fit `requiredWords` per frame slot. When non-null,
    /// replaced buffers are appended to `outRetiredBuffers` for deferred destruction after GPU retirement.
    bool ReserveTableRingCapacity(Rendering::IDevice& device, uint32 requiredWords,
                                  std::vector<Rendering::BufferHandle>* outRetiredBuffers = nullptr);

    /// Returns the slice descriptor for `frameSlot` within the currently allocated table ring buffer.
    VirtualMaterialGpuTableSlice TableSliceForSlot(uint32 frameSlot, uint32 activeWords = 0u) const;

    /// Uploads the packed page-table snapshot for `bundleId` into `frameSlot`'s ring slice.
    bool SyncBundleTable(Rendering::IDevice& device, uint32 frameSlot,
                         const PageStreaming::VirtualMaterialPageTableRing& ring, uint32 bundleId,
                         VirtualMaterialGpuTableSlice& outSlice,
                         std::optional<uint64> versionFrame = std::nullopt,
                         std::vector<Rendering::BufferHandle>* outRetiredBuffers = nullptr);

    /// Uploads all configured bundle page tables in the selected frame snapshot consecutively
    /// into `frameSlot`'s ring slice and emits each bundle's local word offset relative to the slice.
    bool SyncFrameTables(Rendering::IDevice& device, uint32 frameSlot,
                         const PageStreaming::VirtualMaterialPageTableRing& ring,
                         VirtualMaterialGpuTableSlice& outSlice,
                         std::vector<VirtualMaterialGpuBundleTableRange>& outBundleRanges,
                         std::optional<uint64> versionFrame = std::nullopt,
                         std::vector<Rendering::BufferHandle>* outRetiredBuffers = nullptr);

    bool IsInitialized() const { return m_Initialized; }
    uint32 PhysicalLayers() const { return m_PhysicalLayers; }
    uint32 RingSlotWords() const { return m_SlotWords; }
    uint32 RingSlotCount() const { return m_RingSlotCount; }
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
    bool EnsureTableRingCapacity(Rendering::IDevice& device, uint32 requiredWords,
                                 std::vector<Rendering::BufferHandle>* outRetiredBuffers);
    bool WriteWordsToFrameSlot(Rendering::IDevice& device, uint32 frameSlot,
                               std::span<const uint32> words,
                               VirtualMaterialGpuTableSlice& outSlice,
                               std::vector<Rendering::BufferHandle>* outRetiredBuffers);

    bool m_Initialized = false;
    bool m_TexturesInitializedToShaderResource = false;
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
