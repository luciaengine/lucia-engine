#include "DX12Device.h"

#if defined(_WIN32) && defined(GE_RENDERING_DX12)

#include "DX12AccelerationStructure.h"
#include "DX12CommandList.h"
#include "DX12QueryPool.h"
#include "DX12RayTracingPipeline.h"
#include "DX12ShaderTranslator.h"
#include "DX12Swapchain.h"
#include "DX12UpscalerHooks.h"
#include "Core/TextureCreateGates.h"
#include "Logger/Logger.h"
#include "Rendering/Core/FrameInterpolator.h"
#include "Rendering/Core/ReverseZ.h"
#include "Rendering/Core/TemporalUpscaler.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <string>

namespace GameEngine::Rendering
{

namespace
{
constexpr uint32_t kRtvHeapCapacity = 1024u;
constexpr uint32_t kDsvHeapCapacity = 512u;
constexpr uint32_t kCpuResourceHeapCapacity = 65536u;
constexpr uint32_t kShaderResourcePersistentCapacity = 16384u;
constexpr uint32_t kShaderResourceTransientPerFrame = 32768u;
constexpr uint32_t kCpuSamplerHeapCapacity = 512u;
constexpr uint32_t kShaderSamplerTransientPerFrame = 512u;

std::string WideToUtf8(const wchar_t* wide)
{
    if (wide == nullptr || wide[0] == L'\0')
    {
        return {};
    }
    const int size = ::WideCharToMultiByte(CP_UTF8, 0, wide, -1, nullptr, 0, nullptr, nullptr);
    if (size <= 1)
    {
        return {};
    }
    std::string out(static_cast<size_t>(size - 1), '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, wide, -1, out.data(), size, nullptr, nullptr);
    return out;
}

void SetResourceName(ID3D12Object* obj, const char* name)
{
    if (obj == nullptr || name == nullptr || name[0] == '\0')
    {
        return;
    }
    const int count = ::MultiByteToWideChar(CP_UTF8, 0, name, -1, nullptr, 0);
    if (count <= 0)
    {
        return;
    }
    std::wstring wide(static_cast<size_t>(count), L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, name, -1, wide.data(), count);
    obj->SetName(wide.c_str());
}

uint64_t AlignUpBytes(uint64_t value, uint64_t alignment) noexcept
{
    if (alignment <= 1ull)
    {
        return value;
    }
    return (value + alignment - 1ull) & ~(alignment - 1ull);
}

uint64_t EstimateTextureBytes(const DX12TextureObject& tex) noexcept
{
    const DX12::FormatInfo info = DX12::GetFormatInfo(tex.Format);
    if (info.BytesPerTexelOrBlock == 0u)
    {
        return 0u;
    }
    uint64_t total = 0u;
    uint32_t w = tex.Width;
    uint32_t h = tex.Height;
    uint32_t d = tex.Depth;
    for (uint32_t mip = 0; mip < tex.MipLevels; ++mip)
    {
        const uint64_t blocksW = info.IsCompressed ? (w + info.BlockWidth - 1u) / info.BlockWidth : w;
        const uint64_t blocksH = info.IsCompressed ? (h + info.BlockHeight - 1u) / info.BlockHeight : h;
        total += blocksW * blocksH * d * info.BytesPerTexelOrBlock * tex.ArrayLayers * tex.SampleCount;
        w = std::max(1u, w >> 1u);
        h = std::max(1u, h >> 1u);
        d = std::max(1u, d >> 1u);
    }
    return total;
}

D3D12_SRV_DIMENSION ToSrvDimension(const TextureDesc& desc) noexcept
{
    if (IsVolumeTexture(desc))
    {
        return D3D12_SRV_DIMENSION_TEXTURE3D;
    }
    if ((desc.flags & TextureCreateFlags::CubeCompatible) != TextureCreateFlags::None)
    {
        return desc.arrayLayers > 6u ? D3D12_SRV_DIMENSION_TEXTURECUBEARRAY : D3D12_SRV_DIMENSION_TEXTURECUBE;
    }
    if (desc.sampleCount > 1u)
    {
        return NeedsArrayView(desc) ? D3D12_SRV_DIMENSION_TEXTURE2DMSARRAY : D3D12_SRV_DIMENSION_TEXTURE2DMS;
    }
    return NeedsArrayView(desc) ? D3D12_SRV_DIMENSION_TEXTURE2DARRAY : D3D12_SRV_DIMENSION_TEXTURE2D;
}

D3D12_SRV_DIMENSION ToSrvDimensionFromView(TextureViewType viewType, uint32_t sampleCount) noexcept
{
    switch (viewType)
    {
    case TextureViewType::View2D:
        return sampleCount > 1u ? D3D12_SRV_DIMENSION_TEXTURE2DMS : D3D12_SRV_DIMENSION_TEXTURE2D;
    case TextureViewType::View2DArray:
        return sampleCount > 1u ? D3D12_SRV_DIMENSION_TEXTURE2DMSARRAY : D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
    case TextureViewType::ViewCube:
        return D3D12_SRV_DIMENSION_TEXTURECUBE;
    case TextureViewType::ViewCubeArray:
        return D3D12_SRV_DIMENSION_TEXTURECUBEARRAY;
    case TextureViewType::View3D:
        return D3D12_SRV_DIMENSION_TEXTURE3D;
    }
    return D3D12_SRV_DIMENSION_TEXTURE2D;
}

D3D12_FILTER ToNativeFilter(DX12::FilterId filter) noexcept
{
    return static_cast<D3D12_FILTER>(filter);
}

D3D12_TEXTURE_ADDRESS_MODE ToNativeAddressMode(DX12::AddressModeId mode) noexcept
{
    return static_cast<D3D12_TEXTURE_ADDRESS_MODE>(mode);
}
} // namespace

DX12Device::DX12Device() = default;

DX12Device::~DX12Device()
{
    Shutdown();
}

bool DX12Device::Initialize(const DeviceDesc& desc)
{
    if (m_Initialized)
    {
        return true;
    }

    m_Desc = desc;
    m_Vsync = desc.vsync;
    m_FramesInFlight = 3u;
    m_FrameIndex = 0u;
    m_FrameFenceValues.fill(0u);
    m_Health.store(DeviceHealth::Healthy, std::memory_order_release);

#if !defined(NDEBUG)
    Microsoft::WRL::ComPtr<ID3D12Debug> debugController;
    if (desc.enableValidation && SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debugController))))
    {
        debugController->EnableDebugLayer();
    }
#endif

    // Enable DRED before D3D12CreateDevice when validation is enabled or GE_DX12_DRED=1.
    const char* dredEnv = std::getenv("GE_DX12_DRED");
    const bool enableDred = desc.enableValidation || (dredEnv != nullptr && dredEnv[0] == '1');
#if defined(__ID3D12DeviceRemovedExtendedDataSettings1_INTERFACE_DEFINED__)
    if (enableDred)
    {
        Microsoft::WRL::ComPtr<ID3D12DeviceRemovedExtendedDataSettings1> dredSettings;
        if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&dredSettings))) && dredSettings)
        {
            dredSettings->SetAutoBreadcrumbsEnablement(D3D12_DRED_ENABLEMENT_FORCED_ON);
            dredSettings->SetPageFaultEnablement(D3D12_DRED_ENABLEMENT_FORCED_ON);
            dredSettings->SetBreadcrumbContextEnablement(D3D12_DRED_ENABLEMENT_FORCED_ON);
        }
    }
#else
    (void)enableDred;
#endif

    if (!CreateFactoryAndSelectAdapter(desc) ||
        !CreateLogicalDevice() ||
        !CreateQueuesAndFences() ||
        !CreateDescriptorHeaps() ||
        !CreateCommandSignatures())
    {
        Shutdown();
        return false;
    }

    m_BindlessResourcePool.Initialize(DX12::kMaxBindlessTier3Resources);
    m_BindlessSamplerPool.Initialize(DX12::kMaxBindlessTier3Samplers);

    m_AccelerationStructures = std::make_unique<DX12AccelerationStructures>(*this);
    if (!m_AccelerationStructures->Initialize())
    {
        m_AccelerationStructures.reset();
    }

    IQueryPool::Config qpCfg{};
    qpCfg.FramesInFlight = m_FramesInFlight;
    qpCfg.EnableValidation = desc.enableValidation;
    m_QueryPool = std::make_unique<DX12QueryPool>(m_Device.Get(), m_DirectQueue.Get(), qpCfg);
    if (!m_QueryPool->Initialize())
    {
        m_QueryPool.reset();
    }

    PopulateCapabilities();
    DX12::RegisterDefaultDx12UpscalingProviders(m_Capabilities.vendorId);
    m_Initialized = true;
    Logger::Log::Info("DX12Device: initialized ({})", m_HardwareDescription);
    return true;
}

void DX12Device::Shutdown()
{
    if (!m_Initialized && !m_Device)
    {
        return;
    }

    InvokePerDeviceCacheCleanups();

    if (m_Device)
    {
        WaitForIdle();
    }

    m_WindowTargets.ForEach([this](Handle /*h*/, std::unique_ptr<DX12Swapchain>& sc)
    {
        if (sc)
        {
            sc->Shutdown(*this);
        }
    });
    m_WindowTargets.Clear();
    m_ActiveWindowTarget = INVALID_HANDLE;

    m_RetiredObjects.clear();
    m_RootSigCache.Clear();

    if (m_QueryPool)
    {
        m_QueryPool->Shutdown();
        m_QueryPool.reset();
    }
    if (m_AccelerationStructures)
    {
        m_AccelerationStructures->Shutdown();
        m_AccelerationStructures.reset();
    }
    m_CustomIndirectSigs.clear();
    m_MipBlitPipeline.Reset();
    m_MipBlitRootSig.Reset();
    m_MipBlitFailed = false;
    m_LastSubmittedDirectFence = 0u;
    m_BindlessResourcePool.Shutdown();
    m_BindlessSamplerPool.Shutdown();

    m_Pipelines.Clear();
    m_DescriptorSets.Clear();
    m_TextureViews.Clear();
    m_Textures.Clear();
    m_Buffers.Clear();
    m_Samplers.Clear();
    m_Semaphores.ForEach([](Handle /*h*/, DX12SemaphoreObject& sem)
    {
        if (sem.Event != nullptr)
        {
            ::CloseHandle(sem.Event);
            sem.Event = nullptr;
        }
    });
    m_Semaphores.Clear();

    m_RtvAllocator.Shutdown();
    m_DsvAllocator.Shutdown();
    m_CpuResourceAllocator.Shutdown();
    m_ShaderResourceAllocator.Shutdown();
    m_CpuSamplerAllocator.Shutdown();
    m_ShaderSamplerAllocator.Shutdown();

    m_DrawIndirectSig.Reset();
    m_DrawIndexedIndirectSig.Reset();
    m_DispatchIndirectSig.Reset();
    m_DispatchMeshIndirectSig.Reset();

    m_RtvHeap.Reset();
    m_DsvHeap.Reset();
    m_CpuResourceHeap.Reset();
    m_ShaderResourceHeap.Reset();
    m_CpuSamplerHeap.Reset();
    m_ShaderSamplerHeap.Reset();

    auto closeFence = [](FenceState& fs)
    {
        if (fs.Event != nullptr)
        {
            ::CloseHandle(fs.Event);
            fs.Event = nullptr;
        }
        fs.Fence.Reset();
        fs.NextValue = 1u;
    };
    closeFence(m_DirectFence);
    closeFence(m_ComputeFence);
    closeFence(m_CopyFence);

    m_DirectQueue.Reset();
    m_ComputeQueue.Reset();
    m_CopyQueue.Reset();
    m_Device.Reset();
    m_Adapter.Reset();
    m_Factory.Reset();
    m_Initialized = false;
}

bool DX12Device::CreateFactoryAndSelectAdapter(const DeviceDesc& desc)
{
    UINT factoryFlags = 0u;
#if !defined(NDEBUG)
    if (desc.enableValidation)
    {
        factoryFlags |= DXGI_CREATE_FACTORY_DEBUG;
    }
#endif

    const HRESULT hr = CreateDXGIFactory2(factoryFlags, IID_PPV_ARGS(&m_Factory));
    if (FAILED(hr) || !m_Factory)
    {
        Logger::Log::Error("DX12Device: CreateDXGIFactory2 failed (hr=0x{:08x})", static_cast<uint32_t>(hr));
        return false;
    }

    int bestScore = std::numeric_limits<int>::min();
    Microsoft::WRL::ComPtr<IDXGIAdapter1> bestAdapter;

    for (UINT idx = 0;; ++idx)
    {
        Microsoft::WRL::ComPtr<IDXGIAdapter1> candidate;
        if (m_Factory->EnumAdapters1(idx, &candidate) == DXGI_ERROR_NOT_FOUND)
        {
            break;
        }

        DXGI_ADAPTER_DESC1 ad{};
        if (FAILED(candidate->GetDesc1(&ad)))
        {
            continue;
        }
        if ((ad.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0u)
        {
            continue;
        }
        if (FAILED(D3D12CreateDevice(candidate.Get(), D3D_FEATURE_LEVEL_12_0, _uuidof(ID3D12Device), nullptr)))
        {
            continue;
        }

        const int vramScore = static_cast<int>(std::min<SIZE_T>(ad.DedicatedVideoMemory / (1024ull * 1024ull), 65536u));
        const int score = (ad.DedicatedVideoMemory > 0u ? 100000 : 10000) + vramScore;
        if (score > bestScore)
        {
            bestScore = score;
            bestAdapter = candidate;
        }
    }

    if (bestAdapter)
    {
        m_Adapter = bestAdapter;
        m_UsingWarpAdapter = false;
        return true;
    }

    // Fall back to software WARP adapter for headless or virtualized environments.
    Microsoft::WRL::ComPtr<IDXGIAdapter1> warpAdapter;
    if (SUCCEEDED(m_Factory->EnumWarpAdapter(IID_PPV_ARGS(&warpAdapter))) && warpAdapter)
    {
        m_Adapter = warpAdapter;
        m_UsingWarpAdapter = true;
        Logger::Log::Warning("DX12Device: no hardware D3D12 adapter found; falling back to software WARP adapter");
        return true;
    }

    Logger::Log::Error("DX12Device: no usable D3D12 adapter (hardware or WARP) found");
    return false;
}

bool DX12Device::CreateLogicalDevice()
{
    const D3D_FEATURE_LEVEL levels[] = {
        D3D_FEATURE_LEVEL_12_2,
        D3D_FEATURE_LEVEL_12_1,
        D3D_FEATURE_LEVEL_12_0,
    };

    HRESULT hr = E_FAIL;
    for (D3D_FEATURE_LEVEL fl : levels)
    {
        hr = D3D12CreateDevice(m_Adapter.Get(), fl, IID_PPV_ARGS(&m_Device));
        if (SUCCEEDED(hr) && m_Device)
        {
            m_FeatureLevel = fl;
            return true;
        }
    }

    Logger::Log::Error("DX12Device: D3D12CreateDevice failed across feature levels 12_2..12_0 (hr=0x{:08x})",
                       static_cast<uint32_t>(hr));
    return false;
}

bool DX12Device::CreateQueuesAndFences()
{
    auto createQueue = [this](D3D12_COMMAND_LIST_TYPE type, const char* name,
                              Microsoft::WRL::ComPtr<ID3D12CommandQueue>& outQueue) -> bool
    {
        D3D12_COMMAND_QUEUE_DESC qd{};
        qd.Type = type;
        qd.Priority = D3D12_COMMAND_QUEUE_PRIORITY_NORMAL;
        const HRESULT hr = m_Device->CreateCommandQueue(&qd, IID_PPV_ARGS(&outQueue));
        if (FAILED(hr))
        {
            Logger::Log::Error("DX12Device: CreateCommandQueue({}) failed (hr=0x{:08x})",
                               name, static_cast<uint32_t>(hr));
            return false;
        }
        SetResourceName(outQueue.Get(), name);
        return true;
    };

    auto createFence = [this](FenceState& fs) -> bool
    {
        const HRESULT hr = m_Device->CreateFence(0u, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fs.Fence));
        if (FAILED(hr))
        {
            Logger::Log::Error("DX12Device: CreateFence failed (hr=0x{:08x})", static_cast<uint32_t>(hr));
            return false;
        }
        fs.Event = ::CreateEventW(nullptr, FALSE, FALSE, nullptr);
        fs.NextValue = 1u;
        return fs.Event != nullptr;
    };

    return createQueue(D3D12_COMMAND_LIST_TYPE_DIRECT, "DX12DirectQueue", m_DirectQueue) &&
           createQueue(D3D12_COMMAND_LIST_TYPE_COMPUTE, "DX12ComputeQueue", m_ComputeQueue) &&
           createQueue(D3D12_COMMAND_LIST_TYPE_COPY, "DX12CopyQueue", m_CopyQueue) &&
           createFence(m_DirectFence) &&
           createFence(m_ComputeFence) &&
           createFence(m_CopyFence);
}

