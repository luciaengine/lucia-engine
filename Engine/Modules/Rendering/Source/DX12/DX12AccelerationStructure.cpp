#include "DX12AccelerationStructure.h"

#if defined(_WIN32) && defined(GE_RENDERING_DX12)

#include "DX12CommandList.h"
#include "DX12Device.h"
#include "DX12Mappings.h"
#include "Logger/Logger.h"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <limits>

namespace GameEngine::Rendering
{

static_assert(sizeof(TlasInstanceData) == sizeof(D3D12_RAYTRACING_INSTANCE_DESC),
              "TlasInstanceData must match D3D12_RAYTRACING_INSTANCE_DESC byte size");
static_assert(offsetof(TlasInstanceData, Transform) == offsetof(D3D12_RAYTRACING_INSTANCE_DESC, Transform),
              "TlasInstanceData::Transform offset mismatch");
static_assert(offsetof(TlasInstanceData, BlasAddress) == offsetof(D3D12_RAYTRACING_INSTANCE_DESC, AccelerationStructure),
              "TlasInstanceData::BlasAddress offset mismatch");
static_assert(kTlasInstanceFlagTriangleFacingCullDisable == D3D12_RAYTRACING_INSTANCE_FLAG_TRIANGLE_CULL_DISABLE);
static_assert(kTlasInstanceFlagForceOpaque == D3D12_RAYTRACING_INSTANCE_FLAG_FORCE_OPAQUE);
static_assert(kTlasInstanceFlagForceNonOpaque == D3D12_RAYTRACING_INSTANCE_FLAG_FORCE_NON_OPAQUE);

namespace
{
using DX12::AlignUp64;

bool CreateAsBuffer(ID3D12Device* device,
                    uint64_t sizeBytes,
                    D3D12_RESOURCE_STATES initialState,
                    Microsoft::WRL::ComPtr<ID3D12Resource>& outResource)
{
    outResource.Reset();
    if (device == nullptr || sizeBytes == 0u)
    {
        return false;
    }

    D3D12_HEAP_PROPERTIES heapProps{};
    heapProps.Type = D3D12_HEAP_TYPE_DEFAULT;

    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width = AlignUp64(sizeBytes, D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BYTE_ALIGNMENT);
    desc.Height = 1u;
    desc.DepthOrArraySize = 1u;
    desc.MipLevels = 1u;
    desc.Format = DXGI_FORMAT_UNKNOWN;
    desc.SampleDesc.Count = 1u;
    desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;

    return SUCCEEDED(device->CreateCommittedResource(
               &heapProps, D3D12_HEAP_FLAG_NONE, &desc, initialState, nullptr, IID_PPV_ARGS(&outResource))) &&
           outResource != nullptr;
}

} // namespace

DX12AccelerationStructures::DX12AccelerationStructures(DX12Device& device) : m_Device(device) {}

DX12AccelerationStructures::~DX12AccelerationStructures()
{
    Shutdown();
}

bool DX12AccelerationStructures::Initialize()
{
    ID3D12Device* base = m_Device.GetD3D12Device();
    if (base == nullptr)
    {
        return false;
    }
    return SUCCEEDED(base->QueryInterface(IID_PPV_ARGS(&m_Device5))) && m_Device5 != nullptr;
}

void DX12AccelerationStructures::Shutdown()
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    m_BlasEntries.clear();
    m_TlasSlots.clear();
    m_Retired.clear();
    m_BlasScratchBuffer.Reset();
    m_BlasScratchCapacity = 0u;
    m_BlasScratchCursor = 0u;
    m_TotalBlasBytes = 0u;
    m_LiveBlasCount = 0u;
    m_CompactedBlasCount = 0u;
    m_Device5.Reset();
}

