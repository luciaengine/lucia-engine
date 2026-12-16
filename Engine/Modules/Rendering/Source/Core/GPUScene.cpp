/**
 * @file GPUScene.cpp
 * @brief Implementation of GPU Scene Management System
 */

#include "Rendering/Core/GPUScene.h"
#include "RowPathLimits.h"
#include "Rendering/Common/MatrixUtils.h"
#include "Logger/Logger.h"
#include "Platform/Environment.h"
#include "Rendering/Core/CommandList.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/GPUCulling.h"
#include "Rendering/Core/GPUInstanceDepthClass.h"
#include "Types/GeometricReserve.h"
#include "Types/StringUtils.h"
#include "Rendering/Core/Pipeline/PipelineTypes.h"
#include "Rendering/Core/SpecializationConstants.h"

static_assert(GameEngine::Rendering::kMaxCullingViewsPerDispatch ==
                  GameEngine::Rendering::kMaxViewsPerCullingDispatch,
              "kMaxCullingViewsPerDispatch (GPUCulling.h) and "
              "kMaxViewsPerCullingDispatch (GPUScene.h) must stay in sync — "
              "both pin the shader's frustumPlanes[N][6] / sliceOffsets[N] sizes.");
#include "Rendering/ShaderCache/ShaderPackageIO.h"
#include <algorithm>
#include <bit>
#include <cassert>
#include <cmath>
#include <cstring>
#include <functional>
#include <limits>

