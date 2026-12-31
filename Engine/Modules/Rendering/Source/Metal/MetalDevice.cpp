#include "MetalDevice.h"
#include "Rendering/ShaderCache/MetalLibraryArchive.h"

#include "MetalAccelerationStructures.h"
#include "MetalCommand/MetalCommandEncoding.h"
#include "MetalCommand/MetalCommandList.h"
#include "MetalCompletedHandler.h"
#include "MetalFrameInterpolator.h"
#include "MetalHdrOutput.h"
#include "MetalIndirectCount/MetalIndirectCountResources.h"
#include "MetalLayerBridge.h"
#include "MetalQueryPool.h"
#include "MetalRasterizationRateMap.h"
#include "MetalSpatialUpscaler.h"
#include "MetalSwapchain.h"
#include "MetalDenoisedUpscaler.h"
#include "MetalTemporalUpscaler.h"
#include "Metal4/Metal4CommandList.h"
#include "Metal4/Metal4Context.h"
#include "Metal4/Metal4Support.h"

#include "Logger/Logger.h"
#include "Platform/Environment.h"
#include "Rendering/Core/RendererProfile.h"
#include "Rendering/Materials/Shader/ShaderCompileService.h"
#include "Types/Fnv1a.h"

#include <chrono>
#include <cmath>
#include <cstring>
#include <objc/runtime.h>
#include <dlfcn.h>
#include <execinfo.h>
#include <format>