D3D12_RAYTRACING_GEOMETRY_DESC DX12AccelerationStructures::MakeGeometryDesc(
    const BlasTriangleGeometry& geometry) const noexcept
{
    D3D12_RAYTRACING_GEOMETRY_DESC desc{};
    desc.Type = D3D12_RAYTRACING_GEOMETRY_TYPE_TRIANGLES;
    desc.Flags = D3D12_RAYTRACING_GEOMETRY_FLAG_OPAQUE;

    const uint64_t indexStride = (geometry.IndexKind == IndexType::Uint32) ? 4ull : 2ull;
    const uint64_t vertexBase = geometry.VertexAddress +
                                static_cast<uint64_t>(geometry.FirstVertex) * geometry.VertexStrideBytes;
    const uint32_t vertexCount = (geometry.MaxVertex >= geometry.FirstVertex)
                                     ? (geometry.MaxVertex - geometry.FirstVertex + 1u)
                                     : 0u;

    desc.Triangles.Transform3x4 = 0u;
    desc.Triangles.IndexFormat = (geometry.IndexKind == IndexType::Uint32) ? DXGI_FORMAT_R32_UINT : DXGI_FORMAT_R16_UINT;
    desc.Triangles.VertexFormat = DXGI_FORMAT_R32G32B32_FLOAT;
    desc.Triangles.IndexCount = geometry.IndexCount;
    desc.Triangles.VertexCount = vertexCount;
    desc.Triangles.IndexBuffer = geometry.IndexAddress + static_cast<uint64_t>(geometry.FirstIndex) * indexStride;
    desc.Triangles.VertexBuffer.StartAddress = vertexBase;
    desc.Triangles.VertexBuffer.StrideInBytes = geometry.VertexStrideBytes;
    return desc;
}

bool DX12AccelerationStructures::EnsureScratchCapacity(uint64_t requiredBytes)
{
    if (requiredBytes <= m_BlasScratchCapacity && m_BlasScratchBuffer)
    {
        return true;
    }

    const uint64_t nextCapacity = std::max<uint64_t>(
        requiredBytes,
        std::max<uint64_t>(m_BlasScratchCapacity * 2ull, 4ull * 1024ull * 1024ull));
    Microsoft::WRL::ComPtr<ID3D12Resource> newScratch;
    if (!CreateAsBuffer(m_Device5.Get(), nextCapacity, D3D12_RESOURCE_STATE_COMMON, newScratch))
    {
        return false;
    }

    if (m_BlasScratchBuffer)
    {
        m_Retired.push_back({m_CurrentFrame, m_BlasScratchCapacity, std::move(m_BlasScratchBuffer)});
    }
    m_BlasScratchBuffer = std::move(newScratch);
    m_BlasScratchCapacity = nextCapacity;
    m_BlasScratchCursor = 0u;
    return true;
}

AccelerationStructureHandle DX12AccelerationStructures::CreateBlas(const BlasTriangleGeometry& geometry)
{
    if (!m_Device5 || geometry.VertexAddress == 0u || geometry.IndexAddress == 0u ||
        geometry.VertexStrideBytes == 0u || geometry.IndexCount == 0u)
    {
        return {};
    }

    const D3D12_RAYTRACING_GEOMETRY_DESC geomDesc = MakeGeometryDesc(geometry);
    D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS inputs{};
    inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
    inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
    inputs.NumDescs = 1u;
    inputs.pGeometryDescs = &geomDesc;
    if (geometry.AllowUpdate)
    {
        inputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_UPDATE |
                       D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_BUILD;
    }
    else
    {
        inputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
        if (geometry.AllowCompaction)
        {
            inputs.Flags |= D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_COMPACTION;
        }
    }

    D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO prebuild{};
    m_Device5->GetRaytracingAccelerationStructurePrebuildInfo(&inputs, &prebuild);
    if (prebuild.ResultDataMaxSizeInBytes == 0u)
    {
        return {};
    }

    Microsoft::WRL::ComPtr<ID3D12Resource> blasResource;
    if (!CreateAsBuffer(m_Device5.Get(), prebuild.ResultDataMaxSizeInBytes,
                        D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE, blasResource))
    {
        Logger::Log::Warning("DX12AccelerationStructures: failed to allocate BLAS ({} bytes)",
                             prebuild.ResultDataMaxSizeInBytes);
        return {};
    }

    BlasEntry entry{};
    entry.Resource = std::move(blasResource);
    entry.SizeBytes = prebuild.ResultDataMaxSizeInBytes;
    entry.ScratchSizeBytes = AlignUp64(prebuild.ScratchDataSizeInBytes,
                                     D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BYTE_ALIGNMENT);
    entry.UpdateScratchSizeBytes = AlignUp64(prebuild.UpdateScratchDataSizeInBytes,
                                           D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BYTE_ALIGNMENT);
    entry.AllowUpdate = geometry.AllowUpdate;
    entry.AllowCompaction = geometry.AllowCompaction && !geometry.AllowUpdate;
    entry.Alive = true;

    std::lock_guard<std::mutex> lock(m_Mutex);
    m_BlasEntries.push_back(std::move(entry));
    m_TotalBlasBytes += prebuild.ResultDataMaxSizeInBytes;
    ++m_LiveBlasCount;
    return AccelerationStructureHandle::FromRaw(static_cast<uint32_t>(m_BlasEntries.size()));
}