bool DX12Device::CreateDescriptorHeaps()
{
    auto createHeap = [this](D3D12_DESCRIPTOR_HEAP_TYPE type, uint32_t count, bool shaderVisible,
                             const char* name, Microsoft::WRL::ComPtr<ID3D12DescriptorHeap>& outHeap) -> bool
    {
        D3D12_DESCRIPTOR_HEAP_DESC hd{};
        hd.Type = type;
        hd.NumDescriptors = count;
        hd.Flags = shaderVisible ? D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE : D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
        const HRESULT hr = m_Device->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&outHeap));
        if (FAILED(hr))
        {
            Logger::Log::Error("DX12Device: CreateDescriptorHeap({}) failed (hr=0x{:08x})",
                               name, static_cast<uint32_t>(hr));
            return false;
        }
        SetResourceName(outHeap.Get(), name);
        return true;
    };

    const uint32_t rtvSize = m_Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    const uint32_t dsvSize = m_Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
    const uint32_t cbvSize = m_Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    const uint32_t sampSize = m_Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER);

    const uint32_t shaderResTotal = kShaderResourcePersistentCapacity +
                                    kShaderResourceTransientPerFrame * m_FramesInFlight;
    const uint32_t shaderSampTotal = kShaderSamplerTransientPerFrame * m_FramesInFlight;

    if (!createHeap(D3D12_DESCRIPTOR_HEAP_TYPE_RTV, kRtvHeapCapacity, false, "DX12RtvHeap", m_RtvHeap) ||
        !createHeap(D3D12_DESCRIPTOR_HEAP_TYPE_DSV, kDsvHeapCapacity, false, "DX12DsvHeap", m_DsvHeap) ||
        !createHeap(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, kCpuResourceHeapCapacity, false,
                    "DX12CpuResourceHeap", m_CpuResourceHeap) ||
        !createHeap(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, shaderResTotal, true,
                    "DX12ShaderResourceHeap", m_ShaderResourceHeap) ||
        !createHeap(D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER, kCpuSamplerHeapCapacity, false,
                    "DX12CpuSamplerHeap", m_CpuSamplerHeap) ||
        !createHeap(D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER, shaderSampTotal, true,
                    "DX12ShaderSamplerHeap", m_ShaderSamplerHeap))
    {
        return false;
    }

    auto makeConfig = [](DX12::DescriptorHeapKind kind, uint32_t persistent, uint32_t transientPerFrame,
                         uint32_t fif, uint32_t size, ID3D12DescriptorHeap* heap, bool shaderVisible)
    {
        DX12::DescriptorHeapConfig cfg{};
        cfg.Kind = kind;
        cfg.PersistentCapacity = persistent;
        cfg.TransientPerFrameCapacity = transientPerFrame;
        cfg.FramesInFlight = fif;
        cfg.DescriptorSizeBytes = size;
        cfg.CpuBaseHandle = static_cast<uint64_t>(heap->GetCPUDescriptorHandleForHeapStart().ptr);
        cfg.GpuBaseHandle = shaderVisible ? static_cast<uint64_t>(heap->GetGPUDescriptorHandleForHeapStart().ptr) : 0u;
        cfg.ShaderVisible = shaderVisible;
        return cfg;
    };

    return m_RtvAllocator.Initialize(
               makeConfig(DX12::DescriptorHeapKind::Rtv, kRtvHeapCapacity, 0u, m_FramesInFlight,
                          rtvSize, m_RtvHeap.Get(), false)) &&
           m_DsvAllocator.Initialize(
               makeConfig(DX12::DescriptorHeapKind::Dsv, kDsvHeapCapacity, 0u, m_FramesInFlight,
                          dsvSize, m_DsvHeap.Get(), false)) &&
           m_CpuResourceAllocator.Initialize(
               makeConfig(DX12::DescriptorHeapKind::CbvSrvUav, kCpuResourceHeapCapacity, 0u, m_FramesInFlight,
                          cbvSize, m_CpuResourceHeap.Get(), false)) &&
           m_ShaderResourceAllocator.Initialize(
               makeConfig(DX12::DescriptorHeapKind::CbvSrvUav, kShaderResourcePersistentCapacity,
                          kShaderResourceTransientPerFrame, m_FramesInFlight, cbvSize,
                          m_ShaderResourceHeap.Get(), true)) &&
           m_CpuSamplerAllocator.Initialize(
               makeConfig(DX12::DescriptorHeapKind::Sampler, kCpuSamplerHeapCapacity, 0u, m_FramesInFlight,
                          sampSize, m_CpuSamplerHeap.Get(), false)) &&
           m_ShaderSamplerAllocator.Initialize(
               makeConfig(DX12::DescriptorHeapKind::Sampler, 0u, kShaderSamplerTransientPerFrame,
                          m_FramesInFlight, sampSize, m_ShaderSamplerHeap.Get(), true));
}

bool DX12Device::CreateCommandSignatures()
{
    D3D12_INDIRECT_ARGUMENT_DESC drawArg{};
    drawArg.Type = D3D12_INDIRECT_ARGUMENT_TYPE_DRAW;
    D3D12_COMMAND_SIGNATURE_DESC drawDesc{};
    drawDesc.ByteStride = sizeof(D3D12_DRAW_ARGUMENTS);
    drawDesc.NumArgumentDescs = 1u;
    drawDesc.pArgumentDescs = &drawArg;
    if (FAILED(m_Device->CreateCommandSignature(&drawDesc, nullptr, IID_PPV_ARGS(&m_DrawIndirectSig))))
    {
        return false;
    }

    D3D12_INDIRECT_ARGUMENT_DESC drawIdxArg{};
    drawIdxArg.Type = D3D12_INDIRECT_ARGUMENT_TYPE_DRAW_INDEXED;
    D3D12_COMMAND_SIGNATURE_DESC drawIdxDesc{};
    drawIdxDesc.ByteStride = sizeof(D3D12_DRAW_INDEXED_ARGUMENTS);
    drawIdxDesc.NumArgumentDescs = 1u;
    drawIdxDesc.pArgumentDescs = &drawIdxArg;
    if (FAILED(m_Device->CreateCommandSignature(&drawIdxDesc, nullptr, IID_PPV_ARGS(&m_DrawIndexedIndirectSig))))
    {
        return false;
    }

    D3D12_INDIRECT_ARGUMENT_DESC dispArg{};
    dispArg.Type = D3D12_INDIRECT_ARGUMENT_TYPE_DISPATCH;
    D3D12_COMMAND_SIGNATURE_DESC dispDesc{};
    dispDesc.ByteStride = sizeof(D3D12_DISPATCH_ARGUMENTS);
    dispDesc.NumArgumentDescs = 1u;
    dispDesc.pArgumentDescs = &dispArg;
    if (FAILED(m_Device->CreateCommandSignature(&dispDesc, nullptr, IID_PPV_ARGS(&m_DispatchIndirectSig))))
    {
        return false;
    }

#if defined(GE_DX12_HAS_DIRECTX_HEADERS) || defined(__ID3D12GraphicsCommandList6_INTERFACE_DEFINED__)
    D3D12_FEATURE_DATA_D3D12_OPTIONS7 opts7{};
    if (SUCCEEDED(m_Device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS7, &opts7, sizeof(opts7))) &&
        opts7.MeshShaderTier >= D3D12_MESH_SHADER_TIER_1)
    {
        D3D12_INDIRECT_ARGUMENT_DESC meshArg{};
        meshArg.Type = D3D12_INDIRECT_ARGUMENT_TYPE_DISPATCH_MESH;
        D3D12_COMMAND_SIGNATURE_DESC meshDesc{};
        meshDesc.ByteStride = sizeof(D3D12_DISPATCH_MESH_ARGUMENTS);
        meshDesc.NumArgumentDescs = 1u;
        meshDesc.pArgumentDescs = &meshArg;
        if (FAILED(m_Device->CreateCommandSignature(&meshDesc, nullptr, IID_PPV_ARGS(&m_DispatchMeshIndirectSig))))
        {
            Logger::Log::Warning("DX12Device: DispatchMesh indirect command signature creation failed");
        }
    }
#endif
    return true;
}

void DX12Device::PopulateCapabilities()
{
    DXGI_ADAPTER_DESC1 ad{};
    if (m_Adapter && SUCCEEDED(m_Adapter->GetDesc1(&ad)))
    {
        m_Capabilities.vendorId = ad.VendorId;
        m_Capabilities.vendor = ClassifyGpuVendor(ad.VendorId);
        m_Capabilities.dedicatedVideoMemory = static_cast<size_t>(ad.DedicatedVideoMemory);
        m_Capabilities.sharedSystemMemory = static_cast<size_t>(ad.SharedSystemMemory);
        m_HardwareDescription = WideToUtf8(ad.Description);
        if (m_UsingWarpAdapter)
        {
            m_HardwareDescription += " (WARP)";
        }
        m_HardwareDescription += (m_FeatureLevel == D3D_FEATURE_LEVEL_12_2) ? "  D3D12.2"
                                 : (m_FeatureLevel == D3D_FEATURE_LEVEL_12_1) ? "  D3D12.1"
                                                                               : "  D3D12.0";
    }

    D3D12_FEATURE_DATA_D3D12_OPTIONS opts{};
    if (SUCCEEDED(m_Device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS, &opts, sizeof(opts))))
    {
        m_ResourceBindingTier = static_cast<uint32_t>(opts.ResourceBindingTier);
        m_Capabilities.supportsShaderFloat64 = (opts.DoublePrecisionFloatShaderOps == TRUE);
    }

    D3D12_FEATURE_DATA_D3D12_OPTIONS1 opts1{};
    if (SUCCEEDED(m_Device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS1, &opts1, sizeof(opts1))))
    {
        m_Capabilities.supportsShaderInt64 = (opts1.Int64ShaderOps == TRUE);
    }

    D3D12_FEATURE_DATA_D3D12_OPTIONS5 opts5{};
    if (SUCCEEDED(m_Device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS5, &opts5, sizeof(opts5))))
    {
        m_HardwareRayTracingTier = static_cast<uint32_t>(opts5.RaytracingTier);
    }

    D3D12_FEATURE_DATA_D3D12_OPTIONS6 opts6{};
    if (SUCCEEDED(m_Device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS6, &opts6, sizeof(opts6))))
    {
        m_SupportsVariableRateShading =
            opts6.VariableShadingRateTier >= D3D12_VARIABLE_SHADING_RATE_TIER_1;
        m_SupportsVariableRateShadingImage =
            opts6.VariableShadingRateTier >= D3D12_VARIABLE_SHADING_RATE_TIER_2;
        if (m_SupportsVariableRateShadingImage)
        {
            m_VrsTileWidth = static_cast<uint32_t>(opts6.ShadingRateImageTileSize);
            m_VrsTileHeight = static_cast<uint32_t>(opts6.ShadingRateImageTileSize);
        }
    }

    D3D12_FEATURE_DATA_D3D12_OPTIONS7 opts7{};
    if (SUCCEEDED(m_Device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS7, &opts7, sizeof(opts7))))
    {
        m_HardwareMeshShaderTier = static_cast<uint32_t>(opts7.MeshShaderTier);
    }

    D3D12_FEATURE_DATA_SHADER_MODEL smData{D3D_SHADER_MODEL_6_6};
    if (SUCCEEDED(m_Device->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL, &smData, sizeof(smData))))
    {
        m_ShaderModel = static_cast<uint32_t>(smData.HighestShaderModel);
    }

#if defined(GE_DX12_HAS_DIRECTX_HEADERS)
    D3D12_FEATURE_DATA_D3D12_OPTIONS9 opts9{};
    if (SUCCEEDED(m_Device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS9, &opts9, sizeof(opts9))))
    {
        m_SupportsAtomicInt64 = (opts9.AtomicInt64OnTypedResourceSupported == TRUE) ||
                                (opts9.AtomicInt64OnGroupSharedSupported == TRUE);
    }

    D3D12_FEATURE_DATA_D3D12_OPTIONS12 opts12{};
    if (SUCCEEDED(m_Device->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS12, &opts12, sizeof(opts12))))
    {
        m_SupportsEnhancedBarriers = (opts12.EnhancedBarriersSupported == TRUE);
    }
