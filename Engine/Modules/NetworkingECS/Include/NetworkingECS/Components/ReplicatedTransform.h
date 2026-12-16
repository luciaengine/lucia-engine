#pragma once

#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "Types/Types.h"

#include <cstdint>

namespace GameEngine::NetworkingECS
{

// Snapshot and remote interpolation state for replicated entity transforms and velocities.
struct ReplicatedTransform
{
    Mathematics::Vector3 TargetPosition{};
    Mathematics::Quaternion TargetRotation = Mathematics::Quaternion::Identity();
    Mathematics::Vector3 LinearVelocity{};
    Mathematics::Vector3 AngularVelocity{};
    uint32 LastSnapshotTick = 0u;
    float32 InterpolationSpeed = 16.0f;
    bool ReplicateVelocity = true;
    bool HasRemoteSnapshot = false;
};

} // namespace GameEngine::NetworkingECS