bool DX12AccelerationStructures::ReserveBlasScratch(AccelerationStructureHandle blas)
{
    if (!blas.IsValid())
    {
        return false;
    }
    std::lock_guard<std::mutex> lock(m_Mutex);
    const size_t idx = static_cast<size_t>(blas.GetRaw()) - 1u;
    if (idx >= m_BlasEntries.size() || !m_BlasEntries[idx].Alive)
    {
        return false;
    }
    BlasEntry& entry = m_BlasEntries[idx];
    const uint64_t scratchNeeded = entry.Built && entry.AllowUpdate
                                       ? std::max(entry.UpdateScratchSizeBytes, static_cast<uint64_t>(256u))
                                       : std::max(entry.ScratchSizeBytes, static_cast<uint64_t>(256u));
    const uint64_t alignedOffset = AlignUp64(m_BlasScratchCursor,
                                           D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BYTE_ALIGNMENT);
    if (!EnsureScratchCapacity(alignedOffset + scratchNeeded))
    {
        return false;
    }
    entry.ReservedScratchOffset = alignedOffset;
    entry.HasReservedScratch = true;
    m_BlasScratchCursor = alignedOffset + scratchNeeded;
    return true;
}

void DX12AccelerationStructures::RecordPreBuildBarrier(CommandList& cmd)
{
    auto& dxCmd = static_cast<DX12CommandList&>(cmd);
    ID3D12GraphicsCommandList* native = dxCmd.GetNativeCommandList();
    if (native == nullptr)
    {
        return;
    }
    D3D12_RESOURCE_BARRIER uav{};
    uav.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
    uav.UAV.pResource = nullptr;
    native->ResourceBarrier(1u, &uav);
}

void DX12AccelerationStructures::RecordBlasBuild(CommandList& cmd,
                                                 AccelerationStructureHandle blas,
                                                 const BlasTriangleGeometry& geometry)
{
    const BlasBuildRequest req{blas, geometry, false};
    RecordBlasBuildBatch(cmd, std::span<const BlasBuildRequest>(&req, 1u));
}

