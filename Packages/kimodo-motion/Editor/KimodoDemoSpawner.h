#pragma once

#include "KimodoSkeletonMap.h"

#include "ECS/ECS.h"
#include "Mathematics/Vector3.h"

#include <string>
#include <vector>

namespace GameEngine::KimodoMotion
{

struct KimodoSpawnReport
{
    ECS::EntityHandle RootEntity{};
    std::vector<ECS::EntityHandle> CreatedEntities;
    std::vector<std::string> AttachedComponents;
    std::vector<std::string> MissingComponents;
    std::string Summary;
};

/// Spawns a single visible articulated humanoid driven by KimodoMotion and SkeletonStore.
KimodoSpawnReport SpawnKimodoDemoHumanoid(ECS::World& world,
                                          const Mathematics::Vector3& position,
                                          KimodoSkeletonKind kind,
                                          bool core30Only,
                                          const std::string& prompt,
                                          ECS::EntityHandle parent = {},
                                          bool notifyAndSelect = true);

/// Spawns a showcase stage of 5 visible articulated humanoids side by side exercising
/// AjianMotion, NekoAnimator, CrayonHumans, KimodoMotion, and Audio2Face via ComponentRegistry.
KimodoSpawnReport SpawnAllFiveAnimationDemos(ECS::World& world);

} // namespace GameEngine::KimodoMotion