#endif

    D3D12_FEATURE_DATA_ARCHITECTURE1 arch{};
    if (SUCCEEDED(m_Device->CheckFeatureSupport(D3D12_FEATURE_ARCHITECTURE1, &arch, sizeof(arch))))
    {
        DeviceMemoryTopology topology{};
        topology.isUnifiedMemory = (arch.UMA == TRUE);
        topology.deviceLocalHeapBytesTotal = m_Capabilities.dedicatedVideoMemory;
        m_Capabilities.memoryTopology = topology;
    }

    Microsoft::WRL::ComPtr<ID3D12Device2> device2;
    const bool hasDevice2 = SUCCEEDED(m_Device.As(&device2)) && (device2 != nullptr);

    const bool hasSm66Bindless = (m_ShaderModel >= static_cast<uint32_t>(D3D_SHADER_MODEL_6_6)) &&
                                 (m_ResourceBindingTier >= static_cast<uint32_t>(D3D12_RESOURCE_BINDING_TIER_3)) &&
                                 !m_Desc.forceDisableBindlessResources;
    const bool hasDxr11 = (m_HardwareRayTracingTier >= static_cast<uint32_t>(D3D12_RAYTRACING_TIER_1_1)) &&
                          (m_AccelerationStructures != nullptr);
    const bool hasMesh = (m_HardwareMeshShaderTier >= static_cast<uint32_t>(D3D12_MESH_SHADER_TIER_1)) &&
                         hasDevice2;

    m_Capabilities.supportsBindlessResources = hasSm66Bindless;
    m_Capabilities.maxBindlessTextures = hasSm66Bindless ? DX12::kMaxBindlessTier3Resources : 0u;
    m_Capabilities.maxBindlessBuffers = hasSm66Bindless ? DX12::kMaxBindlessTier3Resources : 0u;
    m_Capabilities.supportsBufferDeviceAddress = true;
    m_Capabilities.supportsRayTracing = hasDxr11;
    m_Capabilities.supportsRayQuery = hasDxr11;
    m_Capabilities.supportsMeshShaders = hasMesh;
    m_Capabilities.supportsTemporalMeshlets = hasMesh;
    m_Capabilities.supportsIndirectMeshTasks = hasMesh && (m_DispatchMeshIndirectSig != nullptr);
    m_Capabilities.supportsDrawIndirectCountNative = true;
    m_Capabilities.supportsVariableRateShading = m_SupportsVariableRateShading;
    m_Capabilities.supportsVariableRateShadingImage = m_SupportsVariableRateShadingImage;
    m_Capabilities.vrsTileWidth = m_VrsTileWidth;
    m_Capabilities.vrsTileHeight = m_VrsTileHeight;
    m_Capabilities.supportsTextureCompressionBC = true;
    m_Capabilities.supportsDualSourceBlending = true;
    m_Capabilities.supportsIndependentBlend = true;
    m_Capabilities.supportsTextureLayerCopy = true;
    m_Capabilities.supportsMultithreadedResourceCreation = true;
    m_Capabilities.supportsMappableStorageBuffers = false;
    m_Capabilities.maxTextureDimension2D = D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION;
    m_Capabilities.maxTextureDimension3D = D3D12_REQ_TEXTURE3D_U_V_OR_W_DIMENSION;
    m_Capabilities.maxTextureArrayLayers = D3D12_REQ_TEXTURE2D_ARRAY_AXIS_DIMENSION;
    m_Capabilities.maxMSAASamples = 8u;
    m_Capabilities.maxSamplerAnisotropy = 16.0f;
    m_Capabilities.minStorageBufferOffsetAlignment = DX12::kConstantBufferAlignmentBytes;
    m_Capabilities.textureCopyRowPitchAlignment = DX12::kTextureCopyRowPitchAlignmentBytes;
    m_Capabilities.preferredDepthAndStencilFormat = TextureFormat::D32_SFLOAT_S8_UINT;
}

void DX12Device::PrintCapabilityReport() const
{
    Logger::Log::Info(
        "DX12Device capabilities: {} | SM=0x{:x} | ResourceBindingTier={} | Bindless={} | "
        "RayTracingTier={} | MeshShaderTier={} | EnhancedBarriers={} | Int64={} | AtomicInt64={} | Float64={}",
        m_HardwareDescription, m_ShaderModel, m_ResourceBindingTier, m_Capabilities.supportsBindlessResources,
        m_HardwareRayTracingTier, m_HardwareMeshShaderTier, m_SupportsEnhancedBarriers,
        m_Capabilities.supportsShaderInt64, m_SupportsAtomicInt64, m_Capabilities.supportsShaderFloat64);
}

uint32_t DX12Device::GetPipelinePushConstantRangeCount(PipelineHandle pipeline) const
{
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    const DX12PipelineObject* obj = m_Pipelines.Get(ToGeneric(pipeline));
    return obj ? static_cast<uint32_t>(obj->PushRanges.size()) : 0u;
}

bool DX12Device::GetPipelinePushConstantRangeInfo(PipelineHandle pipeline, uint32_t id,
                                                  PushConstantRangeInfo& outInfo) const
{
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    const DX12PipelineObject* obj = m_Pipelines.Get(ToGeneric(pipeline));
    if (obj == nullptr || id >= obj->PushRanges.size())
    {
        return false;
    }
    const DX12PushRange& r = obj->PushRanges[id];
    outInfo = {id, r.Name.c_str(), r.Offset, r.Size, r.StagesMask};
    return true;
}

bool DX12Device::FindPipelinePushConstantRangeId(PipelineHandle pipeline, const char* name, uint32_t& outId) const
{
    if (name == nullptr)
    {
        return false;
    }
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    const DX12PipelineObject* obj = m_Pipelines.Get(ToGeneric(pipeline));
    if (obj == nullptr)
    {
        return false;
    }
    for (uint32_t i = 0; i < obj->PushRanges.size(); ++i)
    {
        if (obj->PushRanges[i].Name == name)
        {
            outId = i;
            return true;
        }
    }
    return false;
}

bool DX12Device::GetPipelinePushConstantInfo(PipelineHandle pipeline, PipelinePushConstantInfo& outInfo) const
{
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    const DX12PipelineObject* obj = m_Pipelines.Get(ToGeneric(pipeline));
    if (obj == nullptr || obj->PushConstantSize == 0u)
    {
        return false;
    }
    outInfo = {obj->PushConstantSize, obj->PushConstantStagesMask};
    return true;
}

BufferHandle DX12Device::CreateBuffer(const BufferDesc& desc)
{
    if (!m_Device || desc.size == 0u)
    {
        return INVALID_BUFFER_HANDLE;
    }

    const bool isUniform = (static_cast<BufferUsage>(desc.usage) & BufferUsage::Uniform) != BufferUsage::None;
    const uint64_t sizeBytes = isUniform ? AlignUpBytes(desc.size, DX12::kConstantBufferAlignmentBytes)
                                         : static_cast<uint64_t>(desc.size);

    D3D12_HEAP_PROPERTIES heapProps{};
    D3D12_RESOURCE_STATES initialState = D3D12_RESOURCE_STATE_COMMON;
    switch (desc.memoryUsage)
    {
    case BufferMemoryUsage::Upload:
    case BufferMemoryUsage::UploadDeviceLocalPreferred:
        heapProps.Type = D3D12_HEAP_TYPE_UPLOAD;
        initialState = D3D12_RESOURCE_STATE_GENERIC_READ;
        break;
    case BufferMemoryUsage::Readback:
        heapProps.Type = D3D12_HEAP_TYPE_READBACK;
        initialState = D3D12_RESOURCE_STATE_COPY_DEST;
        break;
    case BufferMemoryUsage::Auto:
    case BufferMemoryUsage::DeviceLocal:
        heapProps.Type = D3D12_HEAP_TYPE_DEFAULT;
        initialState = D3D12_RESOURCE_STATE_COMMON;
        break;
    }

    D3D12_RESOURCE_DESC resDesc{};
    resDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    resDesc.Width = sizeBytes;
    resDesc.Height = 1u;
    resDesc.DepthOrArraySize = 1u;
    resDesc.MipLevels = 1u;
    resDesc.Format = DXGI_FORMAT_UNKNOWN;
    resDesc.SampleDesc.Count = 1u;
    resDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    resDesc.Flags = heapProps.Type == D3D12_HEAP_TYPE_DEFAULT
                        ? static_cast<D3D12_RESOURCE_FLAGS>(DX12::ToDx12BufferResourceFlags(desc.usage))
                        : D3D12_RESOURCE_FLAG_NONE;

    DX12BufferObject obj{};
    obj.SizeBytes = sizeBytes;
    obj.Usage = desc.usage;
    obj.MemoryUsage = desc.memoryUsage;
    if (desc.debugName != nullptr)
    {
        obj.DebugName = desc.debugName;
    }

    const HRESULT hr = m_Device->CreateCommittedResource(
        &heapProps, D3D12_HEAP_FLAG_NONE, &resDesc, initialState, nullptr, IID_PPV_ARGS(&obj.Resource));
    if (FAILED(hr) || !obj.Resource)
    {
        Logger::Log::Error("DX12Device::CreateBuffer('{}') failed (hr=0x{:08x})",
                           obj.DebugName, static_cast<uint32_t>(hr));
        RecordDeviceFailure(hr, "CreateCommittedResource(Buffer)");
        return INVALID_BUFFER_HANDLE;
    }

    SetResourceName(obj.Resource.Get(), desc.debugName);

    const bool persistentlyMapped = (desc.flags & BufferCreateFlags::PersistentlyMapped) != BufferCreateFlags::None;
    if (persistentlyMapped && (heapProps.Type == D3D12_HEAP_TYPE_UPLOAD || heapProps.Type == D3D12_HEAP_TYPE_READBACK))
    {
        D3D12_RANGE emptyRead{0u, 0u};
        const D3D12_RANGE* readRange = (heapProps.Type == D3D12_HEAP_TYPE_UPLOAD) ? &emptyRead : nullptr;
        if (SUCCEEDED(obj.Resource->Map(0u, readRange, &obj.MappedPtr)))
        {
            obj.MapRefCount = 1u;
        }
    }

    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    return FromGeneric<BufferTag>(m_Buffers.Create(std::move(obj)));
}

TextureHandle DX12Device::CreateTexture(const TextureDesc& desc)
{
    if (!m_Device || desc.width == 0u || desc.height == 0u)
    {
        return INVALID_TEXTURE_HANDLE;
    }
    if (TextureSizeGateRefuses(*this, desc) || TextureFormatSupportGateRefuses(*this, desc))
    {
        return INVALID_TEXTURE_HANDLE;
    }

    const auto format = static_cast<TextureFormat>(desc.format);
    const DX12::FormatInfo info = DX12::GetFormatInfo(format);
    if (info.Format == DX12::DxgiFormatId::Unknown)
    {
        return INVALID_TEXTURE_HANDLE;
    }

    const bool is3D = IsVolumeTexture(desc);
    const bool wantsSrv = (static_cast<TextureUsage>(desc.usage) & TextureUsage::ShaderResource) != TextureUsage::None;
    const DXGI_FORMAT resourceFormat = static_cast<DXGI_FORMAT>(
        (info.IsDepthStencil && wantsSrv) ? info.TypelessFormat : info.Format);

    D3D12_HEAP_PROPERTIES heapProps{};
    heapProps.Type = D3D12_HEAP_TYPE_DEFAULT;

    D3D12_RESOURCE_DESC resDesc{};
    resDesc.Dimension = is3D ? D3D12_RESOURCE_DIMENSION_TEXTURE3D : D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    resDesc.Width = desc.width;
    resDesc.Height = desc.height;
    resDesc.DepthOrArraySize = static_cast<UINT16>(is3D ? desc.depth : desc.arrayLayers);
    resDesc.MipLevels = static_cast<UINT16>(std::max(1u, desc.mipLevels));
    resDesc.Format = resourceFormat;
    resDesc.SampleDesc.Count = std::max(1u, desc.sampleCount);
    resDesc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    resDesc.Flags = static_cast<D3D12_RESOURCE_FLAGS>(DX12::ToDx12TextureResourceFlags(desc.usage, format));

    D3D12_RESOURCE_STATES initialState = static_cast<D3D12_RESOURCE_STATES>(
        DX12::ToDx12ResourceState(desc.initialState));
    D3D12_CLEAR_VALUE clearValue{};
    const D3D12_CLEAR_VALUE* clearPtr = nullptr;
    if ((resDesc.Flags & D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL) != 0)
    {
        clearValue.Format = static_cast<DXGI_FORMAT>(info.Format);
        clearValue.DepthStencil.Depth = ReverseZ::kClearFar;
        clearValue.DepthStencil.Stencil = 0u;
        clearPtr = &clearValue;
    }
    else if ((resDesc.Flags & D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET) != 0)
    {
        clearValue.Format = static_cast<DXGI_FORMAT>(info.Format);
        clearPtr = &clearValue;
    }

    DX12TextureObject obj{};
    obj.Format = format;
    obj.NativeFormat = resourceFormat;
    obj.Width = desc.width;
    obj.Height = desc.height;
    obj.Depth = is3D ? desc.depth : 1u;
    obj.MipLevels = std::max(1u, desc.mipLevels);
    obj.ArrayLayers = is3D ? 1u : std::max(1u, desc.arrayLayers);
    obj.SampleCount = std::max(1u, desc.sampleCount);
    obj.Usage = desc.usage;
    if (desc.debugName != nullptr)
    {
        obj.DebugName = desc.debugName;
    }

    const HRESULT hr = m_Device->CreateCommittedResource(
        &heapProps, D3D12_HEAP_FLAG_NONE, &resDesc, initialState, clearPtr, IID_PPV_ARGS(&obj.Resource));
    if (FAILED(hr) || !obj.Resource)
    {
        Logger::Log::Error("DX12Device::CreateTexture('{}') failed (hr=0x{:08x})",
                           obj.DebugName, static_cast<uint32_t>(hr));
        RecordDeviceFailure(hr, "CreateCommittedResource(Texture)");
        return INVALID_TEXTURE_HANDLE;
    }
    SetResourceName(obj.Resource.Get(), desc.debugName);

    if (wantsSrv && m_CpuResourceAllocator.AllocatePersistent(1u, obj.SrvAlloc))
    {
        D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
        srv.Format = static_cast<DXGI_FORMAT>(info.SrvFormat);
        srv.ViewDimension = ToSrvDimension(desc);
        srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        if (srv.ViewDimension == D3D12_SRV_DIMENSION_TEXTURE2D)
        {
            srv.Texture2D.MipLevels = obj.MipLevels;
        }
        else if (srv.ViewDimension == D3D12_SRV_DIMENSION_TEXTURE2DARRAY)
        {
            srv.Texture2DArray.MipLevels = obj.MipLevels;
            srv.Texture2DArray.ArraySize = obj.ArrayLayers;
        }
        else if (srv.ViewDimension == D3D12_SRV_DIMENSION_TEXTURECUBE)
        {
            srv.TextureCube.MipLevels = obj.MipLevels;
        }
        else if (srv.ViewDimension == D3D12_SRV_DIMENSION_TEXTURECUBEARRAY)
        {
            srv.TextureCubeArray.MipLevels = obj.MipLevels;
            srv.TextureCubeArray.NumCubes = obj.ArrayLayers / 6u;
        }
        else if (srv.ViewDimension == D3D12_SRV_DIMENSION_TEXTURE3D)
        {
            srv.Texture3D.MipLevels = obj.MipLevels;
        }
        m_Device->CreateShaderResourceView(obj.Resource.Get(), &srv,
                                           D3D12_CPU_DESCRIPTOR_HANDLE{static_cast<SIZE_T>(obj.SrvAlloc.CpuHandle)});
    }

    if ((resDesc.Flags & D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS) != 0 &&
        m_CpuResourceAllocator.AllocatePersistent(1u, obj.UavAlloc))
    {
        m_Device->CreateUnorderedAccessView(obj.Resource.Get(), nullptr, nullptr,
                                            D3D12_CPU_DESCRIPTOR_HANDLE{static_cast<SIZE_T>(obj.UavAlloc.CpuHandle)});
    }

    if ((resDesc.Flags & D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET) != 0 &&
        m_RtvAllocator.AllocatePersistent(1u, obj.RtvAlloc))
    {
        m_Device->CreateRenderTargetView(obj.Resource.Get(), nullptr,
                                         D3D12_CPU_DESCRIPTOR_HANDLE{static_cast<SIZE_T>(obj.RtvAlloc.CpuHandle)});
    }

    if ((resDesc.Flags & D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL) != 0 &&
        m_DsvAllocator.AllocatePersistent(1u, obj.DsvAlloc))
    {
        D3D12_DEPTH_STENCIL_VIEW_DESC dsv{};
        dsv.Format = static_cast<DXGI_FORMAT>(info.Format);
        dsv.ViewDimension = obj.SampleCount > 1u ? D3D12_DSV_DIMENSION_TEXTURE2DMS : D3D12_DSV_DIMENSION_TEXTURE2D;
        m_Device->CreateDepthStencilView(obj.Resource.Get(), &dsv,
                                         D3D12_CPU_DESCRIPTOR_HANDLE{static_cast<SIZE_T>(obj.DsvAlloc.CpuHandle)});
    }

    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    return FromGeneric<TextureTag>(m_Textures.Create(std::move(obj)));
}