namespace GameEngine
{
namespace Rendering
{

namespace
{
// Each native I/O queue can keep several dispatch workers alive beyond device teardown.
// Reuse the concurrent queue while the default GPU is unchanged. Each caller owns a retain.
MTL::IOCommandQueue* AcquireDirectFileQueue(MTL::Device* device)
{
    static std::mutex s_Mutex;
    static NS::SharedPtr<MTL::Device> s_Device;
    static NS::SharedPtr<MTL::IOCommandQueue> s_Queue;
    std::lock_guard lock(s_Mutex);
    if (s_Device.get() == device && s_Queue)
        return s_Queue->retain();

    const auto descriptor = NS::TransferPtr(MTL::IOCommandQueueDescriptor::alloc()->init());
    if (!descriptor)
        return nullptr;
    descriptor->setType(MTL::IOCommandQueueTypeConcurrent);
    descriptor->setPriority(MTL::IOPriorityNormal);
    NS::Error* error = nullptr;
    auto queue = NS::TransferPtr(device->newIOCommandQueue(descriptor.get(), &error));
    if (!queue)
    {
        if (error)
            Logger::Log::Warning("MetalDevice: MTLIOCommandQueue unavailable: {}",
                                 error->localizedDescription()->utf8String());
        return nullptr;
    }
    queue->setLabel(NS::String::string("GE Direct File IO Queue", NS::UTF8StringEncoding));
    s_Device = NS::RetainPtr(device);
    s_Queue = std::move(queue);
    return s_Queue->retain();
}

// GE_FRAME_TRACE: log each frame's waits and each command buffer enqueued between frames.
bool IsFrameTraceEnabled()
{
    static const bool kEnabled = Platform::EnvironmentSwitchEnabled("GE_FRAME_TRACE", false);
    return kEnabled;
}

// The callers above TrackFrameCommandBuffer as image+offset (atos resolves it) and the nearest
// exported symbol, so the trace names the code that enqueued a buffer.
std::string DescribeEnqueueCallers()
{
    void* frames[6] = {};
    const int count = backtrace(frames, 6);
    std::string callers;
    for (int i = 1; i < count; ++i)
    {
        Dl_info info{};
        if (dladdr(frames[i], &info) == 0 || info.dli_fname == nullptr)
        {
            continue;
        }
        const char* image = std::strrchr(info.dli_fname, '/');
        callers += std::format("{}{}+{:#x}({})", callers.empty() ? "" : " < ", image != nullptr ? image + 1 : info.dli_fname,
                               reinterpret_cast<uintptr_t>(frames[i]) - reinterpret_cast<uintptr_t>(info.dli_fbase),
                               info.dli_sname != nullptr ? info.dli_sname : "?");
    }
    return callers;
}
} // namespace

MetalDevice::MetalDevice() = default;

MetalDevice::~MetalDevice()
{
    Shutdown();
}

bool MetalDevice::Initialize(const DeviceDesc& desc)
{
    if (m_Initialized)
    {
        return true;
    }
    m_Desc = desc;
    m_SubmissionFailed.store(false, std::memory_order_release);
    // The EDR decision needs the window's screen, which exists only once a
    // window target does; SetActiveWindowTarget applies this request through
    // SetHdrOutputMode on the first activation.
    m_StartupHdrRequest = MetalStartupHdrRequest(desc);

    m_Device = MTL::CreateSystemDefaultDevice();
    if (m_Device == nullptr)
    {
        Logger::Log::Error("MetalDevice: MTLCreateSystemDefaultDevice returned null");
        return false;
    }

    // Starts at the last value of an earlier Initialize: Shutdown drained that work, so its tokens read complete.
    m_GraphicsTimeline =
        CreateTimelineSemaphore(std::max(m_GraphicsTimelineNext, m_GraphicsSubmitQueue.LastTimelineValue()));
    if (!m_GraphicsTimeline.IsValid())
    {
        Logger::Log::Error("MetalDevice: failed to create the graphics timeline event");
        Shutdown();
        return false;
    }
    m_IdleDrainSemaphore = CreateTimelineSemaphore(0);
    m_IdleDrainValue = 0;
    if (IsMetal4Available(m_Device) && !InitializeMetal4())
    {
        Logger::Log::Warning("MetalDevice: Metal 4 command path unavailable; using the Metal 3 path");
    }
    if (!UsesMetal4() && !InitializeMetal3Queues())
    {
        Shutdown();
        return false;
    }

    const bool tier2ArgumentBuffers = m_Device->argumentBuffersSupport() >= MTL::ArgumentBuffersTier2;
    if (tier2ArgumentBuffers)
    {
        m_IndirectCountResources = std::make_shared<MetalIndirectCountResources>(m_Device);
        std::vector<MTL::CommandQueue*> legacyQueues;
        if (!UsesMetal4())
            legacyQueues = {m_GraphicsQueue, m_ComputeQueue, m_TransferQueue};
        if (!m_IndirectCountResources->Initialize(legacyQueues))
            m_IndirectCountResources.reset();
        else if (UsesMetal4())
            m_Metal4->AttachResidencySet(m_IndirectCountResources->GetResidencySet());
    }

    m_FrameSemaphore = dispatch_semaphore_create(kFramesQueuedOnGpu);

    m_QueryPool = std::make_unique<MetalQueryPool>(m_Device, IQueryPool::Config{}, m_Metal4.get());
    if (!m_QueryPool->Initialize())
    {
        m_QueryPool.reset();
    }

    m_Capabilities = {};
    m_Capabilities.prefersForwardShaderSpecialization =
        Platform::EnvironmentSwitchEnabled("GE_METAL_TRY_FORWARD_SPECIALIZATION", true);
    m_Capabilities.supportsFilterableFloat32 = m_Device->supports32BitFloatFiltering();
    // Bindless: the engine's texture/sampler arrays map onto Tier2 argument
    // buffers where supported; descriptor writes are raw 8-byte slot
    // stores, so update-after-bind semantics hold trivially.
    m_Capabilities.supportsBindlessResources = tier2ArgumentBuffers;
    m_Capabilities.maxBindlessTextures = tier2ArgumentBuffers ? kMetalBindlessTextureCount : 0;
    m_Capabilities.maxBindlessBuffers = tier2ArgumentBuffers ? 16384 : 0;
    m_IoCommandQueue = AcquireDirectFileQueue(m_Device);
    m_Capabilities.supportsDirectGpuFileIo = m_IoCommandQueue != nullptr;
    // MTLBuffer::gpuAddress + per-encoder useResource residency (see
    // DeclareDeviceAddressResidency) back the engine's BDA contract.
    m_Capabilities.supportsBufferDeviceAddress = tier2ArgumentBuffers;
    // Metal encodes cull, winding, depth bias, depth clip, depth-stencil state, and
    // draw primitive type on the command encoder rather than baking them into the PSO.
    m_Capabilities.supportsDynamicRasterState = true;
    m_Capabilities.supportsDynamicDepthClamp = true;
    // Mesh shaders need Metal 3 + an Apple-family-7 GPU (M1/A14 and later);
    // both Apple7 and Metal3 capability imply the drawMeshThreadgroups API.
    m_Capabilities.supportsMeshShaders =
        m_Device->supportsFamily(MTL::GPUFamilyApple7) || m_Device->supportsFamily(MTL::GPUFamilyMetal3);
    m_Capabilities.supportsIndirectMeshTasks = m_Capabilities.supportsMeshShaders;
    m_Capabilities.supportsRasterizationRateMap = m_Device->supportsRasterizationRateMap(1);
    m_Capabilities.supportsVariableRateShading = m_Capabilities.supportsRasterizationRateMap;
    if (m_Capabilities.supportsRasterizationRateMap)
    {
        m_Capabilities.vrsTileWidth = 16u;
        m_Capabilities.vrsTileHeight = 16u;
    }
    // Plain 64-bit integer math is available on Apple GPU family 3 and newer.
    // CBT terrain uses non-atomic ulong load/store and arithmetic for HeapID;
    // its atomics remain 32-bit and do not require Metal's 64-bit atomics.
    m_Capabilities.supportsShaderInt64 = m_Device->supportsFamily(MTL::GPUFamilyApple3);
    {
        const bool hardSupported = m_Capabilities.supportsMeshShaders &&
                                   m_Capabilities.supportsBufferDeviceAddress &&
                                   m_Capabilities.supportsShaderInt64;
        const bool isAppleSiliconM1Plus = m_Device->supportsFamily(MTL::GPUFamilyApple7);
        const bool staticEnabled =
            hardSupported && Platform::EnvironmentSwitchEnabled("GE_STATIC_MESHLETS", false);
        const bool temporalEnabled =
            staticEnabled && Platform::EnvironmentSwitchEnabled("GE_TEMPORAL_MESHLETS", false);
        m_Capabilities.staticMeshletDrawLimit = staticEnabled ? 65535u : 0u;
        m_Capabilities.supportsTemporalMeshlets = temporalEnabled;
        Logger::Log::Info("MetalDevice: static meshlets {} (drawLimit={}, temporal={}, apple7={})",
                          staticEnabled ? "ON" : "OFF",
                          m_Capabilities.staticMeshletDrawLimit,
                          temporalEnabled ? "ON" : "OFF",
                          isAppleSiliconM1Plus ? "yes" : "no");
    }
    m_Capabilities.supportsDescriptorBuffer = false;
    // DrawIndexedIndirectCount draws exactly min(count, maxDrawCount) records
    // (an indirect command buffer run over a GPU-written execution range; see
    // MetalIndirectCountEncoder), so producers need not zero-fill the rest.
    m_Capabilities.supportsDrawIndirectCountNative = m_IndirectCountResources != nullptr;
    constexpr NS::UInteger kOwnerReplayScratchBytes = 64u * 1024u * 1024u;
    m_Capabilities.supportsIndexedDepthOwnerReplay =
        tier2ArgumentBuffers && m_Capabilities.supportsBufferDeviceAddress &&
        m_Capabilities.supportsShaderInt64 && m_Capabilities.supportsDrawIndirectCountNative &&
        m_Device->supportsFamily(MTL::GPUFamilyApple7);
    m_Capabilities.supportsIndexedDepthMeshReplay =
        m_Capabilities.supportsIndexedDepthOwnerReplay && m_Capabilities.supportsIndirectMeshTasks &&
        m_Device->maxBufferLength() >= kOwnerReplayScratchBytes;
    m_Capabilities.supportsTextureLayerCopy = true;
    // Ray query: MTLAccelerationStructure plus MSL's intersection_query.
    // supportsRaytracing is Metal's own answer for exactly that pair, so it is
    // the gate rather than a GPU-family proxy. It is an API gate, not a
    // performance one — dedicated ray-tracing hardware only arrives with Apple
    // family 9 (M3); earlier families report true here and intersect on the
    // shader cores instead, which is correct but slower.
    m_Capabilities.supportsRayQuery = m_Device->supportsRaytracing();
    // BC1 to BC7 sampling, as Metal reports it for this device rather than
    // inferred from a GPU family. TextureService publishes it to the asset
    // layer, which picks a block-compressed cook artifact and the BC7 Basis
    // transcode target only when it is true.
    m_Capabilities.supportsTextureCompressionBC = m_Device->supportsBCTextureCompression();
    m_Capabilities.supportsTextureCompressionASTC = m_Device->supportsFamily(MTL::GPUFamilyApple2);
    m_Capabilities.supportsTextureCompressionETC2 = m_Device->supportsFamily(MTL::GPUFamilyApple1);
    // SPIRV-Cross translates interpolateAtOffset and its kin to MSL pull-model interpolation
    // (MSL 2.3 and later), so the device's own answer for that feature is the gate.
    m_Capabilities.supportsShaderInterpolationFunctions = m_Device->supportsPullModelInterpolation();
    // SPIRV-Cross writes gl_ClipDistance as an MSL [[clip_distance]] output, which every Metal device
    // the engine runs on (MSL 3.0) accepts. The desktop cook keys its programs with clip distances on.
    m_Capabilities.supportsShaderClipDistance = true;
    // SPIRV-Cross writes subgroup quad swaps as quad_shuffle_xor and a ballot as simd_ballot: SIMD-group
    // functions, which the Apple6 and later and the Mac2 GPU families have.
    m_Capabilities.supportsFragmentQuadOperations =
        m_Device->supportsFamily(MTL::GPUFamilyApple6) || m_Device->supportsFamily(MTL::GPUFamilyMac2);
    // Measured on an M4 Max with the TAA upscaling resolve. An Intel Mac's discrete GPU is in no Apple family.
    m_Capabilities.prefersSharedMemoryNeighborhoods = m_Device->supportsFamily(MTL::GPUFamilyApple1);

    // The Metal backend consumes SPIR-V via SPIRV-Cross, which accepts up to
    // SPIR-V 1.6, so material shaders can use the full 1.6 target here too.
    ShaderCompileService::SetMaxSupportedSpirv(::GameEngine::Rendering::SpirvTarget::Spirv_1_6);
    m_Capabilities.maxPerStageSamplers = 16;
    // Metal's per-stage buffer argument table.
    m_Capabilities.maxPerStageStorageBuffers = tier2ArgumentBuffers ? 31 : 25;
    // MTLTextureDescriptor.arrayLength is at most 2048 on every Metal device.
    m_Capabilities.maxTextureArrayLayers = 2048;

    // Per-stage sampled-image / resource limits. Callers (e.g. the UI texture
    // registry) size their bindless sampled-image arrays against these. The
    // engine realizes every descriptor-set image array as consecutive 8-byte
    // entries inside a Tier2 argument buffer bound with setFragmentBuffer, with
    // residency declared via useResources -- NOT as direct [[texture(n)]]
    // fragment arguments. So the relevant ceiling is the argument buffer's
    // bindless capacity, not the ~128 direct-argument-per-stage limit. On Tier2
    // that capacity matches maxBindlessTextures; reporting the conservative
    // direct-argument count here is what starved the UI array. Tier1 lacks the
    // unbounded argument-buffer addressing, so fall back to the safe direct
    // limit there.
    static constexpr uint32_t kDirectFragmentSampledImageLimit = 96;
    static constexpr uint32_t kNonImageFragmentBindingHeadroom = 16;
    if (tier2ArgumentBuffers)
    {
        m_Capabilities.maxPerStageSampledImages = m_Capabilities.maxBindlessTextures;
        m_Capabilities.maxPerStageResources =
            m_Capabilities.maxBindlessTextures + kNonImageFragmentBindingHeadroom;
    }
    else
    {
        m_Capabilities.maxPerStageSampledImages = kDirectFragmentSampledImageLimit;
        m_Capabilities.maxPerStageResources = kDirectFragmentSampledImageLimit;
    }
    // Max threads in a threadgroup's primary dimension (1024 on Apple GPUs),
    // queried rather than hardcoded.
    m_Capabilities.maxComputeWorkGroupSize =
        static_cast<uint32_t>(m_Device->maxThreadsPerThreadgroup().width);
    // Threadgroup memory of one compute threadgroup, in bytes (32 KiB on Apple GPUs). The depth
    // pyramid builds in two dispatches only when its finalize pass fits in this size.
    m_Capabilities.maxComputeSharedMemorySize = static_cast<uint32_t>(m_Device->maxThreadgroupMemoryLength());
    // Metal has no query for texture sizes. Apple's feature set tables give them by GPU family: 16384 a side on
    // Apple3 and later and on Mac2, 8192 on Apple1 and Apple2; 2048 array layers and 2048 a 3D side on every family.
    const bool wide2DTextures =
        m_Device->supportsFamily(MTL::GPUFamilyApple3) || m_Device->supportsFamily(MTL::GPUFamilyMac2);
    m_Capabilities.maxTextureDimension2D = wide2DTextures ? 16384u : 8192u;
    m_Capabilities.maxTextureArrayLayers = 2048u;
    m_Capabilities.maxTextureDimension3D = 2048u;
    m_Capabilities.maxMSAASamples = 1;
    for (uint32_t samples : {2u, 4u, 8u})
    {
        if (m_Device->supportsTextureSampleCount(samples))
        {
            m_Capabilities.maxMSAASamples = samples;
        }
    }
    // MTLSamplerDescriptor.maxAnisotropy accepts 1 to 16 on every Metal GPU.
    m_Capabilities.maxSamplerAnisotropy = 16.0f;
    m_Capabilities.dedicatedVideoMemory = m_Device->recommendedMaxWorkingSetSize();

    // Queried, not assumed true: Apple silicon is unified, but an Intel Mac
    // with a discrete AMD GPU running Metal is not.
    {
        DeviceMemoryTopology topology{};
        topology.isUnifiedMemory = m_Device->hasUnifiedMemory();
        topology.deviceLocalHeapBytesTotal = m_Device->recommendedMaxWorkingSetSize();
        // On unified memory every byte the GPU can address is also CPU-writable,
        // so the whole working set is the host-visible window. On a discrete Mac
        // the answer is a real zero rather than an unknown: Metal exposes no
        // CPU-writable VRAM aperture at all — shared storage is host memory and
        // managed storage is a mirrored pair the driver blits, so there are
        // genuinely no device-local host-visible bytes to budget.
        topology.largestHostVisibleDeviceLocalHeapBytes =
            topology.isUnifiedMemory ? topology.deviceLocalHeapBytesTotal : 0;
        m_Capabilities.memoryTopology = topology;
    }

    m_Capabilities.minStorageBufferOffsetAlignment = 16;
    m_Capabilities.supportedDepthResolveModes =
        ResolveModeToBit(RenderPassDesc::ResolveMode::SampleZero) |
        ResolveModeToBit(RenderPassDesc::ResolveMode::Average) |
        ResolveModeToBit(RenderPassDesc::ResolveMode::Min) |
        ResolveModeToBit(RenderPassDesc::ResolveMode::Max);
    m_Capabilities.supportedStencilResolveModes = ResolveModeToBit(RenderPassDesc::ResolveMode::SampleZero);
    m_Capabilities.preferredDepthAndStencilFormat = TextureFormat::D32_SFLOAT_S8_UINT;

    // GE_FORCE_COMPAT=1: clamp to the WebGPU-class subset here too. Metal is the
    // default macOS device, so without this hook the override would be a
    // Windows/Vulkan-only test path.
    ApplyForceCompatOverride(m_Capabilities);

    if (!m_Desc.pipelineCacheDirectory.empty())
    {
        const uint64_t devOptionsHash = Hashing::HashCombine(
            ComputeMetalLibraryOptionsHash(MetalFastMathEnabled()),
            m_Capabilities.supportsBindlessResources ? 1ull : 0ull);
        m_ShippedPipelines.InitializeDevCache(m_Device, m_Desc.pipelineCacheDirectory, devOptionsHash);
    }

    m_Initialized = true;
    Logger::Log::Info("MetalDevice: initialized on '{}'", m_Device->name()->utf8String());
    return true;
}

bool MetalDevice::InitializeMetal3Queues()
{
    m_GraphicsQueue = m_Device->newCommandQueue();
    m_ComputeQueue = m_Device->newCommandQueue();
    m_TransferQueue = m_Device->newCommandQueue();
    if (m_GraphicsQueue == nullptr || m_ComputeQueue == nullptr || m_TransferQueue == nullptr)
    {
        Logger::Log::Error("MetalDevice: failed to create command queues");
        return false;
    }
    m_GraphicsQueue->setLabel(NS::String::string("GE Graphics Queue", NS::UTF8StringEncoding));
    m_ComputeQueue->setLabel(NS::String::string("GE Compute Queue", NS::UTF8StringEncoding));
    m_TransferQueue->setLabel(NS::String::string("GE Transfer Queue", NS::UTF8StringEncoding));

    MTL::SharedEvent* graphicsTimeline = nullptr;
    {
        std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
        if (const MetalSemaphore* sem = m_Semaphores.Get(ToGeneric(m_GraphicsTimeline)))
            graphicsTimeline = sem->event;
    }
    if (graphicsTimeline == nullptr)
    {
        Logger::Log::Error("MetalDevice: failed to obtain the graphics timeline event");
        return false;
    }
    m_GraphicsSubmitQueue.Start(m_GraphicsQueue, *this, graphicsTimeline);
    m_ComputeSubmitQueue.Start(m_ComputeQueue, *this);
    m_TransferSubmitQueue.Start(m_TransferQueue, *this);

    // Residency-set + fence path for the BDA registry (macOS 15+): declare the
    // device-address buffers resident once on the queues instead of a blanket
    // useResources on every render/compute encoder, and order compute->draw
    // with an explicit fence (residency sets don't carry hazard tracking).
    // newResidencySet returns null on older OSes, so a successful set is the
    // capability gate; without it, encoders declare residents with useResources.
    // GE_METAL_RESIDENCY_SET=0 selects useResources where sets are supported.
    if (Platform::EnvironmentSwitchEnabled("GE_METAL_RESIDENCY_SET", true) &&
        class_respondsToSelector(object_getClass(reinterpret_cast<id>(m_Device)),
                                 sel_registerName("newResidencySetWithDescriptor:error:")))
    {
        MTL::ResidencySetDescriptor* rsDesc = MTL::ResidencySetDescriptor::alloc()->init();
        NS::Error* rsError = nullptr;
        MTL::ResidencySet* set = m_Device->newResidencySet(rsDesc, &rsError);
        rsDesc->release();
        MTL::Fence* fence = m_Device->newFence();
        if (set != nullptr && fence != nullptr)
        {
            m_BdaResidencySet = set;
            m_GpuDrivenFence = fence;
            m_GpuDrivenFence->setLabel(NS::String::string("GE BDA Compute->Draw Fence", NS::UTF8StringEncoding));
            m_GraphicsQueue->addResidencySet(m_BdaResidencySet);
            m_ComputeQueue->addResidencySet(m_BdaResidencySet);
            m_TransferQueue->addResidencySet(m_BdaResidencySet);
            m_UseResidencySet = true;
            Logger::Log::Info("MetalDevice: residency-set + fence path enabled (GE_METAL_RESIDENCY_SET)");
        }
        else
        {
            if (set != nullptr) set->release();
            if (fence != nullptr) fence->release();
            Logger::Log::Warning("MetalDevice: GE_METAL_RESIDENCY_SET requested but residency sets are unavailable; using useResources path");
        }
    }
    return true;
}

void MetalDevice::Shutdown()
{
    if (m_Device == nullptr)
    {
        return;
    }
    WaitForIdle();
    const StageLibraryCounts stageCounts = GetStageLibraryCounts();
    if (stageCounts.Shipped + stageCounts.Compiled + stageCounts.Cached > 0)
    {
        Logger::Log::Info(
            "MetalDevice: {} shader stages from shipped libraries, {} from in-memory stage cache, {} compiled at run time",
            stageCounts.Shipped, stageCounts.Cached, stageCounts.Compiled);
    }

    // Let subsystems drop their per-device caches while the objects those handles
    // name are still alive, before the backend tears down Metal objects.
    InvokePerDeviceCacheCleanups();

    m_GraphicsSubmitQueue.Stop();
    m_ComputeSubmitQueue.Stop();
    m_TransferSubmitQueue.Stop();
    // WaitForIdle returned every frame permit, so the semaphore is at its starting value.
    if (m_FrameSemaphore != nullptr)
    {
        dispatch_release(m_FrameSemaphore);
        m_FrameSemaphore = nullptr;
    }

    m_QueryPool.reset();
    if (m_Metal4 != nullptr && m_IndirectCountResources != nullptr)
    {
        m_Metal4->DetachResidencySet(m_IndirectCountResources->GetResidencySet());
    }
    // Command lists and completion handlers may still hold the indirect-count
    // pool; detach its residency set from the queues while they exist.
    if (m_IndirectCountResources != nullptr)
    {
        m_IndirectCountResources->Shutdown();
        m_IndirectCountResources.reset();
    }
    // Ahead of the resource pools below: its destructor releases Metal
    // acceleration structures and returns scratch/staging buffers.
    m_AccelerationStructures.reset();

    if (m_FramePool != nullptr)
    {
        m_FramePool->release();
        m_FramePool = nullptr;
    }

    {
        std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);

        m_WindowTargets.ForEach([this](Handle, std::unique_ptr<MetalSwapchain>& swapchain) {
            if (swapchain)
            {
                swapchain->Shutdown(*this);
            }
        });
        m_WindowTargets.Clear();
        m_ActiveWindowTarget = WindowTargetHandle{};

        for (auto& slot : m_DeferredReleases)
        {
            for (NS::Object* object : slot)
            {
                object->release();
            }
            slot.clear();
        }
        m_DeferredTextureViewCounts.fill(0);

        m_Buffers.ForEach([](Handle, MetalBuffer& buffer) {
            if (buffer.buffer != nullptr)
            {
                buffer.buffer->release();
                buffer.buffer = nullptr;
            }
        });
        m_Buffers.Clear();

        m_Textures.ForEach([](Handle, MetalTexture& texture) {
            for (const MetalAttachmentView& kept : texture.attachmentViews)
            {
                kept.view->release();
            }
            texture.attachmentViews.clear();
            if (!texture.isSwapchainSlot && texture.texture != nullptr)
            {
                texture.texture->release();
            }
            texture.texture = nullptr;
        });
        m_Textures.Clear();

        m_Samplers.ForEach([](Handle, MetalSampler& sampler) {
            if (sampler.sampler != nullptr)
            {
                sampler.sampler->release();
                sampler.sampler = nullptr;
            }
        });
        m_Samplers.Clear();

        m_TextureViews.ForEach([](Handle, MetalTextureView& view) {
            if (view.view != nullptr)
            {
                view.view->release();
                view.view = nullptr;
            }
        });
        m_TextureViews.Clear();

        m_Semaphores.ForEach([](Handle, MetalSemaphore& sem) {
            if (sem.event != nullptr)
            {
                sem.event->release();
                sem.event = nullptr;
            }
            if (sem.deviceEvent != nullptr)
            {
                sem.deviceEvent->release();
                sem.deviceEvent = nullptr;
            }
        });
        m_Semaphores.Clear();
        m_UploadSemaphore = SemaphoreHandle{};
        m_GraphicsTimeline = SemaphoreHandle{};
        m_IdleDrainSemaphore = SemaphoreHandle{};
        m_IdleDrainValue = 0;

        m_DescriptorSets.ForEach([](::GenerationalVector::Handle, MetalDescriptorSet& set) {
            if (set.ownsArgumentBuffer)
            {
                set.argumentBuffer->release();
            }
            set.argumentBuffer = nullptr;
        });
        m_DescriptorSets.Clear();
        for (auto& slot : m_TransientDescriptorSets)
        {
            slot.clear();
        }
        for (MetalTransientDescriptorArena& arena : m_TransientDescriptorArenas)
        {
            arena.Release();
        }

        if (m_FillBufferPipeline != nullptr)
        {
            m_FillBufferPipeline->release();
            m_FillBufferPipeline = nullptr;
        }
        for (auto& [format, pipeline] : m_MipBlitPipelines)
        {
            if (pipeline != nullptr)
            {
                pipeline->release();
            }
        }
        m_MipBlitPipelines.Clear();
        if (m_MipBlitSampler != nullptr)
        {
            m_MipBlitSampler->release();
            m_MipBlitSampler = nullptr;
        }
        if (m_MipBlitLibrary != nullptr)
        {
            m_MipBlitLibrary->release();
            m_MipBlitLibrary = nullptr;
        }
        if (m_DebugAlwaysDepthState != nullptr)
        {
            m_DebugAlwaysDepthState->release();
            m_DebugAlwaysDepthState = nullptr;
        }
        for (MTL::DepthStencilState*& state : m_DepthStencilStates)
        {
            if (state != nullptr)
            {
                state->release();
                state = nullptr;
            }
        }

        m_Pipelines.ForEach([](Handle, MetalPipeline& pipeline) {
            if (pipeline.renderPipeline != nullptr)
            {
                pipeline.renderPipeline->release();
            }
            if (pipeline.computePipeline != nullptr)
            {
                pipeline.computePipeline->release();
            }
            if (pipeline.depthStencilState != nullptr)
            {
                pipeline.depthStencilState->release();
            }
            pipeline.renderPipeline = nullptr;
            pipeline.computePipeline = nullptr;
            pipeline.depthStencilState = nullptr;
        });
        m_Pipelines.Clear();
    }