namespace GameEngine
{
namespace Rendering
{

namespace
{
// Optional, host-provided loader for the culling compute shader. When set,
// CreateCullingPipeline() will call this to retrieve SPIR-V bytes instead of
// performing any file I/O itself. This keeps renderer-core independent of
// the asset system and concrete paths.
GPUScene::CullingShaderLoaderFunc g_CullingShaderLoader = nullptr;
constexpr const char* kFrustumCullingPkg = "Shaders/frustum_culling.shaderpkg";
// The culling and the scatter dispatch (rows + 63) / 64 workgroups in the first dimension, one row per invocation.
constexpr uint64_t kRowsPerCullingWorkGroup = 64u;

// The words of the start log line for each term of the instance row limit.
const char* InstanceRowLimitTermName(InstanceRowLimitTerm term)
{
    switch (term)
    {
    case InstanceRowLimitTerm::Requested:
        return "the requested limit";
    case InstanceRowLimitTerm::EngineMaximum:
        return "the engine maximum";
    case InstanceRowLimitTerm::StorageBindingRange:
        return "the device storage-buffer binding range";
    case InstanceRowLimitTerm::DispatchWidth:
        return "the device compute dispatch width";
    case InstanceRowLimitTerm::IndirectDrawCount:
        return "the device indirect draw count";
    }
    return "an unknown term";
}

// Lowers `limit` to `rows` with `term` when `rows` is smaller. A tie keeps the earlier term.
void LowerRowLimit(InstanceRowLimit& limit, uint64_t rows, InstanceRowLimitTerm term)
{
    if (rows < limit.Rows)
        limit = {static_cast<uint32_t>(rows), term};
}

// Descriptor set layout used both for pipeline creation and per-dispatch
// descriptor sets in the GPU culling pass. Matches frustum_culling.comp:
//   set = 0, binding 0: GPUInstance buffer (SSBO)
//   set = 0, binding 1: GPUCullingData buffer (SSBO)
//   set = 0, binding 2: frustumResults / visibility buffer (SSBO)
//   set = 0, binding 3: per-material deformation margins (SSBO)
// The shader declares bindings 0, 1 and 3 `readonly`, so the layout marks them read-only too.
DescriptorSetLayoutDesc MakeCullingDescriptorSetLayout()
{
    DescriptorSetLayoutDesc layout;
    layout.debugName = "CullingDescriptorSetLayout";

    DescriptorBinding instanceBinding;
    instanceBinding.binding = 0;
    instanceBinding.type = DescriptorType::StorageBuffer;
    instanceBinding.count = 1;
    instanceBinding.shaderStages = kShaderStageCompute;
    instanceBinding.debugName = "InstanceDataBuffer";
    instanceBinding.flags = kDescriptorBindingReadOnlyStorage;
    layout.bindings.push_back(instanceBinding);

    DescriptorBinding cullingDataBinding;
    cullingDataBinding.binding = 1;
    cullingDataBinding.type = DescriptorType::StorageBuffer;
    cullingDataBinding.count = 1;
    cullingDataBinding.shaderStages = kShaderStageCompute;
    cullingDataBinding.debugName = "CullingDataBuffer";
    cullingDataBinding.flags = kDescriptorBindingReadOnlyStorage;
    layout.bindings.push_back(cullingDataBinding);

    DescriptorBinding visibilityBinding;
    visibilityBinding.binding = 2;
    visibilityBinding.type = DescriptorType::StorageBuffer;
    visibilityBinding.count = 1;
    visibilityBinding.shaderStages = kShaderStageCompute;
    visibilityBinding.debugName = "VisibilityResultsBuffer";
    layout.bindings.push_back(visibilityBinding);

    DescriptorBinding marginBinding;
    marginBinding.binding = 3;
    marginBinding.type = DescriptorType::StorageBuffer;
    marginBinding.count = 1;
    marginBinding.shaderStages = kShaderStageCompute;
    marginBinding.debugName = "DeformationMarginBuffer";
    marginBinding.flags = kDescriptorBindingReadOnlyStorage;
    layout.bindings.push_back(marginBinding);

    return layout;
}

// World-space box of a row's bounding sphere, with its center composed against sector (0,0,0).
// A row without bounds (radius <= 0, as a tombstone) gives AABB::Empty().
Mathematics::AABB InstanceWorldBox(const GPUInstance& instance)
{
    const float radius = instance.boundingRadius;
    if (radius <= 0.0f)
        return Mathematics::AABB::Empty();
    const Vector3 center =
        SectorLocalPointRelativeTo(instance.boundingCenter, instance.sectorPacked[0], instance.sectorPacked[1], {0, 0, 0});
    return {{center.x - radius, center.y - radius, center.z - radius},
            {center.x + radius, center.y + radius, center.z + radius}};
}

// True when two rows have the same bounding sphere and sector, so their world boxes are equal.
bool SameWorldBoxFields(const GPUInstance& a, const GPUInstance& b)
{
    return a.boundingCenter.x == b.boundingCenter.x && a.boundingCenter.y == b.boundingCenter.y &&
           a.boundingCenter.z == b.boundingCenter.z && a.boundingRadius == b.boundingRadius &&
           a.sectorPacked[0] == b.sectorPacked[0] && a.sectorPacked[1] == b.sectorPacked[1];
}

// True when `box`, inside `bounds`, reaches a face of it: without `box`, the union can shrink.
bool TouchesFace(const Mathematics::AABB& box, const Mathematics::AABB& bounds)
{
    return box.min.x <= bounds.min.x || box.min.y <= bounds.min.y || box.min.z <= bounds.min.z ||
           box.max.x >= bounds.max.x || box.max.y >= bounds.max.y || box.max.z >= bounds.max.z;
}

GPUInstance MakeTombstoneInstance()
{
    GPUInstance instance{};
    instance.meshIndex = kTombstoneIndex;
    instance.materialIndex = kTombstoneIndex;
    instance.boundingRadius = 0.0f;
    return instance;
}

// GE_SCATTER_COMPACT gates the coalesced scatter-hot mirror (Scatter.World
// fetch lever). Default on; "0" restores the pre-lever full-fat fetch path for
// A/B benching. Read once per process — GPUDrawStreamBuilder reads the same var
// to pick the matching pipeline/binding, so they agree by construction.
bool ScatterHotEnabledFromEnv()
{
    static const bool kEnabled = Platform::EnvironmentSwitchEnabled("GE_SCATTER_COMPACT", true);
    return kEnabled;
}

struct CullingPushConstants
{
	    // Number of candidate instances processed by this pass. The first
	    // candidate index is provided via GPUCullingData::firstInstance so the
	    // compute shader can address arbitrary subranges of the global instance
	    // buffer.
	    uint32_t instanceCount;
	    uint32_t padding1;
	    uint32_t padding2;
	    uint32_t padding3;
	    // Per-view output base offset (in *element* units, i.e. uint32_t slots)
	    // into the shared visibility buffer. The shader writes to
	    //   frustumResults[sliceOffsets[c] + localIndex]
	    // The whole visibility buffer is bound at descriptor offset 0 so this
	    // is the sole control surface for per-view fan-out. The N=1 PSO
	    // variant reads only sliceOffsets[0].
	    uint32_t sliceOffsets[kMaxViewsPerCullingDispatch];
};
// 4-uint header + 4-uint sliceOffsets array. Must match the std430 push-constant
// block declared in frustum_culling.comp. Tripping this assert means the shader
// and host structs have drifted — fix BEFORE shipping or every culling
// dispatch silently reads garbage offsets.
static_assert(sizeof(CullingPushConstants) == 32,
              "CullingPushConstants must match frustum_culling.comp push-constant block layout");

struct SceneCullingPassData
{
    PipelineHandle Pipeline{};
    RenderGraph::RGBuffer Instances{}, Visibility{};
    BufferHandle CullingData{};
    size_t CullingDataOffset = 0, InstanceBytes = 0;
    uint32_t VisibilityBytes = 0;
    CullDeformationMargins Margins{};
    CullingPushConstants PushConstants{};
    DescriptorSetHandle DescriptorSet{};
};

bool PrepareSceneCullingPass(RenderGraph::RGPrepareContext& context, SceneCullingPassData& data)
{
    data.DescriptorSet = {};
    IDevice* device = context.GetDevice();
    if (device == nullptr || !data.Pipeline.IsValid() || !data.CullingData.IsValid() || !data.Margins.Valid())
        return false;
    const BufferHandle instances = context.GetBuffer(data.Instances);
    const BufferHandle visibility = context.GetBuffer(data.Visibility);
    if (!instances.IsValid() || !visibility.IsValid())
        return false;
    DescriptorSetDesc setDesc{};
    setDesc.layout = MakeCullingDescriptorSetLayout();
    setDesc.transient = true;
    setDesc.debugName = "GPUScene_Culling_DS0";
    data.DescriptorSet = device->CreateDescriptorSet(setDesc);
    if (!data.DescriptorSet.IsValid())
        return false;
    // Every storage binding uses its explicit byte range.
    device->UpdateStorageBufferBinding(data.DescriptorSet, 0, instances, 0, data.InstanceBytes);
    device->UpdateStorageBufferBinding(data.DescriptorSet, 1, data.CullingData, data.CullingDataOffset,
                                      sizeof(GPUCullingData));
    device->UpdateStorageBufferBinding(data.DescriptorSet, 2, visibility, 0, data.VisibilityBytes);
    device->UpdateStorageBufferBinding(data.DescriptorSet, 3, data.Margins.Buffer, data.Margins.Offset,
                                      data.Margins.Bytes);
    return true;
}

void RecordSceneCullingPass(RenderGraph::RGContext& context, const SceneCullingPassData& data)
{
    context.Cmd->SetPipeline(data.Pipeline);
    context.Cmd->BindDescriptorSet(0, data.DescriptorSet, data.Pipeline);
    context.Cmd->SetPushConstants(data.PushConstants);
    context.Cmd->Dispatch((data.PushConstants.instanceCount + 63u) / 64u, 1, 1);
}
} // anonymous namespace

void GPUScene::SetCullingShaderLoader(CullingShaderLoaderFunc loader)
{
    g_CullingShaderLoader = loader;
}

GPUScene::GPUScene(IDevice* device)
    : m_Device(device),
      m_DebugName("GPUScene"),
      m_MeshBuffer(INVALID_BUFFER_HANDLE),
      m_IndirectArgsBuffer(INVALID_BUFFER_HANDLE),
      m_MaxInstances(0),
      m_MaxMeshes(0),
      m_InstanceCount(0),
      m_MeshCount(0),
      m_InstancesDirty(false),
      m_MeshesDirty(false),
      m_FrameIndex(0),
      m_FrameSlot(0),
      m_FramesInFlight(device ? device->GetFramesInFlight() : 1u),
      m_ScatterHotEnabled(ScatterHotEnabledFromEnv()),
      m_CullingPipeline(INVALID_PIPELINE_HANDLE),
      m_CullingSetDesc{MakeCullingDescriptorSetLayout(), "GPUScene_Culling_DS0", true}
{
    assert(m_Device != nullptr);
}

GPUScene::~GPUScene()
{
    Shutdown();
}

InstanceRowLimit ComputeInstanceRowLimit(const RenderingDeviceCapabilities& capabilities, uint32_t requested)
{
    InstanceRowLimit limit{requested, InstanceRowLimitTerm::Requested};
    LowerRowLimit(limit, GPUScene::kMaxInstanceRows, InstanceRowLimitTerm::EngineMaximum);
    // One storage-buffer binding covers the whole instance table (the culling binds it at
    // capacity x sizeof(GPUInstance)), so the binding range bounds the rows. 0 states no range.
    if (capabilities.maxStorageBufferBindingSize != 0)
        LowerRowLimit(limit, uint64_t{capabilities.maxStorageBufferBindingSize} / sizeof(GPUInstance),
                      InstanceRowLimitTerm::StorageBindingRange);
    LowerRowLimit(limit, uint64_t{capabilities.maxComputeWorkGroupCountX} * kRowsPerCullingWorkGroup,
                  InstanceRowLimitTerm::DispatchWidth);
    LowerRowLimit(limit, capabilities.maxDrawIndirectCount, InstanceRowLimitTerm::IndirectDrawCount);
    return limit;
}

bool GPUScene::Initialize(uint32_t instanceRowLimit, uint32_t maxMeshes, bool cullsOnGpu)
{
    m_CullsOnGpu = cullsOnGpu;
    const InstanceRowLimit limit = ComputeInstanceRowLimit(m_Device->GetCapabilities(), instanceRowLimit);
    m_MaxInstances = limit.Rows;
    m_MaxMeshes = maxMeshes;
    m_MeshCapacityErrorLogged = false;
    m_InstanceRowLimitReported = false;
    m_InstanceRowRefusedFrame.reset();
    Logger::Log::Info("GPUScene: instance row limit {} (asked {}; set by {}), {} mesh rows", m_MaxInstances,
                      instanceRowLimit, InstanceRowLimitTermName(limit.Term), maxMeshes);

    // Each slot's first instance upload must be a full one.
    for (uint32_t s = 0; s < kMaxFramesInFlight; ++s)
    {
        m_InstanceDirtyAllSlots[s] = true;
        m_Frames[s].instanceCapacity = std::min(kInitialInstanceCapacity, m_MaxInstances);
    }

    // The CPU instance arrays start at the GPU buffers' first capacity; AddInstance doubles them.
    const uint32_t initialInstanceRows = std::min(kInitialInstanceCapacity, m_MaxInstances);
    m_Instances.reserve(initialInstanceRows);
    // m_Instances keeps its capacity across Shutdown: the free set covers that capacity.
    m_FreeInstanceSlots.Reserve(static_cast<uint32_t>(m_Instances.capacity()));
    if (m_ScatterHotEnabled)
        m_ScatterHot.reserve(initialInstanceRows);
    m_ImpostorOwners.reserve(initialInstanceRows);
    m_Meshes.reserve(maxMeshes);

    // Create GPU buffers
    CreateBuffers();

    // GPUScene owns only the GPU culling compute pipeline; HZB and per-view
    // visibility resources live under GPUCullingPipeline.
    RequestCullingPipeline();
    EnsureTransformStreamInitialized();

    Logger::Log::Debug("GPUScene: initialized");
    return true;
}

namespace
{
// One buffer of a frame slot's row set (instance, scatter hot, far sphere): `rowBytes` per row for `rowCapacity` rows,
// at least `minimumBytes`; host-written, frame-slotted.
BufferHandle CreateSlotBuffer(IDevice& device, size_t minimumBytes, size_t rowBytes, uint32_t rowCapacity,
                              uint32_t usage, const char* debugName)
{
    BufferDesc d{};
    d.size = std::max(minimumBytes, static_cast<size_t>(rowCapacity) * rowBytes);
    d.usage = usage;
    d.memoryUsage = BufferMemoryUsage::Upload;
    // FrameSlotted: one element of a ring as deep as the device paces, so the CPU writes it
    // only behind BeginFrame, where UpdateGPUBuffers runs.
    d.flags = BufferCreateFlags::FrameSlotted;
    d.debugName = debugName;
    return device.CreateBuffer(d);
}

// Frees a frame slot's row set in the order instance, scatter hot, far sphere, and clears each handle. The device
// defers each free until the GPU has finished every frame that read the buffer.
void FreeSlotBuffers(IDevice& device, GPUSceneFrameResources& frame)
{
    for (BufferHandle* buffer :
         {&frame.instanceBuffer, &frame.scatterHotBuffer, &frame.impostorOwnerBuffer, &frame.farSphereBuffer})
    {
        if (buffer->IsValid())
            device.DestroyBuffer(*buffer);
        *buffer = {};
    }
}
} // namespace

void GPUScene::Shutdown()
{
    if (m_Device)
    {
        // Destroy buffers
        if (m_MeshBuffer.IsValid())
        {
            m_Device->DestroyBuffer(m_MeshBuffer);
            m_MeshBuffer = INVALID_BUFFER_HANDLE;
        }
        if (m_IndirectArgsBuffer.IsValid())
        {
            m_Device->DestroyBuffer(m_IndirectArgsBuffer);
            m_IndirectArgsBuffer = INVALID_BUFFER_HANDLE;
        }

        for (uint32_t i = 0; i < kMaxFramesInFlight; ++i)
        {
            auto& fr = m_Frames[i];
            FreeSlotBuffers(*m_Device, fr);
            m_FarSphereBufferFailureReported[i] = false;
            if (fr.meshBuffer.IsValid() && fr.meshBuffer != m_MeshBuffer)
                m_Device->DestroyBuffer(fr.meshBuffer);
            if (fr.indirectArgsBuffer.IsValid() && fr.indirectArgsBuffer != m_IndirectArgsBuffer)
                m_Device->DestroyBuffer(fr.indirectArgsBuffer);
            fr = {};
        }

        // Destroy pipelines
        if (m_CullingPipeline.IsValid())
        {
            m_Device->DestroyPipeline(m_CullingPipeline);
            m_CullingPipeline = INVALID_PIPELINE_HANDLE;
        }
    }

    m_TransformStream.Shutdown();
    m_TransformStreamInitAttempted = false;
    for (uint32_t s = 0; s < kMaxFramesInFlight; ++s)
    {
        m_PendingTransformRecords[s].clear();
        m_PendingScatterHotSlots[s].clear();
        m_InstanceNeedsPrevSyncBits[s].clear();
    }

    // Clear CPU data
    m_Instances.clear();
    m_ScatterHot.clear();
    m_ImpostorOwners.clear();
    m_FarSpheres.clear();
    m_FreeInstanceSlots.Clear();
    m_Meshes.clear();
    m_BatchRegistry.Clear();
    m_FreeMeshSlots.clear();

    m_PrevVisibleResetSlots.clear();
    // Every slot is gone without a release entry: move the log's start past
    // every cursor handed out, so each consumer rebuilds what it keyed by slot.
    m_ReleaseLogStart = GetReleasedSlotCount() + 1u;
    m_ReleaseLog.clear();
    m_InstanceContinuityStamps.clear();
    m_ContinuityResetSlots.clear();
    m_InstanceSlotHighWater = 0;

    m_InstanceCount = 0;
    m_MeshCount = 0;
    m_InstancesAABBDirty = true;
}

void GPUScene::ReprovisionAfterDeviceRebuild()
{
    if (!m_Device)
        return;

    // Recreate the GPU buffers over the dead handle members. CreateBuffers
    // assigns fresh handles unconditionally; the old VkBuffers were already freed
    // by the device-rebuild teardown, so there is nothing to destroy here (and
    // DestroyBuffer on a dead handle would double-free a recycled slot).
    CreateBuffers();

    // The lazily-created culling pipeline handles are dead; drop them ALL so they
    // recompile on next use (the device's concrete pipeline cache was cleared too).
    // The single-view handle AND its "attempted" latch must reset together — a
    // reset handle whose latch stayed true never recreates (CreateCullingPipeline
    // early-returns), leaving culling pipeline-less. The cascade (N=2..4) variants
    // are worse: a stale-but-still-IsValid() handle is returned as-is by
    // GetOrCreateCascadeCullingPipeline, so its SetPipeline resolves null on the
    // rebuilt device, the bind is silently skipped, and the next SetConstants
    // pushes against whatever pipeline was last bound — tripping the push-constant
    // range assert on the first resumed frame.
    m_CullingPipeline = INVALID_PIPELINE_HANDLE;
    m_CullingPipelineId = {};
    m_CullingPipelineCreationAttempted = false;
    for (uint32_t v = 0; v <= kMaxViewsPerCullingDispatch; ++v)
    {
        m_CascadeCullingPipelines[v] = INVALID_PIPELINE_HANDLE;
        m_CascadeCullingPipelineAttempted[v] = false;
    }
    RequestCullingPipeline();
    m_TransformStreamInitAttempted = false;
    EnsureTransformStreamInitialized();

    // Force a full re-upload of the retained CPU mirror. UpdateGPUBuffers only
    // touches the current slot, so mark every slot fully dirty: the first frame
    // after resume uploads immediately and the rest converge as they rotate in.
    for (uint32_t s = 0; s < kMaxFramesInFlight; ++s)
    {
        m_InstanceDirtyAllSlots[s] = true;
        m_InstancesDirtySlots[s] = true;
        m_MeshesDirtySlots[s] = true;
    }
    m_InstancesAABBDirty = true;

    // Upload the current slot now; remaining slots flush as they become current.
    UpdateGPUBuffers();
}

namespace
{
bool SetInstanceDirtyBit(std::vector<uint64_t>& bits, uint32_t instanceIndex)
{
    const uint64_t bit = 1ull << (instanceIndex % 64u);
    return std::atomic_ref<uint64_t>(bits[instanceIndex / 64u]).fetch_or(bit, std::memory_order_relaxed) == 0ull;
}

bool TestBit(const std::vector<uint64_t>& bits, uint32_t index)
{
    const uint32_t word = index / 64u;
    if (word >= bits.size())
        return false;
    return (bits[word] & (1ull << (index % 64u))) != 0ull;
}

void SetBit(std::vector<uint64_t>& bits, uint32_t index)
{
    const uint32_t word = index / 64u;
    if (word >= bits.size())
        bits.resize(word + 1u, 0ull);
    bits[word] |= (1ull << (index % 64u));
}

void ClearBit(std::vector<uint64_t>& bits, uint32_t index)
{
    const uint32_t word = index / 64u;
    if (word < bits.size())
        bits[word] &= ~(1ull << (index % 64u));
}

float ComputeTransformDeterminant3x3(const Mathematics::Matrix4x4& m)
{
    const float* d = m.Data();
    const float m00 = d[0], m10 = d[1], m20 = d[2];
    const float m01 = d[4], m11 = d[5], m21 = d[6];
    const float m02 = d[8], m12 = d[9], m22 = d[10];
    return m00 * (m11 * m22 - m12 * m21) - m01 * (m10 * m22 - m12 * m20) +
           m02 * (m10 * m21 - m11 * m20);
}

void ComputeNormalColumnsFromTransform(const Mathematics::Matrix4x4& m, float det, Vector3& col0,
                                       Vector4& col1, Vector4& col2)
{
    if (std::abs(det) <= 1.0e-10f)
    {
        col0 = Vector3(1.0f, 0.0f, 0.0f);
        col1.x = 0.0f;
        col1.y = 1.0f;
        col1.z = 0.0f;
        col2.x = 0.0f;
        col2.y = 0.0f;
        col2.z = 1.0f;
        return;
    }
    const float* d = m.Data();
    const float m00 = d[0], m10 = d[1], m20 = d[2];
    const float m01 = d[4], m11 = d[5], m21 = d[6];
    const float m02 = d[8], m12 = d[9], m22 = d[10];
    const float invDet = 1.0f / det;
    col0 = Vector3((m11 * m22 - m12 * m21) * invDet, (m12 * m20 - m10 * m22) * invDet,
                   (m10 * m21 - m11 * m20) * invDet);
    col1.x = (m02 * m21 - m01 * m22) * invDet;
    col1.y = (m00 * m22 - m02 * m20) * invDet;
    col1.z = (m01 * m20 - m00 * m21) * invDet;
    col2.x = (m01 * m12 - m02 * m11) * invDet;
    col2.y = (m02 * m10 - m00 * m12) * invDet;
    col2.z = (m00 * m11 - m01 * m10) * invDet;
}
} // namespace

void GPUScene::EnsureTransformStreamInitialized()
{
    if (m_TransformStream.IsInitialized() || m_TransformStreamInitAttempted || !m_Device)
        return;
    m_TransformStreamInitAttempted = true;
    m_TransformStream.Initialize(*m_Device);
}

void GPUScene::ClearPendingTransformForSlot(uint32_t slot, uint32_t instanceIndex)
{
    auto& pending = m_PendingTransformRecords[slot];
    if (!pending.empty())
    {
        for (size_t i = 0; i < pending.size(); ++i)
        {
            if ((pending[i].slotAndSpan & 0x00FFFFFFu) == instanceIndex)
            {
                pending[i] = pending.back();
                pending.pop_back();
                break;
            }
        }
    }
    auto& hotPending = m_PendingScatterHotSlots[slot];
    if (!hotPending.empty())
    {
        for (size_t i = 0; i < hotPending.size(); ++i)
        {
            if (hotPending[i] == instanceIndex)
            {
                hotPending[i] = hotPending.back();
                hotPending.pop_back();
                break;
            }
        }
    }
}

void GPUScene::MarkInstanceDirtySingleSlot(uint32_t slot, uint32_t instanceIndex)
{
    if (m_InstanceDirtyAllSlots[slot])
        return;
    const uint32_t word = instanceIndex / 64u;
    auto& bits = m_InstanceDirtyBits[slot];
    if (word >= bits.size())
        bits.resize(word + 1u, 0ull);
    if (SetInstanceDirtyBit(bits, instanceIndex))
        m_InstanceDirtyWords[slot].push_back(word);
    m_InstancesDirtySlots[slot] = true;
    ClearBit(m_InstanceNeedsPrevSyncBits[slot], instanceIndex);
}

void GPUScene::MarkInstanceDirtyAllSlots(uint32_t instanceIndex)
{
    const uint32_t word = instanceIndex / 64u;
    for (uint32_t s = 0; s < m_FramesInFlight; ++s)
    {
        ClearPendingTransformForSlot(s, instanceIndex);
        ClearBit(m_InstanceNeedsPrevSyncBits[s], instanceIndex);
        if (m_InstanceDirtyAllSlots[s])
            continue;
        auto& bits = m_InstanceDirtyBits[s];
        if (word >= bits.size())
            bits.resize(word + 1u, 0ull);
        if (SetInstanceDirtyBit(bits, instanceIndex))
            m_InstanceDirtyWords[s].push_back(word);
    }
}

uint32_t GPUScene::AddInstance(const GPUInstance& instance)
{
    assert(!m_RowBatchInFlight.load(std::memory_order_relaxed) &&
           "GPUScene::AddInstance during UpdateInstances: no other mutator may run while its rows copy");
    // A refused row gets no slot, so no dispatch, upload or submission ever covers it.
    if (m_FreeInstanceSlots.GetSetCount() == 0u && m_Instances.size() >= m_MaxInstances)
    {
        m_InstanceRowRefusedFrame = m_FrameIndex;
        ReportInstanceRowLimit();
        return kInvalidInstanceIndex;
    }
    // Removal is also called by ECS resource-release hooks. Provision its
    // dirty-word storage before a new row becomes owned/live.
    const size_t rows = m_Instances.size() + (m_FreeInstanceSlots.GetSetCount() == 0u ? 1 : 0);
    // Doubling from the first capacity gives the GPU buffers' power-of-two capacities. The
    // appends below cannot throw, so the instance arrays and the free set stay size-locked.
    const size_t capacityBefore = m_Instances.capacity();
    ReserveGeometric(m_Instances, rows);
    if (m_Instances.capacity() != capacityBefore)
        m_FreeInstanceSlots.Reserve(static_cast<uint32_t>(m_Instances.capacity()));
    if (m_ScatterHotEnabled)
        ReserveGeometric(m_ScatterHot, rows);
    // The release log takes one entry per removed row: room for every live row
    // keeps RemoveInstances allocation-free (its trim only erases).
    ReserveGeometric(m_ReleaseLog, m_ReleaseLog.size() + m_InstanceCount + 1u);
    const size_t words = (rows + 63) / 64;
    for (uint32_t slot = 0; slot < m_FramesInFlight; ++slot)
    {
        ReserveGeometric(m_InstanceDirtyWords[slot], words);
        auto& bits = m_InstanceDirtyBits[slot];
        ReserveGeometric(bits, words);
        if (bits.size() < words)
            bits.resize(words, 0);
    }
    uint32_t index = AllocateInstanceSlot();

    if (index < m_Instances.size())
    {
        m_Instances[index] = instance;
    }
    else
    {
        m_Instances.push_back(instance);
        // The free set stays size-locked to m_Instances; a fresh slot is live.
        m_FreeInstanceSlots.PushBack();
    }

    // Mirror stays index-locked to m_Instances (same append/reuse decision).
    if (m_ScatterHotEnabled)
    {
        if (index < m_ScatterHot.size())
            m_ScatterHot[index] = MakeScatterHot(instance);
        else
            m_ScatterHot.push_back(MakeScatterHot(instance));
    }
    // A new tenant has no placement owner until the impostor system names one.
    if (index < m_ImpostorOwners.size())
        m_ImpostorOwners[index] = kNoImpostorOwner;
    else
        m_ImpostorOwners.push_back(kNoImpostorOwner);

    // Continuity stamp: sized to the high-water mark, never trimmed, so a
    // recycled slot AND a re-appended trimmed index both continue the prior
    // tenant's count and the two tenants can never share a stamp.
    AdvanceContinuityStamp(index);

    // Two-phase HZB history reset: a slot the scene has used before (free-slot
    // reuse or re-append into a trimmed index) may still hold the prior tenant's
    // prevVisible occlusion state, so queue it for a 0xFFFFFFFF reset. A slot at
    // the high-water mark is genuinely fresh — its prevVisible is the buffer's
    // 0xFFFFFFFF first-touch fill, so no reset is owed.
    if (index < m_InstanceSlotHighWater)
        m_PrevVisibleResetSlots.push_back(index);
    else
        m_InstanceSlotHighWater = index + 1u;

    m_InstanceCount++;
    m_InstancesDirty = true;
    // A new row has no old box, so it can only widen the cached box.
    ApplyInstanceBoundsChange({.Added = InstanceWorldBox(instance)});
    MarkInstanceDirtyAllSlots(index);
    for (uint32_t s = 0; s < m_FramesInFlight; ++s) m_InstancesDirtySlots[s] = true;

    // Reused free slots always hold a tombstone (RemoveInstance wrote it
    // before freeing), so Add never owes a decrement for the previous tenant.
    m_BatchRegistry.OnInstanceAdded(instance.materialIndex, instance.meshIndex,
                                    (instance.flags & kInstanceFlagMirrored) != 0u);

    assert(m_FreeInstanceSlots.GetSize() == m_Instances.size() &&
           "GPUScene: the free set and the rows are size-locked");
    return index;
}

void GPUScene::UpdateInstance(uint32_t instanceIndex, const GPUInstance& instance)
{
    assert(!m_RowBatchInFlight.load(std::memory_order_relaxed) &&
           "GPUScene::UpdateInstance during UpdateInstances: no other mutator may run while its rows copy");
    if (instanceIndex >= m_Instances.size())
    {
        Logger::Log::Warning("GPUScene: Invalid instance index {}", instanceIndex);
        return;
    }

    // Callers that rebuild instances every frame (asset previews, feature
    // renderers) usually produce identical bytes — don't dirty the row for
    // a no-op write. (Byte-identical rows imply identical batch keys, so the
    // registry never misses a membership change through this early-out.)
    if (std::memcmp(&m_Instances[instanceIndex], &instance, sizeof(GPUInstance)) == 0)
        return;

    m_BatchRegistry.OnInstanceUpdated(
        m_Instances[instanceIndex].materialIndex, m_Instances[instanceIndex].meshIndex,
        (m_Instances[instanceIndex].flags & kInstanceFlagMirrored) != 0u,
        instance.materialIndex, instance.meshIndex,
        (instance.flags & kInstanceFlagMirrored) != 0u);
    InstanceBoundsChange boundsChange;
    CollectInstanceBoundsChange(boundsChange, instanceIndex, m_Instances[instanceIndex], instance);
    m_Instances[instanceIndex] = instance;
    // The no-op skip above compared the whole 240 B; a change reaching here can
    // touch scatter-hot fields, so refresh the mirror row unconditionally (it
    // is a byte-cheap subset of what we just wrote).
    if (m_ScatterHotEnabled && instanceIndex < m_ScatterHot.size())
        m_ScatterHot[instanceIndex] = MakeScatterHot(instance);
    m_InstancesDirty = true;
    ApplyInstanceBoundsChange(boundsChange);
    MarkInstanceDirtyAllSlots(instanceIndex);
    for (uint32_t s = 0; s < m_FramesInFlight; ++s) m_InstancesDirtySlots[s] = true;
}

bool GPUScene::UpdateInstanceTransform(const uint32_t instanceIndex, const Mathematics::Matrix4x4& transform,
                                       const Mathematics::Vector3& boundingCenter, const float boundingRadius,
                                       const uint32_t sectorPacked0, const uint32_t sectorPacked1)
{
    assert(!m_RowBatchInFlight.load(std::memory_order_relaxed) &&
           "GPUScene::UpdateInstanceTransform during UpdateInstances: no other mutator may run");
    if (instanceIndex >= m_Instances.size())
    {
        Logger::Log::Warning("GPUScene: Invalid instance index {}", instanceIndex);
        return false;
    }

    GPUInstance& dst = m_Instances[instanceIndex];
    if (std::memcmp(&dst.transform, &transform, sizeof(Mathematics::Matrix4x4)) == 0 &&
        dst.boundingCenter.x == boundingCenter.x && dst.boundingCenter.y == boundingCenter.y &&
        dst.boundingCenter.z == boundingCenter.z && dst.boundingRadius == boundingRadius &&
        dst.sectorPacked[0] == sectorPacked0 && dst.sectorPacked[1] == sectorPacked1)
    {
        return false;
    }

    constexpr uint32_t kMirroredFlag = 1u << 4u; // kInstanceFlagMirrored
    const float det = ComputeTransformDeterminant3x3(transform);
    const bool newMirrored = det < 0.0f;
    const uint32_t oldFlags = dst.flags;
    const uint32_t newFlags = newMirrored ? (oldFlags | kMirroredFlag) : (oldFlags & ~kMirroredFlag);

    if (((oldFlags & kMirroredFlag) != 0u) != newMirrored)
    {
        m_BatchRegistry.OnInstanceUpdated(dst.materialIndex, dst.meshIndex, (oldFlags & kMirroredFlag) != 0u,
                                          dst.materialIndex, dst.meshIndex, newMirrored);
    }

    GPUInstance candidate = dst;
    candidate.prevTransform = dst.transform;
    candidate.transform = transform;
    ComputeNormalColumnsFromTransform(transform, det, candidate.normalMatrixCol0, candidate.normalMatrixCol1,
                                      candidate.normalMatrixCol2);
    candidate.flags = newFlags;
    candidate.boundingCenter = boundingCenter;
    candidate.boundingRadius = boundingRadius;
    candidate.sectorPacked[0] = sectorPacked0;
    candidate.sectorPacked[1] = sectorPacked1;

    InstanceBoundsChange boundsChange;
    CollectInstanceBoundsChange(boundsChange, instanceIndex, dst, candidate);
    dst = candidate;

    if (m_ScatterHotEnabled && instanceIndex < m_ScatterHot.size())
        m_ScatterHot[instanceIndex] = MakeScatterHot(dst);
    m_InstancesDirty = true;
    ApplyInstanceBoundsChange(boundsChange);
    ++m_ContentEpoch;

    EnsureTransformStreamInitialized();
    const bool slotHasFullBit =
        m_InstanceDirtyAllSlots[m_FrameSlot] || TestBit(m_InstanceDirtyBits[m_FrameSlot], instanceIndex);
    if (m_TransformStream.IsInitialized() && !slotHasFullBit &&
        !TestBit(m_InstanceNeedsPrevSyncBits[m_FrameSlot], instanceIndex))
    {
        auto& pending = m_PendingTransformRecords[m_FrameSlot];
        bool updatedExisting = false;
        const RetainedTransformRecordGPU rec = PackRetainedTransformRecord(
            instanceIndex, 1u, transform, boundingCenter, boundingRadius, sectorPacked0, sectorPacked1,
            kRetainedTransformDefaultFlags);
        for (RetainedTransformRecordGPU& existing : pending)
        {
            if ((existing.slotAndSpan & 0x00FFFFFFu) == instanceIndex)
            {
                existing = rec;
                updatedExisting = true;
                break;
            }
        }
        if (!updatedExisting)
            pending.push_back(rec);

        if (m_ScatterHotEnabled)
            m_PendingScatterHotSlots[m_FrameSlot].push_back(instanceIndex);

        for (uint32_t s = 0; s < m_FramesInFlight; ++s)
        {
            if (s != m_FrameSlot && !m_InstanceDirtyAllSlots[s])
                SetBit(m_InstanceNeedsPrevSyncBits[s], instanceIndex);
        }
        return true;
    }

    if (m_TransformStream.IsInitialized())
    {
        ClearPendingTransformForSlot(m_FrameSlot, instanceIndex);
        MarkInstanceDirtySingleSlot(m_FrameSlot, instanceIndex);
        for (uint32_t s = 0; s < m_FramesInFlight; ++s)
        {
            if (s != m_FrameSlot && !m_InstanceDirtyAllSlots[s])
                SetBit(m_InstanceNeedsPrevSyncBits[s], instanceIndex);
        }
    }
    else
    {
        MarkInstanceDirtyAllSlots(instanceIndex);
        for (uint32_t s = 0; s < m_FramesInFlight; ++s)
            m_InstancesDirtySlots[s] = true;
    }
    return false;
}

void GPUScene::SetInstanceFarSphere(uint32_t instanceIndex, const GPUFarSphere& sphere)
{
    assert(!m_RowBatchInFlight.load(std::memory_order_relaxed) &&
           "GPUScene::SetInstanceFarSphere during UpdateInstances: no other mutator may run while its rows copy");
    if (instanceIndex >= m_Instances.size())
    {
        Logger::Log::Warning("GPUScene: Invalid instance index {} for a far sphere", instanceIndex);
        return;
    }
    if (m_FarSpheres.size() < m_Instances.size())
        m_FarSpheres.resize(m_Instances.size(), GPUFarSphere{});
    if (std::memcmp(&m_FarSpheres[instanceIndex], &sphere, sizeof(GPUFarSphere)) == 0)
        return;
    m_FarSpheres[instanceIndex] = sphere;
    MarkInstanceDirtyAllSlots(instanceIndex);
    for (uint32_t s = 0; s < m_FramesInFlight; ++s)
        m_InstancesDirtySlots[s] = true;
}

#ifndef NDEBUG
void GPUScene::AssertEachRowWrittenOnce(std::span<const InstanceWrite> writes)
{
    if (++m_RowBatchNumber == 0)
    {
        std::fill(m_RowBatchStamp.begin(), m_RowBatchStamp.end(), 0u);
        m_RowBatchNumber = 1;
    }
    if (m_RowBatchStamp.size() < m_Instances.size())
        m_RowBatchStamp.resize(m_Instances.size(), 0u);
    for (const InstanceWrite& write : writes)
    {
        if (write.InstanceIndex >= m_RowBatchStamp.size())
            continue; // the bookkeeping phase warns about an out-of-range index
        uint32_t& stamp = m_RowBatchStamp[write.InstanceIndex];
        assert(stamp != m_RowBatchNumber &&
               "GPUScene::UpdateInstances: an instance index appears twice in the span; "
               "write each row once (dedupe the writes, keeping the last)");
        stamp = m_RowBatchNumber;
    }
}
#endif

void GPUScene::UpdateInstances(std::span<const InstanceWrite> writes, RangeRunner runRanges)
{
    if (writes.empty())
        return;
    assert(!m_RowBatchInFlight.load(std::memory_order_relaxed) && "GPUScene::UpdateInstances re-entered");
#ifndef NDEBUG
    AssertEachRowWrittenOnce(writes);
#endif

    // The row phase marks dirty bits in place, so every slot's bit array must
    // already cover every row; AddInstance keeps it so, this restates it.
    const size_t words = (m_Instances.size() + 63u) / 64u;
    for (uint32_t s = 0; s < m_FramesInFlight; ++s)
        if (m_InstanceDirtyBits[s].size() < words)
            m_InstanceDirtyBits[s].resize(words, 0ull);

    // Row phase, concurrent over disjoint writes (see CopyInstanceRows): rows,
    // scatter-hot rows and dirty bits, with each range's outcome merged once.
    m_RowWriteOutcomes.resize(writes.size());
    m_RowBatchExceptions.clear();
    m_RowBatchAnyChanged = false;
    m_RowBatchBoundsChange = {};
    m_RowBatchInFlight.store(true, std::memory_order_relaxed);
    runRanges(writes.size(), [this, writes](size_t begin, size_t end) { CopyInstanceRows(writes, begin, end); });
    m_RowBatchInFlight.store(false, std::memory_order_relaxed);

    // The writes the row phase could not finish, in span order: an index past
    // the scene is reported, and a changed batch key updates the registry in
    // the order per-write UpdateInstance calls would. Usually none.
    std::sort(m_RowBatchExceptions.begin(), m_RowBatchExceptions.end());
    for (const size_t i : m_RowBatchExceptions)
    {
        const RowWriteOutcome& outcome = m_RowWriteOutcomes[i];
        if (outcome.InstanceIndex >= m_Instances.size())
        {
            Logger::Log::Warning("GPUScene: Invalid instance index {}", outcome.InstanceIndex);
            continue;
        }
        m_BatchRegistry.OnInstanceUpdated(outcome.OldMaterialIndex, outcome.OldMeshIndex,
                                          outcome.OldMirrored, outcome.NewMaterialIndex,
                                          outcome.NewMeshIndex, outcome.NewMirrored);
    }
    if (!m_RowBatchAnyChanged)
        return;
    m_InstancesDirty = true;
    ApplyInstanceBoundsChange(m_RowBatchBoundsChange);
    for (uint32_t s = 0; s < m_FramesInFlight; ++s) m_InstancesDirtySlots[s] = true;
}

void GPUScene::CopyInstanceRows(std::span<const InstanceWrite> writes, size_t begin, size_t end)
{
    // Touches only the rows of writes [begin, end) (indices are unique across
    // the span) and their outcome slots, so disjoint ranges run concurrently.
    // Two ranges can share a dirty word: the bit is set with an atomic OR, and
    // the range whose OR turned the word nonzero lists it, so each word is
    // listed once per slot. The list's order is free (the flush sorts it).
    const size_t rowCount = m_Instances.size();
    uint32_t newWords[kMaxFramesInFlight][kRowBatchWordStage];
    uint32_t newWordCount[kMaxFramesInFlight]{};
    std::vector<size_t> exceptions;
    bool anyChanged = false;
    InstanceBoundsChange boundsChange;
    for (size_t i = begin; i < end; ++i)
    {
        const InstanceWrite& write = writes[i];
        RowWriteOutcome& outcome = m_RowWriteOutcomes[i];
        outcome.InstanceIndex = write.InstanceIndex;
        if (write.InstanceIndex >= rowCount)
        {
            exceptions.push_back(i);
            continue;
        }
        GPUInstance& row = m_Instances[write.InstanceIndex];
        if (std::memcmp(&row, &write.Instance, sizeof(GPUInstance)) == 0)
            continue;
        outcome.OldMaterialIndex = row.materialIndex;
        outcome.OldMeshIndex = row.meshIndex;
        outcome.OldMirrored = (row.flags & kInstanceFlagMirrored) != 0u;
        outcome.NewMaterialIndex = write.Instance.materialIndex;
        outcome.NewMeshIndex = write.Instance.meshIndex;
        outcome.NewMirrored = (write.Instance.flags & kInstanceFlagMirrored) != 0u;
        anyChanged = true;
        if (outcome.OldMaterialIndex != outcome.NewMaterialIndex || outcome.OldMeshIndex != outcome.NewMeshIndex ||
            outcome.OldMirrored != outcome.NewMirrored)
            exceptions.push_back(i);
        CollectInstanceBoundsChange(boundsChange, write.InstanceIndex, row, write.Instance);
        row = write.Instance;
        if (m_ScatterHotEnabled && write.InstanceIndex < m_ScatterHot.size())
            m_ScatterHot[write.InstanceIndex] = MakeScatterHot(write.Instance);

        const uint32_t word = write.InstanceIndex / 64u;
        for (uint32_t s = 0; s < m_FramesInFlight; ++s)
        {
            if (m_InstanceDirtyAllSlots[s])
                continue;
            if (!SetInstanceDirtyBit(m_InstanceDirtyBits[s], write.InstanceIndex))
                continue;
            if (newWordCount[s] == kRowBatchWordStage)
            {
                AppendRowBatchWords(s, newWords[s], newWordCount[s]);
                newWordCount[s] = 0;
            }
            newWords[s][newWordCount[s]++] = word;
        }
    }
    for (uint32_t s = 0; s < m_FramesInFlight; ++s)
        if (newWordCount[s] != 0)
            AppendRowBatchWords(s, newWords[s], newWordCount[s]);
    if (!exceptions.empty() || anyChanged)
    {
        std::lock_guard lock(m_RowBatchMutex);
        m_RowBatchExceptions.insert(m_RowBatchExceptions.end(), exceptions.begin(), exceptions.end());
        m_RowBatchAnyChanged = m_RowBatchAnyChanged || anyChanged;
        m_RowBatchBoundsChange.NeedsRescan = m_RowBatchBoundsChange.NeedsRescan || boundsChange.NeedsRescan;
        m_RowBatchBoundsChange.Added.Expand(boundsChange.Added);
    }
}

void GPUScene::CollectInstanceBoundsChange(InstanceBoundsChange& change, uint32_t instanceIndex,
                                           const GPUInstance& oldRow, const GPUInstance& newRow) const
{
    // A pending rescan reads every row anyway. A free slot and an equal sphere leave the box as it is.
    if (m_InstancesAABBDirty || change.NeedsRescan || m_FreeInstanceSlots.IsSet(instanceIndex) ||
        SameWorldBoxFields(oldRow, newRow))
        return;
    const Mathematics::AABB oldBox = InstanceWorldBox(oldRow);
    if (!oldBox.IsEmpty() && TouchesFace(oldBox, m_InstancesAABB))
        change.NeedsRescan = true;
    else
        change.Added.Expand(InstanceWorldBox(newRow));
}

void GPUScene::ApplyInstanceBoundsChange(const InstanceBoundsChange& change)
{
    if (change.NeedsRescan)
        m_InstancesAABBDirty = true;
    else if (!m_InstancesAABBDirty)
        m_InstancesAABB.Expand(change.Added);
}

void GPUScene::AppendRowBatchWords(uint32_t slot, const uint32_t* words, uint32_t count)
{
    std::lock_guard lock(m_RowBatchMutex);
    m_InstanceDirtyWords[slot].insert(m_InstanceDirtyWords[slot].end(), words, words + count);
}

void GPUScene::RemoveInstance(uint32_t instanceIndex)
{
    // Delegate to the batched path so the invariant-heavy remove logic lives in
    // one place and single/batched behavior can't drift.
    RemoveInstances(std::span<const uint32_t>(&instanceIndex, 1));
}

void GPUScene::RemoveInstances(std::span<const uint32_t> instanceIndices)
{
    assert(!m_RowBatchInFlight.load(std::memory_order_relaxed) &&
           "GPUScene::RemoveInstances during UpdateInstances: a release hook ran inside the extraction "
           "wave; structural changes must go through the world's command buffer");
    if (instanceIndices.empty())
        return;

    // Dense free-membership already folds duplicates in O(1), so walk the
    // caller's span without an allocating copy (including single removals).
    // The free set and the final rows do not depend on the order of the span.
    bool anyRemoved = false;
    InstanceBoundsChange boundsChange;
    const GPUInstance tombstone = MakeTombstoneInstance();
    for (uint32_t index : instanceIndices)
    {
        if (index >= m_Instances.size())
        {
            Logger::Log::Warning("GPUScene: Invalid instance index {}", index);
            continue;
        }
        // A slot that is already free (this call or a prior one) is skipped.
        if (m_FreeInstanceSlots.IsSet(index))
            continue;

        // Read the outgoing pair before tombstoning. A row that is already a
        // tombstone (disable-then-delete: ClearMeshGpuInstance wrote it via
        // UpdateInstance) is untracked and decrements nothing.
        m_BatchRegistry.OnInstanceRemoved(m_Instances[index].materialIndex,
                                          m_Instances[index].meshIndex,
                                          (m_Instances[index].flags & kInstanceFlagMirrored) != 0u);

        const GPUInstance& outgoing = m_Instances[index];
        m_ReleasedInstances[GetReleasedSlotCount() % kReleasedInstanceRetention] = {
            outgoing.flags, outgoing.boundingRadius, outgoing.boundingCenter,
            {outgoing.sectorPacked[0], outgoing.sectorPacked[1]}};
        CollectInstanceBoundsChange(boundsChange, index, outgoing, tombstone);
        m_Instances[index] = tombstone;
        // Mirror the tombstone (meshIndex=0xFFFFFFFF self-rejects in the scatter).
        if (m_ScatterHotEnabled && index < m_ScatterHot.size())
            m_ScatterHot[index] = MakeScatterHot(m_Instances[index]);
        if (index < m_ImpostorOwners.size())
            m_ImpostorOwners[index] = kNoImpostorOwner;
        MarkInstanceDirtyAllSlots(index);
        m_FreeInstanceSlots.Set(index);
        m_ReleaseLog.push_back(index);
        if (m_InstanceCount > 0)
            --m_InstanceCount;
        anyRemoved = true;
    }

    if (!anyRemoved)
        return;

    // Bounded retention: drop the older half once the log doubles its window,
    // so a trim is amortized O(1) per entry.
    if (m_ReleaseLog.size() > 2u * kReleaseLogRetention)
    {
        const std::size_t dropped = m_ReleaseLog.size() - kReleaseLogRetention;
        m_ReleaseLog.erase(m_ReleaseLog.begin(), m_ReleaseLog.begin() + static_cast<std::ptrdiff_t>(dropped));
        m_ReleaseLogStart += dropped;
    }

    // Single trailing-trim pass: strip the maximal suffix of free slots so the
    // instance array (and its mirrors) shrink back to one past the highest live row.
    const uint32_t trimmedSize = m_FreeInstanceSlots.TrimTrailingSet();
    m_Instances.erase(m_Instances.begin() + static_cast<std::ptrdiff_t>(trimmedSize), m_Instances.end());
    if (m_ScatterHotEnabled && m_ScatterHot.size() > trimmedSize)
        m_ScatterHot.erase(m_ScatterHot.begin() + static_cast<std::ptrdiff_t>(trimmedSize), m_ScatterHot.end());
    if (m_ImpostorOwners.size() > trimmedSize)
        m_ImpostorOwners.erase(m_ImpostorOwners.begin() + static_cast<std::ptrdiff_t>(trimmedSize),
                               m_ImpostorOwners.end());
    if (m_FarSpheres.size() > trimmedSize)
        m_FarSpheres.erase(m_FarSpheres.begin() + static_cast<std::ptrdiff_t>(trimmedSize), m_FarSpheres.end());
    assert(m_FreeInstanceSlots.GetSize() == m_Instances.size() &&
           "GPUScene: the free set and the rows are size-locked");

    m_InstancesDirty = true;
    ApplyInstanceBoundsChange(boundsChange);
    for (uint32_t s = 0; s < m_FramesInFlight; ++s) m_InstancesDirtySlots[s] = true;
}

bool GPUScene::ReadReleasedSlotsSince(uint64_t cursor, std::vector<uint32_t>& out) const
{
    out.clear();
    if (cursor < m_ReleaseLogStart)
        return false;
    const uint64_t end = GetReleasedSlotCount();
    if (cursor > end)
        return false;
    const auto first = m_ReleaseLog.begin() + static_cast<std::ptrdiff_t>(cursor - m_ReleaseLogStart);
    out.assign(first, m_ReleaseLog.end());
    return true;
}

bool GPUScene::ForEachReleasedInstanceSince(uint64_t cursor,
                                            FunctionRef<void(const ReleasedInstance&)> visit) const
{
    const uint64_t end = GetReleasedSlotCount();
    if (cursor < m_ReleaseLogStart || cursor > end || end - cursor > kReleasedInstanceRetention)
        return false;
    for (uint64_t release = cursor; release < end; ++release)
        visit(m_ReleasedInstances[release % kReleasedInstanceRetention]);
    return true;
}

void GPUScene::DrainPrevVisibleResetSlots(std::vector<uint32_t>& outSlots)
{
    // Ping-pong the buffers so neither side reallocates in steady state: outSlots
    // is emptied (capacity kept) then swapped with the queue, leaving the queue
    // holding outSlots' freed buffer.
    outSlots.clear();
    outSlots.swap(m_PrevVisibleResetSlots);
}

void GPUScene::BumpInstanceContinuityStamp(uint32_t instanceIndex)
{
    if (instanceIndex >= m_InstanceContinuityStamps.size())
    {
        Logger::Log::Warning("GPUScene: Invalid instance index {}", instanceIndex);
        return;
    }
    AdvanceContinuityStamp(instanceIndex);
}

void GPUScene::AdvanceContinuityStamp(uint32_t instanceIndex)
{
    if (instanceIndex < m_InstanceContinuityStamps.size())
        ++m_InstanceContinuityStamps[instanceIndex];
    else
        m_InstanceContinuityStamps.push_back(1u);
    m_ContinuityResetSlots.push_back(instanceIndex);
}

std::vector<uint32_t> GPUScene::DrainContinuityResetSlots()
{
    std::vector<uint32_t> drained;
    drained.swap(m_ContinuityResetSlots);
    return drained;
}

uint32_t GPUScene::AddMesh(const GPUMesh& mesh)
{
    ReserveGeometric(m_FreeMeshSlots, m_Meshes.size() + (m_FreeMeshSlots.empty() ? 1 : 0));
    uint32_t index = AllocateMeshSlot();

    if (index < m_Meshes.size())
    {
        m_Meshes[index] = mesh;
    }
    else
    {
        m_Meshes.push_back(mesh);
    }
    if ((m_Meshes[index].lodFlags & kGPUMeshLodImpostorBit) != 0u)
    {
        m_Meshes[index].lodFlags &= ~kGPUMeshLodImpostorBit;
        m_Meshes[index].impostorCard = 0u;
    }
    m_Meshes[index].nextImpostorPart = 0u;
    m_Meshes[index].impostorSwitchCoverage = 0.0f;

    m_MeshCount++;
    m_MeshesDirty = true;
    for (uint32_t s = 0; s < m_FramesInFlight; ++s) m_MeshesDirtySlots[s] = true;

    return index;
}

void GPUScene::UpdateMesh(uint32_t meshIndex, const GPUMesh& mesh)
{
    if (meshIndex >= m_Meshes.size())
    {
        Logger::Log::Warning("GPUScene: Invalid mesh index {}", meshIndex);
        return;
    }

    const bool hadImpostor = (m_Meshes[meshIndex].lodFlags & kGPUMeshLodImpostorBit) != 0u;
    const uint32_t impostorCard = m_Meshes[meshIndex].impostorCard;
    const uint32_t nextImpostorPart = m_Meshes[meshIndex].nextImpostorPart;
    const float switchCoverage = m_Meshes[meshIndex].impostorSwitchCoverage;
    const float impostorRadius = m_Meshes[meshIndex].impostorRadius;
    m_Meshes[meshIndex] = mesh;
    if (hadImpostor)
    {
        m_Meshes[meshIndex].lodFlags |= kGPUMeshLodImpostorBit;
        m_Meshes[meshIndex].impostorCard = impostorCard;
    }
    m_Meshes[meshIndex].nextImpostorPart = nextImpostorPart;
    m_Meshes[meshIndex].impostorSwitchCoverage = switchCoverage;
    m_Meshes[meshIndex].impostorRadius = impostorRadius;
    m_MeshesDirty = true;
    for (uint32_t s = 0; s < m_FramesInFlight; ++s) m_MeshesDirtySlots[s] = true;
}

bool GPUScene::SetMeshImpostorGroup(std::span<const uint32_t> parts, uint32_t cardMaterialIndex,
                                    uint32_t cardMeshIndex, float switchCoverage, float cardRadius)
{
    if (parts.empty() || cardMeshIndex >= m_Meshes.size() || m_Meshes[cardMeshIndex].indexCount == 0u
        || cardMaterialIndex >= kGPUMeshImpostorMaterialMask
        || !(switchCoverage >= 0.0f && switchCoverage <= 1.0f) || !(cardRadius >= 0.0f && std::isfinite(cardRadius)))
        return false;

    const uint32_t material = cardMaterialIndex + 1u;
    bool needsLink = false;
    bool needsCoverageUpdate = false;
    for (size_t i = 0; i < parts.size(); ++i)
    {
        const uint32_t index = parts[i];
        const auto previousParts = parts.first(i);
        if (index >= m_Meshes.size() || index == cardMeshIndex || m_Meshes[index].indexCount == 0u
            || std::ranges::find(previousParts, index) != previousParts.end())
            return false;
        const GPUMesh& mesh = m_Meshes[index];
        const bool hasImpostor = (mesh.lodFlags & kGPUMeshLodImpostorBit) != 0u;
        const uint32_t word = material | (i == 0 ? kGPUMeshImpostorPrimaryBit : 0u);
        if (!hasImpostor)
        {
            if (mesh.farTerms != 0u)
                return false;
            needsLink = true;
        }
        else if (mesh.impostorCard != word || mesh.nextImpostorPart != parts[(i + 1u) % parts.size()])
            return false;
        needsCoverageUpdate |= mesh.impostorSwitchCoverage != switchCoverage || mesh.impostorRadius != cardRadius;
    }
    if (!needsLink && !needsCoverageUpdate)
        return true;

    for (size_t i = 0; i < parts.size(); ++i)
    {
        GPUMesh& mesh = m_Meshes[parts[i]];
        mesh.lodFlags |= kGPUMeshLodImpostorBit;
        mesh.impostorCard = material | (i == 0 ? kGPUMeshImpostorPrimaryBit : 0u);
        mesh.nextImpostorPart = parts[(i + 1u) % parts.size()];
        mesh.impostorSwitchCoverage = switchCoverage;
        mesh.impostorRadius = cardRadius;
    }
    if (needsLink)
        m_BatchRegistry.SetMeshCardRow(parts.front(), cardMaterialIndex, cardMeshIndex);
    m_MeshesDirty = true;
    for (uint32_t s = 0; s < m_FramesInFlight; ++s) m_MeshesDirtySlots[s] = true;
    return true;
}

void GPUScene::ClearMeshImpostorGroup(uint32_t meshIndex)
{
    if (meshIndex >= m_Meshes.size() || (m_Meshes[meshIndex].lodFlags & kGPUMeshLodImpostorBit) == 0u)
        return;
    uint32_t part = meshIndex;
    do
    {
        GPUMesh& mesh = m_Meshes[part];
        const uint32_t next = mesh.nextImpostorPart;
        if ((mesh.impostorCard & kGPUMeshImpostorPrimaryBit) != 0u)
            m_BatchRegistry.ClearMeshCardRow(part);
        mesh.lodFlags &= ~kGPUMeshLodImpostorBit;
        mesh.impostorCard = 0u;
        mesh.nextImpostorPart = 0u;
        mesh.impostorSwitchCoverage = 0.0f;
        mesh.impostorRadius = 0.0f;
        part = next;
    } while (part != meshIndex);
    m_MeshesDirty = true;
    for (uint32_t s = 0; s < m_FramesInFlight; ++s) m_MeshesDirtySlots[s] = true;
}

void GPUScene::SetInstanceImpostorOwner(uint32_t instanceIndex, uint32_t ownerInstanceIndex)
{
    if (instanceIndex >= m_ImpostorOwners.size() || m_ImpostorOwners[instanceIndex] == ownerInstanceIndex)
        return;
    m_ImpostorOwners[instanceIndex] = ownerInstanceIndex;
    m_InstancesDirty = true;
    MarkInstanceDirtyAllSlots(instanceIndex);
    for (uint32_t s = 0; s < m_FramesInFlight; ++s)
        m_InstancesDirtySlots[s] = true;
}

void GPUScene::RemoveMesh(uint32_t meshIndex)
{
    if (meshIndex >= m_Meshes.size())
    {
        Logger::Log::Warning("GPUScene: Invalid mesh index {}", meshIndex);
        return;
    }

    // Zero-fill the slot so any GPU read before the slot is reused sees a
    // well-defined empty record. Avoid double-free by treating a row whose
    // index count is already zero as already-freed.
    if (m_Meshes[meshIndex].indexCount == 0)
        return;
    ClearMeshImpostorGroup(meshIndex);
    m_Meshes[meshIndex] = GPUMesh{};

    FreeMeshSlot(meshIndex);
    if (m_MeshCount > 0)
        --m_MeshCount;
    m_MeshesDirty = true;
    for (uint32_t s = 0; s < m_FramesInFlight; ++s) m_MeshesDirtySlots[s] = true;
}

void GPUScene::BeginFrame()
{
    AdvanceFrameSlot();
    UpdateGPUBuffers();
}

void GPUScene::AdvanceFrameSlot()
{
    m_FrameIndex++;
    m_FrameSlot = m_Device->GetFrameIndex() % m_FramesInFlight;
}

void GPUScene::EndFrame()
{
    // Reset dirty flags
    m_InstancesDirty = false;
    m_MeshesDirty = false;
}

// ── RenderGraph arm ──────────────────────────────────────────────────────────────────

bool GPUScene::DeclarePendingTransformScatter(RenderGraph::RGFrame& frame, const GPUSceneFrameRG& sceneRG,
                                            const int32_t phase)
{
    auto& pending = m_PendingTransformRecords[m_FrameSlot];
    if (pending.empty() || !m_TransformStream.IsInitialized() || !sceneRG.Instances.IsValid())
        return false;

    const uint32_t capacity = m_Frames[m_FrameSlot].instanceCapacity;
    if (!m_TransformStream.DeclareScatterPass(frame, sceneRG.Instances, pending, capacity,
                                              "GPUScene.RetainedTransformScatter", phase))
    {
        return false;
    }

    const uint64_t recordCount = static_cast<uint64_t>(pending.size());
    m_TransformScatterRecordCountTotal.fetch_add(recordCount, std::memory_order_relaxed);
    m_TransformScatterBytesTotal.fetch_add(recordCount * sizeof(RetainedTransformRecordGPU),
                                           std::memory_order_relaxed);
    pending.clear();
    return true;
}

GPUScene::GPUSceneFrameRG GPUScene::ImportFrameResources(RenderGraph::RGFrame& frame) const
{
    GPUSceneFrameRG out;
    out.Instances = frame.ImportExternalBuffer("GPUScene.Instances", GetInstanceBuffer());
    if (BufferHandle hot = GetScatterHotBuffer(); hot.IsValid())
        out.ScatterHot = frame.ImportExternalBuffer("GPUScene.ScatterHot", hot);
    if (BufferHandle farSpheres = GetFarSphereBuffer(); farSpheres.IsValid())
        out.FarSpheres = frame.ImportExternalBuffer("GPUScene.FarSpheres", farSpheres);
    out.Meshes = frame.ImportExternalBuffer("GPUScene.Meshes", GetMeshBuffer());
    if (BufferHandle owners = GetImpostorOwnerBuffer(); owners.IsValid())
        out.ImpostorOwners = frame.ImportExternalBuffer("GPUScene.ImpostorOwners", owners);
    return out;
}

void GPUScene::ScheduleCullingPassForRange(RenderGraph::RGFrame& frame, const GPUSceneFrameRG& sceneRG,
                                           RenderGraph::RGBuffer visibility, uint32_t visibilityTotalBytes,
                                           uint32_t visibilityOffsetElements,
                                           uint32_t firstInstance, uint32_t instanceCount,
                                           const GPUCullingData& cullingData,
                                           const CullDeformationMargins& margins, uint64_t sliceStableKey)
{
    if (!m_CullingPipeline.IsValid())
    {
        CreateCullingPipeline();
        if (!m_CullingPipeline.IsValid())
            return;
    }
    const uint32_t sliceOffsets[1] = {visibilityOffsetElements};
    ScheduleCullingPassImpl(frame, sceneRG, visibility, visibilityTotalBytes, m_CullingPipeline,
                            sliceOffsets, /*viewCount=*/1u, firstInstance, instanceCount,
                            cullingData, margins, sliceStableKey);
}

bool GPUScene::ScheduleCullingPassForCascadeGroup(RenderGraph::RGFrame& frame, const GPUSceneFrameRG& sceneRG,
                                                  RenderGraph::RGBuffer visibility, uint32_t visibilityTotalBytes,
                                                  const uint32_t* sliceOffsetsElements, uint32_t viewCount,
                                                  uint32_t firstInstance, uint32_t instanceCount,
                                                  const GPUCullingData& cullingData,
                                                  const CullDeformationMargins& margins, uint64_t groupStableKey)
{
    if (instanceCount == 0u || viewCount == 0u)
        return false;
    if (viewCount > kMaxViewsPerCullingDispatch)
        viewCount = kMaxViewsPerCullingDispatch;

    // Single-cascade groups are degenerate — fall back to the single-view PSO
    // so we don't lazy-compile a redundant N=1 variant.
    PipelineHandle pso;
    if (viewCount == 1u)
    {
        if (!m_CullingPipeline.IsValid())
        {
            CreateCullingPipeline();
            if (!m_CullingPipeline.IsValid())
                return false;
        }
        pso = m_CullingPipeline;
    }
    else
    {
        pso = GetOrCreateCascadeCullingPipeline(viewCount);
        if (!pso.IsValid())
            return false;
    }
    return ScheduleCullingPassImpl(frame, sceneRG, visibility, visibilityTotalBytes, pso,
                            sliceOffsetsElements, viewCount, firstInstance, instanceCount,
                            cullingData, margins, groupStableKey);
}

bool GPUScene::ScheduleCullingPassImpl(RenderGraph::RGFrame& frame, const GPUSceneFrameRG& sceneRG,
                                       RenderGraph::RGBuffer visibility, uint32_t visibilityTotalBytes,
                                       PipelineHandle pipeline,
                                       const uint32_t* sliceOffsetsElements, uint32_t viewCount,
                                       uint32_t firstInstance, uint32_t instanceCount,
                                       const GPUCullingData& cullingData,
                                       const CullDeformationMargins& margins, uint64_t sliceStableKey)
{
    if (!visibility.IsValid() || !pipeline.IsValid() || !margins.Valid() || instanceCount == 0u ||
        viewCount == 0u)
        return false;

    // Per-dispatch params written NOW, at declaration, into the frame's upload
    // ring (256-aligned ≥ minStorageBufferOffsetAlignment). The old arm's
    // 256-slot grid, slot indices, and exec-time UpdateBuffer all dissolve.
    auto cd = frame.AllocUpload<GPUCullingData>();
    if (!cd.Valid())
        return false;
    *cd.Ptr = cullingData;
    cd.Ptr->instanceCount = instanceCount;
    cd.Ptr->firstInstance = firstInstance;

    char passName[64];
    std::snprintf(passName, sizeof(passName), "GPUCulling.View%u.C%u",
                  static_cast<uint32_t>(sliceStableKey >> 16),
                  static_cast<uint32_t>(sliceStableKey & 0xFFFF)); // arena-copied by AddPass

    CullingPushConstants pc{};
    pc.instanceCount = instanceCount;
    for (uint32_t c = 0; c < kMaxViewsPerCullingDispatch; ++c)
        pc.sliceOffsets[c] = (c < viewCount) ? sliceOffsetsElements[c] : 0u;

    const size_t kMinInstanceBufferSize = 1024;
    const size_t instBytes =
        std::max(kMinInstanceBufferSize, static_cast<size_t>(GetInstanceCapacity()) * sizeof(GPUInstance));

    // Graphics queue deliberately (slice-2 decision D1): the old graph recorded
    // these inline on the graphics CL; AddComputePass would smuggle in real
    // async compute + cross-queue semaphores. Flip-to-compute is a post-gate-2
    // experiment.
    auto* data = frame.AllocatePassData<SceneCullingPassData>();
    data->Pipeline = pipeline;
    data->Instances = sceneRG.Instances;
    data->Visibility = visibility;
    data->CullingData = cd.Buffer;
    data->CullingDataOffset = cd.Offset;
    data->InstanceBytes = instBytes;
    data->VisibilityBytes = visibilityTotalBytes;
    data->Margins = margins;
    data->PushConstants = pc;

    frame.AddPass(passName, static_cast<int32_t>(PassPhase::kEarlySetup),
                  [&](RenderGraph::RGPassBuilder& p)
                  {
                      // Meshes deliberately not declared: frustum_culling.comp
                      // never reads it (the old declaration existed only for
                      // import-name dedup).
                      p.Read(sceneRG.Instances);
                      p.Write(visibility);
                      p.Prepare([data](RenderGraph::RGPrepareContext& context)
                                { return PrepareSceneCullingPass(context, *data); });
                  },
                  [data](RenderGraph::RGContext& context) { RecordSceneCullingPass(context, *data); });
    return true;
}

void GPUScene::CreateBuffers()
{
    Logger::Log::Debug("GPUScene: creating GPU buffers");
    // Fresh (or re-provisioned) physicals: whatever GPU content existed is
    // gone, so the elision epoch must advance even with no CPU dirty bits.
    ++m_ContentEpoch;

    // Mesh metadata table: one GPUMesh row per declared mesh slot. What keeps
    // an upload inside the allocation is this size TOGETHER WITH the row clamp
    // in UpdateGPUBuffers; the size alone bounds nothing.
    //
    // The instance buffers grow with the rows (GrowInstanceBuffers); AddInstance
    // refuses a row past the instance row limit, so no instance row is clamped.
    {
        BufferDesc d{};
        const size_t kMinMeshBufferSize = 1024;
        const size_t maxMeshBytes = static_cast<size_t>(m_MaxMeshes) * sizeof(GPUMesh);
        d.size = std::max(kMinMeshBufferSize, maxMeshBytes);
        d.usage = static_cast<uint32_t>(BufferUsage::Vertex | BufferUsage::Index | BufferUsage::Storage | BufferUsage::TransferDst);
        d.memoryUsage = BufferMemoryUsage::Upload;
        d.flags = BufferCreateFlags::None;
        d.debugName = "GPUScene_MeshBuffer";
        m_MeshBuffer = m_Device->CreateBuffer(d);
    }

    // Indirect args buffer (legacy single-buffer for demo paths)
    {
        BufferDesc d{};
        d.size = 4 * 1024;
        d.usage = static_cast<uint32_t>(BufferUsage::Indirect | BufferUsage::TransferDst | BufferUsage::TransferSrc);
        d.memoryUsage = BufferMemoryUsage::DeviceLocal;
        d.flags = BufferCreateFlags::None;
        d.debugName = "GPUScene_IndirectArgs";
        m_IndirectArgsBuffer = m_Device->CreateBuffer(d);
    }

    for (uint32_t i = 0; i < m_FramesInFlight; ++i)
    {
        CreateInstanceBuffers(i);
        {
            BufferDesc d{};
            const size_t kMinMeshBufferSize = 1024;
            const size_t maxMeshBytes = static_cast<size_t>(m_MaxMeshes) * sizeof(GPUMesh);
            d.size = std::max(kMinMeshBufferSize, maxMeshBytes);
            d.usage = static_cast<uint32_t>(BufferUsage::Vertex | BufferUsage::Index | BufferUsage::Storage | BufferUsage::TransferDst);
            d.memoryUsage = BufferMemoryUsage::Upload;
            d.flags = BufferCreateFlags::FrameSlotted;
            d.debugName = "GPUScene_MeshBuffer_PerFrame";
            m_Frames[i].meshBuffer = m_Device->CreateBuffer(d);
        }
        {
            BufferDesc d{};
            d.size = 4 * 1024;
            d.usage = static_cast<uint32_t>(BufferUsage::Indirect | BufferUsage::TransferDst | BufferUsage::TransferSrc);
            d.memoryUsage = BufferMemoryUsage::DeviceLocal;
            d.flags = BufferCreateFlags::None;
            d.debugName = "GPUScene_IndirectArgs_PerFrame";
            m_Frames[i].indirectArgsBuffer = m_Device->CreateBuffer(d);
        }
    }
    Logger::Log::Debug("GPUScene: GPU buffers created");
}

void GPUScene::CreateInstanceBuffers(uint32_t slot)
{
    GPUSceneFrameResources& frame = m_Frames[slot];
    {
        const size_t kMinInstanceBufferSize = 1024;
        // ShaderDeviceAddress: instanced vertex shaders read this through GL_EXT_buffer_reference
        // (instance_io.glsl GE_INSTANCED path). Without BDA, consumers bind it as an SSBO.
        uint32_t usage = static_cast<uint32_t>(BufferUsage::Vertex | BufferUsage::Storage |
                                               BufferUsage::TransferDst | BufferUsage::TransferSrc);
        if (m_Device->GetCapabilities().supportsBufferDeviceAddress)
            usage |= static_cast<uint32_t>(BufferUsage::ShaderDeviceAddress);
        frame.instanceBuffer = CreateSlotBuffer(*m_Device, kMinInstanceBufferSize, sizeof(GPUInstance),
                                                frame.instanceCapacity, usage, "GPUScene_InstanceBuffer_PerFrame");
    }
    // Coalesced scatter-hot mirror (44 B/instance), read by the scatter compute through a
    // descriptor binding and uploaded on the same runs as the instance buffer.
    if (m_ScatterHotEnabled)
    {
        const size_t kMinScatterHotBufferSize = 256;
        frame.scatterHotBuffer = CreateSlotBuffer(
            *m_Device, kMinScatterHotBufferSize, sizeof(GPUInstanceScatterHot), frame.instanceCapacity,
            static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::TransferDst), "GPUScene_ScatterHotBuffer_PerFrame");
    }
    // Placement owners (4 B/instance), read by the scatter for linked meshes only.
    {
        const size_t kMinImpostorOwnerBufferSize = 256;
        frame.impostorOwnerBuffer = CreateSlotBuffer(
            *m_Device, kMinImpostorOwnerBufferSize, sizeof(uint32_t), frame.instanceCapacity,
            static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::TransferDst),
            "GPUScene_ImpostorOwnerBuffer_PerFrame");
    }
    if (!m_FarSpheres.empty())
        CreateFarSphereBuffer(slot);
}