void DX12AccelerationStructures::RecordBlasBuildBatch(CommandList& cmd,
                                                      std::span<const BlasBuildRequest> builds)
{
    if (builds.empty() || !m_Device5)
    {
        return;
    }
    auto& dxCmd = static_cast<DX12CommandList&>(cmd);
    ID3D12GraphicsCommandList* baseList = dxCmd.GetNativeCommandList();
    if (baseList == nullptr)
    {
        return;
    }
    Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList4> list4;
    if (FAILED(baseList->QueryInterface(IID_PPV_ARGS(&list4))) || !list4)
    {
        return;
    }

    std::lock_guard<std::mutex> lock(m_Mutex);
    if (!m_BlasScratchBuffer)
    {
        return;
    }
    const D3D12_GPU_VIRTUAL_ADDRESS scratchBase = m_BlasScratchBuffer->GetGPUVirtualAddress();

    for (const BlasBuildRequest& req : builds)
    {
        if (!req.Handle.IsValid())
        {
            continue;
        }
        const size_t idx = static_cast<size_t>(req.Handle.GetRaw()) - 1u;
        if (idx >= m_BlasEntries.size())
        {
            continue;
        }
        BlasEntry& entry = m_BlasEntries[idx];
        if (!entry.Alive || !entry.Resource || !entry.HasReservedScratch)
        {
            continue;
        }

        const D3D12_RAYTRACING_GEOMETRY_DESC geomDesc = MakeGeometryDesc(req.Geometry);
        D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC buildDesc{};
        buildDesc.DestAccelerationStructureData = entry.Resource->GetGPUVirtualAddress();
        buildDesc.ScratchAccelerationStructureData = scratchBase + entry.ReservedScratchOffset;
        buildDesc.Inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
        buildDesc.Inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
        buildDesc.Inputs.NumDescs = 1u;
        buildDesc.Inputs.pGeometryDescs = &geomDesc;

        const bool doUpdate = req.PreferUpdate && entry.AllowUpdate && entry.Built;
        if (entry.AllowUpdate)
        {
            buildDesc.Inputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_UPDATE |
                                     D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_BUILD;
            if (doUpdate)
            {
                buildDesc.Inputs.Flags |= D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PERFORM_UPDATE;
                buildDesc.SourceAccelerationStructureData = buildDesc.DestAccelerationStructureData;
            }
        }
        else
        {
            buildDesc.Inputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;
            if (entry.AllowCompaction)
            {
                buildDesc.Inputs.Flags |= D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_COMPACTION;
            }
        }

        const bool emitCompactionInfo = !entry.AllowUpdate && entry.AllowCompaction && !entry.Compacted;
        D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_DESC postInfoDesc{};
        if (emitCompactionInfo)
        {
            if (!entry.PostBuildInfoBuffer)
            {
                CreateAsBuffer(m_Device5.Get(), sizeof(D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_COMPACTED_SIZE_DESC),
                               D3D12_RESOURCE_STATE_COMMON, entry.PostBuildInfoBuffer);
            }
            if (!entry.PostBuildReadbackBuffer)
            {
                D3D12_HEAP_PROPERTIES rbProps{};
                rbProps.Type = D3D12_HEAP_TYPE_READBACK;
                D3D12_RESOURCE_DESC rbDesc{};
                rbDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
                rbDesc.Width = sizeof(D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_COMPACTED_SIZE_DESC);
                rbDesc.Height = 1u;
                rbDesc.DepthOrArraySize = 1u;
                rbDesc.MipLevels = 1u;
                rbDesc.Format = DXGI_FORMAT_UNKNOWN;
                rbDesc.SampleDesc.Count = 1u;
                rbDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
                m_Device5->CreateCommittedResource(&rbProps, D3D12_HEAP_FLAG_NONE, &rbDesc,
                                                   D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                   IID_PPV_ARGS(&entry.PostBuildReadbackBuffer));
            }
            if (entry.PostBuildInfoBuffer && entry.PostBuildReadbackBuffer)
            {
                postInfoDesc.DestBuffer = entry.PostBuildInfoBuffer->GetGPUVirtualAddress();
                postInfoDesc.InfoType = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_COMPACTED_SIZE;
            }
        }

        const bool hasPostInfo = (postInfoDesc.DestBuffer != 0u);
        list4->BuildRaytracingAccelerationStructure(&buildDesc, hasPostInfo ? 1u : 0u,
                                                    hasPostInfo ? &postInfoDesc : nullptr);
        if (hasPostInfo)
        {
            D3D12_RESOURCE_BARRIER toCopySrc{};
            toCopySrc.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            toCopySrc.Transition.pResource = entry.PostBuildInfoBuffer.Get();
            toCopySrc.Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
            toCopySrc.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
            toCopySrc.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            baseList->ResourceBarrier(1u, &toCopySrc);

            baseList->CopyBufferRegion(entry.PostBuildReadbackBuffer.Get(), 0u,
                                       entry.PostBuildInfoBuffer.Get(), 0u,
                                       sizeof(D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_COMPACTED_SIZE_DESC));

            D3D12_RESOURCE_BARRIER toUav{};
            toUav.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            toUav.Transition.pResource = entry.PostBuildInfoBuffer.Get();
            toUav.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
            toUav.Transition.StateAfter = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
            toUav.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
            baseList->ResourceBarrier(1u, &toUav);

            entry.PostBuildInfoFrame = m_CurrentFrame;
            entry.CompactionInfoPending = true;
            entry.CompactionScheduled = false;
        }
        entry.Built = true;
        entry.HasReservedScratch = false;
    }
}