    {
        std::lock_guard<std::mutex> stageLock(m_StageFunctionMutex);
        for (auto& [key, cached] : m_StageFunctions)
        {
            if (cached.Function != nullptr)
            {
                cached.Function->release();
                cached.Function = nullptr;
            }
        }
        m_StageFunctions.clear();
        m_StageFunctionsInFlight.clear();
    }

    if (m_BdaResidencySet != nullptr)
    {
        if (m_GraphicsQueue != nullptr) m_GraphicsQueue->removeResidencySet(m_BdaResidencySet);
        if (m_ComputeQueue != nullptr) m_ComputeQueue->removeResidencySet(m_BdaResidencySet);
        if (m_TransferQueue != nullptr) m_TransferQueue->removeResidencySet(m_BdaResidencySet);
        m_BdaResidencySet->release();
        m_BdaResidencySet = nullptr;
    }
    if (m_GpuDrivenFence != nullptr)
    {
        m_GpuDrivenFence->release();
        m_GpuDrivenFence = nullptr;
    }

    if (m_Metal4 != nullptr)
    {
        m_Metal4->Shutdown();
        m_Metal4.reset();
    }
    {
        std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
        for (auto& queueWaits : m_PendingExternalWaits)
        {
            for (auto& [event, value] : queueWaits)
            {
                (void)value;
                if (event != nullptr)
                    event->release();
            }
            queueWaits.clear();
        }
        if (m_ExternalQueueSyncEvent != nullptr)
        {
            m_ExternalQueueSyncEvent->release();
            m_ExternalQueueSyncEvent = nullptr;
        }
    }
    if (m_GraphicsQueue != nullptr)
    {
        m_GraphicsQueue->release();
        m_GraphicsQueue = nullptr;
    }
    if (m_ComputeQueue != nullptr)
    {
        m_ComputeQueue->release();
        m_ComputeQueue = nullptr;
    }
    if (m_TransferQueue != nullptr)
    {
        m_TransferQueue->release();
        m_TransferQueue = nullptr;
    }
    if (m_IoCommandQueue != nullptr)
    {
        m_IoCommandQueue->release();
        m_IoCommandQueue = nullptr;
    }
    const MetalShippedPipelines::Counts pipelineCounts = GetPipelineArchiveCounts();
    if (pipelineCounts.Archived + pipelineCounts.DevArchived + pipelineCounts.Compiled > 0)
    {
        Logger::Log::Info(
            "MetalDevice: {} pipelines from shipped archive, {} from dev binary archive, {} compiled at run time",
            pipelineCounts.Archived, pipelineCounts.DevArchived, pipelineCounts.Compiled);
    }
    m_ShippedPipelines.ShutdownDevCache();
    m_Device->release();
    m_Device = nullptr;
    m_Initialized = false;
}

std::string MetalDevice::GetHardwareDescription() const
{
    if (m_Device == nullptr)
    {
        return {};
    }
    return std::string(m_Device->name()->utf8String()) + (UsesMetal4() ? "  Metal 4" : "  Metal 3");
}

void MetalDevice::PrintCapabilityReport() const
{
    const RenderingDeviceCapabilities& c = m_Capabilities;
    Logger::Log::Info("Metal capabilities | {}", GetHardwareDescription());
    Logger::Log::Info("  bindless={} maxBindlessTex={} maxBindlessBuf={} BDA={} residencySet={}",
                      c.supportsBindlessResources, c.maxBindlessTextures, c.maxBindlessBuffers,
                      c.supportsBufferDeviceAddress, m_UseResidencySet);
    Logger::Log::Info("  maxMSAA={} maxComputeWorkGroup={} maxPerStageSamplers={} timestamps={}",
                      c.maxMSAASamples, c.maxComputeWorkGroupSize, c.maxPerStageSamplers,
                      m_QueryPool != nullptr && m_QueryPool->IsValid());
    Logger::Log::Info("  meshShaders={} rayTracing={} descriptorBuffer={} occlusionQueries=available",
                      c.supportsMeshShaders, c.supportsRayTracing, c.supportsDescriptorBuffer);
}

// ---------------------------------------------------------------------------
// Internal accessors
// ---------------------------------------------------------------------------

MTL::CommandQueue* MetalDevice::GetQueue(QueueType queue) const
{
    switch (queue)
    {
    case QueueType::Compute:  return m_ComputeQueue;
    case QueueType::Transfer: return m_TransferQueue;
    case QueueType::Graphics:
    default:                  return m_GraphicsQueue;
    }
}

HdrOutputState MetalDevice::GetHdrOutputState() const
{
    const MetalSwapchain* swapchain = GetSwapchain(m_ActiveWindowTarget);
    return swapchain ? swapchain->m_HdrState : HdrOutputState{};
}

HdrOutputMode MetalDevice::GetActiveHdrOutputMode() const
{
    const MetalSwapchain* swapchain = GetSwapchain(m_ActiveWindowTarget);
    return swapchain ? swapchain->m_HdrState.activeMode : HdrOutputMode::Off;
}

bool MetalDevice::SetHdrOutputMode(HdrOutputMode mode, const HdrStaticMetadata* metadata,
                                   HdrSwapchainBitDepth bitDepth)
{
    MetalSwapchain* swapchain = GetSwapchain(m_ActiveWindowTarget);
    if (!swapchain)
        return false;
    swapchain->ApplyHdrOutput(*this, mode, metadata, bitDepth);
    return true;
}

void MetalDevice::SetVsync(bool vsync)
{
    m_Desc.vsync = vsync;
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    m_WindowTargets.ForEach([vsync](Handle, std::unique_ptr<MetalSwapchain>& swapchain) {
        if (swapchain)
        {
            swapchain->SetDisplaySync(vsync);
        }
    });
}

void MetalDevice::SetPresentMinDurationSeconds(double seconds)
{
    const double clamped = (std::isfinite(seconds) && seconds > 0.0) ? seconds : 0.0;
    m_PresentMinDurationSeconds = clamped;
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    m_WindowTargets.ForEach([clamped](Handle, std::unique_ptr<MetalSwapchain>& swapchain) {
        if (swapchain)
        {
            swapchain->SetPresentMinDurationSeconds(clamped);
        }
    });
}

void MetalDevice::CommitResidencyIfDirty()
{
    if (m_BdaResidencySet == nullptr)
    {
        return;
    }
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    if (m_ResidencyDirty)
    {
        m_ResidencyDirty = false;
        m_BdaResidencySet->commit();
        m_BdaResidencySet->requestResidency();
    }
}

std::shared_ptr<MetalSubmitQueue::Submit::TrackedBuffer> MetalDevice::TrackFrameCommandBuffer(
    MTL::CommandBuffer* buffer, dispatch_semaphore_t frameSemaphore)
{
    if (buffer == nullptr)
        return {};
    // Commit new residency membership before the command buffer reaches the GPU.
    CommitResidencyIfDirty();
    auto tracked = std::make_shared<MetalSubmitQueue::Submit::TrackedBuffer>();
    tracked->Buffer = buffer;
    tracked->FrameSlot = m_FrameIndex.load(std::memory_order_relaxed);
    tracked->FrameSemaphore = frameSemaphore;
    tracked->OnGraphicsQueue = buffer->commandQueue() == m_GraphicsQueue;
    m_SlotInFlightCbs[tracked->FrameSlot].fetch_add(1, std::memory_order_acq_rel);
    if (tracked->OnGraphicsQueue)
        m_GraphicsCbsInFlight.fetch_add(1, std::memory_order_acq_rel);
    AddCompletedHandler(buffer, [this, tracked](MTL::CommandBuffer* completed) {
        // Metal also invokes this handler when an uncommitted buffer is destroyed.
        // Cancellation can retire it before the handler runs or the device is destroyed.
        if (tracked->RetirementClaimed.exchange(true, std::memory_order_acq_rel))
            return;
        const GpuCompletion completion{completed->status() == MTL::CommandBufferStatusError,
                                       completed->GPUEndTime()};
        RetireTrackedCommandBuffer(*tracked, &completion);
    });
    return tracked;
}

void MetalDevice::RecordSubmissionFailure()
{
    if (!m_SubmissionFailed.exchange(true, std::memory_order_acq_rel))
    {
        Logger::Log::Error(
            "MetalDevice: GPU submission failed; rendering is stopped. Restart the editor to recreate the Metal "
            "device.");
        m_GraphicsSubmitQueue.CancelAllHeld();
        m_ComputeSubmitQueue.CancelAllHeld();
        m_TransferSubmitQueue.CancelAllHeld();
    }
}

void MetalDevice::RetireTrackedCommandBuffer(const MetalSubmitQueue::Submit::TrackedBuffer& tracked,
                                           const GpuCompletion* completion)
{
    if (completion != nullptr && completion->Failed)
        RecordSubmissionFailure();
    if (tracked.FrameSemaphore != nullptr)
    {
        if (completion != nullptr)
            RecordFrameGpuTiming(completion->GpuEndTime);
        dispatch_semaphore_signal(tracked.FrameSemaphore);
    }
    std::lock_guard<std::mutex> lock(m_SlotCbMutex);
    if (tracked.OnGraphicsQueue)
    {
        m_GraphicsCbsInFlight.fetch_sub(1, std::memory_order_acq_rel);
    }
    if (m_SlotInFlightCbs[tracked.FrameSlot].fetch_sub(1, std::memory_order_acq_rel) == 1)
    {
        m_SlotCbCv.notify_all();
    }
}

void MetalDevice::EncodeGraphicsTimelineSignal(MTL::CommandBuffer* buffer)
{
    if (buffer == nullptr)
        return;
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    MetalSemaphore* sem = m_Semaphores.Get(ToGeneric(m_GraphicsTimeline));
    if (sem == nullptr || sem->event == nullptr)
        return;
    const uint64_t value = ++m_GraphicsTimelineNext;
    buffer->encodeSignalEvent(sem->event, value);
    m_GraphicsTimelineLastSignalled.store(value, std::memory_order_release);
}

IDevice::GpuSyncToken MetalDevice::LastSubmissionToken(QueueType queue) const
{
    // Every family index is 0, so frames keep every pass on the graphics queue and every queue
    // reports the graphics timeline. A direct commit on the compute or transfer queue does not
    // signal it. Zero (no graphics commit yet) gives an invalid token.
    (void)queue;
    const uint64_t value = UsesMetal4()
        ? std::max(m_GraphicsTimelineLastSignalled.load(std::memory_order_acquire),
                   m_GraphicsSubmitQueue.LastTimelineValue())
        : m_GraphicsSubmitQueue.LastTimelineValue();
    if (value == 0 || !m_GraphicsTimeline.IsValid())
        return {};
    GpuSyncToken token{};
    token.sem = m_GraphicsTimeline;
    token.value = value;
    return token;
}

bool MetalDevice::IsPreviousFrameGraphicsComplete() const
{
    // Non-blocking. Metal runs a command buffer's completion handler only after
    // the GPU has finished it, when its writes to shared storage are visible to
    // the CPU; the acquire pairs with the handler's decrement. Zero in flight
    // therefore means the newest graphics submission, and any readback copy it
    // carried, has completed. A buffer the submit queue still holds behind a
    // semaphore wait was counted at enqueue and reads as in flight. Nothing
    // submitted yet reads as complete. A failed device reports incomplete.
    // A failed completion records the fault before dropping the count. Acquire the
    // zero first so the health check observes a fault from the last retiring buffer.
    return m_GraphicsCbsInFlight.load(std::memory_order_acquire) == 0 &&
           GetDeviceHealth() == DeviceHealth::Healthy;
}

void MetalDevice::WaitForSlotCommandBuffers(uint32_t slot)
{
    if (m_SlotInFlightCbs[slot].load(std::memory_order_acquire) == 0)
    {
        return;
    }
    std::unique_lock<std::mutex> lock(m_SlotCbMutex);
    int waitedSeconds = 0;
    int failedGraceSeconds = 0;
    while (!m_SlotCbCv.wait_for(lock, std::chrono::seconds(1), [this, slot]() {
        return m_SlotInFlightCbs[slot].load(std::memory_order_acquire) == 0;
    }))
    {
        ++waitedSeconds;
        if (GetDeviceHealth() != DeviceHealth::Healthy)
        {
            lock.unlock();
            m_GraphicsSubmitQueue.CancelAllHeld();
            m_ComputeSubmitQueue.CancelAllHeld();
            m_TransferSubmitQueue.CancelAllHeld();
            lock.lock();
            if (m_SlotInFlightCbs[slot].load(std::memory_order_acquire) == 0)
            {
                break;
            }
            if (++failedGraceSeconds >= 3)
            {
                Logger::Log::Error(
                    "MetalDevice: aborting wait for {} command buffer(s) on frame slot {} after device failure "
                    "(gfx=[{}] compute=[{}] transfer=[{}])",
                    m_SlotInFlightCbs[slot].load(std::memory_order_acquire), slot,
                    m_GraphicsSubmitQueue.DescribePendingState(), m_ComputeSubmitQueue.DescribePendingState(),
                    m_TransferSubmitQueue.DescribePendingState());
                break;
            }
            continue;
        }
        if (waitedSeconds == 3 || (waitedSeconds > 3 && (waitedSeconds - 3) % 15 == 0))
        {
            Logger::Log::Warning(
                "MetalDevice: still waiting on {} command buffer(s) from frame slot {} "
                "(gfx=[{}] compute=[{}] transfer=[{}])",
                m_SlotInFlightCbs[slot].load(std::memory_order_acquire), slot,
                m_GraphicsSubmitQueue.DescribePendingState(), m_ComputeSubmitQueue.DescribePendingState(),
                m_TransferSubmitQueue.DescribePendingState());
        }
    }
}

MetalSubmitQueue* MetalDevice::GetSubmitQueue(QueueType queue)
{
    switch (queue)
    {
    case QueueType::Compute:  return &m_ComputeSubmitQueue;
    case QueueType::Transfer: return &m_TransferSubmitQueue;
    case QueueType::Graphics:
    default:                  return &m_GraphicsSubmitQueue;
    }
}

MetalBuffer* MetalDevice::GetMetalBuffer(BufferHandle handle)
{
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    ++m_ResourceLookupCount;
    return m_Buffers.Get(ToGeneric(handle));
}

MetalTextureView* MetalDevice::GetMetalTextureView(TextureViewHandle handle)
{
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    ++m_ResourceLookupCount;
    return m_TextureViews.Get(ToGeneric(handle));
}

MetalDescriptorSet* MetalDevice::GetMetalDescriptorSet(DescriptorSetHandle handle)
{
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    ++m_ResourceLookupCount;
    return m_DescriptorSets.Get(ToGenerationalHandle<::GenerationalVector::Handle>(handle));
}

MetalDescriptorSet* MetalDevice::GetMetalDescriptorSetAndResidentsVersion(DescriptorSetHandle handle,
                                                                          uint64_t& residentsVersion)
{
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    ++m_ResourceLookupCount;
    MetalDescriptorSet* set = m_DescriptorSets.Get(ToGenerationalHandle<::GenerationalVector::Handle>(handle));
    residentsVersion = set != nullptr ? set->residentsVersion : 0;
    return set;
}

MetalTexture* MetalDevice::GetMetalTexture(TextureHandle handle)
{
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    ++m_ResourceLookupCount;
    return m_Textures.Get(ToGeneric(handle));
}

MetalPipeline* MetalDevice::GetMetalPipeline(PipelineHandle handle)
{
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    ++m_ResourceLookupCount;
    return m_Pipelines.Get(ToGeneric(handle));
}

const MetalPipeline* MetalDevice::GetMetalPipeline(PipelineHandle handle) const
{
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    ++m_ResourceLookupCount;
    return m_Pipelines.Get(ToGeneric(handle));
}

uint64_t MetalDevice::DebugGetResourceLookupCount() const
{
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    return m_ResourceLookupCount;
}

void MetalDevice::DeferRelease(NS::Object* object, bool isTextureView)
{
    if (object == nullptr)
    {
        return;
    }
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    const uint32_t slot = m_FrameIndex.load(std::memory_order_relaxed);
    m_DeferredReleases[slot].push_back(object);
    if (isTextureView)
        ++m_DeferredTextureViewCounts[slot];
}

void MetalDevice::ScrubResidency(MTL::Resource* resource)
{
    if (resource == nullptr)
    {
        return;
    }
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    m_DescriptorSets.ForEach([this, resource](::GenerationalVector::Handle, MetalDescriptorSet& set) {
        for (size_t slot = 0; slot < set.residentResources.Size(); ++slot)
        {
            if (set.residentResources[slot] == resource)
            {
                set.residentResources[slot] = nullptr;
                set.residentFlags[slot] = MetalResidentFlags::None;
                MarkResidentsChangedLocked(set);
            }
        }
    });
}

void MetalDevice::MarkResidentsChangedLocked(MetalDescriptorSet& set)
{
    set.residentsDirty = true;
    set.residentsVersion = ++m_ResidentsVersionClock;
}

void MetalDevice::DrainDeferredReleases(uint32_t slot)
{
    std::vector<NS::Object*> pending;
    {
        std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
        pending.swap(m_DeferredReleases[slot]);
        m_DeferredTextureViewCounts[slot] = 0;
        // Ahead of the releases: a residency set must not hold a freed allocation.
        if (m_Metal4 != nullptr)
        {
            for (const MTL::Allocation* allocation : m_DeferredResidencyRemovals[slot])
                m_Metal4->RemoveResident(allocation);
        }
        m_DeferredResidencyRemovals[slot].clear();
    }
    for (NS::Object* object : pending)
    {
        object->release();
    }
}

// ---------------------------------------------------------------------------
// Synchronization
// ---------------------------------------------------------------------------

uint64_t MetalDevice::GetBufferDeviceAddress(BufferHandle handle)
{
    MetalBuffer* buf = GetMetalBuffer(handle);
    return (buf != nullptr && buf->buffer != nullptr) ? buf->buffer->gpuAddress() : 0;
}

IDevice::DirectFileIoStatus MetalDevice::ReadFileToBufferDirect(
    const DirectFileReadToBufferRequest& request, std::string* outError)
{
    if (!m_IoCommandQueue || !m_Device)
    {
        if (outError)
            *outError = "MTLIOCommandQueue unavailable";
        return DirectFileIoStatus::Unsupported;
    }
    if (!request.FilePath || request.FilePath[0] == '\0' || !request.DstBuffer.IsValid() || request.ByteSize == 0u)
    {
        if (outError)
            *outError = "Invalid direct file read request";
        return DirectFileIoStatus::Failed;
    }
    MetalBuffer* dst = GetMetalBuffer(request.DstBuffer);
    if (!dst || !dst->buffer || request.DstOffset + request.ByteSize > dst->size)
    {
        if (outError)
            *outError = "Direct file read destination buffer missing or out of bounds";
        return DirectFileIoStatus::Failed;
    }

    NS::AutoreleasePool* pool = NS::AutoreleasePool::alloc()->init();
    NS::String* pathStr = NS::String::string(request.FilePath, NS::UTF8StringEncoding);
    NS::URL* url = NS::URL::fileURLWithPath(pathStr);
    NS::Error* openErr = nullptr;
    MTL::IOFileHandle* fileHandle = m_Device->newIOFileHandle(url, &openErr);
    if (!fileHandle)
    {
        if (outError)
            *outError = openErr && openErr->localizedDescription()
                ? openErr->localizedDescription()->utf8String()
                : "Failed to open MTLIOFileHandle";
        pool->release();
        return DirectFileIoStatus::Failed;
    }
    MTL::IOCommandBuffer* ioCmd = m_IoCommandQueue->commandBuffer();
    if (!ioCmd)
    {
        fileHandle->release();
        pool->release();
        if (outError)
            *outError = "Failed to allocate MTLIOCommandBuffer";
        return DirectFileIoStatus::Failed;
    }
    ioCmd->loadBuffer(dst->buffer, request.DstOffset, request.ByteSize, fileHandle, request.FileOffset);
    ioCmd->commit();
    ioCmd->waitUntilCompleted();
    const bool ok = ioCmd->status() == MTL::IOStatusComplete;
    if (!ok && outError)
    {
        NS::Error* cmdErr = ioCmd->error();
        *outError = cmdErr && cmdErr->localizedDescription()
            ? cmdErr->localizedDescription()->utf8String()
            : "MTLIOCommandBuffer failed";
    }
    fileHandle->release();
    pool->release();
    return ok ? DirectFileIoStatus::Complete : DirectFileIoStatus::Failed;
}

void MetalDevice::ReadFileToBufferDirectAsync(
    const DirectFileReadToBufferRequest& request,
    std::function<void(DirectFileIoStatus, std::string)> onComplete)
{
    if (!m_IoCommandQueue || !m_Device)
    {
        if (onComplete)
            onComplete(DirectFileIoStatus::Unsupported, "MTLIOCommandQueue unavailable");
        return;
    }
    if (!request.FilePath || request.FilePath[0] == '\0' || !request.DstBuffer.IsValid() || request.ByteSize == 0u)
    {
        if (onComplete)
            onComplete(DirectFileIoStatus::Failed, "Invalid direct file read request");
        return;
    }
    MetalBuffer* dst = GetMetalBuffer(request.DstBuffer);
    if (!dst || !dst->buffer || request.DstOffset + request.ByteSize > dst->size)
    {
        if (onComplete)
            onComplete(DirectFileIoStatus::Failed, "Direct file read destination buffer missing or out of bounds");
        return;
    }

    NS::AutoreleasePool* pool = NS::AutoreleasePool::alloc()->init();
    NS::String* pathStr = NS::String::string(request.FilePath, NS::UTF8StringEncoding);
    NS::URL* url = NS::URL::fileURLWithPath(pathStr);
    NS::Error* openErr = nullptr;
    MTL::IOFileHandle* fileHandle = m_Device->newIOFileHandle(url, &openErr);
    if (!fileHandle)
    {
        std::string msg = openErr && openErr->localizedDescription()
            ? openErr->localizedDescription()->utf8String()
            : "Failed to open MTLIOFileHandle";
        pool->release();
        if (onComplete)
            onComplete(DirectFileIoStatus::Failed, std::move(msg));
        return;
    }
    MTL::IOCommandBuffer* ioCmd = m_IoCommandQueue->commandBuffer();
    if (!ioCmd)
    {
        fileHandle->release();
        pool->release();
        if (onComplete)
            onComplete(DirectFileIoStatus::Failed, "Failed to allocate MTLIOCommandBuffer");
        return;
    }
    MTL::Buffer* retainedDst = dst->buffer;
    retainedDst->retain();
    ioCmd->loadBuffer(retainedDst, request.DstOffset, request.ByteSize, fileHandle, request.FileOffset);
    ioCmd->addCompletedHandler([fileHandle, retainedDst, onComplete = std::move(onComplete)](MTL::IOCommandBuffer* completed) {
        const bool ok = completed && completed->status() == MTL::IOStatusComplete;
        std::string errMsg;
        if (!ok && completed && completed->error() && completed->error()->localizedDescription())
            errMsg = completed->error()->localizedDescription()->utf8String();
        else if (!ok)
            errMsg = "MTLIOCommandBuffer failed";
        fileHandle->release();
        retainedDst->release();
        if (onComplete)
            onComplete(ok ? DirectFileIoStatus::Complete : DirectFileIoStatus::Failed, std::move(errMsg));
    });
    ioCmd->commit();
    pool->release();
}

SemaphoreHandle MetalDevice::CreateTimelineSemaphore(uint64_t initialValue)
{
    if (m_Device == nullptr)
    {
        return SemaphoreHandle{};
    }
    MTL::SharedEvent* event = m_Device->newSharedEvent();
    if (event == nullptr)
    {
        return SemaphoreHandle{};
    }
    event->setSignaledValue(initialValue);
    MetalSemaphore wrapper{};
    wrapper.event = event;
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    return FromGeneric<SemaphoreTag>(m_Semaphores.Create(std::move(wrapper)));
}

void MetalDevice::DestroySemaphore(SemaphoreHandle handle)
{
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    MetalSemaphore* sem = m_Semaphores.Get(ToGeneric(handle));
    if (sem == nullptr)
    {
        return;
    }
    DeferRelease(sem->event);
    DeferRelease(sem->deviceEvent);
    sem->event = nullptr;
    sem->deviceEvent = nullptr;
    m_Semaphores.Destroy(ToGeneric(handle));
}

bool MetalDevice::GetTimelineSemaphoreValue(SemaphoreHandle handle, uint64_t& outValue) const
{
    if (GetDeviceHealth() != DeviceHealth::Healthy)
        return false;
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    const MetalSemaphore* sem = m_Semaphores.Get(ToGeneric(handle));
    if (sem == nullptr || sem->event == nullptr)
    {
        return false;
    }
    outValue = sem->event->signaledValue();
    return true;
}

bool MetalDevice::WaitTimelineSemaphoreValue(SemaphoreHandle handle, uint64_t value, uint64_t timeoutNs)
{
    if (GetDeviceHealth() != DeviceHealth::Healthy)
        return false;
    NS::SharedPtr<MTL::SharedEvent> event;
    {
        std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
        MetalSemaphore* sem = m_Semaphores.Get(ToGeneric(handle));
        if (sem == nullptr || sem->event == nullptr)
        {
            return false;
        }
        event = NS::RetainPtr(sem->event);
    }
    if (event->waitUntilSignaledValue(value, 0))
        return GetDeviceHealth() == DeviceHealth::Healthy;
    if (timeoutNs == 0)
        return false;

    constexpr uint64_t kWaitSliceNs = 100'000'000;
    constexpr uint64_t kNanosecondsPerMillisecond = 1'000'000;
    const auto start = std::chrono::steady_clock::now();
    while (GetDeviceHealth() == DeviceHealth::Healthy)
    {
        uint64_t sliceNs = kWaitSliceNs;
        if (timeoutNs != ~0ull)
        {
            const auto elapsedNs = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now() - start).count());
            if (elapsedNs >= timeoutNs)
                return false;
            sliceNs = std::min(sliceNs, timeoutNs - elapsedNs);
        }
        const uint64_t sliceMs = (sliceNs + kNanosecondsPerMillisecond - 1) / kNanosecondsPerMillisecond;
        if (event->waitUntilSignaledValue(value, sliceMs))
            return GetDeviceHealth() == DeviceHealth::Healthy;
    }
    return false;
}