SamplerHandle DX12Device::CreateSampler(const SamplerDesc& desc)
{
    if (!m_Device)
    {
        return INVALID_SAMPLER_HANDLE;
    }

    DX12SamplerObject obj{};
    if (!m_CpuSamplerAllocator.AllocatePersistent(1u, obj.CpuAlloc))
    {
        Logger::Log::Error("DX12Device::CreateSampler: CPU sampler heap exhausted");
        return INVALID_SAMPLER_HANDLE;
    }

    D3D12_SAMPLER_DESC sd{};
    sd.Filter = ToNativeFilter(DX12::ToDx12Filter(
        desc.minFilter, desc.magFilter, desc.mipFilter, desc.compareEnable, desc.maxAnisotropy));
    sd.AddressU = ToNativeAddressMode(DX12::ToDx12AddressMode(desc.addressModeU));
    sd.AddressV = ToNativeAddressMode(DX12::ToDx12AddressMode(desc.addressModeV));
    sd.AddressW = ToNativeAddressMode(DX12::ToDx12AddressMode(desc.addressModeW));
    sd.MipLODBias = desc.mipLodBias;
    sd.MaxAnisotropy = static_cast<UINT>(std::clamp(desc.maxAnisotropy, 1.0f, 16.0f));
    sd.ComparisonFunc = desc.compareEnable
                            ? static_cast<D3D12_COMPARISON_FUNC>(DX12::ToDx12ComparisonFunc(desc.compareOp))
                            : D3D12_COMPARISON_FUNC_NEVER;
    const float borderVal = desc.borderColor != 0u ? 1.0f : 0.0f;
    sd.BorderColor[0] = borderVal;
    sd.BorderColor[1] = borderVal;
    sd.BorderColor[2] = borderVal;
    sd.BorderColor[3] = 1.0f;
    sd.MinLOD = desc.minLod;
    sd.MaxLOD = desc.maxLod;

    m_Device->CreateSampler(&sd, D3D12_CPU_DESCRIPTOR_HANDLE{static_cast<SIZE_T>(obj.CpuAlloc.CpuHandle)});
    if (desc.debugName != nullptr)
    {
        obj.DebugName = desc.debugName;
    }

    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    return FromGeneric<SamplerTag>(m_Samplers.Create(std::move(obj)));
}

TextureViewHandle DX12Device::CreateTextureView(TextureHandle texture, const TextureViewDesc& desc)
{
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    DX12TextureObject* tex = m_Textures.Get(ToGeneric(texture));
    if (tex == nullptr || !tex->Resource)
    {
        return INVALID_TEXTURE_VIEW_HANDLE;
    }

    const TextureFormat effectiveFmt =
        desc.formatOverride != 0u ? static_cast<TextureFormat>(desc.formatOverride) : tex->Format;
    const DX12::FormatInfo info = DX12::GetFormatInfo(effectiveFmt);

    DX12TextureViewObject view{};
    view.OwnerTexture = texture;
    if (desc.debugName != nullptr)
    {
        view.DebugName = desc.debugName;
    }

    const uint32_t mipLevels = desc.levelCount > 0u ? desc.levelCount : (tex->MipLevels - desc.baseMip);
    const uint32_t layers = desc.layerCount > 0u ? desc.layerCount : (tex->ArrayLayers - desc.baseLayer);

    if ((static_cast<TextureUsage>(tex->Usage) & TextureUsage::ShaderResource) != TextureUsage::None &&
        m_CpuResourceAllocator.AllocatePersistent(1u, view.SrvAlloc))
    {
        D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
        srv.Format = static_cast<DXGI_FORMAT>(info.SrvFormat);
        srv.ViewDimension = ToSrvDimensionFromView(desc.viewType, tex->SampleCount);
        srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        if (srv.ViewDimension == D3D12_SRV_DIMENSION_TEXTURE2D)
        {
            srv.Texture2D.MostDetailedMip = desc.baseMip;
            srv.Texture2D.MipLevels = mipLevels;
        }
        else if (srv.ViewDimension == D3D12_SRV_DIMENSION_TEXTURE2DARRAY)
        {
            srv.Texture2DArray.MostDetailedMip = desc.baseMip;
            srv.Texture2DArray.MipLevels = mipLevels;
            srv.Texture2DArray.FirstArraySlice = desc.baseLayer;
            srv.Texture2DArray.ArraySize = layers;
        }
        else if (srv.ViewDimension == D3D12_SRV_DIMENSION_TEXTURECUBE)
        {
            srv.TextureCube.MostDetailedMip = desc.baseMip;
            srv.TextureCube.MipLevels = mipLevels;
        }
        else if (srv.ViewDimension == D3D12_SRV_DIMENSION_TEXTURECUBEARRAY)
        {
            srv.TextureCubeArray.MostDetailedMip = desc.baseMip;
            srv.TextureCubeArray.MipLevels = mipLevels;
            srv.TextureCubeArray.First2DArrayFace = desc.baseLayer;
            srv.TextureCubeArray.NumCubes = layers / 6u;
        }
        else if (srv.ViewDimension == D3D12_SRV_DIMENSION_TEXTURE3D)
        {
            srv.Texture3D.MostDetailedMip = desc.baseMip;
            srv.Texture3D.MipLevels = mipLevels;
        }
        m_Device->CreateShaderResourceView(tex->Resource.Get(), &srv,
                                           D3D12_CPU_DESCRIPTOR_HANDLE{static_cast<SIZE_T>(view.SrvAlloc.CpuHandle)});
    }

    const bool is3D = tex->Depth > 1u;
    if ((static_cast<TextureUsage>(tex->Usage) & TextureUsage::UnorderedAccess) != TextureUsage::None &&
        m_CpuResourceAllocator.AllocatePersistent(1u, view.UavAlloc))
    {
        D3D12_UNORDERED_ACCESS_VIEW_DESC uav{};
        uav.Format = static_cast<DXGI_FORMAT>(info.Format);
        if (is3D)
        {
            uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE3D;
            uav.Texture3D.MipSlice = desc.baseMip;
            uav.Texture3D.FirstWSlice = 0u;
            uav.Texture3D.WSize = std::max(1u, tex->Depth >> desc.baseMip);
        }
        else if (tex->ArrayLayers > 1u || layers > 1u)
        {
            uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2DARRAY;
            uav.Texture2DArray.MipSlice = desc.baseMip;
            uav.Texture2DArray.FirstArraySlice = desc.baseLayer;
            uav.Texture2DArray.ArraySize = layers;
        }
        else
        {
            uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
            uav.Texture2D.MipSlice = desc.baseMip;
        }
        m_Device->CreateUnorderedAccessView(tex->Resource.Get(), nullptr, &uav,
                                            D3D12_CPU_DESCRIPTOR_HANDLE{static_cast<SIZE_T>(view.UavAlloc.CpuHandle)});
    }

    if ((static_cast<TextureUsage>(tex->Usage) & TextureUsage::RenderTarget) != TextureUsage::None &&
        !info.IsDepthStencil && m_RtvAllocator.AllocatePersistent(1u, view.RtvAlloc))
    {
        CreateSubresourceRtv(texture, desc, D3D12_CPU_DESCRIPTOR_HANDLE{static_cast<SIZE_T>(view.RtvAlloc.CpuHandle)});
    }

    if ((static_cast<TextureUsage>(tex->Usage) & TextureUsage::DepthStencil) != TextureUsage::None &&
        info.IsDepthStencil && m_DsvAllocator.AllocatePersistent(1u, view.DsvAlloc))
    {
        CreateSubresourceDsv(texture, desc, false,
                             D3D12_CPU_DESCRIPTOR_HANDLE{static_cast<SIZE_T>(view.DsvAlloc.CpuHandle)});
    }

    return FromGeneric<TextureViewTag>(m_TextureViews.Create(std::move(view)));
}

void DX12Device::DestroyTextureView(TextureViewHandle handle)
{
    EvictCachedDescriptorSetsUsing(handle);
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    DX12TextureViewObject* view = m_TextureViews.Get(ToGeneric(handle));
    if (view == nullptr)
    {
        return;
    }
    RetiredObject retired{};
    retired.FenceValue = m_DirectFence.NextValue;
    retired.SrvAlloc = view->SrvAlloc;
    retired.UavAlloc = view->UavAlloc;
    retired.RtvAlloc = view->RtvAlloc;
    retired.DsvAlloc = view->DsvAlloc;
    m_RetiredObjects.push_back(std::move(retired));
    m_TextureViews.Destroy(ToGeneric(handle));
}

void DX12Device::DestroyBuffer(BufferHandle handle)
{
    EvictCachedDescriptorSetsUsing(handle);
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    DX12BufferObject* buf = m_Buffers.Get(ToGeneric(handle));
    if (buf == nullptr)
    {
        return;
    }
    if (buf->Resource && buf->MappedPtr != nullptr)
    {
        buf->Resource->Unmap(0u, nullptr);
        buf->MappedPtr = nullptr;
        buf->MapRefCount = 0u;
    }
    RetiredObject retired{};
    retired.FenceValue = m_DirectFence.NextValue;
    retired.Resource = std::move(buf->Resource);
    m_RetiredObjects.push_back(std::move(retired));
    m_Buffers.Destroy(ToGeneric(handle));
}

void DX12Device::DestroyTexture(TextureHandle handle)
{
    EvictCachedDescriptorSetsUsing(handle);
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    DX12TextureObject* tex = m_Textures.Get(ToGeneric(handle));
    if (tex == nullptr)
    {
        return;
    }
    if (tex->IsSwapchainBackBuffer)
    {
        m_Textures.Destroy(ToGeneric(handle));
        return;
    }
    RetiredObject retired{};
    retired.FenceValue = m_DirectFence.NextValue;
    retired.IsTexture = true;
    retired.Resource = std::move(tex->Resource);
    retired.SrvAlloc = tex->SrvAlloc;
    retired.UavAlloc = tex->UavAlloc;
    retired.RtvAlloc = tex->RtvAlloc;
    retired.DsvAlloc = tex->DsvAlloc;
    m_RetiredObjects.push_back(std::move(retired));
    m_Textures.Destroy(ToGeneric(handle));
}

void DX12Device::DestroySampler(SamplerHandle handle)
{
    EvictCachedDescriptorSetsUsing(handle);
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    DX12SamplerObject* samp = m_Samplers.Get(ToGeneric(handle));
    if (samp == nullptr)
    {
        return;
    }
    RetiredObject retired{};
    retired.FenceValue = m_DirectFence.NextValue;
    retired.SamplerAlloc = samp->CpuAlloc;
    m_RetiredObjects.push_back(std::move(retired));
    m_Samplers.Destroy(ToGeneric(handle));
}

void DX12Device::DestroyPipeline(PipelineHandle handle)
{
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    DX12PipelineObject* pipe = m_Pipelines.Get(ToGeneric(handle));
    if (pipe == nullptr)
    {
        return;
    }
    RetiredObject retired{};
    retired.FenceValue = m_DirectFence.NextValue;
    retired.PipelineState = std::move(pipe->PipelineState);
    retired.RootSignature = std::move(pipe->RootSignature);
    m_RetiredObjects.push_back(std::move(retired));
    m_Pipelines.Destroy(ToGeneric(handle));
}

void* DX12Device::MapBuffer(BufferHandle handle)
{
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    DX12BufferObject* buf = m_Buffers.Get(ToGeneric(handle));
    if (buf == nullptr || !buf->Resource)
    {
        return nullptr;
    }
    if (buf->MappedPtr != nullptr)
    {
        ++buf->MapRefCount;
        return buf->MappedPtr;
    }
    if (buf->MemoryUsage != BufferMemoryUsage::Upload &&
        buf->MemoryUsage != BufferMemoryUsage::UploadDeviceLocalPreferred &&
        buf->MemoryUsage != BufferMemoryUsage::Readback)
    {
        return nullptr;
    }

    D3D12_RANGE emptyRead{0u, 0u};
    const D3D12_RANGE* readRange = buf->MemoryUsage == BufferMemoryUsage::Readback ? nullptr : &emptyRead;
    void* ptr = nullptr;
    if (FAILED(buf->Resource->Map(0u, readRange, &ptr)))
    {
        return nullptr;
    }
    buf->MappedPtr = ptr;
    buf->MapRefCount = 1u;
    return ptr;
}

void DX12Device::UnmapBuffer(BufferHandle handle)
{
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    DX12BufferObject* buf = m_Buffers.Get(ToGeneric(handle));
    if (buf == nullptr || !buf->Resource || buf->MapRefCount == 0u)
    {
        return;
    }
    --buf->MapRefCount;
    if (buf->MapRefCount == 0u)
    {
        buf->Resource->Unmap(0u, nullptr);
        buf->MappedPtr = nullptr;
    }
}

void DX12Device::UpdateBuffer(BufferHandle handle, size_t offset, size_t size, const void* data)
{
    if (data == nullptr || size == 0u)
    {
        return;
    }
    if (TryWriteCoherentBuffer(handle, offset, size, data))
    {
        return;
    }

    ID3D12Resource* dstResource = nullptr;
    {
        std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
        DX12BufferObject* buf = m_Buffers.Get(ToGeneric(handle));
        if (buf == nullptr || !buf->Resource || offset > buf->SizeBytes || size > (buf->SizeBytes - offset))
        {
            return;
        }
        dstResource = buf->Resource.Get();
    }

    D3D12_HEAP_PROPERTIES uploadProps{};
    uploadProps.Type = D3D12_HEAP_TYPE_UPLOAD;
    D3D12_RESOURCE_DESC stageDesc{};
    stageDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    stageDesc.Width = static_cast<UINT64>(size);
    stageDesc.Height = 1u;
    stageDesc.DepthOrArraySize = 1u;
    stageDesc.MipLevels = 1u;
    stageDesc.Format = DXGI_FORMAT_UNKNOWN;
    stageDesc.SampleDesc.Count = 1u;
    stageDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

    Microsoft::WRL::ComPtr<ID3D12Resource> staging;
    if (FAILED(m_Device->CreateCommittedResource(
            &uploadProps, D3D12_HEAP_FLAG_NONE, &stageDesc, D3D12_RESOURCE_STATE_GENERIC_READ,
            nullptr, IID_PPV_ARGS(&staging))) || !staging)
    {
        Logger::Log::Error("DX12Device::UpdateBuffer: staging buffer allocation failed ({} bytes)", size);
        return;
    }

    void* mapped = nullptr;
    const D3D12_RANGE emptyRead{0u, 0u};
    if (FAILED(staging->Map(0u, &emptyRead, &mapped)) || mapped == nullptr)
    {
        return;
    }
    std::memcpy(mapped, data, size);
    staging->Unmap(0u, nullptr);

    Microsoft::WRL::ComPtr<ID3D12CommandAllocator> allocator;
    Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> cmdList;
    if (FAILED(m_Device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator))) ||
        FAILED(m_Device->CreateCommandList(0u, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator.Get(),
                                           nullptr, IID_PPV_ARGS(&cmdList))))
    {
        return;
    }
    cmdList->CopyBufferRegion(dstResource, offset, staging.Get(), 0u, size);
    if (FAILED(cmdList->Close()))
    {
        return;
    }
    ID3D12CommandList* lists[] = {cmdList.Get()};
    m_DirectQueue->ExecuteCommandLists(1u, lists);
    const uint64_t signalVal = m_DirectFence.NextValue++;
    if (SUCCEEDED(m_DirectQueue->Signal(m_DirectFence.Fence.Get(), signalVal)))
    {
        WaitForFence(m_DirectFence, signalVal);
    }
}