void GPUScene::CreateFarSphereBuffer(uint32_t slot)
{
    GPUSceneFrameResources& frame = m_Frames[slot];
    const size_t kMinFarSphereBufferSize = 256;
    frame.farSphereBuffer = CreateSlotBuffer(
        *m_Device, kMinFarSphereBufferSize, sizeof(GPUFarSphere), frame.instanceCapacity,
        static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::TransferDst), "GPUScene_FarSphereBuffer_PerFrame");
}

void GPUScene::GrowInstanceBuffers(uint32_t rowCount)
{
    GPUSceneFrameResources& frame = m_Frames[m_FrameSlot];
    const uint32_t previousCapacity = frame.instanceCapacity;
    FreeSlotBuffers(*m_Device, frame);
    frame.instanceCapacity = std::min(std::bit_ceil(rowCount), m_MaxInstances);
    CreateInstanceBuffers(m_FrameSlot);
    m_InstanceDirtyAllSlots[m_FrameSlot] = true;
    ++m_ContentEpoch;
    const bool farSpheres = !m_FarSpheres.empty();
    if (!frame.instanceBuffer.IsValid() || (m_ScatterHotEnabled && !frame.scatterHotBuffer.IsValid()) ||
        (farSpheres && !frame.farSphereBuffer.IsValid()))
    {
        Logger::Log::Error("GPUScene: the device could not allocate frame slot {}'s instance buffers for {} rows "
                           "({} B); no row reaches the GPU in this slot. Remove renderers from the scene.",
                           m_FrameSlot, frame.instanceCapacity,
                           static_cast<uint64_t>(frame.instanceCapacity) *
                               (sizeof(GPUInstance) + (m_ScatterHotEnabled ? sizeof(GPUInstanceScatterHot) : 0u) +
                                (farSpheres ? sizeof(GPUFarSphere) : 0u)));
        return;
    }
    Logger::Log::Info("GPUScene: frame slot {} instance capacity {} -> {} for {} rows", m_FrameSlot,
                      previousCapacity, frame.instanceCapacity, rowCount);
}