bool MetalDevice::SynchronizeExternalNativeQueue(void* nativeExternalQueue, QueueType queue)
{
    if (m_Device == nullptr || nativeExternalQueue == nullptr || GetDeviceHealth() != DeviceHealth::Healthy)
    {
        return false;
    }
    MTL::SharedEvent* syncEvent = nullptr;
    {
        std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
        if (m_ExternalQueueSyncEvent == nullptr)
        {
            m_ExternalQueueSyncEvent = m_Device->newSharedEvent();
        }
        syncEvent = m_ExternalQueueSyncEvent;
    }
    if (syncEvent == nullptr)
    {
        return false;
    }

    const NS::SharedPtr<NS::AutoreleasePool> autoreleasePool = NS::TransferPtr(NS::AutoreleasePool::alloc()->init());
    auto* externalQueue = static_cast<MTL::CommandQueue*>(nativeExternalQueue);
    const uint64_t signalValue = m_ExternalQueueSyncValue.fetch_add(1, std::memory_order_acq_rel) + 1u;
    MTL::CommandBuffer* signalCb = externalQueue->commandBuffer();
    if (signalCb == nullptr)
    {
        return false;
    }
    signalCb->encodeSignalEvent(syncEvent, signalValue);
    signalCb->commit();

    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    const size_t qIdx = static_cast<size_t>(queue);
    if (qIdx >= m_PendingExternalWaits.size())
    {
        return false;
    }
    syncEvent->retain();
    m_PendingExternalWaits[qIdx].emplace_back(syncEvent, signalValue);
    return true;
}

