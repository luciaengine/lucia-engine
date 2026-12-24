#include "PhysicsECS/Systems/PhysicsWritebackSystem.h"

#include "PhysicsPoseWriteback.h"

#include "PhysicsECS/PhysicsWorldService.h"

#include "PhysicsECS/Components/KinematicBody.h"
#include "PhysicsECS/Components/MovingPlatform.h"
#include "PhysicsECS/Components/PhysicsBody.h"

#include "Components/Transform.h"
#include "ECS/Query.h"

#include <algorithm>
#include <atomic>
#include <mutex>
#include <vector>

namespace GameEngine::PhysicsECS
{
namespace
{
// Lower than QueryPolicy::MinBatchSizeDefaultBatch so physics-heavy scenes fan out across workers.
constexpr std::size_t kMinWritebackBatch = 256;

template <typename QueryT>
void RunChunkedWriteback(ECS::World& world, Physics::PhysicsWorld& pw, float32 alpha, QueryT& query,
                         ECS::ComponentTypeId worldTransformType, bool feedOn,
                         std::atomic<uint32>& totalComposed, std::atomic<size_t>& chunksRun,
                         std::mutex& stampMutex, std::vector<ECS::EntityHandle>& transformStampChunks,
                         std::vector<ECS::EntityHandle>& worldStampChunks)
{
    query.ParallelBatchEach(
        [&](const ECS::EntityHandle* entities,
            const GameEngine::Components::Transform* readTransforms,
            const GameEngine::Components::WorldTransform* readWorlds,
            GameEngine::Components::PhysicsBody* bodyCol,
            std::size_t chunkCount)
        {
            // Bound as Read so unchanged chunks keep their column versions; changed chunks are
            // stamped once in a single batch after the pass (same contract as TransformHierarchySystem).
            auto* transforms = const_cast<GameEngine::Components::Transform*>(readTransforms);
            auto* worlds = const_cast<GameEngine::Components::WorldTransform*>(readWorlds);

            thread_local std::vector<ECS::EntityHandle> tl_DirtyWorlds;
            tl_DirtyWorlds.clear();

            std::size_t firstTransformChanged = chunkCount;
            std::size_t firstWorldChanged = chunkCount;
            uint32 chunkComposed = 0;

            for (std::size_t row = 0; row < chunkCount; ++row)
            {
                auto& body = bodyCol[row];
                if (!body.initialized || !pw.IsBodyValid(body.body))
                    continue;

                const Physics::Transform* interpolateFrom =
                    (body.hasPrevPhysicsTransform && alpha < 1.0f) ? &body.prevPhysicsTransform : nullptr;
                const PhysicsPoseWritebackResult result = WritePhysicsPoseDirect(
                    pw.GetBodyTransform(body.body), interpolateFrom, alpha,
                    transforms[row], worlds[row], body.WritebackRecord);
                if (!result.Composed)
                    continue;

                body.WritebackRecord = result.Record;
                ++chunkComposed;
                if (result.TransformChanged)
                    firstTransformChanged = std::min(firstTransformChanged, row);
                if (result.WorldTransformChanged)
                {
                    firstWorldChanged = std::min(firstWorldChanged, row);
                    if (feedOn)
                        tl_DirtyWorlds.push_back(entities[row]);
                }
            }

            if (!tl_DirtyWorlds.empty())
                world.EmitComponentDirtyBatch(worldTransformType, tl_DirtyWorlds.data(), tl_DirtyWorlds.size());

            if (firstTransformChanged < chunkCount || firstWorldChanged < chunkCount)
            {
                std::lock_guard lock(stampMutex);
                if (firstTransformChanged < chunkCount)
                    transformStampChunks.push_back(entities[firstTransformChanged]);
                if (firstWorldChanged < chunkCount)
                    worldStampChunks.push_back(entities[firstWorldChanged]);
            }

            if (chunkComposed > 0)
                totalComposed.fetch_add(chunkComposed, std::memory_order_relaxed);
            chunksRun.fetch_add(1, std::memory_order_relaxed);
        },
        kMinWritebackBatch);
}
} // namespace

void PhysicsWritebackSystem::Update(ECS::World& world, float32 /*deltaTime*/)
{
    m_LastParallelChunkCount = 0;
    auto* pw = PhysicsWorldService::TryGet();
    if (!pw)
        return;

    const float32 alpha = world.GetSimulationClock().GetAlpha();
    const auto transformType = ECS::GetComponentTypeId<GameEngine::Components::Transform>();
    const auto worldTransformType = ECS::GetComponentTypeId<GameEngine::Components::WorldTransform>();
    const bool feedOn = world.IsComponentDirtyFeedEnabledFor(worldTransformType);

    std::atomic<uint32> totalComposed{0};
    std::atomic<size_t> chunksRun{0};
    std::mutex stampMutex;
    std::vector<ECS::EntityHandle> transformStampChunks;
    std::vector<ECS::EntityHandle> worldStampChunks;

    auto bodies = world.Query<
        ECS::Read<GameEngine::Components::Transform>,
        ECS::Read<GameEngine::Components::WorldTransform>,
        ECS::Write<GameEngine::Components::PhysicsBody>>();
    // A kinematic body follows its Transform (PhysicsStepSystem moves it there over the frame's steps), so
    // the Transform is the source and is not written back. Leaving its chunks out of the visit also leaves
    // their WorldTransform unstamped, so the step's change gate sees only the bodies that moved.
    bodies.Without<GameEngine::Components::KinematicBody>();
    RunChunkedWriteback(world, *pw, alpha, bodies, worldTransformType, feedOn, totalComposed, chunksRun,
                        stampMutex, transformStampChunks, worldStampChunks);

    // A moving platform is the exception: MovingPlatformSystem moves its kinematic body, and the body
    // pose is the source of its Transform.
    auto platforms = world.Query<
        ECS::Read<GameEngine::Components::Transform>,
        ECS::Read<GameEngine::Components::WorldTransform>,
        ECS::Write<GameEngine::Components::PhysicsBody>>();
    platforms.With<GameEngine::Components::KinematicBody, GameEngine::Components::MovingPlatform>();
    RunChunkedWriteback(world, *pw, alpha, platforms, worldTransformType, feedOn, totalComposed, chunksRun,
                        stampMutex, transformStampChunks, worldStampChunks);

    if (!transformStampChunks.empty())
        world.StampComponentWriteBatch(transformStampChunks.data(), transformStampChunks.size(), transformType);
    if (!worldStampChunks.empty())
        world.StampComponentWriteBatch(worldStampChunks.data(), worldStampChunks.size(), worldTransformType);

    m_LastParallelChunkCount = world.GetJobSystem() ? chunksRun.load(std::memory_order_relaxed) : 0u;
    PhysicsWorldService::SetLastBodiesComposed(totalComposed.load(std::memory_order_relaxed));
}

} // namespace GameEngine::PhysicsECS
