#pragma once

#include "ECS/ECS.h"
#include "Mathematics/Vector3.h"

#include <string>

namespace GameEngine::Audio2Face
{

struct Audio2FaceSpawnReport
{
    ECS::EntityHandle RootEntity{};
    std::string Summary;
};

/// Spawns an articulated talking-face rig carrying Audio2Face + 52-channel MorphTargetWeights.
Audio2FaceSpawnReport SpawnTalkingFaceDemo(ECS::World& world,
                                           const Mathematics::Vector3& position);

} // namespace GameEngine::Audio2Face
