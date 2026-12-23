#include "Engine/Rendering/RuntimeVirtualTexture/RuntimeVirtualTextureGpuCache.h"

#include "Rendering/Common/Utils.h"
#include "Rendering/Core/Device.h"

#include <algorithm>
#include <vector>

namespace GameEngine::Engine::Renderer
{

bool RuntimeVirtualTextureGpuCache::Initialize(Rendering::IDevice& device,
                                               const RuntimeVirtualTextureDesc& desc)
{
    Release(&device);
    m_Mapping = RuntimeVirtualTextureMapping(desc);
    if (!m_Mapping.IsValid())
        return false;

    const uint32 physicalSize = m_Mapping.PhysicalSize();
    Rendering::TextureDesc textureDesc{};
    textureDesc.width = physicalSize;
    textureDesc.height = physicalSize;
    textureDesc.depth = 1u;
    textureDesc.mipLevels = 1u;
    textureDesc.arrayLayers = desc.PhysicalPages;
    textureDesc.sampleCount = 1u;
    textureDesc.format = static_cast<uint32_t>(Rendering::TextureFormat::RGBA8_UNORM);
    textureDesc.usage = static_cast<uint32_t>(Rendering::TextureUsage::ShaderResource |
                                              Rendering::TextureUsage::UnorderedAccess |
                                              Rendering::TextureUsage::TransferSrc |
                                              Rendering::TextureUsage::TransferDst);
    // World shaders sample the cache as texture2DArray through the default view; keep a 1-page
    // cache array-typed so its default view never degrades to 2D.
    textureDesc.flags = Rendering::TextureCreateFlags::ForceArrayView;
    // Projection writes the cache as a storage image while world shading samples it. Keep the
    // physical image in GENERAL for its whole lifetime so the sampled descriptor never claims a
    // layout the render graph's storage write does not restore.
    textureDesc.sampledInGeneralLayout = true;
    textureDesc.initialState = Rendering::ResourceState::UnorderedAccess;
    textureDesc.debugName = "RuntimeVirtualTexture.Cache";
    m_Texture = device.CreateTexture(textureDesc);
    if (!m_Texture.IsValid())
    {
        Release(&device);
        return false;
    }

    Rendering::TextureViewDesc sampledViewDesc{};
    sampledViewDesc.viewType = Rendering::TextureViewType::View2DArray;
    sampledViewDesc.baseMip = 0u;
    sampledViewDesc.levelCount = 1u;
    sampledViewDesc.baseLayer = 0u;
    sampledViewDesc.layerCount = desc.PhysicalPages;
    sampledViewDesc.debugName = "RuntimeVirtualTexture.CacheView";
    m_ArrayView = device.CreateTextureView(m_Texture, sampledViewDesc);

    Rendering::TextureViewDesc storageViewDesc = sampledViewDesc;
    storageViewDesc.debugName = "RuntimeVirtualTexture.CacheStorageView";
    m_StorageView = device.CreateTextureView(m_Texture, storageViewDesc);
    if (!m_ArrayView.IsValid() || !m_StorageView.IsValid())
    {
        Release(&device);
        return false;
    }

    Rendering::SamplerDesc samplerDesc =
        Rendering::SamplerDesc::MaterialLinearClamp("RuntimeVirtualTexture.LinearClamp");
    samplerDesc.maxAnisotropy = 1.0f;
    m_ClampSampler = device.CreateSampler(samplerDesc);
    if (!m_ClampSampler.IsValid())
    {
        Release(&device);
        return false;
    }

    m_RingSlotCount = std::min(Rendering::IDevice::kMaxSupportedFramesInFlight,
                               std::max(1u, desc.FramesInFlight + 1u));
    const size_t alignment = std::max(sizeof(uint32), device.GetCapabilities().minStorageBufferOffsetAlignment);
    const size_t words = std::max(kRuntimeVirtualTextureMinTableSlotWords, m_Mapping.TableWordCount());
    m_SlotWords = static_cast<uint32>(Rendering::Utils::AlignUp(words * sizeof(uint32), alignment) / sizeof(uint32));
    Rendering::BufferDesc tableDesc{};
    tableDesc.size = static_cast<size_t>(m_SlotWords) * m_RingSlotCount * sizeof(uint32);
    tableDesc.usage = static_cast<uint32_t>(Rendering::BufferUsage::Storage |
                                            Rendering::BufferUsage::TransferDst);
    tableDesc.memoryUsage = Rendering::BufferMemoryUsage::Upload;
    tableDesc.persistent = true;
    tableDesc.debugName = "RuntimeVirtualTexture.PageTableRing";
    m_TableBuffer = device.CreateBuffer(tableDesc);
    if (!m_TableBuffer.IsValid())
    {
        Release(&device);
        return false;
    }

    std::vector<uint32> emptyTable(m_SlotWords * m_RingSlotCount, kRuntimeVirtualTextureInvalidLayer);
    device.UpdateBuffer(m_TableBuffer, 0u, emptyTable.size() * sizeof(uint32), emptyTable.data());

    m_PhysicalPages = desc.PhysicalPages;
    m_Initialized = true;
    return true;
}

void RuntimeVirtualTextureGpuCache::ForgetHandlesForDeviceRebuild()
{
    Release(nullptr);
}

void RuntimeVirtualTextureGpuCache::Release(Rendering::IDevice* device)
{
    if (device)
    {
        if (m_ArrayView.IsValid())
            device->DestroyTextureView(m_ArrayView);
        if (m_StorageView.IsValid())
            device->DestroyTextureView(m_StorageView);
        if (m_Texture.IsValid())
            device->DestroyTexture(m_Texture);
        if (m_ClampSampler.IsValid())
            device->DestroySampler(m_ClampSampler);
        if (m_TableBuffer.IsValid())
            device->DestroyBuffer(m_TableBuffer);
    }
    m_ArrayView = {};
    m_StorageView = {};
    m_Texture = {};
    m_ClampSampler = {};
    m_TableBuffer = {};
    m_PhysicalPages = 0u;
    m_RingSlotCount = 0u;
    m_SlotWords = 0u;
    m_Initialized = false;
}

RuntimeVirtualTextureGpuTableSlice RuntimeVirtualTextureGpuCache::TableSliceForSlot(
    uint32 frameSlot, uint32 activeWords) const
{
    RuntimeVirtualTextureGpuTableSlice slice{};
    if (!m_Initialized || m_RingSlotCount == 0u)
        return slice;
    const uint32 slot = frameSlot % m_RingSlotCount;
    const uint32 words = activeWords > 0u ? std::min(activeWords, m_SlotWords) : m_SlotWords;
    slice.Buffer = m_TableBuffer;
    slice.FirstWord = slot * m_SlotWords;
    slice.WordCount = words;
    slice.ByteOffset = static_cast<uint64>(slice.FirstWord) * sizeof(uint32);
    slice.ByteSize = static_cast<uint64>(words) * sizeof(uint32);
    return slice;
}

bool RuntimeVirtualTextureGpuCache::SyncPageTable(Rendering::IDevice& device, uint32 frameSlot,
                                                  const RuntimeVirtualTexturePageCache& cache,
                                                  uint32 version,
                                                  RuntimeVirtualTextureGpuTableSlice& outSlice) const
{
    outSlice = {};
    if (!m_Initialized || !cache.IsValid() || cache.PhysicalPages() != m_PhysicalPages ||
        cache.Mapping().MipCount() != m_Mapping.MipCount())
        return false;
    std::vector<uint32> words;
    if (!cache.PackPageTableWords(version, words) || words.size() > m_SlotWords)
        return false;
    outSlice = TableSliceForSlot(frameSlot, static_cast<uint32>(words.size()));
    if (!outSlice.Buffer.IsValid())
        return false;
    device.UpdateBuffer(outSlice.Buffer, static_cast<size_t>(outSlice.ByteOffset),
                        words.size() * sizeof(uint32), words.data());
    return true;
}

} // namespace GameEngine::Engine::Renderer