bool MetalDevice::QueueSubmit(QueueType queue,
                              const std::vector<CommandList*>& cmdLists,
                              const std::vector<std::pair<SemaphoreHandle, uint64_t>>& waitSemaphores,
                              const std::vector<std::pair<SemaphoreHandle, uint64_t>>& signalSemaphores)
{
    MetalSubmitQueue* submitQueue = GetSubmitQueue(queue);
    if (submitQueue == nullptr || GetDeviceHealth() != DeviceHealth::Healthy)
    {
        return false;
    }

    // Queue-level event waits stall every later command buffer on the queue
    // and deadlock on wait-before-signal submission order, so the submit queue
    // holds the buffers on the CPU until their semaphore waits are met.
    MetalSubmitQueue::Submit submit;
    {
        std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
        const size_t qIdx = static_cast<size_t>(queue);
        if (qIdx < m_PendingExternalWaits.size() && !m_PendingExternalWaits[qIdx].empty())
        {
            for (const auto& [extEvent, extValue] : m_PendingExternalWaits[qIdx])
            {
                if (extEvent != nullptr)
                    submit.Waits.PushBack({extEvent, extValue});
            }
            m_PendingExternalWaits[qIdx].clear();
        }
        for (const auto& [handle, value] : waitSemaphores)
        {
            MetalSemaphore* sem = m_Semaphores.Get(ToGeneric(handle));
            if (sem != nullptr && sem->event != nullptr)
            {
                sem->event->retain();
                submit.Waits.PushBack({sem->event, value});
            }
        }
        for (const auto& [handle, value] : signalSemaphores)
        {
            MetalSemaphore* sem = m_Semaphores.Get(ToGeneric(handle));
            if (sem != nullptr && sem->event != nullptr)
            {
                sem->event->retain();
                submit.Signals.PushBack({sem->event, value});
            }
        }
    }
    for (CommandList* list : cmdLists)
    {
        if (list == nullptr)
        {
            continue;
        }
        if (UsesMetal4())
        {
            if (std::unique_ptr<Metal4Recording> recording = static_cast<Metal4CommandList*>(list)->Detach())
                submit.Buffers.push_back(TrackFrameRecording(std::move(recording), queue));
            continue;
        }
        MTL::CommandBuffer* cb = static_cast<MetalCommandList*>(list)->Detach();
        if (cb != nullptr)
        {
            auto tracked = TrackFrameCommandBuffer(cb);
            submit.Buffers.push_back(std::move(tracked));
        }
    }
    submitQueue->Enqueue(std::move(submit));
    return GetDeviceHealth() == DeviceHealth::Healthy;
}

IDevice::GpuSyncToken MetalDevice::SubmitTextureUploads(const TextureUploadRequest* requests, uint32_t count)
{
    if (GetDeviceHealth() != DeviceHealth::Healthy)
        return {};
    if (m_Device == nullptr || requests == nullptr || count == 0 ||
        (m_TransferQueue == nullptr && !UsesMetal4()))
    {
        return {};
    }
    std::vector<StagedTextureUpload> regions;
    regions.reserve(count);
    size_t totalBytes = 0;
    {
        std::lock_guard lock(m_ResourceMutex);
        for (uint32_t i = 0; i < count; ++i)
        {
            const TextureUploadRequest& req = requests[i];
            const MetalTexture* tex = m_Textures.Get(ToGeneric(req.Texture));
            if (!tex || !tex->texture || !req.Pixels || !req.Width || !req.Height ||
                req.MipLevel >= tex->mipLevels || req.ArrayLayer >= tex->arrayLayers ||
                req.Width > std::max(1u, tex->width >> req.MipLevel) ||
                req.Height > std::max(1u, tex->height >> req.MipLevel))
                return {};
            const TightCopyRows rows = ComputeTightCopyRows(tex->format, req.Width, req.Height);
            if (!rows.ByteCount(req.RowPitchBytes))
                return {};
            const size_t alignment = std::max(BytesPerBlock(tex->format), BytesPerPixel(tex->format));
            const size_t padding = (alignment - totalBytes % alignment) % alignment;
            const size_t bytes = rows.ByteCount();
            if (padding > SIZE_MAX - totalBytes || bytes > SIZE_MAX - totalBytes - padding)
                return {};
            totalBytes += padding;
            regions.push_back({NS::RetainPtr(tex->texture), rows, totalBytes});
            totalBytes += bytes;
        }
    }
    MTL::Buffer* staging = m_Device->newBuffer(totalBytes, MTL::ResourceStorageModeShared);
    if (staging == nullptr)
    {
        return {};
    }

    uint8_t* dst = static_cast<uint8_t*>(staging->contents());
    for (uint32_t i = 0; i < count; ++i)
    {
        const TextureUploadRequest& req = requests[i];
        const StagedTextureUpload& region = regions[i];
        const TightCopyRows& rows = region.Rows;
        if (!req.RowPitchBytes || req.RowPitchBytes == rows.RowBytes)
            std::memcpy(dst + region.Offset, req.Pixels, rows.ByteCount());
        else
        {
            const auto* source = static_cast<const uint8_t*>(req.Pixels);
            for (size_t row = 0; row < rows.RowCount; ++row)
                std::memcpy(dst + region.Offset + row * rows.RowBytes, source + row * req.RowPitchBytes, rows.RowBytes);
        }
    }
    const NS::SharedPtr<NS::AutoreleasePool> autoreleasePool = MakeCallAutoreleasePool();
    if (UsesMetal4())
        return SubmitStagedTextureUploadsMetal4(staging, requests, regions);
    MTL::CommandBuffer* cb = m_TransferQueue->commandBuffer();
    MTL::BlitCommandEncoder* blit = cb != nullptr ? cb->blitCommandEncoder() : nullptr;
    if (blit == nullptr)
    {
        staging->release();
        return {};
    }
    for (uint32_t i = 0; i < count; ++i)
    {
        const TextureUploadRequest& req = requests[i];
        const StagedTextureUpload& region = regions[i];
        blit->copyFromBuffer(staging, region.Offset, region.Rows.RowBytes, 0,
                             MTL::Size(req.Width, req.Height, 1), region.Destination.get(), req.ArrayLayer,
                             req.MipLevel, MTL::Origin(0, 0, 0));
    }
    blit->endEncoding();

    // Assign the timeline value and enqueue in the same order across upload workers.
    std::lock_guard submitLock(m_UploadSubmitMutex);
    if (!m_UploadSemaphore.IsValid())
        m_UploadSemaphore = CreateTimelineSemaphore(0);
    if (!m_UploadSemaphore.IsValid())
    {
        staging->release();
        return {};
    }
    const uint64_t value = ++m_UploadCounter;
    {
        std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
        MetalSemaphore* sem = m_Semaphores.Get(ToGeneric(m_UploadSemaphore));
        if (sem != nullptr && sem->event != nullptr)
        {
            cb->encodeSignalEvent(sem->event, value);
        }
    }
    auto tracked = TrackFrameCommandBuffer(cb);
    cb->retain();
    {
        MetalSubmitQueue::Submit submit;
        submit.Buffers.push_back(std::move(tracked));
        m_TransferSubmitQueue.Enqueue(std::move(submit));
    }
    staging->release(); // command buffer retains it until completion

    GpuSyncToken token{};
    token.sem = m_UploadSemaphore;
    token.value = value;
    return token;
}