bool DX12Device::TryWriteCoherentBuffer(BufferHandle handle, size_t offset, size_t size, const void* data)
{
    if (data == nullptr || size == 0u)
    {
        return false;
    }
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    DX12BufferObject* buf = m_Buffers.Get(ToGeneric(handle));
    if (buf == nullptr || !buf->Resource || offset > buf->SizeBytes || size > (buf->SizeBytes - offset))
    {
        return false;
    }
    if (buf->MemoryUsage != BufferMemoryUsage::Upload &&
        buf->MemoryUsage != BufferMemoryUsage::UploadDeviceLocalPreferred)
    {
        return false;
    }
    void* mapped = MapBuffer(handle);
    if (mapped == nullptr)
    {
        return false;
    }
    std::memcpy(static_cast<uint8_t*>(mapped) + offset, data, size);
    UnmapBuffer(handle);
    return true;
}

void DX12Device::UpdateBufferRanges(BufferHandle handle, std::span<const BufferUpdateRange> ranges)
{
    if (ranges.empty())
    {
        return;
    }
    {
        std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
        const DX12BufferObject* buf = m_Buffers.Get(ToGeneric(handle));
        if (buf == nullptr || !buf->Resource)
        {
            return;
        }
        for (const BufferUpdateRange& r : ranges)
        {
            if (r.size == 0u)
            {
                continue;
            }
            if (r.data == nullptr || r.offset > buf->SizeBytes || r.size > (buf->SizeBytes - r.offset))
            {
                return;
            }
        }
    }
    for (const BufferUpdateRange& r : ranges)
    {
        if (r.size != 0u)
        {
            UpdateBuffer(handle, r.offset, r.size, r.data);
        }
    }
}

IDevice::BufferMemoryResidency DX12Device::GetBufferMemoryResidency(BufferHandle handle) const
{
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    const DX12BufferObject* buf = m_Buffers.Get(ToGeneric(handle));
    if (buf == nullptr || !buf->Resource)
    {
        return {};
    }
    BufferMemoryResidency res{};
    res.reported = true;
    const bool isUpload = (buf->MemoryUsage == BufferMemoryUsage::Upload ||
                           buf->MemoryUsage == BufferMemoryUsage::UploadDeviceLocalPreferred);
    const bool isReadback = (buf->MemoryUsage == BufferMemoryUsage::Readback);
    res.deviceLocal = !isUpload && !isReadback;
    res.hostVisible = isUpload || isReadback;
    res.hostCoherent = isUpload || isReadback;
    res.hostCached = isReadback;
    res.writesStaged = !isUpload;
    res.heapSizeBytes = res.deviceLocal ? m_Capabilities.dedicatedVideoMemory : m_Capabilities.sharedSystemMemory;
    return res;
}

IDevice::MemoryResidencyReport DX12Device::GetMemoryResidencyReport() const
{
    MemoryResidencyReport report{};
    if (m_Adapter)
    {
        Microsoft::WRL::ComPtr<IDXGIAdapter3> adapter3;
        if (SUCCEEDED(m_Adapter.As(&adapter3)) && adapter3)
        {
            DXGI_QUERY_VIDEO_MEMORY_INFO localInfo{};
            if (SUCCEEDED(adapter3->QueryVideoMemoryInfo(0u, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &localInfo)))
            {
                MemoryHeapUse localHeap{};
                localHeap.deviceLocal = true;
                localHeap.sizeBytes = m_Capabilities.dedicatedVideoMemory;
                localHeap.usageBytes = localInfo.CurrentUsage;
                localHeap.budgetBytes = localInfo.Budget;
                report.heaps.push_back(localHeap);
            }
            DXGI_QUERY_VIDEO_MEMORY_INFO nonLocalInfo{};
            if (SUCCEEDED(adapter3->QueryVideoMemoryInfo(0u, DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL, &nonLocalInfo)))
            {
                MemoryHeapUse sysHeap{};
                sysHeap.deviceLocal = false;
                sysHeap.sizeBytes = m_Capabilities.sharedSystemMemory;
                sysHeap.usageBytes = nonLocalInfo.CurrentUsage;
                sysHeap.budgetBytes = nonLocalInfo.Budget;
                report.heaps.push_back(sysHeap);
            }
        }
    }
    return report;
}

uint64_t DX12Device::GetBufferDeviceAddress(BufferHandle handle)
{
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    const DX12BufferObject* buf = m_Buffers.Get(ToGeneric(handle));
    return (buf && buf->Resource) ? buf->Resource->GetGPUVirtualAddress() : 0u;
}

PipelineHandle DX12Device::CreateConcreteGraphicsPipeline(const GraphicsPipelineDesc& gd,
                                                          const PipelineFormatKey& fk)
{
    const std::vector<DescriptorSetLayoutDesc> setLayouts = CopyDescriptorSetLayouts(gd.DescriptorSetLayouts);
    DX12PipelineObject obj{};
    std::string error;
    if (!DX12PipelineBuilder::BuildGraphicsPipeline(m_Device.Get(), m_RootSigCache, gd, setLayouts, fk, obj, error,
                                                    m_Capabilities.supportsBindlessResources))
    {
        SetLastGraphicsPipelineFailure(std::move(error));
        return INVALID_PIPELINE_HANDLE;
    }
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    return FromGeneric<PipelineTag>(m_Pipelines.Create(std::move(obj)));
}

PipelineHandle DX12Device::CreateConcreteComputePipeline(const ComputePipelineDesc& cd)
{
    const std::vector<DescriptorSetLayoutDesc> setLayouts = CopyDescriptorSetLayouts(cd.DescriptorSetLayouts);
    DX12PipelineObject obj{};
    std::string error;
    if (!DX12PipelineBuilder::BuildComputePipeline(m_Device.Get(), m_RootSigCache, cd, setLayouts, obj, error,
                                                   m_Capabilities.supportsBindlessResources))
    {
        Logger::Log::Error("DX12Device::CreateConcreteComputePipeline('{}'): {}", cd.DebugName, error);
        return INVALID_PIPELINE_HANDLE;
    }
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    return FromGeneric<PipelineTag>(m_Pipelines.Create(std::move(obj)));
}

IAccelerationStructureBackend* DX12Device::GetAccelerationStructureBackend()
{
    return m_Capabilities.supportsRayQuery ? m_AccelerationStructures.get() : nullptr;
}

RayTracingPipelineCapabilities DX12Device::GetRayTracingPipelineCapabilities() const
{
    RayTracingPipelineCapabilities caps{};
    caps.SupportsRayQuery = m_Capabilities.supportsRayQuery;
    caps.SupportsRayTracingPipeline = m_Capabilities.supportsRayTracing;
    caps.SupportsShaderExecutionReordering = m_SupportsSer;
    caps.SupportsOpacityMicromap = m_SupportsOmm;
    if (caps.SupportsRayTracingPipeline)
    {
        caps.ShaderGroupHandleSize = D3D12_SHADER_IDENTIFIER_SIZE_IN_BYTES;
        caps.ShaderGroupHandleAlignment = D3D12_RAYTRACING_SHADER_RECORD_BYTE_ALIGNMENT;
        caps.ShaderGroupBaseAlignment = D3D12_RAYTRACING_SHADER_TABLE_BYTE_ALIGNMENT;
        caps.MaxRayRecursionDepth = D3D12_RAYTRACING_MAX_DECLARABLE_TRACE_RECURSION_DEPTH;
        caps.MaxDispatchRaysDimension = D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION;
    }
    return caps;
}

std::unique_ptr<IRayTracingPipeline> DX12Device::CreateRayTracingPipeline(const RayTracingPipelineDesc& desc)
{
    if (!m_Capabilities.supportsRayTracing)
    {
        return nullptr;
    }
    auto pipeline = std::make_unique<DX12RayTracingPipeline>(*this, desc);
    return pipeline->IsValid() ? std::move(pipeline) : nullptr;
}

DescriptorSetHandle DX12Device::CreateDescriptorSet(const DescriptorSetDesc& desc)
{
    DX12DescriptorSetObject obj{};
    obj.Layout = desc.layout;
    obj.Transient = desc.transient;
    if (desc.debugName != nullptr)
    {
        obj.DebugName = desc.debugName;
    }
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    return FromGeneric<DescriptorSetTag>(m_DescriptorSets.Create(std::move(obj)));
}

void DX12Device::UpdateDescriptorSet(DescriptorSetHandle descriptorSet, const DescriptorSetUpdate& update)
{
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    DX12DescriptorSetObject* set = m_DescriptorSets.Get(ToGeneric(descriptorSet));
    if (set == nullptr)
    {
        return;
    }

    auto it = std::find_if(set->Entries.begin(), set->Entries.end(),
                           [&update](const DX12DescriptorBindingEntry& e)
                           { return e.Binding == update.binding; });
    if (it == set->Entries.end())
    {
        DX12DescriptorBindingEntry created{};
        created.Binding = update.binding;
        created.ArrayElement = update.arrayElement;
        created.Type = update.type;
        set->Entries.push_back(std::move(created));
        it = set->Entries.end() - 1;
    }

    DX12DescriptorBindingEntry& entry = *it;
    entry.Type = update.type;
    entry.ArrayElement = update.arrayElement;

    auto writeRange = [&update]<typename T>(std::vector<T>& dst, const std::vector<T>& src)
    {
        if (src.empty())
        {
            return;
        }
        const size_t end = static_cast<size_t>(update.arrayElement) + src.size();
        if (dst.size() < end)
        {
            dst.resize(end);
        }
        for (size_t i = 0u; i < src.size(); ++i)
        {
            dst[static_cast<size_t>(update.arrayElement) + i] = src[i];
        }
    };

    writeRange(entry.Buffers, update.buffers);
    writeRange(entry.BufferOffsets, update.bufferOffsets);
    writeRange(entry.BufferRanges, update.bufferRanges);
    writeRange(entry.Textures, update.textures);
    writeRange(entry.TextureViews, update.textureViews);
    writeRange(entry.Samplers, update.samplers);
    writeRange(entry.AccelerationStructures, update.accelerationStructures);
}

void DX12Device::DestroyDescriptorSet(DescriptorSetHandle descriptorSet)
{
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    m_DescriptorSets.Destroy(ToGeneric(descriptorSet));
}

IQueryPool* DX12Device::GetQueryPool()
{
    return m_QueryPool.get();
}

std::unique_ptr<ITemporalUpscaler> DX12Device::CreateTemporalUpscaler(const TemporalUpscalerDesc& desc)
{
    return GetDefaultUpscalingProviderRegistry().CreateTemporalUpscaler(*this, desc);
}

std::unique_ptr<IFrameInterpolator> DX12Device::CreateFrameInterpolator(const FrameInterpolatorDesc& desc)
{
    return GetDefaultUpscalingProviderRegistry().CreateFrameInterpolator(*this, desc);
}

GpuToolingReport DX12Device::GetGpuToolingReport() const
{
    GpuToolingReport report{};
    report.DebugLabelsAvailable = true;
    report.ValidationLayerEnabled = m_Desc.enableValidation;
    report.ToolingQueryAvailable = true;
    return report;
}

bool DX12Device::RebuildDevice()
{
    const DeviceDesc savedDesc = m_Desc;
    Shutdown();
    if (!Initialize(savedDesc))
    {
        return false;
    }
    m_RebuildGeneration.fetch_add(1u, std::memory_order_relaxed);
    m_Health.store(DeviceHealth::AwaitingReprovision, std::memory_order_release);
    InvokeDeviceRebuiltCallbacks();
    return true;
}

void DX12Device::TickDeviceRecovery()
{
    if (m_Health.load(std::memory_order_acquire) == DeviceHealth::Lost)
    {
        RebuildDevice();
    }
}

void DX12Device::UpdateDescriptorSetBatch(DescriptorSetHandle descriptorSet,
                                          std::span<const DescriptorSetUpdate> updates)
{
    for (const DescriptorSetUpdate& u : updates)
    {
        UpdateDescriptorSet(descriptorSet, u);
    }
}

