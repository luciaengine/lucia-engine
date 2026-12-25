#include "Scene/BlasSharingClassifier.h"

#include "Types/Fnv1a.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <tuple>

namespace GameEngine::Scene
{
namespace
{

constexpr BlasInstanceFlags kCompatibilityFlagMask =
    BlasInstanceFlags::Opaque | BlasInstanceFlags::NoCulling;

struct GeometryClassKey
{
    uint64 GeometryId = 0u;
    uint32 CompatFlags = 0u;

    bool operator==(const GeometryClassKey& other) const = default;
};

struct GeometryClassKeyHash
{
    size_t operator()(const GeometryClassKey& key) const noexcept
    {
        uint64 h = Hashing::kFnv1a64OffsetBasis;
        h = Hashing::Fnv1a64Value(h, key.GeometryId);
        h = Hashing::Fnv1a64Value(h, key.CompatFlags);
        return static_cast<size_t>(h);
    }
};

struct LodBucketKey
{
    uint32 MinLod = 0u;
    uint32 MaxLod = 0u;

    bool operator==(const LodBucketKey& other) const = default;
};

struct LodBucketKeyHash
{
    size_t operator()(const LodBucketKey& key) const noexcept
    {
        uint64 h = Hashing::kFnv1a64OffsetBasis;
        h = Hashing::Fnv1a64Value(h, key.MinLod);
        h = Hashing::Fnv1a64Value(h, key.MaxLod);
        return static_cast<size_t>(h);
    }
};

struct NormalizedLodRange
{
    uint32 MinLod = 0u;
    uint32 MaxLod = 0u;
};

NormalizedLodRange NormalizeLodRange(uint32 rawMin, uint32 rawMax, uint32 maxLodLevels)
{
    const uint32 maxValidLod = maxLodLevels > 0u ? maxLodLevels - 1u : 0u;
    uint32 minLod = std::min(rawMin, rawMax);
    uint32 maxLod = std::max(rawMin, rawMax);
    minLod = std::min(minLod, maxValidLod);
    maxLod = std::min(maxLod, maxValidLod);
    return {minLod, maxLod};
}

bool LodRangesCompatible(const NormalizedLodRange& candidate,
                         const NormalizedLodRange& representative,
                         uint32 maxSpread)
{
    const uint32 minDiff = candidate.MinLod > representative.MinLod
        ? candidate.MinLod - representative.MinLod
        : representative.MinLod - candidate.MinLod;
    const uint32 maxDiff = candidate.MaxLod > representative.MaxLod
        ? candidate.MaxLod - representative.MaxLod
        : representative.MaxLod - candidate.MaxLod;
    return minDiff <= maxSpread && maxDiff <= maxSpread;
}

bool IsSmallStaticCandidate(const BlasInstanceInput& instance, const BlasSharingConfig& config)
{
    if (instance.WorldBounds.IsEmpty())
        return false;
    if (config.SmallStaticMaxTriangles > 0u && instance.TriangleCount > config.SmallStaticMaxTriangles)
        return false;
    const Mathematics::Vector3 extent = instance.WorldBounds.max - instance.WorldBounds.min;
    const float diagonal = extent.Length();
    if (!std::isfinite(diagonal))
        return false;
    return diagonal <= config.SmallStaticMaxDiagonal;
}

uint32 ComputeCacheKey(uint64 geometryId, uint32 minLod, uint32 maxLod, uint32 compatFlags)
{
    uint64 h = Hashing::kFnv1a64OffsetBasis;
    h = Hashing::Fnv1a64Value(h, geometryId);
    h = Hashing::Fnv1a64Value(h, minLod);
    h = Hashing::Fnv1a64Value(h, maxLod);
    h = Hashing::Fnv1a64Value(h, compatFlags);
    return static_cast<uint32>((h ^ (h >> 32u)) & 0xFFFFFFFFu);
}

bool IsBetterRepresentative(const BlasInstanceInput& candidate,
                            const NormalizedLodRange& candidateLod,
                            const BlasInstanceInput& current,
                            const NormalizedLodRange& currentLod)
{
    // Prefer finest LOD, higher triangle fidelity, then smallest InstanceId for determinism.
    if (candidateLod.MinLod != currentLod.MinLod)
        return candidateLod.MinLod < currentLod.MinLod;
    if (candidateLod.MaxLod != currentLod.MaxLod)
        return candidateLod.MaxLod < currentLod.MaxLod;
    if (candidate.TriangleCount != current.TriangleCount)
        return candidate.TriangleCount > current.TriangleCount;
    return candidate.InstanceId < current.InstanceId;
}

struct ElectedBucket
{
    LodBucketKey Bucket{};
    uint32       Count = 0u;
    size_t       RepresentativeIndex = 0u;
};

} // namespace

BlasSharingResult ClassifyBlasSharing(std::span<const BlasInstanceInput> instances,
                                      const BlasSharingConfig& config)
{
    BlasSharingResult result;
    result.Instances.resize(instances.size());
    result.Stats.TotalInstances = static_cast<uint32>(instances.size());

    if (instances.empty())
        return result;

    const uint32 maxLodLevels = std::max(1u, config.MaxLodLevels);
    const uint32 minMergeCount = std::max(1u, config.MinMergedStaticCount);
    const uint32 maxMergeBatchSize = std::max(1u, config.MaxMergedStaticBatchSize);

    Vector<uint8> resolved(instances.size(), 0u);
    Vector<size_t> smallStaticCandidates;
    FastHashMap<GeometryClassKey, Vector<size_t>, GeometryClassKeyHash> classBuckets;
    FastHashMap<uint64, BlasGeometryClassSummary> geometrySummaries;

    auto& stats = result.Stats;

    for (size_t i = 0u; i < instances.size(); ++i)
    {
        const BlasInstanceInput& inst = instances[i];
        const NormalizedLodRange lod = NormalizeLodRange(inst.MinLod, inst.MaxLod, maxLodLevels);

        BlasClassifiedInstance& out = result.Instances[i];
        out.InstanceId = inst.InstanceId;
        out.GeometryId = inst.GeometryId;
        out.EffectiveMinLod = lod.MinLod;
        out.EffectiveMaxLod = lod.MaxLod;

        BlasGeometryClassSummary& summary = geometrySummaries[inst.GeometryId];
        summary.GeometryId = inst.GeometryId;
        ++summary.TotalInstances;

        if (!inst.IsStatic ||
            HasBlasInstanceFlag(inst.Flags, BlasInstanceFlags::Deforming) ||
            HasBlasInstanceFlag(inst.Flags, BlasInstanceFlags::ForceUnique))
        {
            out.Routing = BlasRouting::UniqueDynamic;
            resolved[i] = 1u;
            ++stats.UniqueDynamicCount;
            ++summary.UniqueDynamicInstances;
            continue;
        }

        if (HasBlasInstanceFlag(inst.Flags, BlasInstanceFlags::Prebuilt))
        {
            out.Routing = BlasRouting::Prebuilt;
            resolved[i] = 1u;
            ++stats.PrebuiltCount;
            ++summary.PrebuiltInstances;
            continue;
        }

        const uint32 compatFlags = static_cast<uint32>(inst.Flags & kCompatibilityFlagMask);
        classBuckets[{inst.GeometryId, compatFlags}].push_back(i);
    }

    // Sort geometry class keys so election and key assignment are independent of hash order.
    Vector<GeometryClassKey> sortedClassKeys;
    sortedClassKeys.reserve(classBuckets.size());
    for (const auto& entry : classBuckets)
    {
        sortedClassKeys.push_back(entry.first);
    }
    std::sort(sortedClassKeys.begin(), sortedClassKeys.end(),
              [](const GeometryClassKey& a, const GeometryClassKey& b)
              {
                  return std::tie(a.GeometryId, a.CompatFlags) < std::tie(b.GeometryId, b.CompatFlags);
              });

    for (const GeometryClassKey& classKey : sortedClassKeys)
    {
        const Vector<size_t>& members = classBuckets[classKey];

        // Build per-LOD-bucket histogram and track best deterministic representative per bucket.
        FastHashMap<LodBucketKey, ElectedBucket, LodBucketKeyHash> histogram;
        for (size_t idx : members)
        {
            const BlasClassifiedInstance& classified = result.Instances[idx];
            const LodBucketKey bucket{classified.EffectiveMinLod, classified.EffectiveMaxLod};
            auto it = histogram.find(bucket);
            if (it == histogram.end())
            {
                histogram.emplace(bucket, ElectedBucket{bucket, 1u, idx});
            }
            else
            {
                ++it->second.Count;
                const NormalizedLodRange candLod{classified.EffectiveMinLod, classified.EffectiveMaxLod};
                const BlasClassifiedInstance& curRep = result.Instances[it->second.RepresentativeIndex];
                const NormalizedLodRange curLod{curRep.EffectiveMinLod, curRep.EffectiveMaxLod};
                if (IsBetterRepresentative(instances[idx], candLod,
                                           instances[it->second.RepresentativeIndex], curLod))
                {
                    it->second.RepresentativeIndex = idx;
                }
            }
        }

        Vector<ElectedBucket> sortedBuckets;
        sortedBuckets.reserve(histogram.size());
        for (const auto& pair : histogram)
        {
            sortedBuckets.push_back(pair.second);
        }

        // Highest frequency first; tie-break toward finest LOD range.
        std::sort(sortedBuckets.begin(), sortedBuckets.end(),
                  [](const ElectedBucket& a, const ElectedBucket& b)
                  {
                      if (a.Count != b.Count)
                          return a.Count > b.Count;
                      if (a.Bucket.MinLod != b.Bucket.MinLod)
                          return a.Bucket.MinLod < b.Bucket.MinLod;
                      return a.Bucket.MaxLod < b.Bucket.MaxLod;
                  });

        Vector<size_t> electedRepresentatives;
        BlasGeometryClassSummary& summary = geometrySummaries[classKey.GeometryId];

        // Elect representatives for repeated buckets (count >= 2) and attach compatible instances.
        for (const ElectedBucket& entry : sortedBuckets)
        {
            if (entry.Count < 2u)
                break;

            const size_t repIdx = entry.RepresentativeIndex;
            if (resolved[repIdx])
                continue;

            const BlasClassifiedInstance& repOut = result.Instances[repIdx];
            const NormalizedLodRange repLod{repOut.EffectiveMinLod, repOut.EffectiveMaxLod};

            result.Instances[repIdx].Routing = BlasRouting::Representative;
            result.Instances[repIdx].RepresentativeInstanceId = repOut.InstanceId;
            result.Instances[repIdx].BatchOrCacheKey = ComputeCacheKey(
                classKey.GeometryId, repLod.MinLod, repLod.MaxLod, classKey.CompatFlags);
            resolved[repIdx] = 1u;
            ++stats.RepresentativeCount;
            ++summary.SharedInstances;
            electedRepresentatives.push_back(repIdx);

            if (summary.SharedInstances == 1u)
            {
                summary.RepresentativeInstanceId = repOut.InstanceId;
                summary.RepresentativeMinLod = repLod.MinLod;
                summary.RepresentativeMaxLod = repLod.MaxLod;
            }
        }

        // Match remaining instances against elected representatives within MaxSharedLodSpread.
        for (size_t idx : members)
        {
            if (resolved[idx])
                continue;

            BlasClassifiedInstance& instOut = result.Instances[idx];
            const NormalizedLodRange instLod{instOut.EffectiveMinLod, instOut.EffectiveMaxLod};

            size_t matchedRepIdx = instances.size();
            for (size_t repIdx : electedRepresentatives)
            {
                const BlasClassifiedInstance& repOut = result.Instances[repIdx];
                const NormalizedLodRange repLod{repOut.EffectiveMinLod, repOut.EffectiveMaxLod};
                if (LodRangesCompatible(instLod, repLod, config.MaxSharedLodSpread))
                {
                    matchedRepIdx = repIdx;
                    break;
                }
            }

            if (matchedRepIdx < instances.size())
            {
                const BlasClassifiedInstance& repOut = result.Instances[matchedRepIdx];
                instOut.Routing = BlasRouting::SharedExisting;
                instOut.RepresentativeInstanceId = repOut.InstanceId;
                instOut.BatchOrCacheKey = repOut.BatchOrCacheKey;
                resolved[idx] = 1u;
                ++stats.SharedExistingCount;
                ++summary.SharedInstances;
                continue;
            }

            if (IsSmallStaticCandidate(instances[idx], config))
            {
                smallStaticCandidates.push_back(idx);
            }
        }
    }

    // Batch small static singletons into MergedStatic when the threshold is met.
    if (smallStaticCandidates.size() >= minMergeCount)
    {
        std::sort(smallStaticCandidates.begin(), smallStaticCandidates.end(),
                  [&](size_t a, size_t b)
                  {
                      const BlasClassifiedInstance& ca = result.Instances[a];
                      const BlasClassifiedInstance& cb = result.Instances[b];
                      return std::tie(ca.GeometryId, ca.EffectiveMinLod, ca.EffectiveMaxLod, ca.InstanceId) <
                             std::tie(cb.GeometryId, cb.EffectiveMinLod, cb.EffectiveMaxLod, cb.InstanceId);
                  });

        for (size_t i = 0u; i < smallStaticCandidates.size(); ++i)
        {
            const size_t idx = smallStaticCandidates[i];
            const uint32 batchIndex = static_cast<uint32>(i / maxMergeBatchSize);
            BlasClassifiedInstance& instOut = result.Instances[idx];
            instOut.Routing = BlasRouting::MergedStatic;
            instOut.BatchOrCacheKey = batchIndex;
            resolved[idx] = 1u;
            ++stats.MergedStaticCount;
            ++geometrySummaries[instOut.GeometryId].MergedStaticInstances;
        }
        stats.MergedStaticBatchCount = static_cast<uint32>(
            (smallStaticCandidates.size() + maxMergeBatchSize - 1u) / maxMergeBatchSize);
    }

    // Route any remaining static singletons to CachedByLod (or Representative if disabled).
    for (size_t i = 0u; i < instances.size(); ++i)
    {
        if (resolved[i])
            continue;

        const uint32 compatFlags = static_cast<uint32>(instances[i].Flags & kCompatibilityFlagMask);
        BlasClassifiedInstance& instOut = result.Instances[i];
        BlasGeometryClassSummary& summary = geometrySummaries[instOut.GeometryId];
        const uint32 cacheKey = ComputeCacheKey(
            instOut.GeometryId, instOut.EffectiveMinLod, instOut.EffectiveMaxLod, compatFlags);

        if (config.CacheLoneStaticByLod)
        {
            instOut.Routing = BlasRouting::CachedByLod;
            instOut.BatchOrCacheKey = cacheKey;
            ++stats.CachedByLodCount;
            ++summary.CachedByLodInstances;
        }
        else
        {
            instOut.Routing = BlasRouting::Representative;
            instOut.RepresentativeInstanceId = instOut.InstanceId;
            instOut.BatchOrCacheKey = cacheKey;
            ++stats.RepresentativeCount;
            ++summary.SharedInstances;
            if (summary.SharedInstances == 1u)
            {
                summary.RepresentativeInstanceId = instOut.InstanceId;
                summary.RepresentativeMinLod = instOut.EffectiveMinLod;
                summary.RepresentativeMaxLod = instOut.EffectiveMaxLod;
            }
        }
        resolved[i] = 1u;
    }

    // Finalize geometry summaries sorted by GeometryId.
    result.GeometryClasses.reserve(geometrySummaries.size());
    for (const auto& pair : geometrySummaries)
    {
        result.GeometryClasses.push_back(pair.second);
    }
    std::sort(result.GeometryClasses.begin(), result.GeometryClasses.end(),
              [](const BlasGeometryClassSummary& a, const BlasGeometryClassSummary& b)
              {
                  return a.GeometryId < b.GeometryId;
              });

    stats.UniqueBlasBuildsRequired =
        stats.RepresentativeCount +
        stats.CachedByLodCount +
        stats.MergedStaticBatchCount +
        stats.UniqueDynamicCount;
    stats.SharedOrReusedCount =
        stats.SharedExistingCount +
        stats.PrebuiltCount +
        (stats.MergedStaticCount - stats.MergedStaticBatchCount);

    if (stats.TotalInstances > 0u)
    {
        stats.ReductionRatio = std::clamp(
            1.0f - static_cast<float>(stats.UniqueBlasBuildsRequired) /
                       static_cast<float>(stats.TotalInstances),
            0.0f,
            1.0f);
    }

    return result;
}

} // namespace GameEngine::Scene
