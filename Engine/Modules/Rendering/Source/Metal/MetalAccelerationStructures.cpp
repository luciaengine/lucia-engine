#include "MetalAccelerationStructures.h"

#include <algorithm>
#include <cassert>
#include <cstring>

#include <Metal/MTL4AccelerationStructure.hpp>

#include "Logger/Logger.h"
#include "Metal4/Metal4CommandList.h"
#include "Metal4/Metal4Context.h"
#include "MetalCommand/MetalCommandList.h"
#include "MetalDevice.h"

namespace GameEngine
{
namespace Rendering
{

namespace
{

// Deferred-destruction margin in CollectGarbage ticks (one per scheduled
// frame), matching the Vulkan backend: an object is only reachable by frames
// recorded before its DeferDestroy, all retired after this many ticks.
constexpr uint64_t kDestroyMarginFrames = IDevice::kMaxSupportedFramesInFlight + 1;

// Metal requires acceleration-structure build scratch offsets to be 32-byte
// aligned. 256 is used here for the same reason the Vulkan backend aligns
// generously: it keeps every region comfortably inside the requirement on any
// family without querying a per-device property Metal does not expose.
constexpr uint64_t kScratchAlignment = 256;

constexpr uint64_t kMinScratchBytes = 1ull << 20;

// Amortized two-phase BLAS compaction settings: skip tiny meshes where the
// size query + copy overhead outweighs savings, and cap per-frame compactions
// to prevent frame spikes on large scene loads.
constexpr uint32_t kMinCompactionTriangles = 1024u;
constexpr size_t kMaxCompactionsPerFrame   = 8u;
constexpr uint32_t kMaxCompactionSlots     = 512u;
constexpr uint64_t kCompactionReadbackLagFrames = 3u;

// Vulkan packs customIndex/mask and sbtOffset/flags into the low 24 / high 8
// bits of two words (VkAccelerationStructureInstanceKHR bitfields). The engine
// writes that layout on every backend, so Metal decodes it here.
constexpr uint32_t kInstanceIndexMask = 0x00FFFFFFu;
constexpr uint32_t kInstanceFlagShift = 24u;

// Every programmable stage: the stages a ray query can run in.
constexpr MTL::Stages kShaderStages = MTL::StageVertex | MTL::StageFragment | MTL::StageTile | MTL::StageObject |
                                      MTL::StageMesh | MTL::StageDispatch;

// Metal 4 build descriptors reference memory by GPU address range: from `offset` to the end of `buffer`.
MTL4::BufferRange RangeOf(const MTL::Buffer* buffer, uint64_t offset)
{
    return MTL4::BufferRange::Make(buffer->gpuAddress() + offset, buffer->length() - offset);
}

MTL::Buffer* ResolveBuffer(MetalDevice& device, BufferHandle handle)
{
    MetalBuffer* buffer = handle.IsValid() ? device.GetMetalBuffer(handle) : nullptr;
    return buffer != nullptr ? buffer->buffer : nullptr;
}

MTL::IndexType ToMtlIndexType(IndexType type)
{
    return type == IndexType::Uint32 ? MTL::IndexTypeUInt32 : MTL::IndexTypeUInt16;
}

uint32_t IndexSizeBytes(IndexType type)
{
    return type == IndexType::Uint32 ? 4u : 2u;
}

// Vulkan's VkGeometryInstanceFlagBitsKHR subset the engine emits -> Metal's
// instance options. Only facing-cull-disable is in use today (occlusion rays);
// unknown bits are dropped rather than reinterpreted.
MTL::AccelerationStructureInstanceOptions ToMtlInstanceOptions(uint32_t vkFlags)
{
    uint32_t options = MTL::AccelerationStructureInstanceOptionNone;
    if ((vkFlags & kTlasInstanceFlagTriangleFacingCullDisable) != 0u)
    {
        options |= MTL::AccelerationStructureInstanceOptionDisableTriangleCulling;
    }
    if ((vkFlags & kTlasInstanceFlagForceOpaque) != 0u)
    {
        options |= MTL::AccelerationStructureInstanceOptionOpaque;
    }
    if ((vkFlags & kTlasInstanceFlagForceNonOpaque) != 0u)
    {
        options |= MTL::AccelerationStructureInstanceOptionNonOpaque;
    }
    return static_cast<MTL::AccelerationStructureInstanceOptions>(options);
}

// The engine's TlasInstanceData carries a ROW-major 3x4 (element (row, col) at
// row * 4 + col). Metal wants a column-major packed_float4x3 (column j holds
// rows 0..2). Same twelve floats, different order — a memcpy would silently
// shear every instance, so the transpose is explicit.
void WriteTransposedTransform(const float (&rowMajor3x4)[12], MTL::PackedFloat4x3& out)
{
    for (int column = 0; column < 4; ++column)
    {
        out.columns[column].x = rowMajor3x4[0 * 4 + column];
        out.columns[column].y = rowMajor3x4[1 * 4 + column];
        out.columns[column].z = rowMajor3x4[2 * 4 + column];
    }
}

// The fields that the instance layouts of both command paths share.
template <typename Instance>
void WriteInstanceFields(const TlasInstanceData& in, Instance& out)
{
    WriteTransposedTransform(in.Transform, out.transformationMatrix);
    out.mask = in.CustomIndexAndMask >> kInstanceFlagShift;
    // rayQueryGetIntersectionInstanceCustomIndexEXT maps to MSL's
    // get_committed_user_instance_id(), which reads userID.
    out.userID = in.CustomIndexAndMask & kInstanceIndexMask;
    out.intersectionFunctionTableOffset = in.SbtOffsetAndFlags & kInstanceIndexMask;
    out.options = ToMtlInstanceOptions(in.SbtOffsetAndFlags >> kInstanceFlagShift);
}

}  // namespace

MetalAccelerationStructures::MetalAccelerationStructures(MetalDevice& device)
    : m_Device(device)
{
}

MetalAccelerationStructures::~MetalAccelerationStructures()
{
    // Device teardown waits for idle before destroying backends, so immediate
    // release is safe here (mirrors other device-owned Metal objects).
    for (PendingDestroy& pending : m_PendingDestroy)
    {
        ReleaseStructure(pending.As);
        if (pending.Storage.IsValid())
        {
            m_Device.DestroyBuffer(pending.Storage);
        }
    }
    for (BlasSlot& slot : m_Blas)
    {
        if (slot.Live)
        {
            ReleaseStructure(slot.As);
        }
    }
    for (TlasSlot& slot : m_TlasSlots)
    {
        if (!slot.Live)
        {
            continue;
        }
        ReleaseStructure(slot.As);
        if (slot.InstanceStaging.IsValid())
        {
            m_Device.DestroyBuffer(slot.InstanceStaging);
        }
    }
    if (m_Scratch.IsValid())
    {
        m_Device.DestroyBuffer(m_Scratch);
    }
    if (m_CompactionSizeBuf.IsValid())
    {
        m_Device.DestroyBuffer(m_CompactionSizeBuf);
        m_CompactionSizeBuf = {};
    }
}

MTL::AccelerationStructureDescriptor* MetalAccelerationStructures::MakeBlasDescriptor(
    const BlasTriangleGeometry& geometry) const
{
    // Metal's geometry descriptor binds MTLBuffer objects, not device
    // addresses. The engine hands out pool addresses, so resolve them back to
    // the owning buffer (+ byte offset) through the device's registry.
    uint64_t vertexOffset = 0;
    MTL::Buffer* vertexBuffer = m_Device.FindBufferByGpuAddress(geometry.VertexAddress, vertexOffset);
    uint64_t indexOffset = 0;
    MTL::Buffer* indexBuffer = m_Device.FindBufferByGpuAddress(geometry.IndexAddress, indexOffset);
    if (vertexBuffer == nullptr || indexBuffer == nullptr)
    {
        Logger::Log::Error("MetalAccelerationStructures: BLAS geometry address did not resolve to a "
                           "live buffer (vertex {}, index {})",
                           geometry.VertexAddress, geometry.IndexAddress);
        return nullptr;
    }
    // Metal has no per-build "value added to every fetched index" (Vulkan's
    // firstVertex / vkCmdDrawIndexed vertexOffset). Folding it into the vertex
    // base is exactly equivalent: the fetch is base + index * stride either way.
    const uint64_t vertexStart =
        vertexOffset + static_cast<uint64_t>(geometry.FirstVertex) * geometry.VertexStrideBytes;
    const uint64_t indexStart =
        indexOffset + static_cast<uint64_t>(geometry.FirstIndex) * IndexSizeBytes(geometry.IndexKind);
    // Position leads every interleaved core vertex (VertexAttributeFlags
    // binding-0 contract), so the pool is read in place at full stride.
    // Opaque-only, matching the Vulkan lane: today's casters are vertex-only
    // with no alpha test, so no intersection function is needed.
    const MTL::AccelerationStructureUsage usage =
        geometry.AllowUpdate
            ? (MTL::AccelerationStructureUsageRefit | MTL::AccelerationStructureUsagePreferFastBuild)
            : MTL::AccelerationStructureUsageNone;
    // Metal's default build already prefers fast intersection; PreferFastBuild
    // would be the opposite trade, so static structures keep UsageNone while
    // dynamic/skinned/morphed structures enable UsageRefit | PreferFastBuild.
    if (m_Device.UsesMetal4())
    {
        MTL4::AccelerationStructureTriangleGeometryDescriptor* tris =
            MTL4::AccelerationStructureTriangleGeometryDescriptor::alloc()->init()->autorelease();
        tris->setVertexBuffer(RangeOf(vertexBuffer, vertexStart));
        tris->setVertexFormat(MTL::AttributeFormatFloat3);
        tris->setVertexStride(geometry.VertexStrideBytes);
        tris->setIndexBuffer(RangeOf(indexBuffer, indexStart));
        tris->setIndexType(ToMtlIndexType(geometry.IndexKind));
        tris->setTriangleCount(geometry.IndexCount / 3u);
        tris->setOpaque(true);
        const NS::Object* geometries[] = {tris};
        MTL4::PrimitiveAccelerationStructureDescriptor* descriptor =
            MTL4::PrimitiveAccelerationStructureDescriptor::alloc()->init()->autorelease();
        descriptor->setGeometryDescriptors(NS::Array::array(geometries, 1));
        descriptor->setUsage(usage);
        return descriptor;
    }

    MTL::AccelerationStructureTriangleGeometryDescriptor* tris =
        MTL::AccelerationStructureTriangleGeometryDescriptor::descriptor();
    tris->setVertexBuffer(vertexBuffer);
    tris->setVertexBufferOffset(vertexStart);
    tris->setVertexFormat(MTL::AttributeFormatFloat3);
    tris->setVertexStride(geometry.VertexStrideBytes);
    tris->setIndexBuffer(indexBuffer);
    tris->setIndexBufferOffset(indexStart);
    tris->setIndexType(ToMtlIndexType(geometry.IndexKind));
    tris->setTriangleCount(geometry.IndexCount / 3u);
    tris->setOpaque(true);
    const NS::Object* geometries[] = {tris};
    MTL::PrimitiveAccelerationStructureDescriptor* descriptor =
        MTL::PrimitiveAccelerationStructureDescriptor::descriptor();
    descriptor->setGeometryDescriptors(NS::Array::array(geometries, 1));
    descriptor->setUsage(usage);
    return descriptor;
}

MTL::AccelerationStructureDescriptor* MetalAccelerationStructures::MakeTlasDescriptor(uint32_t instanceCount,
                                                                                      MTL::Buffer* instances) const
{
    if (m_Device.UsesMetal4())
    {
        MTL4::InstanceAccelerationStructureDescriptor* descriptor =
            MTL4::InstanceAccelerationStructureDescriptor::alloc()->init()->autorelease();
        descriptor->setInstanceCount(instanceCount);
        descriptor->setInstanceDescriptorType(MTL::AccelerationStructureInstanceDescriptorTypeIndirect);
        descriptor->setInstanceDescriptorStride(InstanceRecordBytes());
        if (instances != nullptr)
        {
            descriptor->setInstanceDescriptorBuffer(RangeOf(instances, 0));
        }
        descriptor->setUsage(MTL::AccelerationStructureUsageNone);
        return descriptor;
    }
    // UserID records: shaders read the instance custom index from userID.
    MTL::InstanceAccelerationStructureDescriptor* descriptor =
        MTL::InstanceAccelerationStructureDescriptor::descriptor();
    descriptor->setInstanceCount(instanceCount);
    descriptor->setInstanceDescriptorType(MTL::AccelerationStructureInstanceDescriptorTypeUserID);
    descriptor->setInstanceDescriptorStride(InstanceRecordBytes());
    if (instances != nullptr)
    {
        descriptor->setInstanceDescriptorBuffer(instances);
        descriptor->setInstanceDescriptorBufferOffset(0);
    }
    descriptor->setUsage(MTL::AccelerationStructureUsageNone);
    return descriptor;
}

uint64_t MetalAccelerationStructures::InstanceRecordBytes() const
{
    return m_Device.UsesMetal4() ? sizeof(MTL::IndirectAccelerationStructureInstanceDescriptor)
                                 : sizeof(MTL::AccelerationStructureUserIDInstanceDescriptor);
}

MTL::AccelerationStructure* MetalAccelerationStructures::NewStructure(uint64_t bytes, const char* label) const
{
    MTL::AccelerationStructure* as = m_Device.GetMTLDevice()->newAccelerationStructure(bytes);
    if (as == nullptr)
    {
        Logger::Log::Error("MetalAccelerationStructures: {} alloc failed ({} bytes)", label, bytes);
        return nullptr;
    }
    as->setLabel(NS::String::string(label, NS::UTF8StringEncoding));
    if (Metal4Context* metal4 = m_Device.GetMetal4Context())
    {
        metal4->AddResident(as);
    }
    return as;
}

void MetalAccelerationStructures::ReleaseStructure(MTL::AccelerationStructure* as) const
{
    if (as == nullptr)
    {
        return;
    }
    if (Metal4Context* metal4 = m_Device.GetMetal4Context())
    {
        metal4->RemoveResident(as);
    }
    as->release();
}

void MetalAccelerationStructures::RecordBuild(CommandList& cmd, MTL::AccelerationStructure* as,
                                              MTL::AccelerationStructureDescriptor* descriptor, MTL::Buffer* scratch,
                                              uint64_t scratchOffset, uint64_t scratchBytes) const
{
    if (m_Device.UsesMetal4())
    {
        MTL4::ComputeCommandEncoder* encoder = static_cast<Metal4CommandList&>(cmd).EnsureComputeEncoder();
        if (encoder != nullptr)
        {
            encoder->buildAccelerationStructure(as, static_cast<MTL4::AccelerationStructureDescriptor*>(descriptor),
                                                MTL4::BufferRange::Make(scratch->gpuAddress() + scratchOffset,
                                                                        scratchBytes));
        }
        return;
    }
    MTL::AccelerationStructureCommandEncoder* encoder =
        static_cast<MetalCommandList&>(cmd).EnsureAccelerationStructureEncoder();
    if (encoder != nullptr)
    {
        encoder->buildAccelerationStructure(as, descriptor, scratch, scratchOffset);
    }
}

void MetalAccelerationStructures::RecordRefit(CommandList& cmd, MTL::AccelerationStructure* as,
                                              MTL::AccelerationStructureDescriptor* descriptor, MTL::Buffer* scratch,
                                              uint64_t scratchOffset, uint64_t scratchBytes) const
{
    if (m_Device.UsesMetal4())
    {
        MTL4::ComputeCommandEncoder* encoder = static_cast<Metal4CommandList&>(cmd).EnsureComputeEncoder();
        if (encoder != nullptr)
        {
            encoder->refitAccelerationStructure(
                as, static_cast<MTL4::AccelerationStructureDescriptor*>(descriptor), as,
                MTL4::BufferRange::Make(scratch->gpuAddress() + scratchOffset, scratchBytes),
                MTL::AccelerationStructureRefitOptionVertexData);
        }
        return;
    }
    MTL::AccelerationStructureCommandEncoder* encoder =
        static_cast<MetalCommandList&>(cmd).EnsureAccelerationStructureEncoder();
    if (encoder != nullptr)
    {
        encoder->refitAccelerationStructure(as, descriptor, as, scratch, scratchOffset,
                                            MTL::AccelerationStructureRefitOptionVertexData);
    }
}

bool MetalAccelerationStructures::EnsureScratchCapacity(uint64_t bytes)
{
    if (bytes <= m_ScratchCapacity)
    {
        return true;
    }

    if (m_Scratch.IsValid())
    {
        // Retire through OUR frame clock rather than DestroyBuffer: previous
        // frames' builds may still be writing this scratch.
        DeferDestroy(nullptr, m_Scratch);
    }

    uint64_t newCapacity = std::max<uint64_t>(m_ScratchCapacity * 2u, kMinScratchBytes);
    newCapacity          = std::max(newCapacity, bytes);

    BufferDesc desc{};
    desc.size        = newCapacity;
    desc.usage       = static_cast<uint32_t>(BufferUsage::Storage);
    desc.memoryUsage = BufferMemoryUsage::DeviceLocal;
    desc.debugName   = "SceneAS.Scratch";
    BufferHandle handle = m_Device.CreateBuffer(desc);
    if (!handle.IsValid())
    {
        Logger::Log::Error("MetalAccelerationStructures: scratch alloc failed ({} bytes)", newCapacity);
        return false;
    }
    m_Scratch         = handle;
    m_ScratchCapacity = newCapacity;
    return true;
}

bool MetalAccelerationStructures::EnsureCompactionSizeBuffer()
{
    if (m_CompactionSizeBuf.IsValid())
    {
        return true;
    }
    BufferDesc desc{};
    desc.size        = static_cast<uint64_t>(kMaxCompactionSlots) * sizeof(uint64_t);
    desc.usage       = static_cast<uint32_t>(BufferUsage::Storage | BufferUsage::TransferDst);
    desc.memoryUsage = BufferMemoryUsage::Readback;
    desc.debugName   = "SceneAS.BLAS.CompactionSizes";
    m_CompactionSizeBuf = m_Device.CreateBuffer(desc);
    if (!m_CompactionSizeBuf.IsValid())
    {
        return false;
    }
    MTL::Buffer* raw = ResolveBuffer(m_Device, m_CompactionSizeBuf);
    if (raw != nullptr && raw->contents() != nullptr)
    {
        std::memset(raw->contents(), 0, static_cast<size_t>(desc.size));
    }
    m_FreeCompactionSlots.clear();
    m_FreeCompactionSlots.reserve(kMaxCompactionSlots);
    for (uint32_t i = kMaxCompactionSlots; i > 0u; --i)
    {
        m_FreeCompactionSlots.push_back(i - 1u);
    }
    return true;
}

uint32_t MetalAccelerationStructures::AllocateCompactionSlot(BlasSlot& slot)
{
    if (!EnsureCompactionSizeBuffer() || m_FreeCompactionSlots.empty())
    {
        return UINT32_MAX;
    }
    const uint32_t slotIdx = m_FreeCompactionSlots.back();
    m_FreeCompactionSlots.pop_back();
    MTL::Buffer* raw = ResolveBuffer(m_Device, m_CompactionSizeBuf);
    if (raw != nullptr && raw->contents() != nullptr)
    {
        static_cast<uint64_t*>(raw->contents())[slotIdx] = 0u;
    }
    slot.CompactionSlot       = slotIdx;
    slot.CompactionQueryFrame = m_FrameClock;
    return slotIdx;
}

void MetalAccelerationStructures::RecordCompactionSizeQuery(CommandList& cmd,
                                                            MTL::AccelerationStructure* as,
                                                            uint32_t slotIdx) const
{
    MTL::Buffer* sizeBuf = ResolveBuffer(m_Device, m_CompactionSizeBuf);
    if (sizeBuf == nullptr || as == nullptr || slotIdx >= kMaxCompactionSlots)
    {
        return;
    }
    const uint64_t offset = static_cast<uint64_t>(slotIdx) * sizeof(uint64_t);
    if (m_Device.UsesMetal4())
    {
        auto& list = static_cast<Metal4CommandList&>(cmd);
        list.StageBarrier(MTL::StageAccelerationStructure, MTL::StageAccelerationStructure);
        if (MTL4::ComputeCommandEncoder* encoder = list.EnsureComputeEncoder())
        {
            encoder->writeCompactedAccelerationStructureSize(
                as, MTL4::BufferRange::Make(sizeBuf->gpuAddress() + offset, sizeof(uint64_t)));
        }
        return;
    }
    if (MTL::AccelerationStructureCommandEncoder* encoder =
            static_cast<MetalCommandList&>(cmd).EnsureAccelerationStructureEncoder())
    {
        encoder->writeCompactedAccelerationStructureSize(as, sizeBuf, offset, MTL::DataTypeULong);
    }
}

AccelerationStructureHandle MetalAccelerationStructures::CreateBlas(const BlasTriangleGeometry& geometry)
{
    if (geometry.IndexCount < 3u)
    {
        return {};
    }

    MTL::AccelerationStructureDescriptor* descriptor = MakeBlasDescriptor(geometry);
    if (descriptor == nullptr)
    {
        return {};
    }

    const MTL::AccelerationStructureSizes sizes = m_Device.GetMTLDevice()->accelerationStructureSizes(descriptor);
    MTL::AccelerationStructure* as = NewStructure(sizes.accelerationStructureSize, "SceneAS.BLAS");
    if (as == nullptr)
    {
        return {};
    }

    const uint32_t triangleCount = geometry.IndexCount / 3u;
    BlasSlot slot{};
    slot.As              = as;
    slot.StorageBytes    = sizes.accelerationStructureSize;
    slot.BuildSize       = sizes.buildScratchBufferSize;
    slot.RefitSize       = sizes.refitScratchBufferSize;
    slot.AllowUpdate     = geometry.AllowUpdate;
    slot.AllowCompaction = geometry.AllowCompaction && !geometry.AllowUpdate &&
                           triangleCount >= kMinCompactionTriangles;
    slot.BuiltOnce       = false;
    slot.Live            = true;
    m_Blas.push_back(slot);
    ++m_LiveBlasCount;
    m_TotalBlasBytes += slot.StorageBytes;

    return AccelerationStructureHandle{static_cast<uint64_t>(m_Blas.size())};
}

bool MetalAccelerationStructures::ReserveBlasScratch(AccelerationStructureHandle blas)
{
    if (!blas.IsValid() || blas.id > m_Blas.size())
    {
        return false;
    }
    BlasSlot& slot = m_Blas[blas.id - 1];
    if (!slot.Live)
    {
        return false;
    }
    const uint64_t scratchNeeded = std::max(slot.BuildSize, slot.RefitSize);
    const uint64_t alignedCursor = (m_ScratchCursor + kScratchAlignment - 1) & ~(kScratchAlignment - 1);
    if (!EnsureScratchCapacity(alignedCursor + scratchNeeded))
    {
        return false;
    }
    slot.ScratchOffset = alignedCursor;
    m_ScratchCursor    = alignedCursor + scratchNeeded;
    return true;
}

void MetalAccelerationStructures::RecordPreBuildBarrier(CommandList& cmd)
{
    // The Metal 3 path needs no command: every structure and the scratch buffer
    // is a tracked resource on one queue, and opening the acceleration-structure
    // encoder ends the encoder before it.
    if (!m_Device.UsesMetal4())
    {
        return;
    }
    // Builds read vertices that shaders wrote, and reuse scratch and structures
    // that earlier builds and ray queries used.
    static_cast<Metal4CommandList&>(cmd).StageBarrier(
        kShaderStages | MTL::StageBlit | MTL::StageAccelerationStructure, MTL::StageAccelerationStructure);
}

void MetalAccelerationStructures::RecordBlasBuild(CommandList& cmd,
                                                  AccelerationStructureHandle blas,
                                                  const BlasTriangleGeometry& geometry)
{
    if (!blas.IsValid() || blas.id > m_Blas.size())
    {
        return;
    }
    BlasSlot& slot = m_Blas[blas.id - 1];
    if (!slot.Live || slot.As == nullptr)
    {
        return;
    }
    MTL::Buffer* scratch = ResolveBuffer(m_Device, m_Scratch);
    if (scratch == nullptr)
    {
        return;
    }
    MTL::AccelerationStructureDescriptor* descriptor = MakeBlasDescriptor(geometry);
    if (descriptor == nullptr)
    {
        return;
    }
    RecordBuild(cmd, slot.As, descriptor, scratch, slot.ScratchOffset, slot.BuildSize);
    slot.BuiltOnce = true;
    if (slot.AllowCompaction && !slot.Compacted && slot.CompactionSlot == UINT32_MAX)
    {
        const uint32_t slotIdx = AllocateCompactionSlot(slot);
        if (slotIdx != UINT32_MAX)
        {
            RecordCompactionSizeQuery(cmd, slot.As, slotIdx);
        }
    }
}

void MetalAccelerationStructures::RecordBlasBuildBatch(CommandList& cmd, std::span<const BlasBuildRequest> builds)
{
    if (builds.empty())
    {
        return;
    }
    MTL::Buffer* scratch = ResolveBuffer(m_Device, m_Scratch);
    if (scratch == nullptr)
    {
        return;
    }
    for (const BlasBuildRequest& req : builds)
    {
        if (!req.Handle.IsValid() || req.Handle.id > m_Blas.size())
        {
            continue;
        }
        BlasSlot& slot = m_Blas[req.Handle.id - 1];
        if (!slot.Live || slot.As == nullptr)
        {
            continue;
        }
        MTL::AccelerationStructureDescriptor* descriptor = MakeBlasDescriptor(req.Geometry);
        if (descriptor == nullptr)
        {
            continue;
        }
        if (req.PreferUpdate && slot.AllowUpdate && slot.BuiltOnce)
        {
            const uint64_t refitScratch = slot.RefitSize > 0 ? slot.RefitSize : slot.BuildSize;
            RecordRefit(cmd, slot.As, descriptor, scratch, slot.ScratchOffset, refitScratch);
        }
        else
        {
            RecordBuild(cmd, slot.As, descriptor, scratch, slot.ScratchOffset, slot.BuildSize);
            slot.BuiltOnce = true;
            if (slot.AllowCompaction && !slot.Compacted && slot.CompactionSlot == UINT32_MAX)
            {
                const uint32_t slotIdx = AllocateCompactionSlot(slot);
                if (slotIdx != UINT32_MAX)
                {
                    RecordCompactionSizeQuery(cmd, slot.As, slotIdx);
                }
            }
        }
    }
}

void MetalAccelerationStructures::PreparePendingCompactions(std::vector<BlasCompactionOp>& outOps)
{
    outOps.clear();
    if (!m_CompactionSizeBuf.IsValid())
    {
        return;
    }
    MTL::Buffer* sizeBuf = ResolveBuffer(m_Device, m_CompactionSizeBuf);
    if (sizeBuf == nullptr || sizeBuf->contents() == nullptr)
    {
        return;
    }
    const auto* sizes = static_cast<const uint64_t*>(sizeBuf->contents());

    for (BlasSlot& slot : m_Blas)
    {
        if (outOps.size() >= kMaxCompactionsPerFrame)
        {
            break;
        }
        if (!slot.Live || slot.Compacted || !slot.AllowCompaction || slot.CompactionSlot == UINT32_MAX ||
            slot.As == nullptr)
        {
            continue;
        }
        if (m_FrameClock < slot.CompactionQueryFrame + kCompactionReadbackLagFrames)
        {
            continue;
        }

        const uint32_t slotIdx       = slot.CompactionSlot;
        const uint64_t compactedSize = sizes[slotIdx];
        m_FreeCompactionSlots.push_back(slotIdx);
        slot.CompactionSlot = UINT32_MAX;

        if (compactedSize == 0u || compactedSize >= slot.StorageBytes)
        {
            slot.AllowCompaction = false;
            continue;
        }

        MTL::AccelerationStructure* compactedAs = NewStructure(compactedSize, "SceneAS.BLAS.Compacted");
        if (compactedAs == nullptr)
        {
            slot.AllowCompaction = false;
            continue;
        }

        MTL::AccelerationStructure* oldAs = slot.As;
        const uint64_t oldBytes           = slot.StorageBytes;

        DeferDestroy(oldAs, BufferHandle{});
        slot.As           = compactedAs;
        slot.StorageBytes = compactedSize;
        slot.Compacted    = true;
        m_TotalBlasBytes -= oldBytes;
        m_TotalBlasBytes += compactedSize;
        ++m_CompactedBlasCount;

        outOps.push_back(BlasCompactionOp{
            static_cast<uint64_t>(reinterpret_cast<uintptr_t>(oldAs)),
            static_cast<uint64_t>(reinterpret_cast<uintptr_t>(compactedAs)),
        });
    }
}

void MetalAccelerationStructures::RecordBlasCompactions(CommandList& cmd,
                                                        std::span<const BlasCompactionOp> ops)
{
    if (ops.empty())
    {
        return;
    }
    if (m_Device.UsesMetal4())
    {
        auto& list = static_cast<Metal4CommandList&>(cmd);
        if (MTL4::ComputeCommandEncoder* encoder = list.EnsureComputeEncoder())
        {
            for (const BlasCompactionOp& op : ops)
            {
                if (op.SrcNative == 0u || op.DstNative == 0u)
                {
                    continue;
                }
                auto* src = reinterpret_cast<MTL::AccelerationStructure*>(static_cast<uintptr_t>(op.SrcNative));
                auto* dst = reinterpret_cast<MTL::AccelerationStructure*>(static_cast<uintptr_t>(op.DstNative));
                encoder->copyAndCompactAccelerationStructure(src, dst);
            }
        }
        list.StageBarrier(MTL::StageAccelerationStructure, MTL::StageAccelerationStructure);
        return;
    }
    if (MTL::AccelerationStructureCommandEncoder* encoder =
            static_cast<MetalCommandList&>(cmd).EnsureAccelerationStructureEncoder())
    {
        for (const BlasCompactionOp& op : ops)
        {
            if (op.SrcNative == 0u || op.DstNative == 0u)
            {
                continue;
            }
            auto* src = reinterpret_cast<MTL::AccelerationStructure*>(static_cast<uintptr_t>(op.SrcNative));
            auto* dst = reinterpret_cast<MTL::AccelerationStructure*>(static_cast<uintptr_t>(op.DstNative));
            encoder->copyAndCompactAccelerationStructure(src, dst);
        }
    }
}

uint64_t MetalAccelerationStructures::GetBlasDeviceAddress(AccelerationStructureHandle blas) const
{
    if (!blas.IsValid() || blas.id > m_Blas.size())
    {
        return 0;
    }
    const BlasSlot& slot = m_Blas[blas.id - 1];
    // Pool index + 1 (see the header): Metal exposes no BLAS address, and the
    // +1 keeps 0 meaning "invalid" exactly as the shared contract expects.
    return slot.Live ? blas.id : 0;
}

void MetalAccelerationStructures::DeferDestroy(MTL::AccelerationStructure* as,
                                               BufferHandle storage,
                                               uint32_t compactionSlot)
{
    m_PendingDestroy.push_back(PendingDestroy{as, storage, m_FrameClock, compactionSlot});
}

void MetalAccelerationStructures::DestroyBlas(AccelerationStructureHandle blas)
{
    if (!blas.IsValid() || blas.id > m_Blas.size())
    {
        return;
    }
    BlasSlot& slot = m_Blas[blas.id - 1];
    if (!slot.Live)
    {
        return;
    }
    DeferDestroy(slot.As, BufferHandle{}, slot.CompactionSlot);
    m_TotalBlasBytes -= slot.StorageBytes;
    --m_LiveBlasCount;
    slot = BlasSlot{};  // Live=false; index stays burned (no recycling)
}

uint64_t MetalAccelerationStructures::ReleaseAllStructures()
{
    uint64_t releasedBytes = 0;

    for (BlasSlot& slot : m_Blas)
    {
        if (!slot.Live)
        {
            continue;
        }
        DeferDestroy(slot.As, BufferHandle{}, slot.CompactionSlot);
        releasedBytes += slot.StorageBytes;
    }
    // New BLAS handle generation: ids restart at 1 (see the interface doc).
    m_Blas.clear();
    m_LiveBlasCount      = 0;
    m_TotalBlasBytes     = 0;
    m_CompactedBlasCount = 0;

    // Legal only while no consumer holds a TLAS slot (see the interface doc),
    // so no slot content is left to release.
    assert(std::none_of(m_TlasSlots.begin(), m_TlasSlots.end(),
                        [](const TlasSlot& slot) { return slot.Live; })
           && "ReleaseAllStructures: a consumer still holds a TLAS slot");

    if (m_Scratch.IsValid())
    {
        DeferDestroy(nullptr, m_Scratch);
        releasedBytes += m_ScratchCapacity;
        m_Scratch         = {};
        m_ScratchCapacity = 0;
        m_ScratchCursor   = 0;
    }

    return releasedBytes;
}

MetalAccelerationStructures::TlasSlot* MetalAccelerationStructures::FindTlasSlot(TlasSlotHandle slot)
{
    if (!slot.IsValid() || slot.id > m_TlasSlots.size())
    {
        return nullptr;
    }
    TlasSlot& found = m_TlasSlots[slot.id - 1];
    return found.Live ? &found : nullptr;
}

const MetalAccelerationStructures::TlasSlot* MetalAccelerationStructures::FindTlasSlot(
    TlasSlotHandle slot) const
{
    if (!slot.IsValid() || slot.id > m_TlasSlots.size())
    {
        return nullptr;
    }
    const TlasSlot& found = m_TlasSlots[slot.id - 1];
    return found.Live ? &found : nullptr;
}

TlasSlotHandle MetalAccelerationStructures::AcquireTlasSlot(const char* /*debugName*/)
{
    m_TlasSlots.emplace_back();
    m_TlasSlots.back().Live = true;
    return TlasSlotHandle{static_cast<uint32_t>(m_TlasSlots.size())};
}

void MetalAccelerationStructures::ReleaseTlasSlot(TlasSlotHandle slotHandle)
{
    TlasSlot* slot = FindTlasSlot(slotHandle);
    if (slot == nullptr)
    {
        return;
    }
    if (slot->As != nullptr || slot->InstanceStaging.IsValid())
    {
        DeferDestroy(slot->As, slot->InstanceStaging);
    }
    *slot = TlasSlot{};  // Live=false; index stays burned (no recycling)
}

bool MetalAccelerationStructures::PrepareTlas(TlasSlotHandle slotHandle, uint32_t instanceCount)
{
    TlasSlot* slot = FindTlasSlot(slotHandle);
    if (slot == nullptr)
    {
        return false;
    }
    // Size for at least one instance so an empty scene still yields a valid
    // (empty) TLAS for consumers to bind.
    const uint32_t sizedCount = std::max(instanceCount, 1u);

    const auto reserveScratch = [this](TlasSlot& target) {
        const uint64_t alignedCursor = (m_ScratchCursor + kScratchAlignment - 1) & ~(kScratchAlignment - 1);
        if (!EnsureScratchCapacity(alignedCursor + target.ScratchBytes))
        {
            return false;
        }
        target.ScratchOffset = alignedCursor;
        m_ScratchCursor      = alignedCursor + target.ScratchBytes;
        return true;
    };

    if (sizedCount <= slot->Capacity && slot->As != nullptr)
    {
        return reserveScratch(*slot);
    }

    // Metal sizes an instance TLAS from a descriptor carrying the instance
    // count; the instance records are only needed at build time.
    const MTL::AccelerationStructureSizes sizes =
        m_Device.GetMTLDevice()->accelerationStructureSizes(MakeTlasDescriptor(sizedCount, nullptr));

    if (slot->As != nullptr)
    {
        DeferDestroy(slot->As, BufferHandle{});
        slot->As         = nullptr;
        slot->ResourceId = 0;
        // The replacement holds no built content until its RecordTlasBuild runs.
        slot->BuiltOnce = false;
    }

    MTL::AccelerationStructure* as = NewStructure(sizes.accelerationStructureSize, "SceneAS.TLAS");
    if (as == nullptr)
    {
        return false;
    }
    slot->As           = as;
    slot->ResourceId   = as->gpuResourceID()._impl;
    slot->StorageBytes = sizes.accelerationStructureSize;
    slot->ScratchBytes = sizes.buildScratchBufferSize;
    slot->Capacity     = sizedCount;

    // Grow this slot's translated-instance staging alongside its capacity.
    const uint64_t stagingBytes = static_cast<uint64_t>(sizedCount) * InstanceRecordBytes();
    if (stagingBytes > slot->InstanceStagingBytes)
    {
        if (slot->InstanceStaging.IsValid())
        {
            DeferDestroy(nullptr, slot->InstanceStaging);
        }
        BufferDesc desc{};
        desc.size        = stagingBytes;
        desc.usage       = static_cast<uint32_t>(BufferUsage::Storage);
        desc.memoryUsage = BufferMemoryUsage::Upload;
        desc.debugName   = "SceneAS.TLAS.Instances";
        slot->InstanceStaging = m_Device.CreateBuffer(desc);
        if (!slot->InstanceStaging.IsValid())
        {
            slot->InstanceStagingBytes = 0;
            return false;
        }
        slot->InstanceStagingBytes = stagingBytes;
    }

    return reserveScratch(*slot);
}

void MetalAccelerationStructures::RecordTlasBuild(CommandList& cmd,
                                                  TlasSlotHandle slotHandle,
                                                  BufferHandle instanceBuffer,
                                                  uint64_t instanceBufferOffset,
                                                  uint32_t instanceCount)
{
    TlasSlot* slot = FindTlasSlot(slotHandle);
    if (slot == nullptr || slot->As == nullptr || !slot->InstanceStaging.IsValid())
    {
        return;
    }
    MTL::Buffer* scratch = ResolveBuffer(m_Device, m_Scratch);
    if (scratch == nullptr)
    {
        return;
    }

    // Translate the engine's Vulkan-shaped instance records into Metal's.
    // Both are host-visible (the source is a mapped Upload buffer), so this is
    // a CPU pass over `instanceCount` 64-byte records. It writes only THIS
    // slot's staging buffer and each slot's RecordTlasBuild runs once per
    // frame, so parallel pass recording across slots stays safe — but unlike
    // the Vulkan backend this call is not purely command recording.
    const auto* source = static_cast<const TlasInstanceData*>(m_Device.MapBuffer(instanceBuffer));
    void* destination = m_Device.MapBuffer(slot->InstanceStaging);
    MTL::Buffer* staging = ResolveBuffer(m_Device, slot->InstanceStaging);
    if (source == nullptr || destination == nullptr || staging == nullptr)
    {
        return;
    }
    source = reinterpret_cast<const TlasInstanceData*>(reinterpret_cast<const uint8_t*>(source)
                                                      + instanceBufferOffset);
    const uint32_t count = std::min(instanceCount, slot->Capacity);

    if (m_Device.UsesMetal4())
    {
        auto& list = static_cast<Metal4CommandList&>(cmd);
        const uint32_t written = WriteIndirectInstances(
            source, count, static_cast<MTL::IndirectAccelerationStructureInstanceDescriptor*>(destination), *slot);
        // The TLAS reads the BLASes that this frame's builds wrote.
        list.StageBarrier(MTL::StageAccelerationStructure, MTL::StageAccelerationStructure);
        RecordBuild(cmd, slot->As, MakeTlasDescriptor(written, staging), scratch, slot->ScratchOffset,
                    slot->ScratchBytes);
        // Ray queries of later passes read the TLAS.
        list.StageBarrier(MTL::StageAccelerationStructure, kShaderStages);
        slot->BuiltOnce = true;
        return;
    }

    const std::vector<const NS::Object*> referenced = WriteIndexedInstances(
        source, count, static_cast<MTL::AccelerationStructureUserIDInstanceDescriptor*>(destination), *slot);
    auto* descriptor = static_cast<MTL::InstanceAccelerationStructureDescriptor*>(MakeTlasDescriptor(count, staging));
    if (!referenced.empty())
    {
        descriptor->setInstancedAccelerationStructures(NS::Array::array(referenced.data(), referenced.size()));
    }
    RecordBuild(cmd, slot->As, descriptor, scratch, slot->ScratchOffset, slot->ScratchBytes);
    slot->BuiltOnce = true;
}

uint32_t MetalAccelerationStructures::WriteIndirectInstances(
    const TlasInstanceData* source, uint32_t count, MTL::IndirectAccelerationStructureInstanceDescriptor* destination,
    TlasSlot& slot) const
{
    // An instance references its BLAS by resource ID. An instance whose BLAS is
    // unavailable is left out: there is no null structure to point it at.
    slot.ReferencedBlas.clear();
    uint32_t written = 0;
    for (uint32_t i = 0; i < count; ++i)
    {
        const TlasInstanceData& in = source[i];
        // GetBlasDeviceAddress returned poolIndex + 1; 0 marks an unavailable BLAS.
        const uint64_t poolIndex = in.BlasAddress - 1;
        if (in.BlasAddress == 0 || poolIndex >= m_Blas.size() || !m_Blas[poolIndex].Live ||
            m_Blas[poolIndex].As == nullptr)
        {
            continue;
        }
        MTL::IndirectAccelerationStructureInstanceDescriptor& out = destination[written++];
        WriteInstanceFields(in, out);
        out.accelerationStructureID = m_Blas[poolIndex].As->gpuResourceID();
    }
    return written;
}

std::vector<const NS::Object*> MetalAccelerationStructures::WriteIndexedInstances(
    const TlasInstanceData* source, uint32_t count, MTL::AccelerationStructureUserIDInstanceDescriptor* destination,
    TlasSlot& slot) const
{
    // Metal references a BLAS by position in the descriptor's structure array,
    // so collect exactly the BLASes this build touches and remap as we go. A
    // pool-index-parallel array would need a placeholder object for every
    // destroyed slot; compacting avoids that and keeps the array minimal.
    std::vector<const NS::Object*> referenced;
    std::unordered_map<uint64_t, uint32_t> poolIndexToArrayIndex;
    referenced.reserve(count);
    slot.ReferencedBlas.clear();
    slot.ReferencedBlas.reserve(count);

    for (uint32_t i = 0; i < count; ++i)
    {
        const TlasInstanceData& in = source[i];
        MTL::AccelerationStructureUserIDInstanceDescriptor& out = destination[i];
        WriteInstanceFields(in, out);

        out.accelerationStructureIndex = 0;
        if (in.BlasAddress == 0)
        {
            continue;  // engine marked this instance's BLAS unavailable
        }
        const auto existing = poolIndexToArrayIndex.find(in.BlasAddress);
        if (existing != poolIndexToArrayIndex.end())
        {
            out.accelerationStructureIndex = existing->second;
            continue;
        }
        // GetBlasDeviceAddress returned poolIndex + 1.
        const uint64_t poolIndex = in.BlasAddress - 1;
        if (poolIndex >= m_Blas.size() || !m_Blas[poolIndex].Live || m_Blas[poolIndex].As == nullptr)
        {
            continue;
        }
        const auto arrayIndex = static_cast<uint32_t>(referenced.size());
        referenced.push_back(m_Blas[poolIndex].As);
        slot.ReferencedBlas.push_back(static_cast<uint32_t>(poolIndex));
        poolIndexToArrayIndex.emplace(in.BlasAddress, arrayIndex);
        out.accelerationStructureIndex = arrayIndex;
    }
    return referenced;
}

bool MetalAccelerationStructures::IsTlasBuilt(TlasSlotHandle slotHandle) const
{
    const TlasSlot* slot = FindTlasSlot(slotHandle);
    return slot != nullptr && slot->BuiltOnce;
}

uint64_t MetalAccelerationStructures::GetTlasDeviceAddress(TlasSlotHandle slotHandle) const
{
    const TlasSlot* slot = FindTlasSlot(slotHandle);
    return slot != nullptr ? slot->ResourceId : 0;
}

void MetalAccelerationStructures::CollectTlasResidentResources(TlasSlotHandle slotHandle,
                                                               std::vector<MTL::Resource*>& out) const
{
    const TlasSlot* slot = FindTlasSlot(slotHandle);
    if (slot == nullptr || slot->As == nullptr)
    {
        return;
    }
    out.push_back(slot->As);
    for (const uint32_t poolIndex : slot->ReferencedBlas)
    {
        if (poolIndex < m_Blas.size() && m_Blas[poolIndex].Live && m_Blas[poolIndex].As != nullptr)
        {
            out.push_back(m_Blas[poolIndex].As);
        }
    }
}

void MetalAccelerationStructures::CollectGarbage()
{
    ++m_FrameClock;
    m_ScratchCursor = 0;  // regions are per-frame; ordering comes from Metal's
                          // hazard tracking on the single queue

    std::erase_if(m_PendingDestroy,
                  [this](PendingDestroy& pending)
                  {
                      if (m_FrameClock - pending.FrameStamp <= kDestroyMarginFrames)
                      {
                          return false;
                      }
                      ReleaseStructure(pending.As);
                      if (pending.Storage.IsValid())
                      {
                          m_Device.DestroyBuffer(pending.Storage);
                      }
                      if (pending.CompactionSlot != UINT32_MAX && m_CompactionSizeBuf.IsValid())
                      {
                          m_FreeCompactionSlots.push_back(pending.CompactionSlot);
                      }
                      return true;
                  });
}

}  // namespace Rendering
}  // namespace GameEngine