uint64_t DX12AccelerationStructures::GetBlasDeviceAddress(AccelerationStructureHandle blas) const
{
    if (!blas.IsValid())
    {
        return 0u;
    }
    std::lock_guard<std::mutex> lock(m_Mutex);
    const size_t idx = static_cast<size_t>(blas.GetRaw()) - 1u;
    if (idx >= m_BlasEntries.size() || !m_BlasEntries[idx].Alive)
    {
        return 0u;
    }
    const BlasEntry& entry = m_BlasEntries[idx];
    ID3D12Resource* res = entry.CompactedResource ? entry.CompactedResource.Get() : entry.Resource.Get();
    return res ? res->GetGPUVirtualAddress() : 0u;
}

void DX12AccelerationStructures::DestroyBlas(AccelerationStructureHandle blas)
{
    if (!blas.IsValid())
    {
        return;
    }
    std::lock_guard<std::mutex> lock(m_Mutex);
    const size_t idx = static_cast<size_t>(blas.GetRaw()) - 1u;
    if (idx >= m_BlasEntries.size() || !m_BlasEntries[idx].Alive)
    {
        return;
    }
    BlasEntry& entry = m_BlasEntries[idx];
    if (entry.Resource)
    {
        m_Retired.push_back({m_CurrentFrame, entry.SizeBytes, std::move(entry.Resource)});
    }
    if (entry.CompactedResource)
    {
        m_Retired.push_back({m_CurrentFrame, 0u, std::move(entry.CompactedResource)});
    }
    if (entry.PostBuildInfoBuffer)
    {
        m_Retired.push_back({m_CurrentFrame, 0u, std::move(entry.PostBuildInfoBuffer)});
    }
    if (entry.PostBuildReadbackBuffer)
    {
        m_Retired.push_back({m_CurrentFrame, 0u, std::move(entry.PostBuildReadbackBuffer)});
    }
    m_TotalBlasBytes = (m_TotalBlasBytes >= entry.SizeBytes) ? (m_TotalBlasBytes - entry.SizeBytes) : 0u;
    if (m_LiveBlasCount > 0u)
    {
        --m_LiveBlasCount;
    }
    entry.Alive = false;
    entry.Built = false;
    entry.HasReservedScratch = false;
}

uint64_t DX12AccelerationStructures::ReleaseAllStructures()
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    uint64_t queuedBytes = 0u;
    for (BlasEntry& entry : m_BlasEntries)
    {
        if (entry.Resource)
        {
            queuedBytes += entry.SizeBytes;
            m_Retired.push_back({m_CurrentFrame, entry.SizeBytes, std::move(entry.Resource)});
        }
        if (entry.CompactedResource)
        {
            m_Retired.push_back({m_CurrentFrame, 0u, std::move(entry.CompactedResource)});
        }
        if (entry.PostBuildInfoBuffer)
        {
            m_Retired.push_back({m_CurrentFrame, 0u, std::move(entry.PostBuildInfoBuffer)});
        }
    }
    m_BlasEntries.clear();
    if (m_BlasScratchBuffer)
    {
        queuedBytes += m_BlasScratchCapacity;
        m_Retired.push_back({m_CurrentFrame, m_BlasScratchCapacity, std::move(m_BlasScratchBuffer)});
    }
    m_BlasScratchCapacity = 0u;
    m_BlasScratchCursor = 0u;
    m_TotalBlasBytes = 0u;
    m_LiveBlasCount = 0u;
    return queuedBytes;
}

TlasSlotHandle DX12AccelerationStructures::AcquireTlasSlot(const char* debugName)
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    TlasEntry entry{};
    entry.Alive = true;
    if (debugName != nullptr)
    {
        entry.DebugName = debugName;
    }
    m_TlasSlots.push_back(std::move(entry));
    return TlasSlotHandle::FromRaw(static_cast<uint32_t>(m_TlasSlots.size()));
}

void DX12AccelerationStructures::ReleaseTlasSlot(TlasSlotHandle slot)
{
    if (!slot.IsValid())
    {
        return;
    }
    std::lock_guard<std::mutex> lock(m_Mutex);
    const size_t idx = static_cast<size_t>(slot.GetRaw()) - 1u;
    if (idx >= m_TlasSlots.size() || !m_TlasSlots[idx].Alive)
    {
        return;
    }
    TlasEntry& entry = m_TlasSlots[idx];
    if (entry.Resource)
    {
        m_Retired.push_back({m_CurrentFrame, entry.ResultBytes, std::move(entry.Resource)});
    }
    if (entry.Scratch)
    {
        m_Retired.push_back({m_CurrentFrame, entry.ScratchBytes, std::move(entry.Scratch)});
    }
    entry.Alive = false;
    entry.Built = false;
    entry.Capacity = 0u;
}

