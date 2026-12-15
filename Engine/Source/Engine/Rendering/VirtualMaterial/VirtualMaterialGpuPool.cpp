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

} // namespace

bool VirtualMaterialGpuPool::Initialize(Rendering::IDevice& device,
                                        const VirtualMaterialGpuPoolDesc& desc)
{
    Release(&device);
    if (desc.PhysicalLayers == 0u || desc.FramesInFlight == 0u)
        return false;

    const auto makePoolTex = [&](Rendering::TextureFormat fmt, const char* debugName,
                                 Rendering::TextureHandle& outTex,
                                 Rendering::TextureViewHandle& outView) -> bool {
        Rendering::TextureDesc td{};
        td.width = PageStreaming::kVirtualPagePhysicalSize;
        td.height = PageStreaming::kVirtualPagePhysicalSize;
        td.depth = 1u;
        td.mipLevels = 1u;
        td.arrayLayers = desc.PhysicalLayers;
        td.sampleCount = 1u;
        td.format = static_cast<uint32_t>(fmt);
        td.usage = static_cast<uint32_t>(Rendering::TextureUsage::ShaderResource |
                                         Rendering::TextureUsage::TransferDst);
        td.debugName = debugName;
        outTex = device.CreateTexture(td);
        if (!outTex.IsValid())
            return false;

        Rendering::TextureViewDesc vd{};
        vd.viewType = Rendering::TextureViewType::View2DArray;
        vd.baseMip = 0u;
        vd.levelCount = 1u;
        vd.baseLayer = 0u;
        vd.layerCount = desc.PhysicalLayers;
        vd.debugName = debugName;
        outView = device.CreateTextureView(outTex, vd);
        return outView.IsValid();
    };

    const Rendering::TextureFormat colorFmt =
        desc.Format == VirtualMaterialGpuFormat::Bc7Bc5 ? Rendering::TextureFormat::BC7_SRGB
                                                        : Rendering::TextureFormat::RGBA8_SRGB;
    const Rendering::TextureFormat normalFmt =
        desc.Format == VirtualMaterialGpuFormat::Bc7Bc5 ? Rendering::TextureFormat::BC5_UNORM
                                                        : Rendering::TextureFormat::RGBA8_UNORM;
    const Rendering::TextureFormat ormFmt =
        desc.Format == VirtualMaterialGpuFormat::Bc7Bc5 ? Rendering::TextureFormat::BC7_UNORM
                                                        : Rendering::TextureFormat::RGBA8_UNORM;

    if (!makePoolTex(colorFmt, "VirtualMaterial.ColorPool", m_ColorTexture, m_ColorView) ||
        !makePoolTex(normalFmt, "VirtualMaterial.NormalPool", m_NormalTexture, m_NormalView) ||
        !makePoolTex(ormFmt, "VirtualMaterial.OrmPool", m_OrmTexture, m_OrmView))
    {
        Release(&device);
        return false;
    }

    m_Sampler = device.CreateSampler(
        Rendering::SamplerDesc::MaterialLinearClamp("VirtualMaterial.LinearClamp"));
    if (!m_Sampler.IsValid())
    {
        Release(&device);
        return false;
    }

    m_PhysicalLayers = desc.PhysicalLayers;
    m_FramesInFlight = desc.FramesInFlight;
    m_RingSlotCount = std::min(Rendering::IDevice::kMaxSupportedFramesInFlight,
                               std::max(1u, desc.FramesInFlight + 1u));
    m_Format = desc.Format;
    m_Initialized = true;
    return true;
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
    m_Initialized = false;
}