// ---------------------------------------------------------------------------
// Internal compute helpers
// ---------------------------------------------------------------------------

MTL::ComputePipelineState* MetalDevice::GetFillBufferPipeline()
{
    if (m_FillBufferPipeline != nullptr)
    {
        return m_FillBufferPipeline;
    }
    static const char* kFillSource = R"(
#include <metal_stdlib>
using namespace metal;
struct FillParams { uint value; uint count; };
kernel void fill_main(device uint* dst [[buffer(0)]],
                      constant FillParams& params [[buffer(1)]],
                      uint tid [[thread_position_in_grid]])
{
    if (tid < params.count) { dst[tid] = params.value; }
}
)";
    NS::Error* error = nullptr;
    MTL::Library* library =
        m_Device->newLibrary(NS::String::string(kFillSource, NS::UTF8StringEncoding), nullptr, &error);
    if (library == nullptr)
    {
        Logger::Log::Error("MetalDevice: fill kernel compile failed: {}",
                           error != nullptr ? error->localizedDescription()->utf8String() : "unknown");
        return nullptr;
    }
    MTL::Function* fn = library->newFunction(NS::String::string("fill_main", NS::UTF8StringEncoding));
    library->release();
    if (fn == nullptr)
    {
        return nullptr;
    }
    error = nullptr;
    m_FillBufferPipeline = m_Device->newComputePipelineState(fn, &error);
    fn->release();
    if (m_FillBufferPipeline == nullptr)
    {
        Logger::Log::Error("MetalDevice: fill pipeline creation failed: {}",
                           error != nullptr ? error->localizedDescription()->utf8String() : "unknown");
    }
    return m_FillBufferPipeline;
}

MTL::RenderPipelineState* MetalDevice::GetMipBlitPipeline(MTL::PixelFormat format)
{
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    if (MTL::RenderPipelineState** cached = m_MipBlitPipelines.Find(static_cast<uint32_t>(format)))
    {
        return *cached;
    }

    if (m_MipBlitLibrary == nullptr)
    {
        static const char* kBlitSource = R"(
#include <metal_stdlib>
using namespace metal;
struct BlitVOut { float4 pos [[position]]; float2 uv; };
vertex BlitVOut ge_mip_blit_vs(uint vid [[vertex_id]])
{
    float2 uv = float2((vid << 1) & 2, vid & 2);
    BlitVOut out;
    out.pos = float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 0.0, 1.0);
    out.uv = uv;
    return out;
}
fragment float4 ge_mip_blit_fs(BlitVOut in [[stage_in]],
                               texture2d<float> src [[texture(0)]],
                               sampler smp [[sampler(0)]])
{
    return src.sample(smp, in.uv, level(0.0));
}
)";
        NS::Error* error = nullptr;
        m_MipBlitLibrary =
            m_Device->newLibrary(NS::String::string(kBlitSource, NS::UTF8StringEncoding), nullptr, &error);
        if (m_MipBlitLibrary == nullptr)
        {
            Logger::Log::Error("MetalDevice: mip blit shader compile failed: {}",
                               error != nullptr ? error->localizedDescription()->utf8String() : "unknown");
            return nullptr;
        }
    }

    MTL::Function* vs = m_MipBlitLibrary->newFunction(NS::String::string("ge_mip_blit_vs", NS::UTF8StringEncoding));
    MTL::Function* fs = m_MipBlitLibrary->newFunction(NS::String::string("ge_mip_blit_fs", NS::UTF8StringEncoding));
    MTL::RenderPipelineState* pipeline = nullptr;
    if (vs != nullptr && fs != nullptr)
    {
        MTL::RenderPipelineDescriptor* desc = MTL::RenderPipelineDescriptor::alloc()->init();
        desc->setVertexFunction(vs);
        desc->setFragmentFunction(fs);
        desc->colorAttachments()->object(0)->setPixelFormat(format);
        desc->setLabel(NS::String::string("GE MipBlit", NS::UTF8StringEncoding));
        NS::Error* error = nullptr;
        pipeline = m_Device->newRenderPipelineState(desc, &error);
        desc->release();
        if (pipeline == nullptr)
        {
            Logger::Log::Error("MetalDevice: mip blit pipeline creation failed for format {}: {}",
                               static_cast<uint32_t>(format),
                               error != nullptr ? error->localizedDescription()->utf8String() : "unknown");
        }
    }
    if (vs != nullptr)
    {
        vs->release();
    }
    if (fs != nullptr)
    {
        fs->release();
    }
    // Cache only on success — a transient creation failure must not poison the
    // slot and make every later call for this format silently return null.
    if (pipeline != nullptr)
        m_MipBlitPipelines.InsertOrAssign(static_cast<uint32_t>(format), pipeline);
    return pipeline;
}

MTL::SamplerState* MetalDevice::GetMipBlitSampler()
{
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    if (m_MipBlitSampler != nullptr)
    {
        return m_MipBlitSampler;
    }
    MTL::SamplerDescriptor* desc = MTL::SamplerDescriptor::alloc()->init();
    desc->setMinFilter(MTL::SamplerMinMagFilterLinear);
    desc->setMagFilter(MTL::SamplerMinMagFilterLinear);
    desc->setMipFilter(MTL::SamplerMipFilterNotMipmapped);
    desc->setSAddressMode(MTL::SamplerAddressModeClampToEdge);
    desc->setTAddressMode(MTL::SamplerAddressModeClampToEdge);
    desc->setLabel(NS::String::string("GE MipBlit Sampler", NS::UTF8StringEncoding));
    // A Metal 4 argument table binds a sampler through its resource ID.
    desc->setSupportArgumentBuffers(true);
    m_MipBlitSampler = m_Device->newSamplerState(desc);
    desc->release();
    return m_MipBlitSampler;
}

void MetalDevice::DeclareDeviceAddressResidency(MTL::RenderCommandEncoder* encoder,
                                                FastHashMap<MTL::Resource*, MTL::ResourceUsage>& residentCache,
                                                MTL::RenderStages stages)
{
    // Residency-set path declares residency once per frame on the queue and
    // orders compute->draw with the fence; the per-encoder blanket is skipped.
    if (m_UseResidencySet)
    {
        return;
    }
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    if (encoder == nullptr || m_DeviceAddressBuffers.empty())
    {
        return;
    }
    // Read-only: graphics stages never write through device-address pointers
    // in this engine (draw-stream/visibility writes happen in compute).
    // Declaring Write here makes the hazard tracker serialize every render
    // encoder against every other encoder touching these buffers.
    encoder->useResources(reinterpret_cast<const MTL::Resource* const*>(m_DeviceAddressBuffers.data()),
                          m_DeviceAddressBuffers.size(), MTL::ResourceUsageRead, stages);
    for (MTL::Buffer* buffer : m_DeviceAddressBuffers)
    {
        residentCache[buffer] = MTL::ResourceUsageRead;
    }
}

void MetalDevice::DeclareDeviceAddressResidency(MTL::ComputeCommandEncoder* encoder,
                                                FastHashMap<MTL::Resource*, MTL::ResourceUsage>& residentCache)
{
    if (m_UseResidencySet)
    {
        return;
    }
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    if (encoder == nullptr || m_DeviceAddressBuffers.empty())
    {
        return;
    }
    encoder->useResources(reinterpret_cast<const MTL::Resource* const*>(m_DeviceAddressBuffers.data()),
                          m_DeviceAddressBuffers.size(), MTL::ResourceUsageRead | MTL::ResourceUsageWrite);
    for (MTL::Buffer* buffer : m_DeviceAddressBuffers)
    {
        residentCache[buffer] = MTL::ResourceUsageRead | MTL::ResourceUsageWrite;
    }
}

void MetalDevice::DeclareIndirectArgumentReads(MTL::ComputeCommandEncoder* encoder)
{
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    if (encoder == nullptr || m_IndirectArgumentBuffers.empty())
    {
        return;
    }
    encoder->useResources(reinterpret_cast<const MTL::Resource* const*>(m_IndirectArgumentBuffers.data()),
                          m_IndirectArgumentBuffers.size(), MTL::ResourceUsageRead);
}

std::unique_ptr<ITemporalUpscaler> MetalDevice::CreateTemporalUpscaler(const TemporalUpscalerDesc& desc)
{
    if (Platform::EnvironmentSwitchEnabled("GE_METAL_DISABLE_METALFX", false))
    {
        return nullptr;
    }
    return MetalTemporalUpscaler::Create(*this, desc);
}

std::unique_ptr<ITemporalDenoisedUpscaler> MetalDevice::CreateTemporalDenoisedUpscaler(
    const TemporalDenoisedUpscalerDesc& desc)
{
    if (Platform::EnvironmentSwitchEnabled("GE_METAL_DISABLE_METALFX", false))
    {
        return nullptr;
    }
    return MetalDenoisedUpscaler::Create(*this, desc);
}

std::unique_ptr<IFrameInterpolator> MetalDevice::CreateFrameInterpolator(const FrameInterpolatorDesc& desc)
{
    if (Platform::EnvironmentSwitchEnabled("GE_METAL_DISABLE_METALFX", false))
    {
        return nullptr;
    }
    return MetalFrameInterpolator::Create(*this, desc);
}

std::unique_ptr<ISpatialUpscaler> MetalDevice::CreateSpatialUpscaler(const SpatialUpscalerDesc& desc)
{
    if (Platform::EnvironmentSwitchEnabled("GE_METAL_DISABLE_METALFX", false))
    {
        return nullptr;
    }
    return MetalSpatialUpscaler::Create(*this, desc);
}

std::unique_ptr<IRasterizationRateMap> MetalDevice::CreateRasterizationRateMap(const RasterizationRateMapDesc& desc)
{
    return MetalRasterizationRateMap::Create(*this, desc);
}

IAccelerationStructureBackend* MetalDevice::GetAccelerationStructureBackend()
{
    if (!m_Capabilities.supportsRayQuery)
    {
        return nullptr;
    }
    if (m_AccelerationStructures == nullptr)
    {
        m_AccelerationStructures = std::make_unique<MetalAccelerationStructures>(*this);
    }
    return m_AccelerationStructures.get();
}

MTL::Buffer* MetalDevice::FindBufferByGpuAddress(uint64_t address, uint64_t& outOffset)
{
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    MTL::Buffer* found = nullptr;
    m_Buffers.ForEach([&](Handle, MetalBuffer& buffer) {
        if (found != nullptr || buffer.buffer == nullptr)
        {
            return;
        }
        const uint64_t base = buffer.buffer->gpuAddress();
        if (address >= base && address < base + buffer.buffer->length())
        {
            found = buffer.buffer;
            outOffset = address - base;
        }
    });
    return found;
}

void MetalDevice::ArmGpuCaptureIfRequested()
{
    static bool s_Requested = Platform::EnvironmentSwitchEnabled("GE_METAL_GPU_CAPTURE", false);
    static bool s_Done = false;
    // Capture the 120th frame: the scene view is fully up by then. Streaming
    // scenes need a later frame before their assets have landed.
    static int s_FrameCountdown =
        Platform::EnvironmentIntOr("GE_METAL_GPU_CAPTURE_FRAME", 120);
    if (!s_Requested || s_Done || m_GpuCaptureActive)
    {
        return;
    }
    if (--s_FrameCountdown > 0)
    {
        return;
    }
    s_Done = true;

    MTL::CaptureManager* manager = MTL::CaptureManager::sharedCaptureManager();
    MTL::CaptureDescriptor* descriptor = MTL::CaptureDescriptor::alloc()->init();
    descriptor->setCaptureObject(m_Device);
    descriptor->setDestination(MTL::CaptureDestinationGPUTraceDocument);
    NS::String* path = NS::String::string("/tmp/ge_metal_frame.gputrace", NS::UTF8StringEncoding);
    descriptor->setOutputURL(NS::URL::fileURLWithPath(path));
    NS::Error* error = nullptr;
    if (manager->startCapture(descriptor, &error))
    {
        m_GpuCaptureActive = true;
        m_GpuCaptureFramesLeft = 1;
        Logger::Log::Warning("MetalDevice: GPU capture started -> /tmp/ge_metal_frame.gputrace");
    }
    else
    {
        Logger::Log::Error("MetalDevice: GPU capture failed to start: {} (set METAL_CAPTURE_ENABLED=1)",
                           error != nullptr ? error->localizedDescription()->utf8String() : "unknown");
    }
    descriptor->release();
}