void GPUScene::UpdateGPUBuffers()
{
    // The row-limit episode ends at an update that finds room in a frame that refused no row, whatever the
    // order of the frame's frees and adds. A freed tail slot is trimmed, not listed.
    const bool hasRoom = m_FreeInstanceSlots.GetSetCount() != 0u || m_Instances.size() < m_MaxInstances;
    if (hasRoom && m_InstanceRowRefusedFrame != m_FrameIndex)
        m_InstanceRowLimitReported = false;
    // Content-epoch bump BEFORE the per-array uploads: any slot flush this
    // frame advances the generation the elision gates key on (the epoch quiets
    // only once the whole slot ring converged — see GetContentEpoch).
    if (IsDirty())
        ++m_ContentEpoch;

    // Upload to the current frame slot only; the other slots retain their own
    // data and converge via their own dirty-instance bits.
    if (m_InstancesDirtySlots[m_FrameSlot])
    {
        m_InstanceUploadRanges.clear();
        m_ScatterHotUploadRanges.clear();
        m_ImpostorOwnerUploadRanges.clear();
        m_FarSphereUploadRanges.clear();
        uint64_t uploadedBytes = 0;

        auto uploadRange = [&](uint32_t firstInstance, uint32_t instanceCount)
        {
            if (instanceCount == 0)
                return;
            const size_t offset = static_cast<size_t>(firstInstance) * sizeof(GPUInstance);
            const size_t bytes = static_cast<size_t>(instanceCount) * sizeof(GPUInstance);
            const GPUInstance* src = m_Instances.data() + firstInstance;
            m_InstanceUploadRanges.push_back({offset, bytes, src});
            uploadedBytes += bytes;

            // Mirror the same run into the compact scatter-hot buffer so the
            // mirror's per-frame bytes stay at 40/240 of the instance bytes.
            if (m_ScatterHotEnabled)
            {
                const size_t hotOffset =
                    static_cast<size_t>(firstInstance) * sizeof(GPUInstanceScatterHot);
                const size_t hotBytes =
                    static_cast<size_t>(instanceCount) * sizeof(GPUInstanceScatterHot);
                m_ScatterHotUploadRanges.push_back(
                    {hotOffset, hotBytes, m_ScatterHot.data() + firstInstance});
                uploadedBytes += hotBytes;
            }
            const size_t ownerOffset = static_cast<size_t>(firstInstance) * sizeof(uint32_t);
            const size_t ownerBytes = static_cast<size_t>(instanceCount) * sizeof(uint32_t);
            m_ImpostorOwnerUploadRanges.push_back({ownerOffset, ownerBytes, m_ImpostorOwners.data() + firstInstance});
            uploadedBytes += ownerBytes;
            if (!m_FarSpheres.empty())
            {
                const size_t farOffset = static_cast<size_t>(firstInstance) * sizeof(GPUFarSphere);
                const size_t farBytes = static_cast<size_t>(instanceCount) * sizeof(GPUFarSphere);
                m_FarSphereUploadRanges.push_back({farOffset, farBytes, m_FarSpheres.data() + firstInstance});
                uploadedBytes += farBytes;
            }
        };

        // AddInstance refuses a row past the limit, so a grown buffer holds every row.
        assert(m_Instances.size() <= m_MaxInstances && "GPUScene holds a row past its instance row limit");
        const uint32_t instanceTotal = static_cast<uint32_t>(m_Instances.size());
        if (instanceTotal > m_Frames[m_FrameSlot].instanceCapacity)
            GrowInstanceBuffers(instanceTotal);
        // The far spheres cover every row that a run uploads. A slot that gets its far sphere buffer now uploads
        // every row once.
        if (!m_FarSpheres.empty())
        {
            if (m_FarSpheres.size() < instanceTotal)
                m_FarSpheres.resize(instanceTotal, GPUFarSphere{});
            if (!m_Frames[m_FrameSlot].farSphereBuffer.IsValid())
            {
                CreateFarSphereBuffer(m_FrameSlot);
                m_InstanceDirtyAllSlots[m_FrameSlot] = true;
                const bool failed = !m_Frames[m_FrameSlot].farSphereBuffer.IsValid();
                if (failed && !m_FarSphereBufferFailureReported[m_FrameSlot])
                    Logger::Log::Error(
                        "GPUScene: the device could not allocate frame slot {}'s far sphere buffer for {} rows ({} B), "
                        "so impostors in this slot switch on wrong data. Free GPU memory, for example by closing other "
                        "programs that use the GPU; the slot tries again at its next upload.",
                        m_FrameSlot, m_Frames[m_FrameSlot].instanceCapacity,
                        static_cast<uint64_t>(m_Frames[m_FrameSlot].instanceCapacity) * sizeof(GPUFarSphere));
                m_FarSphereBufferFailureReported[m_FrameSlot] = failed;
            }
        }
        if (m_InstanceDirtyAllSlots[m_FrameSlot])
        {
            uploadRange(0u, instanceTotal);
            m_PendingTransformRecords[m_FrameSlot].clear();
            m_PendingScatterHotSlots[m_FrameSlot].clear();
            std::fill(m_InstanceNeedsPrevSyncBits[m_FrameSlot].begin(),
                      m_InstanceNeedsPrevSyncBits[m_FrameSlot].end(), 0ull);
        }
        else
        {
            auto& words = m_InstanceDirtyWords[m_FrameSlot];
            std::sort(words.begin(), words.end());
            uint32_t first = 0;
            uint32_t end = 0;
            for (uint32_t word : words)
            {
                uint64_t mask = m_InstanceDirtyBits[m_FrameSlot][word];
                while (mask != 0)
                {
                    const uint32_t bit = static_cast<uint32_t>(std::countr_zero(mask));
                    const uint32_t count = static_cast<uint32_t>(std::countr_one(mask >> bit));
                    const uint32_t next = word * 64u + bit;
                    if (next >= instanceTotal)
                        break; // Trimmed rows have no upload.
                    if (next != end)
                    {
                        uploadRange(first, end - first);
                        first = next;
                    }
                    end = next + std::min(count, instanceTotal - next);
                    const uint32_t consumed = bit + count;
                    mask = consumed == 64u ? 0ull : mask & (~0ull << consumed);
                }
            }
            uploadRange(first, end - first);
        }

        m_Device->UpdateBufferRanges(GetInstanceBuffer(), m_InstanceUploadRanges);
        if (m_ScatterHotEnabled)
            m_Device->UpdateBufferRanges(GetScatterHotBuffer(), m_ScatterHotUploadRanges);
        if (GetImpostorOwnerBuffer().IsValid())
            m_Device->UpdateBufferRanges(GetImpostorOwnerBuffer(), m_ImpostorOwnerUploadRanges);
        if (!m_FarSpheres.empty() && GetFarSphereBuffer().IsValid())
            m_Device->UpdateBufferRanges(GetFarSphereBuffer(), m_FarSphereUploadRanges);
        m_InstanceUploadBytesTotal.fetch_add(uploadedBytes, std::memory_order_relaxed);
        for (uint32_t word : m_InstanceDirtyWords[m_FrameSlot])
        {
            m_InstanceDirtyBits[m_FrameSlot][word] = 0;
            if (word < m_InstanceNeedsPrevSyncBits[m_FrameSlot].size())
                m_InstanceNeedsPrevSyncBits[m_FrameSlot][word] = 0;
        }
        m_InstanceDirtyWords[m_FrameSlot].clear();
        m_InstanceDirtyAllSlots[m_FrameSlot] = false;
        m_InstancesDirtySlots[m_FrameSlot] = false;
    }

    if (!m_PendingScatterHotSlots[m_FrameSlot].empty())
    {
        if (m_ScatterHotEnabled && GetScatterHotBuffer().IsValid())
        {
            auto& hotSlots = m_PendingScatterHotSlots[m_FrameSlot];
            std::sort(hotSlots.begin(), hotSlots.end());
            hotSlots.erase(std::unique(hotSlots.begin(), hotSlots.end()), hotSlots.end());
            m_ScatterHotUploadRanges.clear();
            uint64_t hotBytesTotal = 0;
            const uint32_t instanceTotal = static_cast<uint32_t>(m_ScatterHot.size());
            for (const uint32_t idx : hotSlots)
            {
                if (idx >= instanceTotal)
                    continue;
                const size_t hotOffset = static_cast<size_t>(idx) * sizeof(GPUInstanceScatterHot);
                m_ScatterHotUploadRanges.push_back(
                    {hotOffset, sizeof(GPUInstanceScatterHot), m_ScatterHot.data() + idx});
                hotBytesTotal += sizeof(GPUInstanceScatterHot);
            }
            if (!m_ScatterHotUploadRanges.empty())
            {
                m_Device->UpdateBufferRanges(GetScatterHotBuffer(), m_ScatterHotUploadRanges);
                m_InstanceUploadBytesTotal.fetch_add(hotBytesTotal, std::memory_order_relaxed);
            }
        }
        m_PendingScatterHotSlots[m_FrameSlot].clear();
    }

    // The mesh GPU table holds exactly m_MaxMeshes rows (CreateBuffers sizes it
    // from the declared capacity), so the upload clamps to that row count. Rows
    // past the capacity never reach the GPU — reported once via the latched
    // error, never silently.
    if (m_MeshesDirtySlots[m_FrameSlot] && !m_Meshes.empty())
    {
        const size_t rowCount = std::min(m_Meshes.size(), static_cast<size_t>(m_MaxMeshes));
        if (rowCount < m_Meshes.size() && !m_MeshCapacityErrorLogged)
        {
            m_MeshCapacityErrorLogged = true;
            Logger::Log::Error(
                "GPUScene: {} meshes exceed the declared capacity of {}; rows {}..{} will not "
                "reach the GPU. Raise maxMeshes in GPUScene::Initialize.",
                m_Meshes.size(), m_MaxMeshes, m_MaxMeshes, m_Meshes.size() - 1);
        }
        if (rowCount > 0)
            m_Device->UpdateBuffer(GetMeshBuffer(), 0, rowCount * sizeof(GPUMesh), m_Meshes.data());
        m_MeshesDirtySlots[m_FrameSlot] = false;
    }
}

