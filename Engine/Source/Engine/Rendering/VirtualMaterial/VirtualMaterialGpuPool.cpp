#include "Engine/Rendering/VirtualMaterial/VirtualMaterialGpuPool.h"

#include "Logger/Logger.h"
#include "PageStreaming/VirtualMaterial/VirtualMaterialResidency.h"
#include "PageStreaming/VirtualMaterial/VirtualMaterialTypes.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"

#include <algorithm>
#include <cstring>
#include <vector>

namespace GameEngine::Engine::Renderer
{
namespace
{

constexpr uint32 kMinTableSlotWords = 256u;

bool CreatePoolTextureArray(Rendering::IDevice& device, Rendering::TextureFormat format,
                          uint32 layerCount, const char* debugName,
                          Rendering::TextureHandle& outTexture,
                          Rendering::TextureViewHandle& outView)
{
    Rendering::TextureDesc textureDesc{};
    textureDesc.width = PageStreaming::kVirtualPagePhysicalSize;
    textureDesc.height = PageStreaming::kVirtualPagePhysicalSize;
    textureDesc.depth = 1u;
    textureDesc.mipLevels = 1u;
    textureDesc.arrayLayers = layerCount;
    textureDesc.sampleCount = 1u;
    textureDesc.format = static_cast<uint32_t>(format);
    textureDesc.usage = static_cast<uint32_t>(Rendering::TextureUsage::ShaderResource |
                                              Rendering::TextureUsage::TransferDst |
                                              Rendering::TextureUsage::TransferSrc);
    textureDesc.debugName = debugName;
    outTexture = device.CreateTexture(textureDesc);
    if (!outTexture.IsValid())
        return false;

    Rendering::TextureViewDesc viewDesc{};
    viewDesc.viewType = Rendering::TextureViewType::View2DArray;
    viewDesc.baseMip = 0u;
    viewDesc.levelCount = 1u;
    viewDesc.baseLayer = 0u;
    viewDesc.layerCount = layerCount;
    viewDesc.debugName = debugName;
    outView = device.CreateTextureView(outTexture, viewDesc);
    return outView.IsValid();
}

} // namespace

bool VirtualMaterialGpuPool::Initialize(Rendering::IDevice& device,
                                        const VirtualMaterialGpuPoolDesc& desc)
{
    Release(&device);
    if (desc.PhysicalLayers == 0u || desc.FramesInFlight == 0u)
        return false;

    const Rendering::TextureFormat colorFmt =
        desc.Format == VirtualMaterialGpuFormat::Bc7Bc5 ? Rendering::TextureFormat::BC7_SRGB
                                                        : Rendering::TextureFormat::RGBA8_SRGB;
    const Rendering::TextureFormat normalFmt =
        desc.Format == VirtualMaterialGpuFormat::Bc7Bc5 ? Rendering::TextureFormat::BC5_UNORM
                                                        : Rendering::TextureFormat::RGBA8_UNORM;
    const Rendering::TextureFormat ormFmt =
        desc.Format == VirtualMaterialGpuFormat::Bc7Bc5 ? Rendering::TextureFormat::BC7_UNORM
                                                        : Rendering::TextureFormat::RGBA8_UNORM;

    if (!CreatePoolTextureArray(device, colorFmt, desc.PhysicalLayers,
                                "VirtualMaterial.ColorPool", m_ColorTexture, m_ColorView) ||
        !CreatePoolTextureArray(device, normalFmt, desc.PhysicalLayers,
                                "VirtualMaterial.NormalPool", m_NormalTexture, m_NormalView) ||
        !CreatePoolTextureArray(device, ormFmt, desc.PhysicalLayers,
                                "VirtualMaterial.OrmPool", m_OrmTexture, m_OrmView))
    {
        Release(&device);
        return false;
    }

    Rendering::SamplerDesc samplerDesc =
        Rendering::SamplerDesc::MaterialLinearClamp("VirtualMaterial.LinearClamp");
    samplerDesc.maxAnisotropy =
        std::clamp(device.GetCapabilities().maxSamplerAnisotropy, 1.0f, 4.0f);
    m_Sampler = device.CreateSampler(samplerDesc);
    if (!m_Sampler.IsValid())
    {
        Release(&device);
        return false;
    }

    // Initialize every pool layer into ShaderResource so any frame importing the arrays
    // (or binding them before fine pages arrive) observes a coherent initial Vulkan layout.
    m_TexturesInitializedToShaderResource = false;
    if (std::unique_ptr<Rendering::CommandList> initCl =
            device.CreateCommandList(Rendering::IDevice::QueueType::Graphics))
    {
        initCl->Begin();
        for (const Rendering::TextureHandle tex : {m_ColorTexture, m_NormalTexture, m_OrmTexture})
        {
            initCl->Barrier(Rendering::ResourceBarrier::CreateTextureBarrier(
                tex, Rendering::ResourceState::Undefined,
                Rendering::ResourceState::ShaderResource, 0u, 1u, 0u, desc.PhysicalLayers));
        }
        initCl->End();
        device.ExecuteCommandLists({initCl.get()});
        m_TexturesInitializedToShaderResource = true;
    }

    m_PhysicalLayers = desc.PhysicalLayers;
    m_FramesInFlight = desc.FramesInFlight;
    m_RingSlotCount = std::min(Rendering::IDevice::kMaxSupportedFramesInFlight,
                               std::max(1u, desc.FramesInFlight + 1u));
    m_Format = desc.Format;
    m_Initialized = true;
    return true;
}

void VirtualMaterialGpuPool::ForgetHandlesForDeviceRebuild()
{
    Release(nullptr);
}

void VirtualMaterialGpuPool::Release(Rendering::IDevice* device)
{
    if (device)
    {
        if (m_ColorView.IsValid())
            device->DestroyTextureView(m_ColorView);
        if (m_NormalView.IsValid())
            device->DestroyTextureView(m_NormalView);
        if (m_OrmView.IsValid())
            device->DestroyTextureView(m_OrmView);
        if (m_ColorTexture.IsValid())
            device->DestroyTexture(m_ColorTexture);
        if (m_NormalTexture.IsValid())
            device->DestroyTexture(m_NormalTexture);
        if (m_OrmTexture.IsValid())
            device->DestroyTexture(m_OrmTexture);
        if (m_Sampler.IsValid())
            device->DestroySampler(m_Sampler);
        if (m_TableBuffer.IsValid())
            device->DestroyBuffer(m_TableBuffer);
    }

    m_ColorView = {};
    m_NormalView = {};
    m_OrmView = {};
    m_ColorTexture = {};
    m_NormalTexture = {};
    m_OrmTexture = {};
    m_Sampler = {};
    m_TableBuffer = {};
    m_PhysicalLayers = 0u;
    m_SlotWords = 0u;
    m_TexturesInitializedToShaderResource = false;
    m_Initialized = false;
}

bool VirtualMaterialGpuPool::StagePagePayload(Rendering::IDevice& device,
                                              std::span<const uint8> pagePayload,
                                              Rendering::BufferHandle& outStagingBuffer) const
{
    outStagingBuffer = {};
    if (!m_Initialized)
        return false;

    const PageStreaming::VirtualMaterialEncoding enc =
        m_Format == VirtualMaterialGpuFormat::Bc7Bc5
            ? PageStreaming::VirtualMaterialEncoding::Bc7Bc5
            : PageStreaming::VirtualMaterialEncoding::Rgba8;
    const uint32 expectedBytes = PageStreaming::VirtualMaterialPagePayloadBytes(enc);
    if (pagePayload.size() != expectedBytes)
        return false;

    Rendering::BufferDesc sbDesc{};
    sbDesc.size = expectedBytes;
    sbDesc.usage = static_cast<uint32_t>(Rendering::BufferUsage::TransferSrc);
    sbDesc.memoryUsage = Rendering::BufferMemoryUsage::Upload;
    sbDesc.debugName = "VirtualMaterial.PageStaging";
    outStagingBuffer = device.CreateBuffer(sbDesc);
    if (!outStagingBuffer.IsValid())
        return false;

    device.UpdateBuffer(outStagingBuffer, 0u, expectedBytes, pagePayload.data());
    return true;
}

bool VirtualMaterialGpuPool::RecordStagedPageUpload(Rendering::CommandList& cl,
                                                    uint32 physicalLayer,
                                                    Rendering::BufferHandle stagingBuffer,
                                                    Rendering::ResourceState currentState,
                                                    bool transitionToShaderResource,
                                                    size_t stagingBaseOffset) const
{
    if (!m_Initialized || physicalLayer >= m_PhysicalLayers || !stagingBuffer.IsValid())
        return false;

    const PageStreaming::VirtualMaterialEncoding enc =
        m_Format == VirtualMaterialGpuFormat::Bc7Bc5
            ? PageStreaming::VirtualMaterialEncoding::Bc7Bc5
            : PageStreaming::VirtualMaterialEncoding::Rgba8;
    const uint32 planeBytes = PageStreaming::VirtualMaterialPlaneBytes(enc);

    constexpr uint32 kDim = PageStreaming::kVirtualPagePhysicalSize;
    const size_t rowPitch =
        m_Format == VirtualMaterialGpuFormat::Bc7Bc5
            ? static_cast<size_t>(PageStreaming::kVirtualPageBlockDim) * 16u
            : static_cast<size_t>(kDim) * 4u;

    cl.CopyBufferToTextureSubresource(stagingBuffer, m_ColorTexture, 0u, physicalLayer, kDim,
                                      kDim, stagingBaseOffset, rowPitch, 1u, 0u, 0u, 0u,
                                      currentState);
    cl.CopyBufferToTextureSubresource(stagingBuffer, m_NormalTexture, 0u, physicalLayer, kDim,
                                      kDim, stagingBaseOffset + planeBytes, rowPitch, 1u, 0u,
                                      0u, 0u, currentState);
    cl.CopyBufferToTextureSubresource(
        stagingBuffer, m_OrmTexture, 0u, physicalLayer, kDim, kDim,
        stagingBaseOffset + static_cast<size_t>(planeBytes) * 2u, rowPitch, 1u, 0u, 0u, 0u,
        currentState);

    if (transitionToShaderResource)
    {
        for (const Rendering::TextureHandle tex : {m_ColorTexture, m_NormalTexture, m_OrmTexture})
        {
            cl.Barrier(Rendering::ResourceBarrier::CreateTextureBarrier(
                tex, Rendering::ResourceState::CopyDest,
                Rendering::ResourceState::ShaderResource, 0u, 1u, physicalLayer, 1u));
        }
    }
    return true;
}

bool VirtualMaterialGpuPool::UploadPage(Rendering::IDevice& device, Rendering::CommandList& cl,
                                        uint32 physicalLayer, std::span<const uint8> pagePayload,
                                        Rendering::BufferHandle& outStagingBuffer) const
{
    outStagingBuffer = {};
    if (!m_Initialized || physicalLayer >= m_PhysicalLayers)
        return false;

    if (!StagePagePayload(device, pagePayload, outStagingBuffer))
        return false;

    const Rendering::ResourceState preState =
        m_TexturesInitializedToShaderResource ? Rendering::ResourceState::ShaderResource
                                              : Rendering::ResourceState::Undefined;
    if (!RecordStagedPageUpload(cl, physicalLayer, outStagingBuffer, preState, true))
    {
        device.DestroyBuffer(outStagingBuffer);
        outStagingBuffer = {};
        return false;
    }
    return true;
}

bool VirtualMaterialGpuPool::EnsureTableRingCapacity(
    Rendering::IDevice& device, uint32 requiredWords,
    std::vector<Rendering::BufferHandle>* outRetiredBuffers)
{
    if (m_TableBuffer.IsValid() && requiredWords <= m_SlotWords)
        return true;

    const uint32 alignedWords = ((requiredWords + 255u) / 256u) * 256u;
    const uint32 nextSlotWords = std::max(kMinTableSlotWords, alignedWords);
    Rendering::BufferDesc bd{};
    bd.size = static_cast<size_t>(m_RingSlotCount) * nextSlotWords * sizeof(uint32);
    bd.usage = static_cast<uint32_t>(Rendering::BufferUsage::Storage |
                                     Rendering::BufferUsage::TransferDst);
    bd.memoryUsage = Rendering::BufferMemoryUsage::Upload;
    bd.persistent = true;
    bd.debugName = "VirtualMaterial.PageTableRing";

    const Rendering::BufferHandle next = device.CreateBuffer(bd);
    if (!next.IsValid())
        return false;

    if (m_TableBuffer.IsValid())
    {
        if (outRetiredBuffers)
            outRetiredBuffers->push_back(m_TableBuffer);
        else
            device.DestroyBuffer(m_TableBuffer);
    }
    m_TableBuffer = next;
    m_SlotWords = nextSlotWords;
    return true;
}

bool VirtualMaterialGpuPool::ReserveTableRingCapacity(
    Rendering::IDevice& device, uint32 requiredWords,
    std::vector<Rendering::BufferHandle>* outRetiredBuffers)
{
    if (!m_Initialized)
        return false;
    return EnsureTableRingCapacity(device, requiredWords, outRetiredBuffers);
}

VirtualMaterialGpuTableSlice VirtualMaterialGpuPool::TableSliceForSlot(uint32 frameSlot,
                                                                       uint32 activeWords) const
{
    VirtualMaterialGpuTableSlice slice{};
    if (!m_Initialized || !m_TableBuffer.IsValid() || m_SlotWords == 0u || m_RingSlotCount == 0u)
        return slice;

    const uint32 slot = frameSlot % m_RingSlotCount;
    const uint32 firstWord = slot * m_SlotWords;
    slice.Buffer = m_TableBuffer;
    slice.ByteOffset = static_cast<uint64>(firstWord) * sizeof(uint32);
    slice.ByteSize = static_cast<uint64>(m_SlotWords) * sizeof(uint32);
    slice.FirstWord = firstWord;
    slice.WordCount = activeWords;
    return slice;
}

bool VirtualMaterialGpuPool::WriteWordsToFrameSlot(
    Rendering::IDevice& device, uint32 frameSlot, std::span<const uint32> words,
    VirtualMaterialGpuTableSlice& outSlice,
    std::vector<Rendering::BufferHandle>* outRetiredBuffers)
{
    outSlice = {};
    if (!m_Initialized || words.empty())
        return false;

    const uint32 wordCount = static_cast<uint32>(words.size());
    if (!EnsureTableRingCapacity(device, wordCount, outRetiredBuffers))
        return false;

    outSlice = TableSliceForSlot(frameSlot, wordCount);
    device.UpdateBuffer(m_TableBuffer, outSlice.ByteOffset,
                        static_cast<uint64>(wordCount) * sizeof(uint32), words.data());
    return true;
}

bool VirtualMaterialGpuPool::SyncBundleTable(
    Rendering::IDevice& device, uint32 frameSlot,
    const PageStreaming::VirtualMaterialPageTableRing& ring, uint32 bundleId,
    VirtualMaterialGpuTableSlice& outSlice, std::optional<uint64> versionFrame,
    std::vector<Rendering::BufferHandle>* outRetiredBuffers)
{
    outSlice = {};
    if (!m_Initialized)
        return false;

    std::vector<uint32> words;
    if (!ring.PackBundleTableWords(bundleId, words, versionFrame) || words.empty())
        return false;

    return WriteWordsToFrameSlot(device, frameSlot, words, outSlice, outRetiredBuffers);
}

bool VirtualMaterialGpuPool::SyncFrameTables(
    Rendering::IDevice& device, uint32 frameSlot,
    const PageStreaming::VirtualMaterialPageTableRing& ring,
    VirtualMaterialGpuTableSlice& outSlice,
    std::vector<VirtualMaterialGpuBundleTableRange>& outBundleRanges,
    std::optional<uint64> versionFrame,
    std::vector<Rendering::BufferHandle>* outRetiredBuffers)
{
    outSlice = {};
    outBundleRanges.clear();
    if (!m_Initialized)
        return false;

    std::vector<uint32> words;
    std::vector<PageStreaming::VirtualMaterialPackedBundleRange> packedRanges;
    if (!ring.PackFrameTableWords(words, packedRanges, versionFrame) || words.empty())
        return false;

    if (!WriteWordsToFrameSlot(device, frameSlot, words, outSlice, outRetiredBuffers))
        return false;

    outBundleRanges.reserve(packedRanges.size());
    for (const auto& range : packedRanges)
    {
        outBundleRanges.push_back(VirtualMaterialGpuBundleTableRange{
            range.BundleId, range.FirstWord, range.WordCount});
    }
    return true;
}

bool VirtualMaterialGpuPool::RecordLayerMigrationFrom(Rendering::CommandList& cmd,
                                                      const VirtualMaterialGpuPool& source,
                                                      std::span<const uint32_t> layersToCopy) const
{
    if (!m_Initialized || !source.m_Initialized || m_Format != source.m_Format)
        return false;
    if (layersToCopy.empty())
        return true;

    for (const uint32_t layer : layersToCopy)
    {
        if (layer >= source.m_PhysicalLayers || layer >= m_PhysicalLayers)
            return false;
    }

    const Rendering::TextureHandle srcTex[3] = {
        source.m_ColorTexture, source.m_NormalTexture, source.m_OrmTexture};
    const Rendering::TextureHandle dstTex[3] = {
        m_ColorTexture, m_NormalTexture, m_OrmTexture};

    for (const uint32_t layer : layersToCopy)
    {
        for (int p = 0; p < 3; ++p)
        {
            cmd.Barrier(Rendering::ResourceBarrier::CreateTextureBarrier(
                srcTex[p], Rendering::ResourceState::ShaderResource,
                Rendering::ResourceState::CopySource, 0u, 1u, layer, 1u));
            cmd.Barrier(Rendering::ResourceBarrier::CreateTextureBarrier(
                dstTex[p], Rendering::ResourceState::ShaderResource,
                Rendering::ResourceState::CopyDest, 0u, 1u, layer, 1u));

            cmd.CopyTextureLayer(srcTex[p], layer, dstTex[p], layer);

            cmd.Barrier(Rendering::ResourceBarrier::CreateTextureBarrier(
                srcTex[p], Rendering::ResourceState::CopySource,
                Rendering::ResourceState::ShaderResource, 0u, 1u, layer, 1u));
            cmd.Barrier(Rendering::ResourceBarrier::CreateTextureBarrier(
                dstTex[p], Rendering::ResourceState::CopyDest,
                Rendering::ResourceState::ShaderResource, 0u, 1u, layer, 1u));
        }
    }

    return true;
}

} // namespace GameEngine::Engine::Renderer