bool DX12AccelerationStructures::PrepareTlas(TlasSlotHandle slot, uint32_t instanceCount)
{
    if (!slot.IsValid() || !m_Device5)
    {
        return false;
    }
    std::lock_guard<std::mutex> lock(m_Mutex);
    const size_t idx = static_cast<size_t>(slot.GetRaw()) - 1u;
    if (idx >= m_TlasSlots.size() || !m_TlasSlots[idx].Alive)
    {
        return false;
    }
    TlasEntry& entry = m_TlasSlots[idx];
    const uint32_t targetCount = std::max(1u, instanceCount);
    if (entry.Resource && entry.Scratch && entry.Capacity >= targetCount)
    {
        return true;
    }

    D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS inputs{};
    inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL;
    inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
    inputs.NumDescs = targetCount;
    inputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;

    D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO prebuild{};
    m_Device5->GetRaytracingAccelerationStructurePrebuildInfo(&inputs, &prebuild);

    Microsoft::WRL::ComPtr<ID3D12Resource> newRes;
    Microsoft::WRL::ComPtr<ID3D12Resource> newScratch;
    if (!CreateAsBuffer(m_Device5.Get(), std::max<uint64_t>(prebuild.ResultDataMaxSizeInBytes, 256u),
                        D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE, newRes) ||
        !CreateAsBuffer(m_Device5.Get(), std::max<uint64_t>(prebuild.ScratchDataSizeInBytes, 256u),
                        D3D12_RESOURCE_STATE_COMMON, newScratch))
    {
        return false;
    }

    if (entry.Resource)
    {
        m_Retired.push_back({m_CurrentFrame, entry.ResultBytes, std::move(entry.Resource)});
    }
    if (entry.Scratch)
    {
        m_Retired.push_back({m_CurrentFrame, entry.ScratchBytes, std::move(entry.Scratch)});
    }

    entry.Resource = std::move(newRes);
    entry.Scratch = std::move(newScratch);
    entry.ResultBytes = prebuild.ResultDataMaxSizeInBytes;
    entry.ScratchBytes = prebuild.ScratchDataSizeInBytes;
    entry.Capacity = targetCount;
    entry.Built = false;
    return true;
}

void DX12AccelerationStructures::RecordTlasBuild(CommandList& cmd,
                                                 TlasSlotHandle slot,
                                                 BufferHandle instanceBuffer,
                                                 uint64_t instanceBufferOffset,
                                                 uint32_t instanceCount)
{
    if (!slot.IsValid() || !m_Device5)
    {
        return;
    }
    auto& dxCmd = static_cast<DX12CommandList&>(cmd);
    ID3D12GraphicsCommandList* baseList = dxCmd.GetNativeCommandList();
    DX12BufferObject* instBuf = m_Device.GetBufferObject(instanceBuffer);
    if (baseList == nullptr || instBuf == nullptr || !instBuf->Resource)
    {
        return;
    }

    Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList4> list4;
    if (FAILED(baseList->QueryInterface(IID_PPV_ARGS(&list4))) || !list4)
    {
        return;
    }

    std::lock_guard<std::mutex> lock(m_Mutex);
    const size_t idx = static_cast<size_t>(slot.GetRaw()) - 1u;
    if (idx >= m_TlasSlots.size() || !m_TlasSlots[idx].Alive)
    {
        return;
    }
    TlasEntry& entry = m_TlasSlots[idx];
    if (!entry.Resource || !entry.Scratch || instanceCount > entry.Capacity)
    {
        return;
    }

    // Order prior BLAS builds before TLAS build.
    D3D12_RESOURCE_BARRIER preBarrier{};
    preBarrier.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
    preBarrier.UAV.pResource = nullptr;
    baseList->ResourceBarrier(1u, &preBarrier);

    D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC buildDesc{};
    buildDesc.DestAccelerationStructureData = entry.Resource->GetGPUVirtualAddress();
    buildDesc.ScratchAccelerationStructureData = entry.Scratch->GetGPUVirtualAddress();
    buildDesc.Inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL;
    buildDesc.Inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
    buildDesc.Inputs.NumDescs = instanceCount;
    buildDesc.Inputs.InstanceDescs = instBuf->Resource->GetGPUVirtualAddress() + instanceBufferOffset;
    buildDesc.Inputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_TRACE;

    list4->BuildRaytracingAccelerationStructure(&buildDesc, 0u, nullptr);

    // Order TLAS build before ray-query / TraceRays consumers.
    D3D12_RESOURCE_BARRIER postBarrier{};
    postBarrier.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
    postBarrier.UAV.pResource = entry.Resource.Get();
    baseList->ResourceBarrier(1u, &postBarrier);

    entry.Built = true;
}