// Internal helper — load shaderpkg bytes once and cache on the GPUScene.
// Both the default N=1 PSO and every per-N cascade variant use the same
// SPIR-V module; only the specialization constant differs at pipeline-
// creation time. Returns false (after logging once) when the bytes are not
// yet available — callers must NOT latch their creation attempt in that
// case, so a loader environment that becomes ready later still recovers.
bool GPUScene::EnsureCullingShaderBytes()
{
    if (m_CullingShaderBytes)
        return true;

    std::string loadErr;
    std::vector<uint8_t> shaderBytes = LoadComputeStageBytes(
        kFrustumCullingPkg, m_Device->PreferredShaderSource(), g_CullingShaderLoader, &loadErr);
    if (shaderBytes.empty())
    {
        if (!m_CullingShaderLoadFailureLogged)
        {
            Logger::Log::Warning(
                "GPUScene: frustum_culling.shaderpkg unavailable ({}); GPU culling pipeline creation deferred",
                loadErr);
            m_CullingShaderLoadFailureLogged = true;
        }
        return false;
    }
    m_CullingShaderBytes = std::make_shared<const std::vector<uint8_t>>(std::move(shaderBytes));
    return true;
}

void GPUScene::CreateCullingPipeline()
{
    // Attempted lazily on first use. Pipeline creation is latched once the
    // shader bytes are in hand (a device-level create failure won't improve
    // on retry); a missing-bytes failure is NOT latched — see
    // EnsureCullingShaderBytes.
    if (m_CullingPipelineCreationAttempted)
    {
        return;
    }
    const ComputePipelineId id = InternCullingPipeline();
    if (!id.IsValid())
        return;
    m_CullingPipelineCreationAttempted = true;
    m_CullingPipeline = m_Device->GetOrCreateComputePipeline(id);

    if (!m_CullingPipeline.IsValid())
    {
        Logger::Log::Error("GPUScene: failed to create GPU culling pipeline");
    }
}

