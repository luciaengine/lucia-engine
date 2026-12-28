#include "Engine/Rendering/SceneAccelerationStructureService.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <utility>

#include "Engine/Rendering/DDGIEmissive.h"
#include "Engine/Rendering/Material.h"
#include "Engine/Rendering/MaterialSystem.h"
#include "Engine/Rendering/RenderOrigin.h"
#include "Logger/Logger.h"
#include "Mathematics/Interpolation.h"
#include "Rendering/Core/Device.h"
#include "Rendering/Core/GPUScene.h"
#include "Rendering/Core/PassPhase.h"
#include "Rendering/Geometry/VertexAttributeFlags.h"
#include "Types/ColorUtils.h"
#include "Types/FlatSet.h"
#include "Types/StringId.h"

namespace GameEngine::Engine::Renderer
{

namespace
{

// Sweep budget: BLAS creations per frame. Small enough to bound the per-frame
// scratch batch (and its growth churn) during streaming scene loads; a
// Synty-scale scene (~900 uniques) completes in a handful of frames. Carried
// verbatim from RTShadowMaskService's original constant.
constexpr size_t kMaxBlasBuildsPerFrame = 128;

// Byte offset of UV0 inside the interleaved core vertex (binding 0), per
// VertexLayoutBuilder's layout: position (vec3) then, if present, normal
// (vec3), then UV0. Position always leads, which is why it needs no
// equivalent; UV0's offset is the one that moves with the flags. Consumed by
// DDGI's hardware trace kernel, which fetches the hit triangle's UVs by device
// address and has no vertex-input stage to lay them out for it.
uint32_t CoreVertexUV0Offset(Rendering::VertexAttributeFlags flags)
{
    using Rendering::VertexAttributeFlags;
    if ((flags & VertexAttributeFlags::HasUV0) == VertexAttributeFlags::None)
        return SceneAccelerationStructureService::kNoUV0Offset;
    constexpr uint32_t kVec3Bytes = 3u * sizeof(float);
    uint32_t offset = kVec3Bytes;  // past position
    if ((flags & VertexAttributeFlags::HasNormal) != VertexAttributeFlags::None)
        offset += kVec3Bytes;
    return offset;
}

uint32_t CoreVertexNormalOffset(Rendering::VertexAttributeFlags flags)
{
    using Rendering::VertexAttributeFlags;
    if ((flags & VertexAttributeFlags::HasNormal) == VertexAttributeFlags::None)
        return SceneAccelerationStructureService::kNoNormalOffset;
    return 3u * sizeof(float);  // immediately follows vec3 position
}

// Pool purge: consecutive BeginFrames with no consumer holding a channel
// before every BLAS and the scratch are released. Frame-based so it shares the
// clock every other deferred margin here uses. 900 frames is 15 s at 60 fps
// and ~4 s at a 240 fps editor — far past any A/B toggle of a consumer, so
// toggling never thrashes a purge + cold-rebuild cycle, while an abandoned
// pool still returns its VRAM within seconds.
constexpr uint64_t kUnclaimedFramesBeforePurge = 900;

// Debug override for exercising the purge without waiting out the threshold
// (runtime smoke, purge-path bisection). Never ship a tiny value: the constant
// above is the shipped behavior.
uint64_t UnclaimedFramesBeforePurge()
{
    static const uint64_t s_Threshold = []
    {
        if (const char* v = std::getenv("GE_SCENE_AS_PURGE_FRAMES"))
        {
            const unsigned long long parsed = std::strtoull(v, nullptr, 10);
            if (parsed > 0)
                return static_cast<uint64_t>(parsed);
        }
        return kUnclaimedFramesBeforePurge;
    }();
    return s_Threshold;
}

}  // namespace

SceneAccelerationStructureService::SceneAccelerationStructureService(
    Rendering::IDevice* device, Rendering::MeshGPURegistry* meshRegistry,
    Rendering::GPUScene* gpuScene)
    : m_Device(device), m_MeshRegistry(meshRegistry), m_GpuScene(gpuScene)
{
    m_Backend = m_Device ? m_Device->GetAccelerationStructureBackend() : nullptr;
    if (m_MeshRegistry)
    {
        // A callback can run under the registry lock on a worker. Reconcile
        // released rows on the render thread before the next scene sweep.
        m_ReloadSubscription = m_MeshRegistry->SubscribeReload(
            [this](const GameEngine::GUID& /*assetGuid*/)
            { m_ReloadPending.store(true, std::memory_order_relaxed); });
    }
}

SceneAccelerationStructureService::~SceneAccelerationStructureService()
{
    if (m_MeshGeometryBuffer.IsValid() && m_Device)
        m_Device->DestroyBuffer(m_MeshGeometryBuffer);
    if (m_Device)
        for (const RetiredBuffer& r : m_RetiredMeshGeometryBuffers)
            m_Device->DestroyBuffer(r.Buffer);
    // BLAS/TLAS objects are backend-owned; the device tears the backend down.
}

uint32_t SceneAccelerationStructureService::GetBlasCount() const
{
    return static_cast<uint32_t>(m_BlasByMeshIndex.size());
}

uint64_t SceneAccelerationStructureService::GetLiveBlasMemoryBytes() const
{
    return m_Backend ? m_Backend->GetTotalBlasMemoryBytes() : 0u;
}

SceneAccelerationStructureService::BlasSourceKey SceneAccelerationStructureService::MakeSourceKey(
    const Rendering::MeshGPUEntry& entry)
{
    BlasSourceKey k{};
    k.ContentHash      = entry.contentHash;
    k.CoreOffsetBytes  = entry.coreSubAlloc.Offset;
    k.IndexOffsetBytes = entry.indexSubAlloc.Offset;
    k.BucketKey        = static_cast<uint32_t>(entry.bucketKey);
    k.CorePoolIndex    = entry.corePoolIndex;
    k.IndexPoolIndex   = entry.indexPoolIndex;
    k.UV1PoolIndex     = entry.uv1PoolIndex;
    k.UV1OffsetBytes   = entry.uv1SubAlloc.Offset;
    k.VertexOffset     = entry.vertexOffset;
    k.FirstIndex       = entry.firstIndex;
    k.IndexCount       = entry.indexCount;
    k.IndexKind        = entry.indexType;
    return k;
}

namespace
{
SceneAccelerationStructureService::MeshGeometryDescGPU MakeGeometryDescGPU(
    const Rendering::BlasTriangleGeometry& g, uint32_t uv0OffsetBytes, uint32_t normalOffsetBytes,
    uint64_t uv1Address)
{
    SceneAccelerationStructureService::MeshGeometryDescGPU desc{};
    desc.VertexAddress     = g.VertexAddress;
    desc.IndexAddress      = g.IndexAddress;
    desc.VertexStrideBytes = g.VertexStrideBytes;
    desc.FirstVertex       = g.FirstVertex;
    desc.FirstIndex        = g.FirstIndex;
    desc.IndexKind         = static_cast<uint32_t>(g.IndexKind);
    desc.UV0OffsetBytes    = uv0OffsetBytes;
    desc.NormalOffsetBytes = normalOffsetBytes;
    desc.UV1Address        = uv1Address;
    return desc;
}

}  // namespace

bool SceneAccelerationStructureService::SameBlasTopology(const BlasSourceKey& a, const BlasSourceKey& b)
{
    return a.BucketKey == b.BucketKey &&
           a.IndexPoolIndex == b.IndexPoolIndex &&
           a.IndexOffsetBytes == b.IndexOffsetBytes &&
           a.FirstIndex == b.FirstIndex &&
           a.IndexCount == b.IndexCount &&
           a.IndexKind == b.IndexKind;
}

uint32_t SceneAccelerationStructureService::BlasIndexOf(uint32_t gpuMeshIndex) const
{
    const uint32_t* source = m_SourceOfDerivedRow.Find(gpuMeshIndex);
    return source != nullptr ? *source : gpuMeshIndex;
}

void SceneAccelerationStructureService::SweepRegistryForNewBlas()
{
    std::swap(m_LastSweepSourceOfDerivedRow, m_SourceOfDerivedRow);
    m_SourceOfDerivedRow.Clear();
    m_MeshRegistry->ForEachDerivedRowSource([this](uint32_t derived, uint32_t source)
                                            { m_SourceOfDerivedRow.InsertOrAssign(derived, source); });
    // A released derived row frees its mesh row, which another mesh can take: that mesh gets its own geometry row.
    for (const auto& [derived, source] : m_LastSweepSourceOfDerivedRow)
    {
        if (m_SourceOfDerivedRow.Find(derived) != nullptr)
            continue;
        m_AttributeRows.erase(derived);
        m_MeshGeometryPublished.erase(derived);
    }
    // A derived row's geometry row is its source's, once the source's BLAS is ready.
    for (const auto& [derived, source] : m_SourceOfDerivedRow)
    {
        const auto blas = m_BlasByMeshIndex.find(source);
        if (blas == m_BlasByMeshIndex.end() || !blas->second.Ready)
            continue;
        const MeshGeometryDescGPU row = MakeGeometryDescGPU(
            blas->second.Geometry, blas->second.UV0OffsetBytes, blas->second.NormalOffsetBytes, blas->second.UV1Address);
        auto [it, inserted] = m_AttributeRows.try_emplace(derived, row);
        if (!inserted && std::memcmp(&it->second, &row, sizeof(row)) != 0)
        {
            it->second = row;
            m_MeshGeometryPublished.erase(derived);
        }
    }
    size_t created = 0;
    FlatSet<uint32_t> seenMeshIndices;
    m_MeshRegistry->ForEachEntry(
        [&](const Rendering::MeshGPUEntry& entry)
        {
            if (entry.gpuMeshIndex == ~0u ||
                m_SourceOfDerivedRow.Find(entry.gpuMeshIndex) != nullptr)
                return;
            seenMeshIndices.Insert(entry.gpuMeshIndex);
            const BlasSourceKey source = MakeSourceKey(entry);
            const auto existing        = m_BlasByMeshIndex.find(entry.gpuMeshIndex);
            if (existing != m_BlasByMeshIndex.end())
            {
                if (existing->second.Source == source)
                    return;
                if (SameBlasTopology(existing->second.Source, source) && existing->second.Ready)
                {
                    if (existing->second.Geometry.AllowUpdate)
                    {
                        const uint32_t coreStrideBytes = m_MeshRegistry->GetEntryCoreStrideBytes(entry);
                        Rendering::MeshGPUEntryBindings bindings{};
                        const uint64_t localVertexCount =
                            coreStrideBytes > 0 ? (entry.coreSubAlloc.Size / coreStrideBytes) : 0u;
                        const uint64_t vertexAddr =
                            (coreStrideBytes > 0 && m_MeshRegistry->TryGetDrawableBindings(entry, bindings))
                                ? m_Device->GetBufferDeviceAddress(bindings.coreVB)
                                : 0u;
                        if (vertexAddr != 0u && localVertexCount > 0u &&
                            existing->second.Geometry.VertexStrideBytes == coreStrideBytes &&
                            (existing->second.Geometry.MaxVertex - existing->second.Geometry.FirstVertex + 1u) ==
                                static_cast<uint32_t>(localVertexCount))
                        {
                            existing->second.Geometry.VertexAddress = vertexAddr;
                            existing->second.Geometry.FirstVertex = entry.vertexOffset;
                            existing->second.Geometry.MaxVertex =
                                entry.vertexOffset + static_cast<uint32_t>(localVertexCount) - 1u;
                            existing->second.UV1Address = m_MeshRegistry->GetEntryUV1Address(entry, bindings);
                            existing->second.Source = source;
                            existing->second.NeedsUpdate = true;
                            m_MeshGeometryPublished.erase(entry.gpuMeshIndex);
                            m_BlasUpdatedInPlaceThisFrame = true;
                            return;
                        }
                    }
                    else if (const uint32_t coreStrideBytes = m_MeshRegistry->GetEntryCoreStrideBytes(entry);
                             coreStrideBytes > 0u)
                    {
                        RegisterDynamicBlasSource(
                            entry.gpuMeshIndex,
                            static_cast<uint32_t>(entry.coreSubAlloc.Size / coreStrideBytes),
                            entry.indexCount);
                    }
                }
                // Drop stale BLAS and rebuild cleanly when topology or update mode changed.
                m_Backend->DestroyBlas(existing->second.Handle);
                m_BlasByMeshIndex.erase(existing);
                m_MeshGeometryPublished.erase(entry.gpuMeshIndex);
                ++m_RebuiltStaleBlas;
            }
            if (created >= kMaxBlasBuildsPerFrame)
                return;
            // Prototype exclusion (carried from the original shadow-mask
            // lane): skinned buckets carry bind-pose geometry only. A
            // bind-pose BLAS is worse than the enumerated no-BLAS diff.
            // The mesh still gets an ATTRIBUTE row (m_AttributeRows):
            // DDGI's per-instance skinned BLASes hit-shade through the
            // geometry table by meshIndex, and a zero row is a raw
            // device-address dereference of 0.
            if ((entry.vertexFlags & Rendering::VertexAttributeFlags::Skinned)
                != Rendering::VertexAttributeFlags::None)
            {
                const uint32_t skinnedStride = m_MeshRegistry->GetEntryCoreStrideBytes(entry);
                Rendering::MeshGPUEntryBindings skinnedBindings{};
                if (skinnedStride < 12u ||
                    !m_MeshRegistry->TryGetDrawableBindings(entry, skinnedBindings))
                    return;
                MeshGeometryDescGPU row{};
                row.VertexAddress     = m_Device->GetBufferDeviceAddress(skinnedBindings.coreVB);
                row.IndexAddress      = m_Device->GetBufferDeviceAddress(skinnedBindings.indexBuffer);
                row.VertexStrideBytes = skinnedStride;
                row.FirstVertex       = entry.vertexOffset;
                row.FirstIndex        = entry.firstIndex;
                row.IndexKind         = entry.indexType;
                row.UV0OffsetBytes    = CoreVertexUV0Offset(entry.vertexFlags);
                row.NormalOffsetBytes = CoreVertexNormalOffset(entry.vertexFlags);
                row.UV1Address        = m_MeshRegistry->GetEntryUV1Address(entry, skinnedBindings);
                if (row.VertexAddress == 0 || row.IndexAddress == 0)
                    return;
                auto [it, inserted] = m_AttributeRows.try_emplace(entry.gpuMeshIndex, row);
                if (!inserted && std::memcmp(&it->second, &row, sizeof(row)) != 0)
                {
                    it->second = row;
                    m_MeshGeometryPublished.erase(entry.gpuMeshIndex);
                }
                return;
            }
            if (entry.indexCount < 3u
                || entry.topology != Rendering::PrimitiveTopology::TriangleList)
                return;

            const uint32_t coreStrideBytes = m_MeshRegistry->GetEntryCoreStrideBytes(entry);
            if (coreStrideBytes == 0)
                return;
            Rendering::MeshGPUEntryBindings bindings{};
            if (!m_MeshRegistry->TryGetDrawableBindings(entry, bindings))
                return;  // Not drawable yet; the next sweep re-tries it.

            Rendering::BlasTriangleGeometry g{};
            g.VertexAddress     = m_Device->GetBufferDeviceAddress(bindings.coreVB);
            g.VertexStrideBytes = coreStrideBytes;
            g.FirstVertex       = entry.vertexOffset;
            const uint64_t localVertexCount = entry.coreSubAlloc.Size / coreStrideBytes;
            if (localVertexCount == 0)
                return;
            g.MaxVertex    = entry.vertexOffset + static_cast<uint32_t>(localVertexCount) - 1u;
            g.IndexAddress = m_Device->GetBufferDeviceAddress(bindings.indexBuffer);
            g.FirstIndex   = entry.firstIndex;  // LOD0 only (documented residual)
            g.IndexCount   = entry.indexCount;
            g.IndexKind    = static_cast<Rendering::IndexType>(entry.indexType);
            g.AllowUpdate  = (m_DynamicBlasSources.Find(entry.gpuMeshIndex) != nullptr);
            g.AllowCompaction = !g.AllowUpdate;
            if (g.VertexAddress == 0 || g.IndexAddress == 0)
                return;
            // Geometry sanity tripwire (fail-visible): a torn or corrupt
            // entry must never reach the driver's BVH builder.
            if (g.IndexCount > 50000000u || g.VertexStrideBytes < 12u
                || g.VertexStrideBytes > 512u || localVertexCount > (1u << 24))
            {
                if (!m_WarnedDegenerate)
                {
                    m_WarnedDegenerate = true;
                    Logger::Log::Warning(
                        "SceneAS: skipped implausible BLAS geometry (gpuMeshIndex {}: {} "
                        "indices, stride {}, {} vertices) — first occurrence, further skips "
                        "counted silently",
                        entry.gpuMeshIndex, g.IndexCount, g.VertexStrideBytes, localVertexCount);
                }
                ++m_SkippedDegenerate;
                return;
            }

            const Rendering::AccelerationStructureHandle handle = m_Backend->CreateBlas(g);
            if (!handle.IsValid())
            {
                Logger::Log::Warning("SceneAS: BLAS creation failed for gpuMeshIndex {} ({} indices)",
                                     entry.gpuMeshIndex, entry.indexCount);
                return;
            }
            MeshBlas blas;
            blas.UV0OffsetBytes    = CoreVertexUV0Offset(entry.vertexFlags);
            blas.NormalOffsetBytes = CoreVertexNormalOffset(entry.vertexFlags);
            blas.UV1Address        = m_MeshRegistry->GetEntryUV1Address(entry, bindings);
            blas.Handle   = handle;
            blas.Address  = m_Backend->GetBlasDeviceAddress(handle);
            blas.Ready    = false;
            blas.Geometry = g;
            blas.Source   = source;
            m_BlasByMeshIndex.emplace(entry.gpuMeshIndex, std::move(blas));
            ++created;
        });

    // Drop BLASes and geometry rows whose registry entries (for example retired ClusterFine pages)
    // are absent from the active registry so deferred GPU destruction reclaims them.
    std::erase_if(m_BlasByMeshIndex, [&](const auto& pair)
    {
        if (seenMeshIndices.Contains(pair.first))
            return false;
        m_Backend->DestroyBlas(pair.second.Handle);
        m_AttributeRows.erase(pair.first);
        m_MeshGeometryPublished.erase(pair.first);
        return true;
    });
}

bool SceneAccelerationStructureService::ConfirmExecutedBuilds()
{
    // Drain confirmations from builds recorded (and provably executed) by a
    // PREVIOUS frame's consumer exec lambda. Render-thread-only mutation of
    // Ready — see BuildConfirmToken's doc for why this cannot happen inside
    // the exec lambda itself.
    bool anyBecameReady = false;
    std::erase_if(m_PendingConfirmTokens,
                  [&](const std::shared_ptr<BuildConfirmToken>& token)
                  {
                      if (!token->m_Executed.load(std::memory_order_acquire))
                          return false;
                      for (uint32_t meshIndex : token->m_MeshIndexes)
                      {
                          auto it = m_BlasByMeshIndex.find(meshIndex);
                          if (it != m_BlasByMeshIndex.end())
                          {
                              it->second.Ready = true;
                              anyBecameReady   = true;
                          }
                      }
                      return true;
                  });

    if (m_ReloadPending.exchange(false, std::memory_order_relaxed))
    {
        // A brush replaces a few mesh rows. Rebuilding every unrelated static
        // BLAS here stalls the GPU and leaves large scenes incomplete for frames.
        // Row numbers alone are unsafe because freed slots can be reused.
        FlatSet<uint32_t> retained;
        Rendering::MeshGPURegistry::TableScope scope(*m_MeshRegistry);
        m_MeshRegistry->ForEachEntry([&](const Rendering::MeshGPUEntry& entry)
        {
            const auto found = m_BlasByMeshIndex.find(entry.gpuMeshIndex);
            if (found == m_BlasByMeshIndex.end() || entry.contentHash == 0 ||
                entry.topology != Rendering::PrimitiveTopology::TriangleList ||
                (entry.vertexFlags & Rendering::VertexAttributeFlags::Skinned) != Rendering::VertexAttributeFlags::None)
                return;
            const auto& blas = found->second;
            const auto& geometry = blas.Geometry;
            if (!blas.Ready || geometry.AllowUpdate || blas.NeedsUpdate || blas.Source != MakeSourceKey(entry))
                return;
            Rendering::MeshGPUEntryBindings bindings{};
            if (m_MeshRegistry->TryGetDrawableBindings(entry, bindings) &&
                geometry.VertexStrideBytes == m_MeshRegistry->GetEntryCoreStrideBytes(entry) &&
                geometry.VertexAddress == m_Device->GetBufferDeviceAddress(bindings.coreVB) &&
                geometry.IndexAddress == m_Device->GetBufferDeviceAddress(bindings.indexBuffer) &&
                blas.UV1Address == m_MeshRegistry->GetEntryUV1Address(entry, bindings))
                retained.Insert(entry.gpuMeshIndex);
        });
        m_MeshRegistry->ForEachDerivedRowSource([&](uint32_t derived, uint32_t) { retained.Erase(derived); });
        std::erase_if(m_BlasByMeshIndex, [&](const auto& pair)
        {
            if (retained.Contains(pair.first))
                return false;
            m_Backend->DestroyBlas(pair.second.Handle);
            return true;
        });
        m_PendingConfirmTokens.clear();  // confirmations for dropped BLASes are moot
        m_MeshGeometryPublished.clear(); // republish once the rebuilt BLASes go Ready
        m_AttributeRows.clear();  // stale pool addresses — the next sweep re-derives
    }
    return anyBecameReady;
}

void SceneAccelerationStructureService::BeginFrame()
{
    m_BlasBecameReadyThisFrame = false;
    m_BlasUpdatedInPlaceThisFrame = false;
    if (!m_Backend || !m_MeshRegistry)
        return;

    m_Backend->CollectGarbage();
    ++m_FrameClock;
    RetireMeshGeometryBuffers();

    ++m_ClaimFrame;  // new frame: every MeshBlas::ClaimedFrame is now stale automatically
    m_BlasBecameReadyThisFrame = ConfirmExecutedBuilds() || m_PendingBlasCompactionRefresh;
    m_PendingBlasCompactionRefresh = false;

    if (m_HeldChannelCount > 0)
    {
        m_UnclaimedFrames = 0;
        SweepRegistryForNewBlas();
    }
    else if (++m_UnclaimedFrames == UnclaimedFramesBeforePurge())
    {
        PurgePool();
    }
}

bool SceneAccelerationStructureService::IsBlasReady(uint32_t gpuMeshIndex) const
{
    const auto it = m_BlasByMeshIndex.find(BlasIndexOf(gpuMeshIndex));
    return it != m_BlasByMeshIndex.end() && it->second.Ready;
}

uint64_t SceneAccelerationStructureService::GetBlasAddress(uint32_t gpuMeshIndex) const
{
    const auto it = m_BlasByMeshIndex.find(BlasIndexOf(gpuMeshIndex));
    return (it != m_BlasByMeshIndex.end() && it->second.Ready) ? it->second.Address : 0;
}

std::vector<SceneAccelerationStructureService::PendingBlasBuild>
SceneAccelerationStructureService::CollectPendingBuilds(std::shared_ptr<BuildConfirmToken>& outToken)
{
    outToken.reset();
    std::vector<PendingBlasBuild> out;
    std::vector<uint32_t> needsConfirm;
    for (auto& [meshIndex, blas] : m_BlasByMeshIndex)
    {
        if ((blas.Ready && !blas.NeedsUpdate) || blas.ClaimedFrame == m_ClaimFrame)
            continue;
        if (!m_Backend->ReserveBlasScratch(blas.Handle))
        {
            Logger::Log::Warning(
                "SceneAS: scratch reservation failed for gpuMeshIndex {}; build deferred a frame",
                meshIndex);
            continue;
        }
        blas.ClaimedFrame = m_ClaimFrame;
        const bool preferUpdate = blas.Ready && blas.NeedsUpdate && blas.Geometry.AllowUpdate;
        if (!blas.Ready)
            needsConfirm.push_back(meshIndex);
        blas.NeedsUpdate = false;
        out.push_back(PendingBlasBuild{meshIndex, blas.Handle, blas.Geometry, preferUpdate});
    }
    if (needsConfirm.empty())
        return out;

    auto token = std::make_shared<BuildConfirmToken>();
    token->m_MeshIndexes = std::move(needsConfirm);
    m_PendingConfirmTokens.push_back(token);
    outToken = std::move(token);
    return out;
}

void SceneAccelerationStructureService::RetireMeshGeometryBuffers()
{
    // Retire mesh-geometry buffers older than the frames-in-flight margin
    // (+1 for the same conservative slack the AS backend uses) — mirrors
    // RTShadowMaskService's instance-buffer retirement exactly.
    constexpr uint64_t kRetireMargin = Rendering::IDevice::kMaxSupportedFramesInFlight + 1;
    std::erase_if(m_RetiredMeshGeometryBuffers,
                  [&](const RetiredBuffer& r)
                  {
                      if (m_FrameClock - r.FrameStamp <= kRetireMargin)
                          return false;
                      if (m_Device)
                          m_Device->DestroyBuffer(r.Buffer);
                      return true;
                  });
}

void SceneAccelerationStructureService::OnDeviceRebuilt()
{
    m_BlasByMeshIndex.clear();
    m_PendingConfirmTokens.clear();
    m_SkippedDegenerate        = 0;
    m_RebuiltStaleBlas         = 0;
    m_WarnedDegenerate         = false;
    m_BlasBecameReadyThisFrame     = false;
    m_PendingBlasCompactionRefresh = false;
    m_MeshGeometryBuffer       = {};
    m_MeshGeometryMapped       = nullptr;
    m_MeshGeometryCapacity     = 0;
    m_MeshGeometryPublished.clear();
    m_AttributeRows.clear();
    m_SourceOfDerivedRow.Clear();
    m_RetiredMeshGeometryBuffers.clear();
    for (auto& [meshIdx, dyn] : m_DynamicBlasSources)
    {
        dyn.Dirty = true;
    }
}

void SceneAccelerationStructureService::RegisterDynamicBlasSource(uint32_t gpuMeshIndex,
                                                                  uint32_t vertexCount,
                                                                  uint32_t indexCount)
{
    DynamicBlasSource& src = m_DynamicBlasSources.GetOrInsert(gpuMeshIndex);
    src.MeshIndex = gpuMeshIndex;
    src.VertexCount = vertexCount;
    src.IndexCount = indexCount;
    src.Dirty = true;
}

void SceneAccelerationStructureService::UnregisterDynamicBlasSource(uint32_t gpuMeshIndex)
{
    m_DynamicBlasSources.Erase(gpuMeshIndex);
}

void SceneAccelerationStructureService::MarkDynamicBlasDirty(uint32_t gpuMeshIndex)
{
    if (DynamicBlasSource* dyn = m_DynamicBlasSources.Find(gpuMeshIndex))
    {
        dyn->Dirty = true;
    }
}

std::vector<uint32_t> SceneAccelerationStructureService::CollectPendingDynamicRefits()
{
    std::vector<uint32_t> refits;
    for (auto& [meshIdx, dyn] : m_DynamicBlasSources)
    {
        if (dyn.Dirty)
        {
            refits.push_back(meshIdx);
            dyn.Dirty = false;
        }
    }
    return refits;
}

void SceneAccelerationStructureService::PurgePool()
{
    const uint32_t blasCount     = m_Backend->GetLiveBlasCount();
    const uint64_t releasedBytes = m_Backend->ReleaseAllStructures();

    m_BlasByMeshIndex.clear();
    m_PendingConfirmTokens.clear();
    m_SkippedDegenerate = 0;
    m_RebuiltStaleBlas  = 0;
    m_WarnedDegenerate  = false;
    m_MeshGeometryPublished.clear();  // republish once the cold-rebuilt BLASes go Ready

    if (releasedBytes > 0)
        Logger::Log::Info("SceneAS: no consumer claimed the pool for {} frames — {} BLAS + scratch, "
                          "{:.1f} MiB queued for deferred release; the next claim cold-rebuilds",
                          UnclaimedFramesBeforePurge(), blasCount,
                          static_cast<double>(releasedBytes) / (1024.0 * 1024.0));
}


Rendering::BufferHandle SceneAccelerationStructureService::PublishMeshGeometry()
{
    if (!m_Device || !m_GpuScene)
        return m_MeshGeometryBuffer;

    // Which meshes still need a row this call: every Ready BLAS not yet
    // published, PLUS (only when a grow is about to happen) every Ready BLAS
    // period — the grow path re-derives the whole buffer from scratch (see
    // below), so it must size for every live index, not just the unpublished
    // subset. Computed as an index set first so sizing and writing agree.
    bool anyUnpublished = false;
    uint32_t highestReadyIndex = 0;
    bool anyReady = false;
    for (const auto& [meshIndex, blas] : m_BlasByMeshIndex)
    {
        if (!blas.Ready)
            continue;
        anyReady = true;
        highestReadyIndex = std::max(highestReadyIndex, meshIndex);
        if (!m_MeshGeometryPublished.contains(meshIndex))
            anyUnpublished = true;
    }
    for (const auto& [meshIndex, row] : m_AttributeRows)
    {
        anyReady = true;
        highestReadyIndex = std::max(highestReadyIndex, meshIndex);
        if (!m_MeshGeometryPublished.contains(meshIndex))
            anyUnpublished = true;
    }
    // Even an empty TLAS needs a valid geometry descriptor. Allocate the
    // zeroed minimum once, then keep the usual no-change fast path.
    if (!anyUnpublished && m_MeshGeometryBuffer.IsValid())
        return m_MeshGeometryBuffer;  // nothing new to publish

    // GetMeshCount() is a soft hint (usually the true capacity), but this
    // buffer must never index past what it actually allocated regardless of
    // that count's exact semantics (live-count vs. capacity is not
    // documented at this call site) — an undersized buffer here is an
    // out-of-bounds WRITE, not a soft miss. Take the max over the hint and
    // the highest index this call could possibly write.
    const uint32_t requiredCapacity =
        std::max(m_GpuScene->GetMeshCount(), anyReady ? highestReadyIndex + 1u : 0u);

    if (requiredCapacity > m_MeshGeometryCapacity || !m_MeshGeometryBuffer.IsValid())
    {
        // Grow-by-doubling avoids a resize per newly-registered mesh during a
        // streaming load (mirrors MeshGPURegistry's pool growth policy).
        uint32_t newCapacity = std::max<uint32_t>(64, m_MeshGeometryCapacity);
        while (newCapacity < requiredCapacity)
            newCapacity *= 2;

        Rendering::BufferDesc desc{};
        desc.size        = static_cast<uint64_t>(newCapacity) * sizeof(MeshGeometryDescGPU);
        desc.usage       = static_cast<uint32_t>(Rendering::BufferUsage::Storage);
        desc.memoryUsage = Rendering::BufferMemoryUsage::UploadDeviceLocalPreferred;
        desc.flags       = Rendering::BufferCreateFlags::PersistentlyMapped;
        desc.debugName   = "SceneAS.MeshGeometry";
        const Rendering::BufferHandle newBuffer = m_Device->CreateBuffer(desc);
        void* newMapped = newBuffer.IsValid() ? m_Device->MapBuffer(newBuffer) : nullptr;
        if (!newMapped)
        {
            Logger::Log::Warning("SceneAS: mesh-geometry buffer growth to {} rows failed", newCapacity);
            if (newBuffer.IsValid())
                m_Device->DestroyBuffer(newBuffer);
            return m_MeshGeometryBuffer;
        }
        std::memset(newMapped, 0, desc.size);
        if (m_MeshGeometryBuffer.IsValid())
            m_RetiredMeshGeometryBuffers.push_back(RetiredBuffer{m_MeshGeometryBuffer, m_FrameClock});
        m_MeshGeometryBuffer   = newBuffer;
        m_MeshGeometryMapped   = newMapped;
        m_MeshGeometryCapacity = newCapacity;
        m_MeshGeometryPublished.clear();
        // Re-derive every row from scratch — simpler and equally cheap to a
        // partial copy-forward (growth is rare, and this loop is bounded by
        // the BLAS count already swept this frame), and guarantees no stale
        // bytes ever reach a shader.
        for (const auto& [meshIndex, blas] : m_BlasByMeshIndex)
        {
            if (!blas.Ready || meshIndex >= m_MeshGeometryCapacity)
                continue;  // meshIndex >= capacity: unreachable given the sizing above, but never trust it blind
            const MeshGeometryDescGPU desc2 =
                MakeGeometryDescGPU(blas.Geometry, blas.UV0OffsetBytes, blas.NormalOffsetBytes, blas.UV1Address);
            std::memcpy(static_cast<MeshGeometryDescGPU*>(m_MeshGeometryMapped) + meshIndex, &desc2,
                        sizeof(MeshGeometryDescGPU));
            m_MeshGeometryPublished[meshIndex] = true;
        }
        for (const auto& [meshIndex, row] : m_AttributeRows)
        {
            if (meshIndex >= m_MeshGeometryCapacity)
                continue;
            std::memcpy(static_cast<MeshGeometryDescGPU*>(m_MeshGeometryMapped) + meshIndex, &row,
                        sizeof(MeshGeometryDescGPU));
            m_MeshGeometryPublished[meshIndex] = true;
        }
        return m_MeshGeometryBuffer;
    }

    for (const auto& [meshIndex, blas] : m_BlasByMeshIndex)
    {
        if (!blas.Ready || m_MeshGeometryPublished.contains(meshIndex))
            continue;
        if (meshIndex >= m_MeshGeometryCapacity)
            continue;  // unreachable given the sizing above; never trust it blind
        const MeshGeometryDescGPU desc =
            MakeGeometryDescGPU(blas.Geometry, blas.UV0OffsetBytes, blas.NormalOffsetBytes, blas.UV1Address);
        std::memcpy(static_cast<MeshGeometryDescGPU*>(m_MeshGeometryMapped) + meshIndex, &desc,
                    sizeof(MeshGeometryDescGPU));
        m_MeshGeometryPublished[meshIndex] = true;
    }
    for (const auto& [meshIndex, row] : m_AttributeRows)
    {
        if (m_MeshGeometryPublished.contains(meshIndex) || meshIndex >= m_MeshGeometryCapacity)
            continue;
        std::memcpy(static_cast<MeshGeometryDescGPU*>(m_MeshGeometryMapped) + meshIndex, &row,
                    sizeof(MeshGeometryDescGPU));
        m_MeshGeometryPublished[meshIndex] = true;
    }
    return m_MeshGeometryBuffer;
}

Rendering::TlasSlotHandle SceneAccelerationStructureService::AcquireTlasChannel(
    const char* debugName)
{
    if (!m_Backend)
        return {};
    const Rendering::TlasSlotHandle channel = m_Backend->AcquireTlasSlot(debugName);
    if (channel.IsValid())
        ++m_HeldChannelCount;
    return channel;
}

void SceneAccelerationStructureService::ReleaseTlasChannel(Rendering::TlasSlotHandle channel)
{
    if (!m_Backend || !channel.IsValid())
        return;
    assert(m_HeldChannelCount > 0 && "ReleaseTlasChannel: channel released twice or never acquired");
    m_Backend->ReleaseTlasSlot(channel);
    --m_HeldChannelCount;
}

void SceneAccelerationStructureService::RetireBufferDeferred(Rendering::BufferHandle& buffer)
{
    if (!buffer.IsValid())
        return;
    m_RetiredMeshGeometryBuffers.push_back(RetiredBuffer{buffer, m_FrameClock});
    buffer = {};
}

SceneAccelerationStructureService::SceneTlasBuildResult
SceneAccelerationStructureService::DeclareSceneTlasAndMaterialsRG(
    Rendering::RenderGraph::RGFrame& frame,
    Rendering::TlasSlotHandle slot,
    Rendering::BufferHandle& ioInstanceBuffer,
    size_t& ioInstanceCapacity,
    Rendering::BufferHandle& ioMaterialBuffer,
    size_t& ioMaterialCapacity,
    const char* passName,
    const MaterialSystem* materials)
{
    SceneTlasBuildResult result{};
    if (!m_Device || !m_Backend || !m_GpuScene || !slot.IsValid())
        return result;

    std::shared_ptr<BuildConfirmToken> blasConfirmToken;
    std::vector<PendingBlasBuild> pendingBuilds = CollectPendingBuilds(blasConfirmToken);
    const std::vector<uint32_t> pendingRefits = CollectPendingDynamicRefits();

    auto compactions = std::make_shared<std::vector<Rendering::BlasCompactionOp>>();
    m_Backend->PreparePendingCompactions(*compactions);
    if (!compactions->empty())
    {
        for (auto& [meshIdx, blas] : m_BlasByMeshIndex)
        {
            if (blas.Ready && blas.Handle.IsValid())
                blas.Address = m_Backend->GetBlasDeviceAddress(blas.Handle);
        }
        // Notify cached TLAS consumers (PathTracing, RTShadowMask, DDGI) on both this
        // frame and the next BeginFrame so none keep tracing the deferred-destroy old BLAS.
        m_BlasBecameReadyThisFrame     = true;
        m_PendingBlasCompactionRefresh = true;
    }

    auto batch = std::make_shared<std::vector<Rendering::BlasBuildRequest>>();
    batch->reserve(pendingBuilds.size() + pendingRefits.size());
    std::vector<Rendering::AccelerationStructureHandle> queuedHandles;
    queuedHandles.reserve(pendingBuilds.size());
    for (const PendingBlasBuild& b : pendingBuilds)
    {
        batch->push_back(Rendering::BlasBuildRequest{b.Handle, b.Geometry, b.PreferUpdate});
        queuedHandles.push_back(b.Handle);
    }
    for (uint32_t dynMeshIdx : pendingRefits)
    {
        auto it = m_BlasByMeshIndex.find(dynMeshIdx);
        if (it == m_BlasByMeshIndex.end() || !it->second.Ready || !it->second.Handle.IsValid())
            continue;
        if (std::find(queuedHandles.begin(), queuedHandles.end(), it->second.Handle) != queuedHandles.end())
            continue;
        if (m_Backend->ReserveBlasScratch(it->second.Handle))
            batch->push_back(Rendering::BlasBuildRequest{it->second.Handle, it->second.Geometry, true});
    }

    const std::vector<Rendering::GPUInstance>& instances = m_GpuScene->GetInstances();
    std::vector<Rendering::TlasInstanceData> tlasInstances;
    std::vector<RtInstanceMaterialGPU> rtMaterials;
    tlasInstances.reserve(instances.size());
    rtMaterials.reserve(instances.size());

    constexpr float kMaxSaneWorldUnits = 1.0e6f;
    const StringId kBaseColorId = HashStringId("baseColor");
    const StringId kTransmissionColorId = HashStringId("transmissionColor");
    const StringId kTransmissionWeightId = HashStringId("transmissionWeight");
    const StringId kMetallicId = HashStringId("metallic");
    const StringId kEmissiveId = HashStringId("emissive");
    const StringId kLuminanceId = HashStringId("emissionLuminance");

    for (const Rendering::GPUInstance& inst : instances)
    {
        if (inst.meshIndex == Rendering::kTombstoneIndex)
            continue;
        const uint64_t blasAddress = GetBlasAddress(inst.meshIndex);
        if (blasAddress == 0u)
            continue;

        const Mathematics::Matrix4x4 worldMatrix =
            ComposeWorldModelMatrix(inst.transform, inst.sectorPacked[0], inst.sectorPacked[1]);
        const float* elem = worldMatrix.Data();
        bool sane = std::isfinite(inst.boundingRadius) && inst.boundingRadius < kMaxSaneWorldUnits;
        for (int f = 0; f < 16 && sane; ++f)
            sane = std::isfinite(elem[f]) && std::fabs(elem[f]) < kMaxSaneWorldUnits;
        if (!sane)
            continue;

        const uint32_t rowIdx = static_cast<uint32_t>(tlasInstances.size());
        Rendering::TlasInstanceData dst{};
        for (uint32_t r = 0u; r < 3u; ++r)
            for (uint32_t c = 0u; c < 4u; ++c)
                dst.Transform[r * 4u + c] = elem[c * 4u + r];
        dst.SbtOffsetAndFlags =
            (Rendering::kTlasInstanceFlagTriangleFacingCullDisable | Rendering::kTlasInstanceFlagForceOpaque) << 24;
        dst.BlasAddress = blasAddress;

        RtInstanceMaterialGPU matRow{};
        Mathematics::Vector4 baseColor(0.65f, 0.65f, 0.65f, 1.0f);
        Mathematics::Vector3 emissive(0.0f, 0.0f, 0.0f);
        float metallic = 0.0f;
        if (materials && inst.materialIndex != Rendering::kTombstoneIndex)
        {
            if (const Material* mat = materials->FindMaterialByGpuIndex(inst.materialIndex))
            {
                Mathematics::Vector4 fetchedColor;
                if (mat->GetVector(kBaseColorId, &fetchedColor.x, 4))
                    baseColor = fetchedColor;
                Mathematics::Vector3 fetchedEmissive;
                if (mat->GetVector(kEmissiveId, &fetchedEmissive.x, 3))
                {
                    // The tint defaults to white even on non-emitting materials.
                    const ColorLinear tint(fetchedEmissive.x, fetchedEmissive.y, fetchedEmissive.z);
                    const auto emission = ComputeDDGIEmissive(tint, mat->GetFloat(kLuminanceId, 0.0f));
                    emissive = Mathematics::Vector3{emission.Color.r, emission.Color.g, emission.Color.b};
                }
                metallic = mat->GetFloat(kMetallicId, metallic);
                if (Rendering::HasKeyword(mat->GetVariantKey().materialKeywords,
                                          Rendering::MaterialKeyword::Transmission))
                {
                    Mathematics::Vector3 tint{1.0f, 1.0f, 1.0f};
                    mat->GetVector(kTransmissionColorId, &tint.x, 3);
                    const float weight = Math::Clamp01(mat->GetFloat(kTransmissionWeightId, 1.0f)) *
                                         (1.0f - Math::Clamp01(metallic));
                    if (weight > 0.0f)
                        matRow.TransmissionArgb = ColorUtils::PackArgbRounded(tint.x, tint.y, tint.z, weight);
                }
            }
        }
        // The first ray and AO see both masks. A continuation through a thin
        // dielectric requests bit zero to avoid hitting its back surface.
        const uint32_t mask = (matRow.TransmissionArgb >> 24) != 0u ? 2u : 0xFFu;
        dst.CustomIndexAndMask = (rowIdx & 0x00FFFFFFu) | (mask << 24);
        tlasInstances.push_back(dst);
        matRow.Albedo = Mathematics::Vector3{
            std::max(0.0f, baseColor.x * inst.custom0.x),
            std::max(0.0f, baseColor.y * inst.custom0.y),
            std::max(0.0f, baseColor.z * inst.custom0.z),
        };
        matRow.EmissiveMetallic = Mathematics::Vector4{
            std::max(0.0f, emissive.x),
            std::max(0.0f, emissive.y),
            std::max(0.0f, emissive.z),
            Math::Clamp01(metallic),
        };
        rtMaterials.push_back(matRow);
    }

    const uint32_t instanceCount = static_cast<uint32_t>(tlasInstances.size());
    bool doTlasBuild = false;
    if (instanceCount > 0u)
    {
        // Always retire and allocate fresh upload buffers per build so in-flight GPU frames
        // and multi-view passes in the same frame never overwrite offset 0 while read.
        {
            RetireBufferDeferred(ioInstanceBuffer);
            const size_t newCap = std::max<size_t>(instanceCount, 64u);
            Rendering::BufferDesc idesc{};
            idesc.size = newCap * sizeof(Rendering::TlasInstanceData);
            idesc.usage = static_cast<uint32_t>(Rendering::BufferUsage::AccelerationStructureBuildInput |
                                                Rendering::BufferUsage::ShaderDeviceAddress);
            idesc.memoryUsage = Rendering::BufferMemoryUsage::Upload;
            idesc.flags = Rendering::BufferCreateFlags::PersistentlyMapped;
            idesc.debugName = "SceneAS.ConsumerInstances";
            ioInstanceBuffer = m_Device->CreateBuffer(idesc);
            ioInstanceCapacity = ioInstanceBuffer.IsValid() ? newCap : 0u;
        }
        {
            RetireBufferDeferred(ioMaterialBuffer);
            const size_t newCap = std::max<size_t>(instanceCount, 64u);
            Rendering::BufferDesc mdesc{};
            mdesc.size = newCap * sizeof(RtInstanceMaterialGPU);
            mdesc.stride = sizeof(RtInstanceMaterialGPU);
            mdesc.usage = static_cast<uint32_t>(Rendering::BufferUsage::Storage);
            mdesc.memoryUsage = Rendering::BufferMemoryUsage::Upload;
            mdesc.flags = Rendering::BufferCreateFlags::PersistentlyMapped;
            mdesc.debugName = "SceneAS.ConsumerMaterials";
            ioMaterialBuffer = m_Device->CreateBuffer(mdesc);
            ioMaterialCapacity = ioMaterialBuffer.IsValid() ? newCap : 0u;
        }

        if (ioInstanceBuffer.IsValid() && ioMaterialBuffer.IsValid() && m_Backend->PrepareTlas(slot, instanceCount))
        {
            m_Device->UpdateBuffer(ioInstanceBuffer, 0u, instanceCount * sizeof(Rendering::TlasInstanceData),
                                   tlasInstances.data());
            m_Device->UpdateBuffer(ioMaterialBuffer, 0u, instanceCount * sizeof(RtInstanceMaterialGPU),
                                   rtMaterials.data());
            doTlasBuild = true;
        }
    }

    if (!doTlasBuild && batch->empty() && compactions->empty())
        return result;

    Rendering::IAccelerationStructureBackend* backend = m_Backend;
    const Rendering::RenderGraph::RGAccelerationStructure tlasRG =
        doTlasBuild ? frame.ImportAccelerationStructure(passName ? passName : "SceneAS.TLAS", slot)
                    : Rendering::RenderGraph::RGAccelerationStructure{};
    const Rendering::BufferHandle instanceBuffer = ioInstanceBuffer;

    frame.AddPass(
        passName ? passName : "SceneAS.ConsumerBuild", Rendering::PassPhase::kEarlySetup,
        [tlasRG](Rendering::RenderGraph::RGPassBuilder& p)
        {
            p.PreventCulling();
            if (tlasRG.IsValid())
                p.Write(tlasRG);
        },
        [backend, batch, compactions, blasConfirmToken, slot, instanceBuffer, instanceCount, doTlasBuild](
            Rendering::RenderGraph::RGContext& ctx)
        {
            if (!ctx.Cmd)
                return;
            backend->RecordPreBuildBarrier(*ctx.Cmd);
            if (!batch->empty())
                backend->RecordBlasBuildBatch(*ctx.Cmd, *batch);
            if (!compactions->empty())
                backend->RecordBlasCompactions(*ctx.Cmd, *compactions);
            if (doTlasBuild)
                backend->RecordTlasBuild(*ctx.Cmd, slot, instanceBuffer, 0u, instanceCount);
            if (blasConfirmToken)
                blasConfirmToken->MarkExecuted();
        });

    result.InstanceCount = doTlasBuild ? instanceCount : 0u;
    result.MaterialTableBuffer = doTlasBuild ? ioMaterialBuffer : Rendering::BufferHandle{};
    result.MaterialTableBytes = doTlasBuild ? static_cast<size_t>(instanceCount) * sizeof(RtInstanceMaterialGPU) : 0u;
    result.TlasRG = tlasRG;
    result.TlasBuilt = doTlasBuild;
    return result;
}

}  // namespace GameEngine::Engine::Renderer