void MetalDevice::EndGpuCaptureIfActive()
{
    if (!m_GpuCaptureActive)
    {
        return;
    }
    if (--m_GpuCaptureFramesLeft > 0)
    {
        return;
    }
    MTL::CaptureManager::sharedCaptureManager()->stopCapture();
    m_GpuCaptureActive = false;
    Logger::Log::Warning("MetalDevice: GPU capture finished -> /tmp/ge_metal_frame.gputrace");
}

MTL::DepthStencilState* MetalDevice::GetReadOnlyDepthState(MTL::CompareFunction compare)
{
    return GetDepthStencilState(true, false, compare);
}

MTL::DepthStencilState* MetalDevice::GetDepthStencilState(bool depthTestEnable, bool depthWriteEnable,
                                                          MTL::CompareFunction compare)
{
    const MTL::CompareFunction effectiveCompare = depthTestEnable ? compare : MTL::CompareFunctionAlways;
    const size_t index = (depthTestEnable ? 16u : 0u) | (depthWriteEnable ? 8u : 0u) |
                         (static_cast<size_t>(effectiveCompare) & 7u);
    std::lock_guard<std::mutex> lock(m_DepthStateMutex);
    if (m_DepthStencilStates[index] == nullptr && m_Device != nullptr)
    {
        MTL::DepthStencilDescriptor* dsd = MTL::DepthStencilDescriptor::alloc()->init();
        dsd->setDepthCompareFunction(effectiveCompare);
        dsd->setDepthWriteEnabled(depthWriteEnable);
        m_DepthStencilStates[index] = m_Device->newDepthStencilState(dsd);
        dsd->release();
    }
    return m_DepthStencilStates[index];
}

MTL::DepthStencilState* MetalDevice::GetDebugAlwaysDepthState()
{
    if (m_DebugAlwaysDepthState == nullptr && m_Device != nullptr)
    {
        MTL::DepthStencilDescriptor* dsd = MTL::DepthStencilDescriptor::alloc()->init();
        dsd->setDepthCompareFunction(MTL::CompareFunctionAlways);
        dsd->setDepthWriteEnabled(true);
        m_DebugAlwaysDepthState = m_Device->newDepthStencilState(dsd);
        dsd->release();
    }
    return m_DebugAlwaysDepthState;
}

// ---------------------------------------------------------------------------
// Push constant introspection
// ---------------------------------------------------------------------------

uint32_t MetalDevice::GetPipelinePushConstantRangeCount(PipelineHandle pipeline) const
{
    const MetalPipeline* mp = GetMetalPipeline(pipeline);
    return mp != nullptr ? static_cast<uint32_t>(mp->pushRanges.size()) : 0u;
}

bool MetalDevice::GetPipelinePushConstantRangeInfo(PipelineHandle pipeline, uint32_t id,
                                                   PushConstantRangeInfo& outInfo) const
{
    const MetalPipeline* mp = GetMetalPipeline(pipeline);
    if (mp == nullptr || id >= mp->pushRanges.size())
    {
        return false;
    }
    const MetalPipeline::PushRange& range = mp->pushRanges[id];
    outInfo.id = id;
    outInfo.name = range.name.c_str();
    outInfo.offset = range.offset;
    outInfo.size = range.size;
    outInfo.stagesMask = range.stagesMask;
    return true;
}

bool MetalDevice::FindPipelinePushConstantRangeId(PipelineHandle pipeline, const char* name, uint32_t& outId) const
{
    const MetalPipeline* mp = GetMetalPipeline(pipeline);
    if (mp == nullptr || name == nullptr)
    {
        return false;
    }
    for (uint32_t i = 0; i < mp->pushRanges.size(); ++i)
    {
        if (mp->pushRanges[i].name == name)
        {
            outId = i;
            return true;
        }
    }
    return false;
}

bool MetalDevice::GetPipelinePushConstantInfo(PipelineHandle pipeline, PipelinePushConstantInfo& outInfo) const
{
    const MetalPipeline* mp = GetMetalPipeline(pipeline);
    if (mp == nullptr)
    {
        return false;
    }
    outInfo.size = mp->pushConstantSize;
    outInfo.stagesMask = mp->pushConstantStagesMask;
    return true;
}

// ---------------------------------------------------------------------------
// Command lists & submission
// ---------------------------------------------------------------------------

std::unique_ptr<CommandList> MetalDevice::CreateCommandList(QueueType queue)
{
    if (UsesMetal4())
        return std::make_unique<Metal4CommandList>(*this, queue);
    return std::make_unique<MetalCommandList>(*this, queue);
}

void MetalDevice::ExecuteCommandLists(const std::vector<CommandList*>& commandLists)
{
    if (GetDeviceHealth() != DeviceHealth::Healthy)
        return;
    auto attachPendingExternalWaits = [this](QueueType queue, MetalSubmitQueue::Submit& submit) {
        std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
        const size_t qIdx = static_cast<size_t>(queue);
        if (qIdx < m_PendingExternalWaits.size() && !m_PendingExternalWaits[qIdx].empty())
        {
            for (const auto& [extEvent, extValue] : m_PendingExternalWaits[qIdx])
            {
                if (extEvent != nullptr)
                    submit.Waits.PushBack({extEvent, extValue});
            }
            m_PendingExternalWaits[qIdx].clear();
        }
    };
    for (CommandList* list : commandLists)
    {
        if (list == nullptr)
        {
            continue;
        }
        if (UsesMetal4())
        {
            auto* metal4List = static_cast<Metal4CommandList*>(list);
            std::unique_ptr<Metal4Recording> recording = metal4List->Detach();
            if (recording == nullptr)
                continue;
            MetalSubmitQueue::Submit submit;
            attachPendingExternalWaits(metal4List->GetQueueType(), submit);
            submit.Buffers.push_back(TrackFrameRecording(std::move(recording), metal4List->GetQueueType()));
            GetSubmitQueue(metal4List->GetQueueType())->Enqueue(std::move(submit));
            continue;
        }
        auto* metalList = static_cast<MetalCommandList*>(list);
        MTL::CommandBuffer* cb = metalList->Detach();
        if (cb == nullptr)
        {
            continue;
        }
        auto tracked = TrackFrameCommandBuffer(cb);
        MetalSubmitQueue* submitQueue = GetSubmitQueue(metalList->GetQueueType());
        if (submitQueue == nullptr)
        {
            cb->commit();
            cb->release();
            continue;
        }
        MetalSubmitQueue::Submit submit;
        attachPendingExternalWaits(metalList->GetQueueType(), submit);
        submit.Buffers.push_back(std::move(tracked));
        submitQueue->Enqueue(std::move(submit));
    }
}

IQueryPool* MetalDevice::GetQueryPool()
{
    return m_QueryPool.get();
}

void MetalDevice::WaitForIdle()
{
    m_IdleDrainCount.fetch_add(1, std::memory_order_relaxed);
    m_GraphicsSubmitQueue.Flush();
    m_ComputeSubmitQueue.Flush();
    m_TransferSubmitQueue.Flush();
    // Completion callbacks retire committed work; cancellation retires deferred work.
    // No new command buffer allocation is needed when memory is exhausted.
    for (uint32_t slot = 0; slot < kFramesInFlight; ++slot)
        WaitForSlotCommandBuffers(slot);
    // On Metal 4, explicit QueueSubmit signals execute via MTL4CommandQueue::signalEvent
    // after the command buffer's commit feedback retires the slot counter. Drain every
    // Metal 4 queue through a pre-allocated shared event so all prior signalEvent calls
    // are visible to QueryGpuSyncToken immediately when WaitForIdle returns.
    if (UsesMetal4() && m_Metal4 != nullptr && m_IdleDrainSemaphore.IsValid() &&
        GetDeviceHealth() == DeviceHealth::Healthy)
    {
        for (const QueueType queueType : {QueueType::Graphics, QueueType::Compute, QueueType::Transfer})
        {
            if (MTL4::CommandQueue* queue = m_Metal4->GetQueue(queueType))
            {
                uint64_t targetValue = 0;
                {
                    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
                    if (MetalSemaphore* sem = m_Semaphores.Get(ToGeneric(m_IdleDrainSemaphore));
                        sem != nullptr && sem->event != nullptr)
                    {
                        targetValue = ++m_IdleDrainValue;
                        queue->signalEvent(sem->event, targetValue);
                    }
                }
                if (targetValue != 0)
                    WaitTimelineSemaphoreValue(m_IdleDrainSemaphore, targetValue);
            }
        }
    }
    struct PendingPresentDrain
    {
        dispatch_queue_t Worker = nullptr;
        std::shared_ptr<MetalSwapchain::ImmediatePresentState> State;
    };
    std::vector<PendingPresentDrain> presentDrains;
    {
        std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
        m_WindowTargets.ForEach([&presentDrains](Handle, std::unique_ptr<MetalSwapchain>& swapchain) {
            if (!swapchain)
                return;
            dispatch_queue_t worker = swapchain->GetPresentWorker();
            auto state = swapchain->GetImmediatePresentState();
            if (worker != nullptr || state)
            {
                if (worker != nullptr)
                    dispatch_retain(worker);
                presentDrains.push_back({worker, std::move(state)});
            }
        });
    }
    for (PendingPresentDrain& drain : presentDrains)
    {
        if (drain.Worker != nullptr)
            dispatch_sync(drain.Worker, ^{});
        if (drain.State)
            drain.State->WaitAll();
        if (drain.Worker != nullptr)
            dispatch_release(drain.Worker);
    }
}

// ---------------------------------------------------------------------------
// Frame loop
// ---------------------------------------------------------------------------

bool MetalDevice::BeginFrame()
{
    if (!m_Initialized || GetDeviceHealth() != DeviceHealth::Healthy)
    {
        return false;
    }
    m_FrameSyncIssued = false;
    m_FrameActive.store(true, std::memory_order_relaxed);

    // The previous frame's end recycled this slot (RecycleFrameSlot). Work submitted since then
    // holds the slot until it completes; the frame does not wait for it.
    if (m_QueryPool != nullptr)
    {
        m_QueryPool->BeginFrame(m_FrameIndex);
    }

    ArmGpuCaptureIfRequested();

    if (m_FramePool != nullptr)
    {
        m_FramePool->release();
    }
    m_FramePool = NS::AutoreleasePool::alloc()->init();

    MetalSwapchain* swapchain = GetSwapchain(m_ActiveWindowTarget);
    double acquireMs = 0.0;
    if (swapchain != nullptr && m_Desc.enableSwapchain)
    {
        uint32_t imageIndex = 0;
        const auto acquireStart = std::chrono::steady_clock::now();
        if (!swapchain->Acquire(*this, imageIndex))
        {
            // Occluded window: the frame still proceeds (offscreen work is
            // legal); Present degrades to FinalizeFrame.
            Logger::Log::Warning("MetalDevice::BeginFrame: drawable acquire failed");
        }
        acquireMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - acquireStart).count();
    }
    // The main thread's wait for the drawable (GetLastFrameSyncTimings). The previous frame's end
    // published its wait for this frame's slot.
    std::lock_guard<std::mutex> lock(m_FrameTimingMutex);
    m_LastFrameSync.acquireMs = acquireMs;
    if (IsFrameTraceEnabled())
    {
        Logger::Log::Debug("[FrameTrace] metal slot={} slotWaitMs={:.3f} slotCbsAtWait={} acquireMs={:.3f}",
                           m_FrameIndex.load(std::memory_order_relaxed), m_SlotWaitMs, m_SlotCbsAtWait, acquireMs);
    }
    return true;
}

void MetalDevice::SignalFrameCompletion()
{
    if (m_FrameSyncIssued)
    {
        return;
    }
    m_FrameSyncIssued = true;
    m_FrameActive.store(false, std::memory_order_relaxed);

    EndGpuCaptureIfActive();
    ReportSkippedIndirectDraws();
    m_ShippedPipelines.MaybeFlushDevCache(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0));

    // The next slot is recycled before the index moves to it. Work enqueued between this frame
    // and the next then holds that slot until it completes, and the next BeginFrame does not wait.
    const uint32_t next = (m_FrameIndex.load(std::memory_order_relaxed) + 1) % kFramesInFlight;
    RecycleFrameSlot(next);
    m_FrameIndex.store(next, std::memory_order_relaxed);
    m_FrameAdvanceToken.fetch_add(1, std::memory_order_relaxed);
}

void MetalDevice::AddSkippedIndirectDraws(uint64_t draws, uint64_t recordSlots)
{
    m_SkippedIndirectDraws.fetch_add(draws, std::memory_order_relaxed);
    m_SkippedIndirectRecordSlots.fetch_add(recordSlots, std::memory_order_relaxed);
}