// A package that the resolver does not find is not asked for: its first use reports it.
bool GPUScene::AsksForCullingPipelinesAhead()
{
    return m_CullsOnGpu && m_Device && m_Device->BuildsPipelineRequestsOffCallingThread() &&
           ShaderPackageResolves(kFrustumCullingPkg);
}

void GPUScene::RequestCullingPipeline()
{
    if (!AsksForCullingPipelinesAhead())
        return;
    if (const ComputePipelineId id = InternCullingPipeline(); id.IsValid() && !m_CullingPipeline.IsValid())
        m_Device->RequestComputePipeline(id);
    for (uint32_t viewCount = 2u; viewCount <= kMaxViewsPerCullingDispatch; ++viewCount)
        if ((m_CascadeViewCountsAskedFor & (1u << viewCount)) != 0u)
            AskForCascadeCullingPipeline(viewCount);
}

void GPUScene::RequestCascadeCullingPipeline(uint32_t viewCount)
{
    if (viewCount < 2u || viewCount > kMaxViewsPerCullingDispatch)
        return;
    if ((m_CascadeViewCountsAskedFor & (1u << viewCount)) != 0u)
        return;
    m_CascadeViewCountsAskedFor |= 1u << viewCount;
    if (AsksForCullingPipelinesAhead())
        AskForCascadeCullingPipeline(viewCount);
}