D3D12_GPU_DESCRIPTOR_HANDLE DX12Device::ResolveDescriptorTableGpuHandle(
    DescriptorSetHandle setHandle, const DX12::RootParameterPlan& param)
{
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    DX12DescriptorSetObject* set = m_DescriptorSets.Get(ToGeneric(setHandle));
    if (set == nullptr)
    {
        return {};
    }

    uint32_t tableDescriptorCount = param.TotalDescriptors;
    if (param.HasUnboundedRange)
    {
        for (const DX12::RootDescriptorRangePlan& range : param.Ranges)
        {
            if (!range.IsUnbounded)
            {
                continue;
            }
            const auto entryIt = std::find_if(
                set->Entries.begin(), set->Entries.end(),
                [&range](const DX12DescriptorBindingEntry& e) { return e.Binding == range.EngineBinding; });
            if (entryIt == set->Entries.end())
            {
                continue;
            }
            const size_t arrayLen = std::max({entryIt->Buffers.size(), entryIt->Textures.size(),
                                              entryIt->TextureViews.size(), entryIt->Samplers.size(),
                                              entryIt->AccelerationStructures.size(), size_t{1u}});
            tableDescriptorCount = std::max(tableDescriptorCount,
                                            range.OffsetInTable + static_cast<uint32_t>(arrayLen));
        }
    }
    if (tableDescriptorCount == 0u)
    {
        return {};
    }

    DX12::DescriptorHeapAllocator& dstAlloc =
        param.IsSamplerTable ? m_ShaderSamplerAllocator : m_ShaderResourceAllocator;
    DX12::DescriptorAllocation tableAlloc{};
    if (!dstAlloc.AllocateTransient(tableDescriptorCount, tableAlloc))
    {
        Logger::Log::Warning("DX12Device: shader-visible {} descriptor ring exhausted",
                             param.IsSamplerTable ? "sampler" : "CBV/SRV/UAV");
        return {};
    }

    const D3D12_DESCRIPTOR_HEAP_TYPE heapType = param.IsSamplerTable
                                                    ? D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER
                                                    : D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    const uint32_t stride = dstAlloc.GetDescriptorSizeBytes();

    for (const DX12::RootDescriptorRangePlan& range : param.Ranges)
    {
        const auto entryIt = std::find_if(
            set->Entries.begin(), set->Entries.end(),
            [&range](const DX12DescriptorBindingEntry& e) { return e.Binding == range.EngineBinding; });
        if (entryIt == set->Entries.end())
        {
            continue;
        }
        const DX12DescriptorBindingEntry& entry = *entryIt;
        const size_t count = range.IsUnbounded
                                 ? (tableDescriptorCount > range.OffsetInTable
                                        ? static_cast<size_t>(tableDescriptorCount - range.OffsetInTable)
                                        : size_t{0u})
                                 : static_cast<size_t>(range.DescriptorCount);

        for (size_t i = 0u; i < count; ++i)
        {
            const D3D12_CPU_DESCRIPTOR_HANDLE dstHandle{
                static_cast<SIZE_T>(tableAlloc.CpuHandle +
                                    static_cast<uint64_t>(range.OffsetInTable + i) * stride)};

            if (param.IsSamplerTable)
            {
                if (i < entry.Samplers.size())
                {
                    if (const DX12SamplerObject* samp = m_Samplers.Get(ToGeneric(entry.Samplers[i])))
                    {
                        m_Device->CopyDescriptorsSimple(
                            1u, dstHandle,
                            D3D12_CPU_DESCRIPTOR_HANDLE{static_cast<SIZE_T>(samp->CpuAlloc.CpuHandle)},
                            heapType);
                    }
                }
                continue;
            }

            if (entry.Type == DescriptorType::AccelerationStructure)
            {
                if (i < entry.AccelerationStructures.size() && m_AccelerationStructures)
                {
                    m_AccelerationStructures->WriteTlasSrvDescriptor(entry.AccelerationStructures[i], dstHandle);
                }
                continue;
            }

            if (range.RangeType == DX12::DescriptorRangeTypeId::Cbv)
            {
                if (i < entry.Buffers.size())
                {
                    if (const DX12BufferObject* buf = m_Buffers.Get(ToGeneric(entry.Buffers[i])); buf && buf->Resource)
                    {
                        const size_t offset = i < entry.BufferOffsets.size() ? entry.BufferOffsets[i] : 0u;
                        const size_t rawRange = i < entry.BufferRanges.size() ? entry.BufferRanges[i] : 0u;
                        const uint64_t rangeBytes = rawRange > 0u
                                                        ? static_cast<uint64_t>(rawRange)
                                                        : (buf->SizeBytes - offset);
                        D3D12_CONSTANT_BUFFER_VIEW_DESC cbv{};
                        cbv.BufferLocation = buf->Resource->GetGPUVirtualAddress() + offset;
                        cbv.SizeInBytes = static_cast<UINT>(
                            AlignUpBytes(rangeBytes, DX12::kConstantBufferAlignmentBytes));
                        m_Device->CreateConstantBufferView(&cbv, dstHandle);
                    }
                }
            }
            else if (i < entry.TextureViews.size() && entry.TextureViews[i].IsValid())
            {
                if (const DX12TextureViewObject* view = m_TextureViews.Get(ToGeneric(entry.TextureViews[i])))
                {
                    const DX12::DescriptorAllocation& src =
                        range.RangeType == DX12::DescriptorRangeTypeId::Uav ? view->UavAlloc : view->SrvAlloc;
                    if (src.IsValid())
                    {
                        m_Device->CopyDescriptorsSimple(
                            1u, dstHandle, D3D12_CPU_DESCRIPTOR_HANDLE{static_cast<SIZE_T>(src.CpuHandle)}, heapType);
                    }
                }
            }
            else if (i < entry.Textures.size() && entry.Textures[i].IsValid())
            {
                if (const DX12TextureObject* tex = m_Textures.Get(ToGeneric(entry.Textures[i])))
                {
                    const DX12::DescriptorAllocation& src =
                        range.RangeType == DX12::DescriptorRangeTypeId::Uav ? tex->UavAlloc : tex->SrvAlloc;
                    if (src.IsValid())
                    {
                        m_Device->CopyDescriptorsSimple(
                            1u, dstHandle, D3D12_CPU_DESCRIPTOR_HANDLE{static_cast<SIZE_T>(src.CpuHandle)}, heapType);
                    }
                }
            }
            else if (i < entry.Buffers.size() && entry.Buffers[i].IsValid())
            {
                if (const DX12BufferObject* buf = m_Buffers.Get(ToGeneric(entry.Buffers[i])); buf && buf->Resource)
                {
                    const size_t offset = i < entry.BufferOffsets.size() ? entry.BufferOffsets[i] : 0u;
                    const size_t rawRange = i < entry.BufferRanges.size() ? entry.BufferRanges[i] : 0u;
                    const uint64_t rangeBytes = rawRange > 0u
                                                    ? static_cast<uint64_t>(rawRange)
                                                    : (buf->SizeBytes - offset);
                    const UINT dwordCount = static_cast<UINT>(rangeBytes / sizeof(uint32_t));
                    if (range.RangeType == DX12::DescriptorRangeTypeId::Uav)
                    {
                        D3D12_UNORDERED_ACCESS_VIEW_DESC uav{};
                        uav.Format = DXGI_FORMAT_R32_TYPELESS;
                        uav.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
                        uav.Buffer.FirstElement = offset / sizeof(uint32_t);
                        uav.Buffer.NumElements = dwordCount;
                        uav.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_RAW;
                        m_Device->CreateUnorderedAccessView(buf->Resource.Get(), nullptr, &uav, dstHandle);
                    }
                    else
                    {
                        D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
                        srv.Format = DXGI_FORMAT_R32_TYPELESS;
                        srv.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
                        srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                        srv.Buffer.FirstElement = offset / sizeof(uint32_t);
                        srv.Buffer.NumElements = dwordCount;
                        srv.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_RAW;
                        m_Device->CreateShaderResourceView(buf->Resource.Get(), &srv, dstHandle);
                    }
                }
            }
        }
    }

    return D3D12_GPU_DESCRIPTOR_HANDLE{tableAlloc.GpuHandle};
}

std::unique_ptr<CommandList> DX12Device::CreateCommandList(QueueType queue)
{
    return std::make_unique<DX12CommandList>(*this, queue);
}

void DX12Device::ExecuteCommandLists(const std::vector<CommandList*>& commandLists)
{
    QueueSubmit(QueueType::Graphics, commandLists, {}, {});
}

void DX12Device::WaitForIdle()
{
    m_IdleDrainCount.fetch_add(1u, std::memory_order_relaxed);
    auto drain = [this](ID3D12CommandQueue* queue, FenceState& fs)
    {
        if (queue == nullptr || !fs.Fence)
        {
            return;
        }
        const uint64_t signalVal = fs.NextValue++;
        if (SUCCEEDED(queue->Signal(fs.Fence.Get(), signalVal)))
        {
            WaitForFence(fs, signalVal);
        }
    };
    drain(m_DirectQueue.Get(), m_DirectFence);
    drain(m_ComputeQueue.Get(), m_ComputeFence);
    drain(m_CopyQueue.Get(), m_CopyFence);
    if (m_DirectFence.Fence)
    {
        DrainRetiredResources(m_DirectFence.Fence->GetCompletedValue());
    }
}

SemaphoreHandle DX12Device::CreateTimelineSemaphore(uint64_t initialValue)
{
    if (!m_Device)
    {
        return INVALID_HANDLE;
    }
    DX12SemaphoreObject sem{};
    if (FAILED(m_Device->CreateFence(initialValue, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&sem.Fence))))
    {
        return INVALID_HANDLE;
    }
    sem.Event = ::CreateEventW(nullptr, FALSE, FALSE, nullptr);
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    return FromGeneric<SemaphoreTag>(m_Semaphores.Create(std::move(sem)));
}

void DX12Device::DestroySemaphore(SemaphoreHandle handle)
{
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    DX12SemaphoreObject* sem = m_Semaphores.Get(ToGeneric(handle));
    if (sem == nullptr)
    {
        return;
    }
    if (sem->Event != nullptr)
    {
        ::CloseHandle(sem->Event);
        sem->Event = nullptr;
    }
    m_Semaphores.Destroy(ToGeneric(handle));
}

bool DX12Device::GetTimelineSemaphoreValue(SemaphoreHandle handle, uint64_t& outValue) const
{
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    const DX12SemaphoreObject* sem = m_Semaphores.Get(ToGeneric(handle));
    if (sem == nullptr || !sem->Fence)
    {
        return false;
    }
    outValue = sem->Fence->GetCompletedValue();
    return true;
}

bool DX12Device::WaitTimelineSemaphoreValue(SemaphoreHandle handle, uint64_t value, uint64_t timeoutNs)
{
    ID3D12Fence* fence = nullptr;
    HANDLE event = nullptr;
    {
        std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
        DX12SemaphoreObject* sem = m_Semaphores.Get(ToGeneric(handle));
        if (sem == nullptr || !sem->Fence)
        {
            return false;
        }
        fence = sem->Fence.Get();
        event = sem->Event;
    }
    if (fence->GetCompletedValue() >= value)
    {
        return true;
    }
    if (event == nullptr || FAILED(fence->SetEventOnCompletion(value, event)))
    {
        return false;
    }
    const DWORD timeoutMs = timeoutNs == ~0ull
                                ? INFINITE
                                : static_cast<DWORD>(std::min<uint64_t>(timeoutNs / 1000000ull, INFINITE - 1u));
    return ::WaitForSingleObject(event, timeoutMs) == WAIT_OBJECT_0;
}

bool DX12Device::QueueSubmit(QueueType queue,
                             const std::vector<CommandList*>& cmdLists,
                             const std::vector<std::pair<SemaphoreHandle, uint64_t>>& waitSemaphores,
                             const std::vector<std::pair<SemaphoreHandle, uint64_t>>& signalSemaphores)
{
    ID3D12CommandQueue* nativeQueue = GetQueue(queue);
    if (nativeQueue == nullptr)
    {
        return false;
    }

    for (const auto& [semHandle, value] : waitSemaphores)
    {
        std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
        if (DX12SemaphoreObject* sem = m_Semaphores.Get(ToGeneric(semHandle)); sem && sem->Fence)
        {
            nativeQueue->Wait(sem->Fence.Get(), value);
        }
    }

    std::vector<ID3D12CommandList*> nativeLists;
    nativeLists.reserve(cmdLists.size());
    for (CommandList* cl : cmdLists)
    {
        if (auto* dxCl = static_cast<DX12CommandList*>(cl); dxCl && dxCl->IsRecorded() && dxCl->GetNativeCommandList())
        {
            nativeLists.push_back(dxCl->GetNativeCommandList());
        }
    }
    if (!nativeLists.empty())
    {
        nativeQueue->ExecuteCommandLists(static_cast<UINT>(nativeLists.size()), nativeLists.data());
    }

    for (const auto& [semHandle, value] : signalSemaphores)
    {
        std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
        if (DX12SemaphoreObject* sem = m_Semaphores.Get(ToGeneric(semHandle)); sem && sem->Fence)
        {
            nativeQueue->Signal(sem->Fence.Get(), value);
        }
    }

    FenceState& fs = GetFenceState(queue);
    if (fs.Fence)
    {
        const uint64_t signalVal = fs.NextValue++;
        const HRESULT hr = nativeQueue->Signal(fs.Fence.Get(), signalVal);
        if (FAILED(hr))
        {
            RecordDeviceFailure(hr, "ID3D12CommandQueue::Signal");
            return false;
        }
        if (queue == QueueType::Graphics)
        {
            m_LastSubmittedDirectFence = signalVal;
        }
    }
    return true;
}

bool DX12Device::WaitForSubmittedQueueWork(QueueType queue)
{
    ID3D12CommandQueue* nativeQueue = GetQueue(queue);
    FenceState& fs = GetFenceState(queue);
    if (nativeQueue == nullptr || !fs.Fence)
    {
        return false;
    }
    const uint64_t signalVal = fs.NextValue++;
    if (FAILED(nativeQueue->Signal(fs.Fence.Get(), signalVal)))
    {
        return false;
    }
    WaitForFence(fs, signalVal);
    return true;
}

bool DX12Device::IsPreviousFrameGraphicsComplete() const
{
    if (!m_DirectFence.Fence || m_LastSubmittedDirectFence == 0u)
    {
        return true;
    }
    return m_DirectFence.Fence->GetCompletedValue() >= m_LastSubmittedDirectFence;
}

bool DX12Device::BeginFrame()
{
    if (!m_Initialized || !m_Device)
    {
        return false;
    }
    if (m_Device->GetDeviceRemovedReason() != S_OK)
    {
        LogDeviceRemovedDiagnostics();
        return false;
    }

    const uint64_t slotFence = m_FrameFenceValues[m_FrameIndex];
    if (slotFence > 0u)
    {
        WaitForFence(m_DirectFence, slotFence);
    }

    if (m_DirectFence.Fence)
    {
        DrainRetiredResources(m_DirectFence.Fence->GetCompletedValue());
    }

    m_ShaderResourceAllocator.BeginFrame(m_FrameIndex);
    m_ShaderSamplerAllocator.BeginFrame(m_FrameIndex);
    if (m_QueryPool)
    {
        m_QueryPool->BeginFrame(m_FrameIndex);
    }
    AgeCachedDescriptorSets();
    return true;
}

void DX12Device::Present()
{
    if (DX12Swapchain* sc = GetSwapchain(m_ActiveWindowTarget))
    {
        sc->Present(sc->GetCurrentBackBufferIndex());
    }
    FinalizeFrame();
}

void DX12Device::FinalizeFrame()
{
    SignalFrameFence();
    m_FrameIndex = (m_FrameIndex + 1u) % std::max(1u, m_FramesInFlight);
    m_FrameAdvanceToken.fetch_add(1u, std::memory_order_relaxed);
}

void DX12Device::SetVsync(bool vsync)
{
    m_Vsync = vsync;
    m_WindowTargets.ForEach([vsync](Handle /*h*/, std::unique_ptr<DX12Swapchain>& sc)
    {
        if (sc)
        {
            sc->SetVsync(vsync);
        }
    });
}

WindowTargetHandle DX12Device::CreateWindowTarget(void* windowHandle, uint32_t width, uint32_t height)
{
    auto sc = std::make_unique<DX12Swapchain>();
    if (!sc->Initialize(*this, windowHandle, width, height, m_Vsync, m_FramesInFlight))
    {
        return INVALID_HANDLE;
    }
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    return FromGeneric<WindowTargetTag>(m_WindowTargets.Create(std::move(sc)));
}

bool DX12Device::DestroyWindowTarget(WindowTargetHandle target)
{
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    std::unique_ptr<DX12Swapchain>* sc = m_WindowTargets.Get(ToGeneric(target));
    if (sc == nullptr)
    {
        return false;
    }
    if (*sc)
    {
        (*sc)->Shutdown(*this);
    }
    if (m_ActiveWindowTarget == target)
    {
        m_ActiveWindowTarget = INVALID_HANDLE;
    }
    m_WindowTargets.Destroy(ToGeneric(target));
    return true;
}

bool DX12Device::SetActiveWindowTarget(WindowTargetHandle target)
{
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    if (!target.IsValid())
    {
        m_ActiveWindowTarget = INVALID_HANDLE;
        return true;
    }
    if (m_WindowTargets.Get(ToGeneric(target)) == nullptr)
    {
        return false;
    }
    m_ActiveWindowTarget = target;
    return true;
}