bool VirtualMaterialGpuPool::UploadPage(Rendering::IDevice& device, Rendering::CommandList& cl,
                                        uint32 physicalLayer, std::span<const uint8> pagePayload,
                                        Rendering::BufferHandle& outStagingBuffer) const
{
    outStagingBuffer = {};
    if (!m_Initialized || physicalLayer >= m_PhysicalLayers)
        return false;

    const PageStreaming::VirtualMaterialEncoding enc =
        m_Format == VirtualMaterialGpuFormat::Bc7Bc5
            ? PageStreaming::VirtualMaterialEncoding::Bc7Bc5
            : PageStreaming::VirtualMaterialEncoding::Rgba8;
    const uint32 expectedBytes = PageStreaming::VirtualMaterialPagePayloadBytes(enc);
    const uint32 planeBytes = PageStreaming::VirtualMaterialPlaneBytes(enc);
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

    constexpr uint32 kDim = PageStreaming::kVirtualPagePhysicalSize;
    const size_t rowPitch =
        m_Format == VirtualMaterialGpuFormat::Bc7Bc5
            ? static_cast<size_t>(PageStreaming::kVirtualPageBlockDim) * 16u
            : static_cast<size_t>(kDim) * 4u;

    cl.CopyBufferToTextureSubresource(outStagingBuffer, m_ColorTexture, 0u, physicalLayer, kDim,
                                      kDim, 0u, rowPitch);
    cl.CopyBufferToTextureSubresource(outStagingBuffer, m_NormalTexture, 0u, physicalLayer, kDim,
                                      kDim, planeBytes, rowPitch);
    cl.CopyBufferToTextureSubresource(outStagingBuffer, m_OrmTexture, 0u, physicalLayer, kDim,
                                      kDim, static_cast<size_t>(planeBytes) * 2u, rowPitch);

    cl.Barrier(Rendering::ResourceBarrier::CreateTextureBarrier(
        m_ColorTexture, Rendering::ResourceState::CopyDest,
        Rendering::ResourceState::ShaderResource));
    cl.Barrier(Rendering::ResourceBarrier::CreateTextureBarrier(
        m_NormalTexture, Rendering::ResourceState::CopyDest,
        Rendering::ResourceState::ShaderResource));
    cl.Barrier(Rendering::ResourceBarrier::CreateTextureBarrier(
        m_OrmTexture, Rendering::ResourceState::CopyDest,
        Rendering::ResourceState::ShaderResource));
    return true;
}

bool VirtualMaterialGpuPool::EnsureTableRingCapacity(Rendering::IDevice& device,
                                                     uint32 requiredWords)
{
    if (m_TableBuffer.IsValid() && requiredWords <= m_SlotWords)
        return true;

    const uint32 nextSlotWords = std::max(kMinTableSlotWords, ((requiredWords + 255u) / 256u) * 256u);
    Rendering::BufferDesc bd{};
    bd.size = static_cast<size_t>(m_RingSlotCount) * nextSlotWords * sizeof(uint32);
    bd.usage = static_cast<uint32_t>(Rendering::BufferUsage::Storage);
    bd.memoryUsage = Rendering::BufferMemoryUsage::Upload;
    bd.persistent = true;
    bd.debugName = "VirtualMaterial.PageTableRing";

    const Rendering::BufferHandle next = device.CreateBuffer(bd);
    if (!next.IsValid())
        return false;

    if (m_TableBuffer.IsValid())
        device.DestroyBuffer(m_TableBuffer);
    m_TableBuffer = next;
    m_SlotWords = nextSlotWords;
    return true;
}

bool VirtualMaterialGpuPool::SyncBundleTable(
    Rendering::IDevice& device, uint32 frameSlot,
    const PageStreaming::VirtualMaterialPageTableRing& ring, uint32 bundleId,
    VirtualMaterialGpuTableSlice& outSlice, std::optional<uint64> versionFrame)
{
    outSlice = {};
    if (!m_Initialized)
        return false;

    std::vector<uint32> words;
    if (!ring.PackBundleTableWords(bundleId, words, versionFrame) || words.empty())
        return false;

    const uint32 wordCount = static_cast<uint32>(words.size());
    if (!EnsureTableRingCapacity(device, wordCount))
        return false;

    const uint32 slot = frameSlot % m_RingSlotCount;
    const uint32 firstWord = slot * m_SlotWords;
    const uint64 byteOffset = static_cast<uint64>(firstWord) * sizeof(uint32);
    const uint64 byteSize = static_cast<uint64>(wordCount) * sizeof(uint32);
    device.UpdateBuffer(m_TableBuffer, byteOffset, byteSize, words.data());

    outSlice.Buffer = m_TableBuffer;
    outSlice.ByteOffset = byteOffset;
    outSlice.ByteSize = static_cast<uint64>(m_SlotWords) * sizeof(uint32);
    outSlice.FirstWord = firstWord;
    outSlice.WordCount = wordCount;
    return true;
}

} // namespace GameEngine::Engine::Renderer
