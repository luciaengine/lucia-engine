#pragma once

#include "Physics/PhysicsQuery.h"

#include <span>
#include <vector>

namespace JobSystem
{
class WorkStealingThreadPool;
}

namespace GameEngine::Physics
{
class PhysicsWorld;

/// Controls worker dispatch and result determinism for batched scene queries.
struct BatchedQueryOptions
{
    size_t MinBatchSize = 64u;      ///< Queries per worker chunk; smaller batches run inline.
    bool SortOverlapResults = true; ///< Sort overlap hits by (BodyHandle, UserData) for determinism.
    bool ForceSequential = false;   ///< Runs inline on the calling thread for parity tests/diagnostics.
};

/// Dispatches a batch of raycasts across JobSystem workers and writes indexed results.
/// Uses uint8 hit flags instead of std::vector<bool> to avoid concurrent bit-pack races.
/// Safe when no physics Step, body creation/destruction, or heightfield update runs concurrently.
uint32 BatchedRayCast(const PhysicsWorld& world,
                      std::span<const RayCastQuery> queries,
                      std::vector<uint8>& outHits,
                      std::vector<RayCastResult>& outResults,
                      const BatchedQueryOptions& options = {},
                      JobSystem::WorkStealingThreadPool* pool = nullptr);

/// Dispatches a batch of multi-hit raycasts across JobSystem workers with deterministic indexed output.
uint32 BatchedRayCastAll(const PhysicsWorld& world,
                         std::span<const RayCastQuery> queries,
                         std::vector<std::vector<RayCastResult>>& outResultLists,
                         uint32 maxResultsPerQuery = 64u,
                         const BatchedQueryOptions& options = {},
                         JobSystem::WorkStealingThreadPool* pool = nullptr);

/// Dispatches a batch of sphere casts across JobSystem workers with deterministic indexed output.
uint32 BatchedSphereCast(const PhysicsWorld& world,
                         std::span<const SphereCastQuery> queries,
                         std::vector<uint8>& outHits,
                         std::vector<RayCastResult>& outResults,
                         const BatchedQueryOptions& options = {},
                         JobSystem::WorkStealingThreadPool* pool = nullptr);

/// Dispatches a batch of capsule casts across JobSystem workers with deterministic indexed output.
uint32 BatchedCapsuleCast(const PhysicsWorld& world,
                          std::span<const CapsuleCastQuery> queries,
                          std::vector<uint8>& outHits,
                          std::vector<RayCastResult>& outResults,
                          const BatchedQueryOptions& options = {},
                          JobSystem::WorkStealingThreadPool* pool = nullptr);

/// Dispatches a batch of box overlap queries across JobSystem workers with deterministic indexed output.
uint32 BatchedBoxOverlap(const PhysicsWorld& world,
                         std::span<const BoxOverlapQuery> queries,
                         std::vector<std::vector<OverlapResult>>& outResultLists,
                         uint32 maxResultsPerQuery = 64u,
                         const BatchedQueryOptions& options = {},
                         JobSystem::WorkStealingThreadPool* pool = nullptr);

/// Dispatches a batch of sphere overlap queries across JobSystem workers with deterministic indexed output.
uint32 BatchedSphereOverlap(const PhysicsWorld& world,
                            std::span<const SphereOverlapQuery> queries,
                            std::vector<std::vector<OverlapResult>>& outResultLists,
                            uint32 maxResultsPerQuery = 64u,
                            const BatchedQueryOptions& options = {},
                            JobSystem::WorkStealingThreadPool* pool = nullptr);

} // namespace GameEngine::Physics