bool DX12Device::RecreateWindowTargetSwapchain(WindowTargetHandle target, uint32_t width, uint32_t height)
{
    DX12Swapchain* sc = GetSwapchain(target);
    return sc ? sc->Resize(*this, width, height) : false;
}

bool DX12Device::GetWindowTargetSize(WindowTargetHandle target, uint32_t& outWidth, uint32_t& outHeight) const
{
    const DX12Swapchain* sc = GetSwapchain(target);
    if (sc == nullptr)
    {
        outWidth = 0u;
        outHeight = 0u;
        return false;
    }
    outWidth = sc->GetWidth();
    outHeight = sc->GetHeight();
    return true;
}

bool DX12Device::GetSwapchainSize(uint32_t& outWidth, uint32_t& outHeight) const
{
    return GetWindowTargetSize(m_ActiveWindowTarget, outWidth, outHeight);
}

bool DX12Device::AcquireNextImage(uint32_t& imageIndex)
{
    DX12Swapchain* sc = GetSwapchain(m_ActiveWindowTarget);
    return sc ? sc->AcquireNextImage(imageIndex) : false;
}

bool DX12Device::PresentImage(uint32_t imageIndex)
{
    DX12Swapchain* sc = GetSwapchain(m_ActiveWindowTarget);
    return sc ? sc->Present(imageIndex) : false;
}

uint32_t DX12Device::GetSwapchainImageCount() const
{
    const DX12Swapchain* sc = GetSwapchain(m_ActiveWindowTarget);
    return sc ? sc->GetBufferCount() : 0u;
}

TextureHandle DX12Device::GetSwapchainImage(uint32_t index) const
{
    const DX12Swapchain* sc = GetSwapchain(m_ActiveWindowTarget);
    return sc ? sc->GetBackBufferTexture(index) : INVALID_TEXTURE_HANDLE;
}

TextureHandle DX12Device::GetCurrentSwapchainImageHandle()
{
    DX12Swapchain* sc = GetSwapchain(m_ActiveWindowTarget);
    return sc ? sc->GetBackBufferTexture(sc->GetCurrentBackBufferIndex()) : INVALID_TEXTURE_HANDLE;
}

TextureFormat DX12Device::GetSwapchainTextureFormat() const
{
    const DX12Swapchain* sc = GetSwapchain(m_ActiveWindowTarget);
    return sc ? sc->GetFormat() : TextureFormat::Unknown;
}

HdrOutputState DX12Device::GetHdrOutputState() const
{
    HdrOutputState state{};
    if (const DX12Swapchain* sc = GetSwapchain(m_ActiveWindowTarget))
    {
        state.display = sc->GetHdrDisplayInfo();
        state.requestedMode = state.display.requestedMode;
        state.activeMode = state.display.resolvedMode;
        state.enabled = IsHdrOutputModeActive(state.activeMode);
    }
    return state;
}

bool DX12Device::DrainWindowTarget(WindowTargetHandle target, uint64_t /*timeoutNs*/)
{
    if (!target.IsValid())
    {
        return true;
    }
    return WaitForSubmittedQueueWork(QueueType::Graphics);
}

TextureFormat DX12Device::GetWindowTargetSwapchainFormat(WindowTargetHandle target) const
{
    const DX12Swapchain* sc = GetSwapchain(target);
    return sc ? sc->GetFormat() : TextureFormat::Unknown;
}

HdrOutputMode DX12Device::GetActiveHdrOutputMode() const
{
    const DX12Swapchain* sc = GetSwapchain(m_ActiveWindowTarget);
    return sc ? sc->GetActiveHdrMode() : HdrOutputMode::Off;
}

void DX12Device::SetHdrDisplayPeakNits(float nits)
{
    if (DX12Swapchain* sc = GetSwapchain(m_ActiveWindowTarget))
    {
        sc->SetDisplayPeakNits(nits);
    }
}

bool DX12Device::SetHdrOutputMode(HdrOutputMode mode, const HdrStaticMetadata* metadata, HdrSwapchainBitDepth bitDepth)
{
    DX12Swapchain* sc = GetSwapchain(m_ActiveWindowTarget);
    return sc ? sc->SetHdrMode(*this, mode, metadata, bitDepth) : false;
}

TextureFormat DX12Device::GetTextureFormat(TextureHandle texture) const
{
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    const DX12TextureObject* tex = m_Textures.Get(ToGeneric(texture));
    return tex ? tex->Format : TextureFormat::Unknown;
}

uint32_t DX12Device::GetTextureSampleCount(TextureHandle texture) const
{
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    const DX12TextureObject* tex = m_Textures.Get(ToGeneric(texture));
    return tex ? tex->SampleCount : 1u;
}

uint32_t DX12Device::GetTextureArrayLayers(TextureHandle texture) const
{
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    const DX12TextureObject* tex = m_Textures.Get(ToGeneric(texture));
    return tex ? tex->ArrayLayers : 1u;
}

void DX12Device::GetTextureSize(TextureHandle texture, uint32_t& outWidth, uint32_t& outHeight) const
{
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    const DX12TextureObject* tex = m_Textures.Get(ToGeneric(texture));
    outWidth = tex ? tex->Width : 0u;
    outHeight = tex ? tex->Height : 0u;
}

bool DX12Device::IsTextureAlive(TextureHandle texture) const
{
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    return m_Textures.IsValid(ToGeneric(texture));
}

bool DX12Device::IsTextureHandleLive(TextureHandle texture) const
{
    return IsTextureAlive(texture);
}

bool DX12Device::IsPipelineAlive(PipelineHandle pipeline) const
{
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    return m_Pipelines.IsValid(ToGeneric(pipeline));
}

bool DX12Device::IsTextureFormatSupported(TextureFormat format, uint32_t /*usageFlags*/) const
{
    return DX12::ToDxgiFormat(format) != DX12::DxgiFormatId::Unknown;
}

void* DX12Device::GetNativeTextureHandle(TextureHandle texture) const
{
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    const DX12TextureObject* tex = m_Textures.Get(ToGeneric(texture));
    return (tex && tex->Resource) ? tex->Resource.Get() : nullptr;
}

size_t DX12Device::DebugGetAllocationCount() const
{
    return DebugGetBufferRegistryCount() + DebugGetImageRegistryCount();
}

size_t DX12Device::DebugGetBufferRegistryCount() const
{
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    return m_Buffers.Size();
}

size_t DX12Device::DebugGetImageRegistryCount() const
{
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    return m_Textures.Size();
}

size_t DX12Device::DebugGetAllocatedBytes() const
{
    return DebugGetBufferBytes() + DebugGetTextureBytes();
}

size_t DX12Device::DebugGetBufferBytes() const
{
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    size_t total = 0u;
    m_Buffers.ForEach([&total](Handle /*h*/, const DX12BufferObject& buf) { total += static_cast<size_t>(buf.SizeBytes); });
    return total;
}

size_t DX12Device::DebugGetTextureBytes() const
{
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    size_t total = 0u;
    m_Textures.ForEach([&total](Handle /*h*/, const DX12TextureObject& tex)
    {
        total += static_cast<size_t>(EstimateTextureBytes(tex));
    });
    return total;
}

IDevice::ResourcePoolStats DX12Device::GetResourcePoolStats() const
{
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    ResourcePoolStats stats{};
    stats.liveBuffers = m_Buffers.Size();
    stats.liveTextures = m_Textures.Size();
    stats.liveTextureViews = m_TextureViews.Size();
    stats.liveSamplers = m_Samplers.Size();
    for (const RetiredObject& retired : m_RetiredObjects)
    {
        if (retired.PipelineState)
        {
            ++stats.deferredPipelines;
        }
        else if (retired.SamplerAlloc.IsValid())
        {
            ++stats.deferredSamplers;
        }
        else if (retired.IsTexture)
        {
            ++stats.deferredTextures;
        }
        else if (retired.SrvAlloc.IsValid() || retired.UavAlloc.IsValid() ||
                 retired.RtvAlloc.IsValid() || retired.DsvAlloc.IsValid())
        {
            ++stats.deferredTextureViews;
        }
        else if (retired.Resource)
        {
            ++stats.deferredBuffers;
        }
    }
    return stats;
}

DX12BufferObject* DX12Device::GetBufferObject(BufferHandle handle)
{
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    return m_Buffers.Get(ToGeneric(handle));
}

DX12TextureObject* DX12Device::GetTextureObject(TextureHandle handle)
{
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    return m_Textures.Get(ToGeneric(handle));
}

DX12PipelineObject* DX12Device::GetPipelineObject(PipelineHandle handle)
{
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    return m_Pipelines.Get(ToGeneric(handle));
}

bool DX12Device::AllocateRtv(DX12::DescriptorAllocation& outAlloc)
{
    return m_RtvAllocator.AllocatePersistent(1u, outAlloc);
}

void DX12Device::FreeRtv(const DX12::DescriptorAllocation& alloc)
{
    m_RtvAllocator.FreePersistent(alloc);
}

bool DX12Device::AllocateTransientRtv(DX12::DescriptorAllocation& outAlloc)
{
    return m_RtvAllocator.AllocatePersistent(1u, outAlloc);
}

bool DX12Device::AllocateTransientDsv(DX12::DescriptorAllocation& outAlloc)
{
    return m_DsvAllocator.AllocatePersistent(1u, outAlloc);
}

void DX12Device::RetireDescriptorAllocation(const DX12::DescriptorAllocation& alloc)
{
    if (!alloc.IsValid())
    {
        return;
    }
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    RetiredObject retired{};
    retired.FenceValue = m_DirectFence.NextValue;
    switch (alloc.Kind)
    {
    case DX12::DescriptorHeapKind::Rtv: retired.RtvAlloc = alloc; break;
    case DX12::DescriptorHeapKind::Dsv: retired.DsvAlloc = alloc; break;
    case DX12::DescriptorHeapKind::CbvSrvUav: retired.SrvAlloc = alloc; break;
    case DX12::DescriptorHeapKind::Sampler: retired.SamplerAlloc = alloc; break;
    }
    m_RetiredObjects.push_back(std::move(retired));
}

bool DX12Device::CreateSubresourceRtv(TextureHandle texture, const TextureViewDesc& viewDesc,
                                      D3D12_CPU_DESCRIPTOR_HANDLE dstHandle)
{
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    DX12TextureObject* tex = m_Textures.Get(ToGeneric(texture));
    if (tex == nullptr || !tex->Resource || !m_Device)
    {
        return false;
    }
    const TextureFormat effectiveFmt =
        viewDesc.formatOverride != 0u ? static_cast<TextureFormat>(viewDesc.formatOverride) : tex->Format;
    const DX12::FormatInfo info = DX12::GetFormatInfo(effectiveFmt);
    D3D12_RENDER_TARGET_VIEW_DESC rtv{};
    rtv.Format = static_cast<DXGI_FORMAT>(info.Format);
    const uint32_t layers = viewDesc.layerCount > 0u ? viewDesc.layerCount : 1u;
    if (tex->ArrayLayers > 1u || layers > 1u)
    {
        rtv.ViewDimension = tex->SampleCount > 1u ? D3D12_RTV_DIMENSION_TEXTURE2DMSARRAY
                                                  : D3D12_RTV_DIMENSION_TEXTURE2DARRAY;
        if (tex->SampleCount > 1u)
        {
            rtv.Texture2DMSArray.FirstArraySlice = viewDesc.baseLayer;
            rtv.Texture2DMSArray.ArraySize = layers;
        }
        else
        {
            rtv.Texture2DArray.MipSlice = viewDesc.baseMip;
            rtv.Texture2DArray.FirstArraySlice = viewDesc.baseLayer;
            rtv.Texture2DArray.ArraySize = layers;
        }
    }
    else
    {
        rtv.ViewDimension = tex->SampleCount > 1u ? D3D12_RTV_DIMENSION_TEXTURE2DMS : D3D12_RTV_DIMENSION_TEXTURE2D;
        if (tex->SampleCount == 1u)
        {
            rtv.Texture2D.MipSlice = viewDesc.baseMip;
        }
    }
    m_Device->CreateRenderTargetView(tex->Resource.Get(), &rtv, dstHandle);
    return true;
}

bool DX12Device::CreateSubresourceDsv(TextureHandle texture, const TextureViewDesc& viewDesc, bool readOnly,
                                      D3D12_CPU_DESCRIPTOR_HANDLE dstHandle)
{
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    DX12TextureObject* tex = m_Textures.Get(ToGeneric(texture));
    if (tex == nullptr || !tex->Resource || !m_Device)
    {
        return false;
    }
    const TextureFormat effectiveFmt =
        viewDesc.formatOverride != 0u ? static_cast<TextureFormat>(viewDesc.formatOverride) : tex->Format;
    const DX12::FormatInfo info = DX12::GetFormatInfo(effectiveFmt);
    D3D12_DEPTH_STENCIL_VIEW_DESC dsv{};
    dsv.Format = static_cast<DXGI_FORMAT>(info.Format);
    dsv.Flags = readOnly ? D3D12_DSV_FLAG_READ_ONLY_DEPTH : D3D12_DSV_FLAG_NONE;
    if (readOnly && info.HasStencil)
    {
        dsv.Flags |= D3D12_DSV_FLAG_READ_ONLY_STENCIL;
    }
    const uint32_t layers = viewDesc.layerCount > 0u ? viewDesc.layerCount : 1u;
    if (tex->ArrayLayers > 1u || layers > 1u)
    {
        dsv.ViewDimension = tex->SampleCount > 1u ? D3D12_DSV_DIMENSION_TEXTURE2DMSARRAY
                                                  : D3D12_DSV_DIMENSION_TEXTURE2DARRAY;
        if (tex->SampleCount > 1u)
        {
            dsv.Texture2DMSArray.FirstArraySlice = viewDesc.baseLayer;
            dsv.Texture2DMSArray.ArraySize = layers;
        }
        else
        {
            dsv.Texture2DArray.MipSlice = viewDesc.baseMip;
            dsv.Texture2DArray.FirstArraySlice = viewDesc.baseLayer;
            dsv.Texture2DArray.ArraySize = layers;
        }
    }
    else
    {
        dsv.ViewDimension = tex->SampleCount > 1u ? D3D12_DSV_DIMENSION_TEXTURE2DMS : D3D12_DSV_DIMENSION_TEXTURE2D;
        if (tex->SampleCount == 1u)
        {
            dsv.Texture2D.MipSlice = viewDesc.baseMip;
        }
    }
    m_Device->CreateDepthStencilView(tex->Resource.Get(), &dsv, dstHandle);
    return true;
}

bool DX12Device::CreateSubresourceSrv(TextureHandle texture, uint32_t mip, uint32_t layer,
                                      D3D12_CPU_DESCRIPTOR_HANDLE dstHandle)
{
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    DX12TextureObject* tex = m_Textures.Get(ToGeneric(texture));
    if (tex == nullptr || !tex->Resource || !m_Device)
    {
        return false;
    }
    const DX12::FormatInfo info = DX12::GetFormatInfo(tex->Format);
    D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
    srv.Format = static_cast<DXGI_FORMAT>(info.SrvFormat);
    srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    if (tex->ArrayLayers > 1u)
    {
        srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
        srv.Texture2DArray.MostDetailedMip = mip;
        srv.Texture2DArray.MipLevels = 1u;
        srv.Texture2DArray.FirstArraySlice = layer;
        srv.Texture2DArray.ArraySize = 1u;
    }
    else
    {
        srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        srv.Texture2D.MostDetailedMip = mip;
        srv.Texture2D.MipLevels = 1u;
    }
    m_Device->CreateShaderResourceView(tex->Resource.Get(), &srv, dstHandle);
    return true;
}