bool DX12AccelerationStructures::IsTlasBuilt(TlasSlotHandle slot) const
{
    if (!slot.IsValid())
    {
        return false;
    }
    std::lock_guard<std::mutex> lock(m_Mutex);
    const size_t idx = static_cast<size_t>(slot.GetRaw()) - 1u;
    return idx < m_TlasSlots.size() && m_TlasSlots[idx].Alive && m_TlasSlots[idx].Built;
}

uint64_t DX12AccelerationStructures::GetTlasDeviceAddress(TlasSlotHandle slot) const
{
    if (!slot.IsValid())
    {
        return 0u;
    }
    std::lock_guard<std::mutex> lock(m_Mutex);
    const size_t idx = static_cast<size_t>(slot.GetRaw()) - 1u;
    if (idx >= m_TlasSlots.size() || !m_TlasSlots[idx].Alive || !m_TlasSlots[idx].Resource)
    {
        return 0u;
    }
    return m_TlasSlots[idx].Resource->GetGPUVirtualAddress();
}

void DX12AccelerationStructures::CollectGarbage()
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    ++m_CurrentFrame;
    m_BlasScratchCursor = 0u;

    const uint64_t safeMargin = static_cast<uint64_t>(m_Device.GetFramesInFlight()) + 1ull;
    if (m_CurrentFrame <= safeMargin)
    {
        return;
    }
    const uint64_t reclaimCutoff = m_CurrentFrame - safeMargin;
    size_t write = 0u;
    for (size_t read = 0u; read < m_Retired.size(); ++read)
    {
        if (m_Retired[read].RetireFrame > reclaimCutoff)
        {
            if (write != read)
            {
                m_Retired[write] = std::move(m_Retired[read]);
            }
            ++write;
        }
    }
    m_Retired.resize(write);
}

uint64_t DX12AccelerationStructures::GetTotalBlasMemoryBytes() const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_TotalBlasBytes;
}

uint32_t DX12AccelerationStructures::GetLiveBlasCount() const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_LiveBlasCount;
}

void DX12AccelerationStructures::PreparePendingCompactions(std::vector<BlasCompactionOp>& outOps)
{
    outOps.clear();
    if (!m_Device5)
    {
        return;
    }
    std::lock_guard<std::mutex> lock(m_Mutex);
    const uint64_t safeMargin = static_cast<uint64_t>(m_Device.GetFramesInFlight()) + 1ull;
    if (m_CurrentFrame < safeMargin)
    {
        return;
    }

    for (size_t i = 0u; i < m_BlasEntries.size(); ++i)
    {
        BlasEntry& entry = m_BlasEntries[i];
        if (!entry.Alive || !entry.CompactionInfoPending || entry.Compacted || entry.CompactionScheduled ||
            !entry.PostBuildReadbackBuffer || !entry.Resource)
        {
            continue;
        }
        if (m_CurrentFrame < entry.PostBuildInfoFrame + safeMargin)
        {
            continue;
        }

        D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_COMPACTED_SIZE_DESC sizeDesc{};
        void* mapped = nullptr;
        const D3D12_RANGE readRange{0u, sizeof(sizeDesc)};
        if (FAILED(entry.PostBuildReadbackBuffer->Map(0u, &readRange, &mapped)) || mapped == nullptr)
        {
            continue;
        }
        std::memcpy(&sizeDesc, mapped, sizeof(sizeDesc));
        const D3D12_RANGE emptyWrite{0u, 0u};
        entry.PostBuildReadbackBuffer->Unmap(0u, &emptyWrite);

        entry.CompactionInfoPending = false;
        const uint64_t compactedBytes = AlignUp64(sizeDesc.CompactedSizeInBytes,
                                                D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BYTE_ALIGNMENT);
        if (compactedBytes == 0u || compactedBytes >= entry.SizeBytes)
        {
            continue;
        }

        Microsoft::WRL::ComPtr<ID3D12Resource> compactedRes;
        if (!CreateAsBuffer(m_Device5.Get(), compactedBytes,
                            D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE, compactedRes))
        {
            continue;
        }

        entry.CompactedResource = std::move(compactedRes);
        entry.CompactionScheduled = true;

        BlasCompactionOp op{};
        op.Handle = AccelerationStructureHandle::FromRaw(static_cast<uint32_t>(i + 1u));
        op.SrcNative = entry.Resource->GetGPUVirtualAddress();
        op.DstNative = entry.CompactedResource->GetGPUVirtualAddress();
        op.CompactedSizeBytes = compactedBytes;
        outOps.push_back(op);
    }
}