void GPUScene::AskForCascadeCullingPipeline(uint32_t viewCount)
{
    if (m_CascadeCullingPipelines[viewCount].IsValid())
        return;
    if (const ComputePipelineId id = InternCullingPipelineOfViewCount(viewCount); id.IsValid())
        m_Device->RequestComputePipeline(id);
}

ComputePipelineId GPUScene::InternCullingPipeline()
{
    if (!m_CullingPipelineId.IsValid())
        m_CullingPipelineId = InternCullingPipelineOfViewCount(1u);
    return m_CullingPipelineId;
}

ComputePipelineId GPUScene::InternCullingPipelineOfViewCount(uint32_t viewCount)
{
    if (!EnsureCullingShaderBytes())
        return {};

    ComputePipelineDesc cd{};
    cd.ComputeShader = m_CullingShaderBytes;
    cd.DescriptorSetLayouts.push_back(m_Device->InternDescriptorSetLayout(m_CullingSetDesc.layout));
    cd.PushConstants.Size      = sizeof(CullingPushConstants);
    cd.PushConstants.StageMask = kShaderStageCompute;
    const std::string debugName = "GPUCullingPipeline.kViewCount" + std::to_string(viewCount);
    cd.DebugName = debugName;

    // The kViewCount specialization constant sets how many views one dispatch culls.
    SpecializationConstants specConstants;
    constexpr uint32_t kViewCountConstantId = 0u;
    specConstants.AddConstant<uint32_t>(kViewCountConstantId, viewCount);
    cd.Specialization = std::move(specConstants);
    return m_Device->InternComputePipeline(cd);
}

