#pragma once

#include "KimodoConstraintSolver.h"

#include "ECS/ECS.h"
#include "ECS/Systems.h"

#include <cstdint>

namespace GameEngine::KimodoMotion
{

/// Evaluates two-stage kinematic motion synthesis per entity and drives SkeletonStore
/// (`CompactSkinMatrices` + `ExternalPoseActive = true`) and optional child bone transforms.
class KimodoMotionSystem : public ECS::ISystem
{
  public:
    KimodoMotionSystem() = default;
    ~KimodoMotionSystem() override = default;

    const char* GetName() const override { return "KimodoMotionSystem"; }
    bool RequiresExclusiveUpdate() const override { return true; }
    bool HasScheduledWork(ECS::World& world) override;
    void Update(ECS::World& world, float32 deltaTime) override;

    static bool GetLastClip(std::uint64_t worldId, ECS::EntityHandle entity, KimodoMotionClip& outClip);
    static bool GetLastPose(std::uint64_t worldId,
                            ECS::EntityHandle entity,
                            Animation::CanonicalHumanoidPose& outPose,
                            KimodoTrajectorySample& outRoot);
    static void ReleaseEntity(std::uint64_t worldId, ECS::EntityHandle entity);
    static void ClearWorld(std::uint64_t worldId);
    static void ClearAll();
};

} // namespace GameEngine::KimodoMotion
