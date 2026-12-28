#include "Physics/BatchedPhysicsQuery.h"

#include "JobSystem/ParallelAlgorithms.h"
#include "Physics/PhysicsWorld.h"

#include <algorithm>

namespace GameEngine::Physics
{
namespace
{
JobSystem::WorkStealingThreadPool* ResolveQueryPool(const PhysicsWorld& world,
                                                    const BatchedQueryOptions& options,
                                                    JobSystem::WorkStealingThreadPool* explicitPool)
{
    if (options.ForceSequential)
        return nullptr;
    return explicitPool ? explicitPool : world.GetThreadPool();
}

void SortOverlapHits(std::vector<OverlapResult>& hits)
{
    std::sort(hits.begin(),
              hits.end(),
              [](const OverlapResult& a, const OverlapResult& b)
              {
                  if (a.body.Value() != b.body.Value())
                      return a.body.Value() < b.body.Value();
                  return a.userData < b.userData;
              });
}

template <typename QueryT, typename Fn>
uint32 DispatchClosestCastBatch(const PhysicsWorld& world,
                                std::span<const QueryT> queries,
                                std::vector<uint8>& outHits,
                                std::vector<RayCastResult>& outResults,
                                const BatchedQueryOptions& options,
                                JobSystem::WorkStealingThreadPool* explicitPool,
                                Fn&& executeOne)
{
    const size_t count = queries.size();
    outHits.assign(count, 0u);
    outResults.assign(count, RayCastResult{});
    if (count == 0u)
        return 0u;

    JobSystem::WorkStealingThreadPool* pool = ResolveQueryPool(world, options, explicitPool);
    const size_t minBatch = std::max<size_t>(1u, options.MinBatchSize);

    JobSystem::ParallelFor(
        pool,
        count,
        [&](size_t chunkBegin, size_t chunkEnd)
        {
            for (size_t i = chunkBegin; i < chunkEnd; ++i)
            {
                RayCastResult hit{};
                if (executeOne(queries[i], hit))
                {
                    outHits[i] = 1u;
                    outResults[i] = hit;
                }
            }
        },
        minBatch);

    uint32 hitCount = 0u;
    for (const uint8 hit : outHits)
    {
        if (hit != 0u)
            ++hitCount;
    }
    return hitCount;
}

template <typename QueryT, typename ResultT, typename Fn>
uint32 DispatchListQueryBatch(const PhysicsWorld& world,
                              std::span<const QueryT> queries,
                              std::vector<std::vector<ResultT>>& outResultLists,
                              const BatchedQueryOptions& options,
                              JobSystem::WorkStealingThreadPool* explicitPool,
                              Fn&& executeOne)
{
    const size_t count = queries.size();
    outResultLists.clear();
    outResultLists.resize(count);
    if (count == 0u)
        return 0u;

    JobSystem::WorkStealingThreadPool* pool = ResolveQueryPool(world, options, explicitPool);
    const size_t minBatch = std::max<size_t>(1u, options.MinBatchSize);

    JobSystem::ParallelFor(
        pool,
        count,
        [&](size_t chunkBegin, size_t chunkEnd)
        {
            for (size_t i = chunkBegin; i < chunkEnd; ++i)
                executeOne(queries[i], outResultLists[i]);
        },
        minBatch);

    uint32 hitCount = 0u;
    for (const auto& list : outResultLists)
    {
        if (!list.empty())
            ++hitCount;
    }
    return hitCount;
}
} // namespace

uint32 BatchedRayCast(const PhysicsWorld& world,
                      std::span<const RayCastQuery> queries,
                      std::vector<uint8>& outHits,
                      std::vector<RayCastResult>& outResults,
                      const BatchedQueryOptions& options,
                      JobSystem::WorkStealingThreadPool* pool)
{
    return DispatchClosestCastBatch(world,
                                    queries,
                                    outHits,
                                    outResults,
                                    options,
                                    pool,
                                    [&world](const RayCastQuery& q, RayCastResult& out)
                                    { return world.RayCast(q, out); });
}

uint32 BatchedRayCastAll(const PhysicsWorld& world,
                         std::span<const RayCastQuery> queries,
                         std::vector<std::vector<RayCastResult>>& outResultLists,
                         uint32 maxResultsPerQuery,
                         const BatchedQueryOptions& options,
                         JobSystem::WorkStealingThreadPool* pool)
{
    return DispatchListQueryBatch(world,
                                  queries,
                                  outResultLists,
                                  options,
                                  pool,
                                  [&world, maxResultsPerQuery](const RayCastQuery& q,
                                                               std::vector<RayCastResult>& out)
                                  { (void)world.RayCastAll(q, out, maxResultsPerQuery); });
}

uint32 BatchedSphereCast(const PhysicsWorld& world,
                         std::span<const SphereCastQuery> queries,
                         std::vector<uint8>& outHits,
                         std::vector<RayCastResult>& outResults,
                         const BatchedQueryOptions& options,
                         JobSystem::WorkStealingThreadPool* pool)
{
    return DispatchClosestCastBatch(world,
                                    queries,
                                    outHits,
                                    outResults,
                                    options,
                                    pool,
                                    [&world](const SphereCastQuery& q, RayCastResult& out)
                                    { return world.SphereCast(q, out); });
}

uint32 BatchedCapsuleCast(const PhysicsWorld& world,
                          std::span<const CapsuleCastQuery> queries,
                          std::vector<uint8>& outHits,
                          std::vector<RayCastResult>& outResults,
                          const BatchedQueryOptions& options,
                          JobSystem::WorkStealingThreadPool* pool)
{
    return DispatchClosestCastBatch(world,
                                    queries,
                                    outHits,
                                    outResults,
                                    options,
                                    pool,
                                    [&world](const CapsuleCastQuery& q, RayCastResult& out)
                                    { return world.CapsuleCast(q, out); });
}

uint32 BatchedBoxOverlap(const PhysicsWorld& world,
                         std::span<const BoxOverlapQuery> queries,
                         std::vector<std::vector<OverlapResult>>& outResultLists,
                         uint32 maxResultsPerQuery,
                         const BatchedQueryOptions& options,
                         JobSystem::WorkStealingThreadPool* pool)
{
    const bool sortHits = options.SortOverlapResults;
    return DispatchListQueryBatch(world,
                                  queries,
                                  outResultLists,
                                  options,
                                  pool,
                                  [&world, maxResultsPerQuery, sortHits](const BoxOverlapQuery& q,
                                                                         std::vector<OverlapResult>& out)
                                  {
                                      if (world.BoxOverlap(q, out, maxResultsPerQuery) && sortHits)
                                          SortOverlapHits(out);
                                  });
}

uint32 BatchedSphereOverlap(const PhysicsWorld& world,
                            std::span<const SphereOverlapQuery> queries,
                            std::vector<std::vector<OverlapResult>>& outResultLists,
                            uint32 maxResultsPerQuery,
                            const BatchedQueryOptions& options,
                            JobSystem::WorkStealingThreadPool* pool)
{
    const bool sortHits = options.SortOverlapResults;
    return DispatchListQueryBatch(world,
                                  queries,
                                  outResultLists,
                                  options,
                                  pool,
                                  [&world, maxResultsPerQuery, sortHits](const SphereOverlapQuery& q,
                                                                         std::vector<OverlapResult>& out)
                                  {
                                      if (world.SphereOverlap(q, out, maxResultsPerQuery) && sortHits)
                                          SortOverlapHits(out);
                                  });
}

} // namespace GameEngine::Physics