void DX12AccelerationStructures::RecordBlasCompactions(CommandList& cmd,
                                                       std::span<const BlasCompactionOp> ops)
{
    if (ops.empty() || !m_Device5)
    {
        return;
    }
    auto& dxCmd = static_cast<DX12CommandList&>(cmd);
    ID3D12GraphicsCommandList* baseList = dxCmd.GetNativeCommandList();
    if (baseList == nullptr)
    {
        return;
    }
    Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList4> list4;
    if (FAILED(baseList->QueryInterface(IID_PPV_ARGS(&list4))) || !list4)
    {
        return;
    }

    std::lock_guard<std::mutex> lock(m_Mutex);
    for (const BlasCompactionOp& op : ops)
    {
        if (op.SrcNative == 0u || op.DstNative == 0u)
        {
            continue;
        }
        list4->CopyRaytracingAccelerationStructure(
            op.DstNative, op.SrcNative, D3D12_RAYTRACING_ACCELERATION_STRUCTURE_COPY_MODE_COMPACT);

        if (!op.Handle.IsValid())
        {
            continue;
        }
        const size_t idx = static_cast<size_t>(op.Handle.GetRaw()) - 1u;
        if (idx >= m_BlasEntries.size() || !m_BlasEntries[idx].Alive)
        {
            continue;
        }
        BlasEntry& entry = m_BlasEntries[idx];
        if (!entry.CompactedResource)
        {
            continue;
        }
        if (entry.Resource)
        {
            m_Retired.push_back({m_CurrentFrame, entry.SizeBytes, std::move(entry.Resource)});
        }
        if (entry.PostBuildInfoBuffer)
        {
            m_Retired.push_back({m_CurrentFrame, 0u, std::move(entry.PostBuildInfoBuffer)});
        }
        if (entry.PostBuildReadbackBuffer)
        {
            m_Retired.push_back({m_CurrentFrame, 0u, std::move(entry.PostBuildReadbackBuffer)});
        }
        m_TotalBlasBytes = (m_TotalBlasBytes >= entry.SizeBytes) ? (m_TotalBlasBytes - entry.SizeBytes) : 0u;
        entry.Resource = std::move(entry.CompactedResource);
        entry.SizeBytes = op.CompactedSizeBytes;
        m_TotalBlasBytes += entry.SizeBytes;
        entry.CompactionScheduled = false;
        entry.Compacted = true;
        ++m_CompactedBlasCount;
    }
}

uint32_t DX12AccelerationStructures::GetCompactedBlasCount() const
{
    std::lock_guard<std::mutex> lock(m_Mutex);
    return m_CompactedBlasCount;
}

bool DX12AccelerationStructures::WriteTlasSrvDescriptor(TlasSlotHandle slot,
                                                        D3D12_CPU_DESCRIPTOR_HANDLE dstHandle) const
{
    const uint64_t address = GetTlasDeviceAddress(slot);
    if (address == 0u || !m_Device5)
    {
        return false;
    }
    D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
    srv.ViewDimension = D3D12_SRV_DIMENSION_RAYTRACING_ACCELERATION_STRUCTURE;
    srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srv.RaytracingAccelerationStructure.Location = address;
    m_Device5->CreateShaderResourceView(nullptr, &srv, dstHandle);
    return true;
}

} // namespace GameEngine::Rendering

#endif // defined(_WIN32) && defined(GE_RENDERING_DX12)
