// Partial TLAS/BLAS rebraiding adapted from Falcon (MIT, Copyright (c) 2026 Tebarem,
// https://github.com/Tebarem/falcon), after Benthin et al. (2017).

#include "SceneBvh/TlasPacker.h"

#include "Logger/Logger.h"
#include "SceneBvh/BinnedSahSplit.h"
#include "SceneBvh/ThreadedBvh.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <numeric>
#include <queue>

namespace GameEngine::SceneBvh
{

namespace
{

using Mathematics::AABB;
using Mathematics::Vector3;

uint32 WidestAxis(const AABB& bounds)
{
    const float32 dx = bounds.max.x - bounds.min.x;
    const float32 dy = bounds.max.y - bounds.min.y;
    const float32 dz = bounds.max.z - bounds.min.z;
    if (dx >= dy && dx >= dz)
        return 0u;
    return dy >= dz ? 1u : 2u;
}

// World AABB of a local AABB under an affine transform: transform the centre
// and sum the absolute per-axis contributions of the half-extents.
AABB TransformBounds(const AABB& local, const glm::mat4& worldFromLocal)
{
    const Vector3 centre{(local.min.x + local.max.x) * 0.5f,
                         (local.min.y + local.max.y) * 0.5f,
                         (local.min.z + local.max.z) * 0.5f};
    const Vector3 extent{(local.max.x - local.min.x) * 0.5f,
                         (local.max.y - local.min.y) * 0.5f,
                         (local.max.z - local.min.z) * 0.5f};

    AABB result;
    for (int axis = 0; axis < 3; ++axis)
    {
        const float32 worldCentre = worldFromLocal[0][axis] * centre.x +
                                    worldFromLocal[1][axis] * centre.y +
                                    worldFromLocal[2][axis] * centre.z +
                                    worldFromLocal[3][axis];
        const float32 worldExtent = std::abs(worldFromLocal[0][axis]) * extent.x +
                                    std::abs(worldFromLocal[1][axis]) * extent.y +
                                    std::abs(worldFromLocal[2][axis]) * extent.z;
        result.min[axis] = worldCentre - worldExtent;
        result.max[axis] = worldCentre + worldExtent;
    }
    return result;
}

// A TLAS node before serialization. Kept separate from the packed floats so the
// SAH partition can run without touching the output buffer's stride.
struct TlasNodeRecord
{
    AABB Bounds{};
    uint32 Miss = 0;
    uint32 InstanceOffset = 0;
    uint32 InstanceCount = 0;
};

struct RebraidEntry
{
    uint32 SourceIndex = 0;
    uint32 BlasRoot = 0;
    uint32 BlasEnd = 0;
    AABB WorldBounds{};
    float32 Area = 0.0f;
    bool AllowRebraid = true;
};

AABB ReadNodeBounds(std::span<const uint32> pooledBlasNodes, uint32 nodeIndex)
{
    const size_t base = static_cast<size_t>(nodeIndex) * kThreadedBvhNodeStrideU32;
    return AABB{
        Vector3{std::bit_cast<float32>(pooledBlasNodes[base + 0u]),
                std::bit_cast<float32>(pooledBlasNodes[base + 1u]),
                std::bit_cast<float32>(pooledBlasNodes[base + 2u])},
        Vector3{std::bit_cast<float32>(pooledBlasNodes[base + 3u]),
                std::bit_cast<float32>(pooledBlasNodes[base + 4u]),
                std::bit_cast<float32>(pooledBlasNodes[base + 5u])},
    };
}

PackedTlas PackEntries(std::span<const UberMaterial> materials,
                       std::span<const TlasInstance> instances,
                       std::span<const RebraidEntry> entries)
{
    PackedTlas packed;
    if (entries.empty())
        return packed;

    if (entries.size() >= kMaxTlasInstances)
    {
        Logger::Log::Error("TlasPacker: {} entries exceeds the TLAS leaf payload ceiling ({})",
                           entries.size(), kMaxTlasInstances);
        return packed;
    }

    const uint32 entryCount = static_cast<uint32>(entries.size());
    const uint32 materialCount = static_cast<uint32>(materials.size());

    // Flat arrays consumed by FindBestBinnedSahSplit for every partition step.
    std::vector<float32> entryBounds(static_cast<size_t>(entryCount) * 6u);
    std::vector<float32> centroids(static_cast<size_t>(entryCount) * 3u);
    AABB sceneBounds = AABB::Empty();
    for (uint32 i = 0; i < entryCount; ++i)
    {
        const AABB& b = entries[i].WorldBounds;
        entryBounds[static_cast<size_t>(i) * 6u + 0u] = b.min.x;
        entryBounds[static_cast<size_t>(i) * 6u + 1u] = b.min.y;
        entryBounds[static_cast<size_t>(i) * 6u + 2u] = b.min.z;
        entryBounds[static_cast<size_t>(i) * 6u + 3u] = b.max.x;
        entryBounds[static_cast<size_t>(i) * 6u + 4u] = b.max.y;
        entryBounds[static_cast<size_t>(i) * 6u + 5u] = b.max.z;
        centroids[static_cast<size_t>(i) * 3u + 0u] = (b.min.x + b.max.x) * 0.5f;
        centroids[static_cast<size_t>(i) * 3u + 1u] = (b.min.y + b.max.y) * 0.5f;
        centroids[static_cast<size_t>(i) * 3u + 2u] = (b.min.z + b.max.z) * 0.5f;
        sceneBounds.Expand(b);
    }

    std::vector<uint32> order(entryCount);
    std::iota(order.begin(), order.end(), 0u);

    // Pre-order threaded emission with 16-bin SAH split (widest-axis median fallback).
    std::vector<TlasNodeRecord> records;
    struct WorkItem
    {
        uint32 Lo = 0;
        uint32 Hi = 0;
        uint32 NodeIndex = 0;
        bool Finalize = false;
    };
    std::vector<WorkItem> work;
    work.push_back(WorkItem{0u, entryCount, 0u, false});

    while (!work.empty())
    {
        const WorkItem item = work.back();
        work.pop_back();

        if (item.Finalize)
        {
            records[item.NodeIndex].Miss = static_cast<uint32>(records.size());
            continue;
        }

        const uint32 index = static_cast<uint32>(records.size());
        records.push_back(TlasNodeRecord{});
        TlasNodeRecord& record = records.back();
        record.Bounds = AABB::Empty();
        AABB centroidBounds = AABB::Empty();
        for (uint32 slot = item.Lo; slot < item.Hi; ++slot)
        {
            const uint32 id = order[slot];
            record.Bounds.Expand(entries[id].WorldBounds);
            centroidBounds.Expand(Vector3{centroids[static_cast<size_t>(id) * 3u + 0u],
                                          centroids[static_cast<size_t>(id) * 3u + 1u],
                                          centroids[static_cast<size_t>(id) * 3u + 2u]});
        }

        if (item.Hi - item.Lo <= kTlasLeafInstances)
        {
            record.InstanceOffset = item.Lo;
            record.InstanceCount = item.Hi - item.Lo;
            record.Miss = index + 1u;
            continue;
        }

        uint32 mid = item.Lo + (item.Hi - item.Lo) / 2u;
        const BinnedSahRange sahRange{
            std::span<const uint32>(order.data() + item.Lo, item.Hi - item.Lo),
            centroids,
            entryBounds,
            centroidBounds,
        };
        const BinnedSahCandidate sah = FindBestBinnedSahSplit(sahRange);

        bool splitApplied = false;
        if (sah.Found)
        {
            auto it = std::partition(order.begin() + item.Lo, order.begin() + item.Hi,
                                     [&](uint32 id) {
                                         return BinnedSahBinOf(
                                                    centroids[static_cast<size_t>(id) * 3u + sah.Axis],
                                                    sah.AxisMin, sah.Scale) <= sah.Bin;
                                     });
            const uint32 partitionedMid = static_cast<uint32>(it - order.begin());
            if (partitionedMid > item.Lo && partitionedMid < item.Hi)
            {
                mid = partitionedMid;
                splitApplied = true;
            }
        }

        if (!splitApplied)
        {
            const uint32 axis = WidestAxis(record.Bounds);
            std::nth_element(order.begin() + item.Lo, order.begin() + mid, order.begin() + item.Hi,
                             [&](uint32 lhs, uint32 rhs) {
                                 const float32 a = centroids[static_cast<size_t>(lhs) * 3u + axis];
                                 const float32 b = centroids[static_cast<size_t>(rhs) * 3u + axis];
                                 return a != b ? a < b : lhs < rhs;
                             });
        }

        work.push_back(WorkItem{0u, 0u, index, true});
        work.push_back(WorkItem{mid, item.Hi, 0u, false});
        work.push_back(WorkItem{item.Lo, mid, 0u, false});
    }

    const uint32 tlasNodeCount = static_cast<uint32>(records.size());
    packed.MaterialCount = materialCount;
    packed.InstanceCount = entryCount;
    packed.TlasNodeCount = tlasNodeCount;
    packed.InstanceBase = materialCount * kUberMaterialStrideFloats;
    packed.TlasBase = packed.InstanceBase + entryCount * kUberMaterialStrideFloats;
    packed.InstanceOrder.resize(entryCount);
    packed.WorldBounds = sceneBounds;
    packed.Buffer.assign(
        static_cast<size_t>(packed.TlasBase) + static_cast<size_t>(tlasNodeCount) * kTlasNodeStrideFloats,
        0.0f);

    for (uint32 i = 0; i < materialCount; ++i)
    {
        std::memcpy(&packed.Buffer[static_cast<size_t>(i) * kUberMaterialStrideFloats],
                    &materials[i], sizeof(UberMaterial));
    }

    // Cache inverse transforms per source instance so rebraided records share the math.
    struct CachedTransform
    {
        float32 Rows[12]{};
        float32 Winding = 1.0f;
        bool Computed = false;
    };
    std::vector<CachedTransform> cached(instances.size());

    for (uint32 slot = 0; slot < entryCount; ++slot)
    {
        const RebraidEntry& entry = entries[order[slot]];
        const uint32 sourceIdx = entry.SourceIndex;
        packed.InstanceOrder[slot] = sourceIdx;

        const TlasInstance& instance = instances[sourceIdx];
        CachedTransform& xform = cached[sourceIdx];
        if (!xform.Computed)
        {
            const glm::mat4& world = instance.WorldFromLocal.GetGLM();
            const glm::mat4 inverse = glm::inverse(world);
            for (int row = 0; row < 3; ++row)
            {
                xform.Rows[row * 4 + 0] = inverse[0][row];
                xform.Rows[row * 4 + 1] = inverse[1][row];
                xform.Rows[row * 4 + 2] = inverse[2][row];
                xform.Rows[row * 4 + 3] = inverse[3][row];
            }
            xform.Winding = glm::determinant(world) < 0.0f ? -1.0f : 1.0f;
            xform.Computed = true;
        }

        float32* record =
            &packed.Buffer[static_cast<size_t>(packed.InstanceBase) + slot * kUberMaterialStrideFloats];
        std::memcpy(record, xform.Rows, sizeof(xform.Rows));
        record[12] = static_cast<float32>(entry.BlasRoot);
        record[13] = static_cast<float32>(entry.BlasEnd);
        record[14] = xform.Winding;
        record[15] = instance.MaterialSlot == kTlasInstanceMaterialFromGeometry
                         ? -1.0f
                         : static_cast<float32>(instance.MaterialSlot);
        record[16] = instance.GIEmitter ? 1.0f : 0.0f;
        record[17] = static_cast<float32>(instance.InstanceId);
    }

    for (uint32 i = 0; i < tlasNodeCount; ++i)
    {
        const TlasNodeRecord& source = records[i];
        float32* node =
            &packed.Buffer[static_cast<size_t>(packed.TlasBase) + i * kTlasNodeStrideFloats];
        node[0] = source.Bounds.min.x;
        node[1] = source.Bounds.min.y;
        node[2] = source.Bounds.min.z;
        node[3] = source.Bounds.max.x;
        node[4] = source.Bounds.max.y;
        node[5] = source.Bounds.max.z;
        node[6] = static_cast<float32>(source.Miss);
        node[7] = static_cast<float32>(source.InstanceOffset);
        node[8] = static_cast<float32>(source.InstanceCount);
    }

    return packed;
}

} // namespace

PackedTlas TlasPacker::Pack(std::span<const UberMaterial> materials,
                            std::span<const TlasInstance> instances)
{
    return Pack(materials, instances, {}, TlasRebraidOptions{1.0f, 1.0f});
}

PackedTlas TlasPacker::Pack(std::span<const UberMaterial> materials,
                            std::span<const TlasInstance> instances,
                            std::span<const uint32> pooledBlasNodes,
                            const TlasRebraidOptions& options)
{
    if (instances.empty())
        return {};

    if (instances.size() >= kMaxTlasInstances)
    {
        Logger::Log::Error("TlasPacker: {} instances exceeds the TLAS leaf payload ceiling ({})",
                           instances.size(), kMaxTlasInstances);
        return {};
    }

    const uint32 initialCount = static_cast<uint32>(instances.size());
    std::vector<RebraidEntry> entries(initialCount);
    AABB sceneBounds = AABB::Empty();
    for (uint32 i = 0; i < initialCount; ++i)
    {
        const AABB wb = TransformBounds(instances[i].LocalBounds,
                                        instances[i].WorldFromLocal.GetGLM());
        entries[i] = RebraidEntry{
            i,
            instances[i].BlasRoot,
            instances[i].BlasEnd,
            wb,
            wb.SurfaceArea(),
            instances[i].AllowRebraid,
        };
        sceneBounds.Expand(wb);
    }

    const uint32 poolNodeCount = static_cast<uint32>(pooledBlasNodes.size() / kThreadedBvhNodeStrideU32);
    const float32 clampedMult = std::max(1.0f, options.MaxRecordMultiplier);
    const uint64 rawBudget = static_cast<uint64>(static_cast<float64>(initialCount) * clampedMult);
    const uint32 budget = static_cast<uint32>(
        std::min<uint64>(rawBudget, kMaxTlasInstances - 1u));
    const float32 minArea = sceneBounds.SurfaceArea() * std::max(0.0f, options.MinAreaFraction);

    if (poolNodeCount > 0u && budget > initialCount)
    {
        struct HeapItem
        {
            float32 Area = 0.0f;
            uint32 EntryIndex = 0;
            bool operator<(const HeapItem& other) const { return Area < other.Area; }
        };

        std::priority_queue<HeapItem> heap;
        for (uint32 i = 0; i < initialCount; ++i)
        {
            if (entries[i].AllowRebraid && entries[i].Area > minArea)
                heap.push(HeapItem{entries[i].Area, i});
        }

        while (!heap.empty() && entries.size() < budget)
        {
            const HeapItem top = heap.top();
            heap.pop();

            if (top.Area <= minArea)
                break;

            const RebraidEntry current = entries[top.EntryIndex];
            if (!current.AllowRebraid || current.BlasRoot + 1u >= current.BlasEnd ||
                current.BlasEnd > poolNodeCount)
                continue;

            const size_t rootWord = static_cast<size_t>(current.BlasRoot) * kThreadedBvhNodeStrideU32;
            const uint32 rootMiss = pooledBlasNodes[rootWord + 6u];
            const uint32 rootLeafWord = pooledBlasNodes[rootWord + 7u];
            if (!IsInteriorLeafWord(rootLeafWord))
                continue;

            const uint32 leftRoot = current.BlasRoot + 1u;
            const uint32 leftEnd = pooledBlasNodes[static_cast<size_t>(leftRoot) * kThreadedBvhNodeStrideU32 + 6u];
            const uint32 rightRoot = leftEnd;
            const uint32 rightEnd = std::min(rootMiss, current.BlasEnd);
            if (leftRoot >= leftEnd || rightRoot >= rightEnd || leftEnd > current.BlasEnd)
                continue;

            const glm::mat4& world = instances[current.SourceIndex].WorldFromLocal.GetGLM();
            const AABB leftWorld = TransformBounds(ReadNodeBounds(pooledBlasNodes, leftRoot), world);
            const AABB rightWorld = TransformBounds(ReadNodeBounds(pooledBlasNodes, rightRoot), world);

            const RebraidEntry leftEntry{
                current.SourceIndex, leftRoot, leftEnd, leftWorld, leftWorld.SurfaceArea(), true};
            const RebraidEntry rightEntry{
                current.SourceIndex, rightRoot, rightEnd, rightWorld, rightWorld.SurfaceArea(), true};

            entries[top.EntryIndex] = leftEntry;
            const uint32 rightIndex = static_cast<uint32>(entries.size());
            entries.push_back(rightEntry);

            if (leftEntry.Area > minArea)
                heap.push(HeapItem{leftEntry.Area, top.EntryIndex});
            if (rightEntry.Area > minArea)
                heap.push(HeapItem{rightEntry.Area, rightIndex});
        }
    }

    return PackEntries(materials, instances, entries);
}

float32 ComputeTlasSahCost(const PackedTlas& packed)
{
    if (packed.IsEmpty() || packed.TlasNodeCount == 0u)
        return 0.0f;

    const float32* root = &packed.Buffer[packed.TlasBase];
    const AABB rootBounds{Vector3{root[0], root[1], root[2]}, Vector3{root[3], root[4], root[5]}};
    const float32 rootArea = rootBounds.SurfaceArea();
    if (rootArea <= 0.0f)
        return 0.0f;

    float32 totalCost = 0.0f;
    for (uint32 node = 0; node < packed.TlasNodeCount; ++node)
    {
        const float32* record = &packed.Buffer[packed.TlasBase + node * kTlasNodeStrideFloats];
        const AABB bounds{Vector3{record[0], record[1], record[2]},
                          Vector3{record[3], record[4], record[5]}};
        const float32 areaRatio = bounds.SurfaceArea() / rootArea;
        const uint32 count = static_cast<uint32>(record[8]);
        totalCost += (count == 0u) ? areaRatio : areaRatio * static_cast<float32>(count);
    }
    return totalCost;
}

} // namespace GameEngine::SceneBvh