void MetalDevice::ReportSkippedIndirectDraws()
{
    const uint64_t draws = m_SkippedIndirectDraws.load(std::memory_order_relaxed);
    if (draws == m_ReportedSkippedIndirectDraws)
    {
        return;
    }
    const uint64_t recordSlots = m_SkippedIndirectRecordSlots.load(std::memory_order_relaxed);
    Logger::Log::Warning("MetalDevice: {} indirect-count draws were skipped in whole or in part last frame, {} record "
                         "slots: Metal refused the memory for their indirect commands, or the indirect-count "
                         "resources are unavailable",
                         draws - m_ReportedSkippedIndirectDraws, recordSlots - m_ReportedSkippedIndirectRecordSlots);
    m_ReportedSkippedIndirectDraws = draws;
    m_ReportedSkippedIndirectRecordSlots = recordSlots;
}

void MetalDevice::RecycleFrameSlot(uint32_t slot)
{
    const auto waitStart = std::chrono::steady_clock::now();
    int waitedSeconds = 0;
    while (dispatch_semaphore_wait(m_FrameSemaphore, dispatch_time(DISPATCH_TIME_NOW, static_cast<int64_t>(NSEC_PER_SEC))) != 0)
    {
        ++waitedSeconds;
        if (GetDeviceHealth() != DeviceHealth::Healthy)
        {
            m_GraphicsSubmitQueue.CancelAllHeld();
            m_ComputeSubmitQueue.CancelAllHeld();
            m_TransferSubmitQueue.CancelAllHeld();
            Logger::Log::Error(
                "MetalDevice: aborting frame-slot {} semaphore wait after {}s because device health failed "
                "(slotCbs={} graphicsCbs={} gfx=[{}] compute=[{}] transfer=[{}])",
                slot, waitedSeconds, m_SlotInFlightCbs[slot].load(std::memory_order_acquire),
                m_GraphicsCbsInFlight.load(std::memory_order_acquire),
                m_GraphicsSubmitQueue.DescribePendingState(), m_ComputeSubmitQueue.DescribePendingState(),
                m_TransferSubmitQueue.DescribePendingState());
            break;
        }
        if (waitedSeconds == 5 || (waitedSeconds > 5 && (waitedSeconds - 5) % 15 == 0))
        {
            Logger::Log::Warning(
                "MetalDevice: waiting {}s on frame-slot {} semaphore "
                "(slotCbs={} graphicsCbs={} gfx=[{}] compute=[{}] transfer=[{}])",
                waitedSeconds, slot, m_SlotInFlightCbs[slot].load(std::memory_order_acquire),
                m_GraphicsCbsInFlight.load(std::memory_order_acquire),
                m_GraphicsSubmitQueue.DescribePendingState(), m_ComputeSubmitQueue.DescribePendingState(),
                m_TransferSubmitQueue.DescribePendingState());
        }
    }
    m_SlotCbsAtWait = m_SlotInFlightCbs[slot].load(std::memory_order_acquire);
    WaitForSlotCommandBuffers(slot);
    m_SlotWaitMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - waitStart).count();
    {
        // Published at once, so a reader before the next BeginFrame sees the wait of the frame that ended.
        std::lock_guard<std::mutex> lock(m_FrameTimingMutex);
        m_LastFrameSync.beginFrameWaitMs = m_SlotWaitMs;
    }

    DrainDeferredReleases(slot);
    // No GPU work uses the slot's transient sets now. One lock covers the list and the arena.
    {
        std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
        std::vector<DescriptorSetHandle>& transientSets = m_TransientDescriptorSets[slot];
        for (DescriptorSetHandle handle : transientSets)
        {
            DestroyDescriptorSet(handle);
        }
        transientSets.clear();
        m_TransientDescriptorArenas[slot].Reset();
    }
    // A frame ended, so the set cache ages one frame.
    AgeCachedDescriptorSets();
}

void MetalDevice::RecordFrameGpuTiming(double gpuEndTime)
{
    // GPUEndTime is the host-clock time (seconds) the GPU finished this buffer.
    // The delta between consecutive frame-terminal buffers is the GPU frame
    // period — analogous to the Vulkan backend's per-frame end-timestamp delta.
    const double endTime = gpuEndTime;
    if (endTime <= 0.0)
        return;
    std::lock_guard<std::mutex> lock(m_FrameTimingMutex);
    if (m_LastFrameGpuEndTime > 0.0 && endTime > m_LastFrameGpuEndTime)
        m_LastFrameSync.frameGpuPeriodMs = (endTime - m_LastFrameGpuEndTime) * 1000.0;
    m_LastFrameGpuEndTime = endTime;
}

bool MetalDevice::GetLastFrameSyncTimings(FrameSyncTimings& out) const
{
    std::lock_guard<std::mutex> lock(m_FrameTimingMutex);
    if (m_LastFrameSync.frameGpuPeriodMs <= 0.0)
        return false; // need at least two frames to compute a delta
    out = m_LastFrameSync;
    return true;
}

void MetalDevice::Present()
{
    if (!m_Initialized)
    {
        return;
    }
    MetalSwapchain* swapchain = GetSwapchain(m_ActiveWindowTarget);
    if (swapchain == nullptr || !swapchain->HasCurrentDrawable())
    {
        FinalizeFrame();
        return;
    }
    if (UsesMetal4())
    {
        PresentMetal4(*swapchain);
        return;
    }

    MTL::CommandBuffer* cb = m_GraphicsQueue->commandBuffer();
    if (cb == nullptr)
    {
        FinalizeFrame();
        return;
    }
    // Process-lifetime constant label — retained once instead of allocating a
    // fresh NS::String every frame.
    static NS::String* const kPresentLabel =
        NS::String::string("GE Present", NS::UTF8StringEncoding)->retain();
    cb->setLabel(kPresentLabel);
    swapchain->Present(cb);
    auto tracked = TrackFrameCommandBuffer(cb, m_FrameSemaphore);
    // Through the submit queue so the present cannot overtake frame work
    // still waiting on semaphores in the FIFO.
    cb->retain();
    MetalSubmitQueue::Submit submit;
    submit.Buffers.push_back(std::move(tracked));
    submit.AdvancesTimeline = false;
    m_GraphicsSubmitQueue.Enqueue(std::move(submit));

    SignalFrameCompletion();

    if (m_FramePool != nullptr)
    {
        m_FramePool->release();
        m_FramePool = nullptr;
    }
}

void MetalDevice::FinalizeFrame()
{
    if (!m_Initialized || m_FrameSyncIssued)
    {
        return;
    }
    if (UsesMetal4())
    {
        FinalizeFrameMetal4();
        return;
    }
    MTL::CommandBuffer* cb = m_GraphicsQueue != nullptr ? m_GraphicsQueue->commandBuffer() : nullptr;
    if (cb != nullptr)
    {
        static NS::String* const kFinalizeLabel =
            NS::String::string("GE FinalizeFrame", NS::UTF8StringEncoding)->retain();
        cb->setLabel(kFinalizeLabel);
        auto tracked = TrackFrameCommandBuffer(cb, m_FrameSemaphore);
        cb->retain();
        MetalSubmitQueue::Submit submit;
        submit.Buffers.push_back(std::move(tracked));
        submit.AdvancesTimeline = false;
        m_GraphicsSubmitQueue.Enqueue(std::move(submit));
    }
    else
    {
        dispatch_semaphore_signal(m_FrameSemaphore);
    }

    SignalFrameCompletion();

    if (m_FramePool != nullptr)
    {
        m_FramePool->release();
        m_FramePool = nullptr;
    }
}

// ---------------------------------------------------------------------------
// Window targets / swapchain
// ---------------------------------------------------------------------------

MetalSwapchain* MetalDevice::GetSwapchain(WindowTargetHandle target)
{
    if (!target.IsValid())
    {
        return nullptr;
    }
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    std::unique_ptr<MetalSwapchain>* swapchain = m_WindowTargets.Get(ToGeneric(target));
    return swapchain != nullptr ? swapchain->get() : nullptr;
}

const MetalSwapchain* MetalDevice::GetSwapchain(WindowTargetHandle target) const
{
    return const_cast<MetalDevice*>(this)->GetSwapchain(target);
}

WindowTargetHandle MetalDevice::CreateWindowTarget(void* windowHandle, uint32_t width, uint32_t height)
{
    if (!m_Initialized || windowHandle == nullptr)
    {
        return WindowTargetHandle{};
    }
    auto swapchain = std::make_unique<MetalSwapchain>();
    if (!swapchain->Initialize(*this, windowHandle, width, height, m_Desc.vsync, m_Desc.steamOverlayCompatibility,
                               m_Desc.allowFramebufferOnlySwapchain))
    {
        return WindowTargetHandle{};
    }
    swapchain->SetPresentMinDurationSeconds(m_PresentMinDurationSeconds);
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    return FromGeneric<WindowTargetTag>(m_WindowTargets.Create(std::move(swapchain)));
}

bool MetalDevice::DestroyWindowTarget(WindowTargetHandle target)
{
    WaitForIdle();
    std::lock_guard<std::recursive_mutex> lock(m_ResourceMutex);
    std::unique_ptr<MetalSwapchain>* swapchain = m_WindowTargets.Get(ToGeneric(target));
    if (swapchain == nullptr)
    {
        return false;
    }
    if (*swapchain)
    {
        (*swapchain)->Shutdown(*this);
    }
    m_WindowTargets.Destroy(ToGeneric(target));
    if (m_ActiveWindowTarget == target)
    {
        m_ActiveWindowTarget = WindowTargetHandle{};
    }
    return true;
}

bool MetalDevice::SetActiveWindowTarget(WindowTargetHandle target)
{
    if (target.IsValid() && GetSwapchain(target) == nullptr)
    {
        return false;
    }
    m_ActiveWindowTarget = target;
    if (target.IsValid() && m_StartupHdrRequest.has_value())
    {
        const MetalHdrOutputRequest request = *m_StartupHdrRequest;
        m_StartupHdrRequest.reset();
        SetHdrOutputMode(request.mode, &request.metadata, request.bitDepth);
    }
    return true;
}

bool MetalDevice::RecreateWindowTargetSwapchain(WindowTargetHandle target, uint32_t width, uint32_t height)
{
    MetalSwapchain* swapchain = GetSwapchain(target);
    return swapchain != nullptr && swapchain->Resize(*this, width, height);
}

bool MetalDevice::GetWindowTargetSize(WindowTargetHandle target, uint32_t& outWidth, uint32_t& outHeight) const
{
    const MetalSwapchain* swapchain = GetSwapchain(target);
    if (swapchain == nullptr)
    {
        outWidth = 0;
        outHeight = 0;
        return false;
    }
    outWidth = swapchain->GetWidth();
    outHeight = swapchain->GetHeight();
    return true;
}

bool MetalDevice::GetSwapchainSize(uint32_t& outWidth, uint32_t& outHeight) const
{
    return GetWindowTargetSize(m_ActiveWindowTarget, outWidth, outHeight);
}

bool MetalDevice::AcquireNextImage(uint32_t& imageIndex)
{
    MetalSwapchain* swapchain = GetSwapchain(m_ActiveWindowTarget);
    return swapchain != nullptr && swapchain->Acquire(*this, imageIndex);
}

bool MetalDevice::PresentImage(uint32_t /*imageIndex*/)
{
    Present();
    return true;
}

uint32_t MetalDevice::GetSwapchainImageCount() const
{
    return GetSwapchain(m_ActiveWindowTarget) != nullptr ? MetalSwapchain::kImageCount : 0u;
}

TextureHandle MetalDevice::GetSwapchainImage(uint32_t index) const
{
    const MetalSwapchain* swapchain = GetSwapchain(m_ActiveWindowTarget);
    return swapchain != nullptr ? swapchain->GetSlotTexture(index) : TextureHandle{};
}

TextureHandle MetalDevice::GetCurrentSwapchainImageHandle()
{
    MetalSwapchain* swapchain = GetSwapchain(m_ActiveWindowTarget);
    if (swapchain == nullptr)
    {
        return TextureHandle{};
    }
    if (!swapchain->HasCurrentDrawable())
    {
        uint32_t imageIndex = 0;
        if (!swapchain->Acquire(*this, imageIndex))
        {
            return TextureHandle{};
        }
    }
    return swapchain->GetSlotTexture(swapchain->GetCurrentSlot());
}

TextureFormat MetalDevice::GetSwapchainTextureFormat() const
{
    // No swapchain (headless, or before a window target attaches): Unknown, as IDevice states.
    const MetalSwapchain* swapchain = GetSwapchain(m_ActiveWindowTarget);
    return swapchain != nullptr ? swapchain->GetFormat() : TextureFormat::Unknown;
}

} // namespace Rendering
} // namespace GameEngine