bool DX12Device::CreateSubresourceUav(TextureHandle texture, uint32_t mip, uint32_t layer,
                                      D3D12_CPU_DESCRIPTOR_HANDLE dstHandle)
{
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    DX12TextureObject* tex = m_Textures.Get(ToGeneric(texture));
    if (tex == nullptr || !tex->Resource || !m_Device)
    {
        return false;
    }
    const DX12::FormatInfo info = DX12::GetFormatInfo(tex->Format);
    D3D12_UNORDERED_ACCESS_VIEW_DESC uav{};
    uav.Format = static_cast<DXGI_FORMAT>(info.Format);
    if (tex->ArrayLayers > 1u)
    {
        uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2DARRAY;
        uav.Texture2DArray.MipSlice = mip;
        uav.Texture2DArray.FirstArraySlice = layer;
        uav.Texture2DArray.ArraySize = 1u;
    }
    else
    {
        uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
        uav.Texture2D.MipSlice = mip;
    }
    m_Device->CreateUnorderedAccessView(tex->Resource.Get(), nullptr, &uav, dstHandle);
    return true;
}

void DX12Device::ResolveQueriesOnCommandList(ID3D12GraphicsCommandList* cmdList, QueueType queueType)
{
    if (m_QueryPool)
    {
        m_QueryPool->ResolveCommandListQueries(cmdList, queueType);
    }
}

ID3D12CommandSignature* DX12Device::GetOrCreateIndirectSignature(DX12::IndirectSignatureKind kind,
                                                                 uint32_t strideBytes)
{
    const uint32_t resolvedStride = DX12::ResolveIndirectCommandStride(kind, strideBytes);
    const DX12::IndirectSignatureSpec spec = DX12::GetIndirectSignatureSpec(kind);
    if (resolvedStride == spec.StrideBytes)
    {
        switch (kind)
        {
        case DX12::IndirectSignatureKind::Draw: return m_DrawIndirectSig.Get();
        case DX12::IndirectSignatureKind::DrawIndexed:
        case DX12::IndirectSignatureKind::DrawIndexedCount: return m_DrawIndexedIndirectSig.Get();
        case DX12::IndirectSignatureKind::Dispatch: return m_DispatchIndirectSig.Get();
        case DX12::IndirectSignatureKind::DispatchMesh: return m_DispatchMeshIndirectSig.Get();
        }
    }

    const uint64_t key = (static_cast<uint64_t>(kind) << 32u) | resolvedStride;
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    for (const auto& [k, sig] : m_CustomIndirectSigs)
    {
        if (k == key)
        {
            return sig.Get();
        }
    }

    D3D12_INDIRECT_ARGUMENT_DESC arg{};
    switch (kind)
    {
    case DX12::IndirectSignatureKind::Draw: arg.Type = D3D12_INDIRECT_ARGUMENT_TYPE_DRAW; break;
    case DX12::IndirectSignatureKind::DrawIndexed:
    case DX12::IndirectSignatureKind::DrawIndexedCount: arg.Type = D3D12_INDIRECT_ARGUMENT_TYPE_DRAW_INDEXED; break;
    case DX12::IndirectSignatureKind::Dispatch: arg.Type = D3D12_INDIRECT_ARGUMENT_TYPE_DISPATCH; break;
    case DX12::IndirectSignatureKind::DispatchMesh:
#if defined(GE_DX12_HAS_DIRECTX_HEADERS) || defined(__ID3D12GraphicsCommandList6_INTERFACE_DEFINED__)
        arg.Type = D3D12_INDIRECT_ARGUMENT_TYPE_DISPATCH_MESH;
        break;
#else
        return nullptr;
#endif
    }

    D3D12_COMMAND_SIGNATURE_DESC desc{};
    desc.ByteStride = resolvedStride;
    desc.NumArgumentDescs = 1u;
    desc.pArgumentDescs = &arg;
    Microsoft::WRL::ComPtr<ID3D12CommandSignature> created;
    if (FAILED(m_Device->CreateCommandSignature(&desc, nullptr, IID_PPV_ARGS(&created))) || !created)
    {
        return nullptr;
    }
    m_CustomIndirectSigs.emplace_back(key, created);
    return created.Get();
}

MipBlitPipelineState DX12Device::EnsureMipBlitPipeline()
{
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    if (m_MipBlitPipeline && m_MipBlitRootSig)
    {
        return {m_MipBlitRootSig.Get(), m_MipBlitPipeline.Get()};
    }
    if (m_MipBlitFailed || !m_Device)
    {
        return {};
    }

    static constexpr const char* kMipBlitHlsl = R"(
cbuffer MipBlitConstants : register(b0) { uint DstWidth; uint DstHeight; };
Texture2D<float4> SrcTex : register(t0);
RWTexture2D<float4> DstTex : register(u0);
SamplerState LinearClamp : register(s0);
[numthreads(8, 8, 1)]
void main(uint3 dtid : SV_DispatchThreadID) {
    if (dtid.x >= DstWidth || dtid.y >= DstHeight) return;
    float2 uv = (float2(dtid.xy) + 0.5) / float2(DstWidth, DstHeight);
    DstTex[dtid.xy] = SrcTex.SampleLevel(LinearClamp, uv, 0.0);
}
)";

    std::vector<uint8_t> dxil;
    std::string error;
    if (!DX12::CompileEmbeddedHlslToDxil(kMipBlitHlsl, DX12::DxilShaderStage::Compute, "main", dxil, error))
    {
        Logger::Log::Warning("DX12Device: mip blit shader compilation unavailable: {}", error);
        m_MipBlitFailed = true;
        return {};
    }

    D3D12_DESCRIPTOR_RANGE srvRange{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1u, 0u, 0u, 0u};
    D3D12_DESCRIPTOR_RANGE uavRange{D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1u, 0u, 0u, 0u};
    D3D12_ROOT_PARAMETER params[3]{};
    params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    params[0].Constants = {0u, 0u, 2u};
    params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[1].DescriptorTable = {1u, &srvRange};
    params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[2].DescriptorTable = {1u, &uavRange};

    D3D12_STATIC_SAMPLER_DESC sampler{};
    sampler.Filter = D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT;
    sampler.AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
    sampler.MaxLOD = D3D12_FLOAT32_MAX;
    sampler.ShaderRegister = 0u;

    D3D12_ROOT_SIGNATURE_DESC rsDesc{};
    rsDesc.NumParameters = 3u;
    rsDesc.pParameters = params;
    rsDesc.NumStaticSamplers = 1u;
    rsDesc.pStaticSamplers = &sampler;

    Microsoft::WRL::ComPtr<ID3DBlob> serialized;
    Microsoft::WRL::ComPtr<ID3DBlob> errBlob;
    if (FAILED(D3D12SerializeRootSignature(&rsDesc, D3D_ROOT_SIGNATURE_VERSION_1_0, &serialized, &errBlob)) ||
        FAILED(m_Device->CreateRootSignature(0u, serialized->GetBufferPointer(), serialized->GetBufferSize(),
                                             IID_PPV_ARGS(&m_MipBlitRootSig))))
    {
        m_MipBlitFailed = true;
        return {};
    }

    D3D12_COMPUTE_PIPELINE_STATE_DESC psoDesc{};
    psoDesc.pRootSignature = m_MipBlitRootSig.Get();
    psoDesc.CS = {dxil.data(), dxil.size()};
    if (FAILED(m_Device->CreateComputePipelineState(&psoDesc, IID_PPV_ARGS(&m_MipBlitPipeline))))
    {
        m_MipBlitRootSig.Reset();
        m_MipBlitFailed = true;
        return {};
    }
    return {m_MipBlitRootSig.Get(), m_MipBlitPipeline.Get()};
}

TextureHandle DX12Device::RegisterSwapchainBackBuffer(ID3D12Resource* resource, uint32_t width, uint32_t height,
                                                      TextureFormat engineFormat, DXGI_FORMAT nativeFormat,
                                                      const DX12::DescriptorAllocation& rtvAlloc)
{
    DX12TextureObject obj{};
    obj.Resource = resource;
    obj.Format = engineFormat;
    obj.NativeFormat = nativeFormat;
    obj.Width = width;
    obj.Height = height;
    obj.Depth = 1u;
    obj.MipLevels = 1u;
    obj.ArrayLayers = 1u;
    obj.SampleCount = 1u;
    obj.Usage = static_cast<uint32_t>(TextureUsage::RenderTarget);
    obj.IsSwapchainBackBuffer = true;
    obj.RtvAlloc = rtvAlloc;
    obj.DebugName = "SwapchainBackBuffer";

    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    return FromGeneric<TextureTag>(m_Textures.Create(std::move(obj)));
}

void DX12Device::UnregisterSwapchainBackBuffer(TextureHandle handle)
{
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    m_Textures.Destroy(ToGeneric(handle));
}

void DX12Device::RecordDeviceFailure(HRESULT hr, const char* context)
{
    if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET ||
        hr == DXGI_ERROR_DEVICE_HUNG || hr == DXGI_ERROR_DRIVER_INTERNAL_ERROR)
    {
        Logger::Log::Error("DX12Device: fatal device error in {} (hr=0x{:08x})", context, static_cast<uint32_t>(hr));
        LogDeviceRemovedDiagnostics();
    }
}

void DX12Device::SignalFrameFence()
{
    if (!m_DirectQueue || !m_DirectFence.Fence)
    {
        return;
    }
    const uint64_t val = m_DirectFence.NextValue++;
    if (SUCCEEDED(m_DirectQueue->Signal(m_DirectFence.Fence.Get(), val)))
    {
        m_FrameFenceValues[m_FrameIndex] = val;
    }
}

void DX12Device::WaitForFence(FenceState& fenceState, uint64_t value)
{
    if (!fenceState.Fence || fenceState.Event == nullptr)
    {
        return;
    }
    if (fenceState.Fence->GetCompletedValue() >= value)
    {
        return;
    }
    if (SUCCEEDED(fenceState.Fence->SetEventOnCompletion(value, fenceState.Event)))
    {
        ::WaitForSingleObject(fenceState.Event, INFINITE);
    }
}

void DX12Device::DrainRetiredResources(uint64_t completedFenceValue)
{
    m_BindlessResourcePool.ReclaimCompleted(completedFenceValue);
    m_BindlessSamplerPool.ReclaimCompleted(completedFenceValue);
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    size_t retiredBuffers = 0u;
    size_t retiredTextures = 0u;
    auto it = m_RetiredObjects.begin();
    while (it != m_RetiredObjects.end())
    {
        if (it->FenceValue <= completedFenceValue)
        {
            if (it->SrvAlloc.IsValid())
            {
                m_CpuResourceAllocator.FreePersistent(it->SrvAlloc);
            }
            if (it->UavAlloc.IsValid())
            {
                m_CpuResourceAllocator.FreePersistent(it->UavAlloc);
            }
            if (it->RtvAlloc.IsValid())
            {
                m_RtvAllocator.FreePersistent(it->RtvAlloc);
            }
            if (it->DsvAlloc.IsValid())
            {
                m_DsvAllocator.FreePersistent(it->DsvAlloc);
            }
            if (it->SamplerAlloc.IsValid())
            {
                m_CpuSamplerAllocator.FreePersistent(it->SamplerAlloc);
            }
            if (it->IsTexture)
            {
                ++retiredTextures;
            }
            else if (it->Resource)
            {
                ++retiredBuffers;
            }
            it = m_RetiredObjects.erase(it);
        }
        else
        {
            ++it;
        }
    }
    m_LastRetiredBufferCount = retiredBuffers;
    m_LastRetiredTextureCount = retiredTextures;
}

void DX12Device::LogDeviceRemovedDiagnostics()
{
    m_Health.store(DeviceHealth::Lost, std::memory_order_release);
    if (!m_Device)
    {
        return;
    }
    const HRESULT reason = m_Device->GetDeviceRemovedReason();
    Logger::Log::Error("DX12Device: device removed (reason=0x{:08x})", static_cast<uint32_t>(reason));

#if defined(__ID3D12DeviceRemovedExtendedData1_INTERFACE_DEFINED__)
    Microsoft::WRL::ComPtr<ID3D12DeviceRemovedExtendedData1> dred;
    if (SUCCEEDED(m_Device->QueryInterface(IID_PPV_ARGS(&dred))))
    {
        D3D12_DRED_AUTO_BREADCRUMBS_OUTPUT1 breadcrumbs{};
        if (SUCCEEDED(dred->GetAutoBreadcrumbsOutput1(&breadcrumbs)))
        {
            for (const D3D12_AUTO_BREADCRUMB_NODE1* node = breadcrumbs.pHeadAutoBreadcrumbNode;
                 node != nullptr;
                 node = node->pNext)
            {
                const uint32_t lastCompleted = node->pLastBreadcrumbValue ? *node->pLastBreadcrumbValue : 0u;
                Logger::Log::Error(
                    "DX12Device DRED breadcrumb: list='{}' queue='{}' completed={}/{}",
                    node->pCommandListDebugNameA ? node->pCommandListDebugNameA : "<unnamed>",
                    node->pCommandQueueDebugNameA ? node->pCommandQueueDebugNameA : "<unnamed>",
                    lastCompleted, node->BreadcrumbCount);
            }
        }
        D3D12_DRED_PAGE_FAULT_OUTPUT1 pageFault{};
        if (SUCCEEDED(dred->GetPageFaultAllocationOutput1(&pageFault)))
        {
            Logger::Log::Error("DX12Device DRED: GPU page fault VA=0x{:016x}", pageFault.PageFaultVA);
        }
    }
#endif
}

ID3D12CommandQueue* DX12Device::GetQueue(QueueType type) const noexcept
{
    switch (type)
    {
    case QueueType::Compute:  return m_ComputeQueue.Get();
    case QueueType::Transfer: return m_CopyQueue.Get();
    case QueueType::Graphics: return m_DirectQueue.Get();
    }
    return m_DirectQueue.Get();
}

DX12Device::FenceState& DX12Device::GetFenceState(QueueType type) noexcept
{
    switch (type)
    {
    case QueueType::Compute:  return m_ComputeFence;
    case QueueType::Transfer: return m_CopyFence;
    case QueueType::Graphics: return m_DirectFence;
    }
    return m_DirectFence;
}

DX12Swapchain* DX12Device::GetSwapchain(WindowTargetHandle target)
{
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    std::unique_ptr<DX12Swapchain>* sc = m_WindowTargets.Get(ToGeneric(target));
    return sc ? sc->get() : nullptr;
}

const DX12Swapchain* DX12Device::GetSwapchain(WindowTargetHandle target) const
{
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    const std::unique_ptr<DX12Swapchain>* sc = m_WindowTargets.Get(ToGeneric(target));
    return sc ? sc->get() : nullptr;
}

} // namespace GameEngine::Rendering

#endif // defined(_WIN32) && defined(GE_RENDERING_DX12)