PipelineHandle GPUScene::GetOrCreateCascadeCullingPipeline(uint32_t viewCount)
{
    if (viewCount < 2u || viewCount > kMaxViewsPerCullingDispatch)
        return INVALID_PIPELINE_HANDLE;

    if (m_CascadeCullingPipelines[viewCount].IsValid())
        return m_CascadeCullingPipelines[viewCount];
    if (m_CascadeCullingPipelineAttempted[viewCount])
        return INVALID_PIPELINE_HANDLE;

    // Missing bytes are not latched — retried on a later call once the
    // loader environment is ready (EnsureCullingShaderBytes logs once).
    const ComputePipelineId id = InternCullingPipelineOfViewCount(viewCount);
    if (!id.IsValid())
        return INVALID_PIPELINE_HANDLE;
    m_CascadeCullingPipelineAttempted[viewCount] = true;
    m_CascadeCullingPipelines[viewCount] = m_Device->GetOrCreateComputePipeline(id);

    if (m_CascadeCullingPipelines[viewCount].IsValid())
    {
        Logger::Log::Info("GPUScene: compiled cascade culling PSO N={}", viewCount);
    }
    else
    {
        Logger::Log::Error("GPUScene: FAILED to compile cascade culling PSO N={}", viewCount);
    }
    return m_CascadeCullingPipelines[viewCount];
}

// Note: HZB generation and ownership live under GPUCullingPipeline. GPUScene
// does not create or manage an HZB compute pipeline; it only provides the
// scene data (instances, meshes) consumed by the culling/HZB
// pipeline.

uint32_t GPUScene::AllocateInstanceSlot()
{
    // The lowest free slot keeps the rows packed at the start, so a removal at the end can trim the
    // scan bound. Its cost is one word per level of the free set: 4 words at 2^24 rows.
    const uint32_t slot = m_FreeInstanceSlots.FindLowestSet();
    if (slot != HierarchicalBitSet::kNone)
    {
        m_FreeInstanceSlots.Reset(slot);
        return slot;
    }
    return static_cast<uint32_t>(m_Instances.size());
}

uint32_t GPUScene::AllocateMeshSlot()
{
    if (!m_FreeMeshSlots.empty())
    {
        uint32_t slot = m_FreeMeshSlots.back();
        m_FreeMeshSlots.pop_back();
        return slot;
    }
    return static_cast<uint32_t>(m_Meshes.size());
}

bool GPUScene::GetInstancesWorldBounds(Vector3& outMin, Vector3& outMax) const
{
    if (m_InstancesAABBDirty)
    {
        m_InstancesAABBDirty = false;
        m_InstancesAABB = Mathematics::AABB::Empty();
        if (m_InstanceCount != 0u)
        {
            // Skip free slots so the box bounds only live geometry.
            for (uint32_t i = 0; i < m_Instances.size(); ++i)
                if (!m_FreeInstanceSlots.IsSet(i))
                    m_InstancesAABB.Expand(InstanceWorldBox(m_Instances[i]));
            m_InstanceBoundsRescanCount.fetch_add(1u, std::memory_order_relaxed);
        }
    }

    if (m_InstancesAABB.IsEmpty())
        return false; // no live instance has bounds
    outMin = m_InstancesAABB.min;
    outMax = m_InstancesAABB.max;
    return true;
}

void GPUScene::ReportInstanceRowLimit()
{
    if (m_InstanceRowLimitReported)
        return;
    m_InstanceRowLimitReported = true;
    Logger::Log::Error("GPUScene: a renderer is not drawn, because the GPU scene holds its limit of {} instance rows "
                       "on this device. Remove renderers from the scene, or combine objects that share a mesh and a "
                       "material into fewer renderers. The debug statistics count the renderers that are not drawn "
                       "(refusedRowCount).",
                       FormatGroupedInteger(m_MaxInstances));
}

void GPUScene::FreeMeshSlot(uint32_t slot)
{
    m_FreeMeshSlots.push_back(slot);
}

// HZB-specific shader creation helpers were removed when HZB ownership moved
// under GPUCullingPipeline. GPUScene no longer constructs an HZB compute
// pipeline directly.

// GPUSceneFactory implementation
std::unique_ptr<GPUScene> GPUSceneFactory::CreateLargeScene(IDevice* device)
{
    auto scene = std::make_unique<GPUScene>(device);
    scene->Initialize(1000000, 100000); // 1M instances, 100K meshes
    scene->SetDebugName("LargeGPUScene");
    return scene;
}

std::unique_ptr<GPUScene> GPUSceneFactory::CreateMediumScene(IDevice* device)
{
    auto scene = std::make_unique<GPUScene>(device);
    scene->Initialize(100000, 10000); // 100K instances, 10K meshes
    scene->SetDebugName("MediumGPUScene");
    return scene;
}

std::unique_ptr<GPUScene> GPUSceneFactory::CreateSmallScene(IDevice* device)
{
    auto scene = std::make_unique<GPUScene>(device);
    scene->Initialize(10000, 1000); // 10K instances, 1K meshes
    scene->SetDebugName("SmallGPUScene");
    return scene;
}

std::unique_ptr<GPUScene> GPUSceneFactory::CreateCustomScene(IDevice* device,
                                                             uint32_t maxInstances,
                                                             uint32_t maxMeshes)
{
    auto scene = std::make_unique<GPUScene>(device);
    scene->Initialize(maxInstances, maxMeshes);
    scene->SetDebugName("CustomGPUScene");
    return scene;
}

} // namespace Rendering
} // namespace GameEngine
