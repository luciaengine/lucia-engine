#pragma once

#include "Animation/Humanoid/CanonicalHumanoidPose.h"
#include "Mathematics/Vector3.h"

#include <cstdint>

namespace GameEngine::AjianMotion
{

/// Sparse key-input pose targets (root, head, hands, feet) in character space (meters, Y-up, +Z forward).
struct AjianSparseTargets
{
    Mathematics::Vector3 RootPosition{0.0f, 0.96f, 0.0f};
    float RootYawRadians = 0.0f;

    /// Sparse input density matching upstream 7 / 13 / 21 pose reconstruction modes.
    std::uint8_t InputPoseCount = 21u;

    Mathematics::Vector3 HeadTarget{0.0f, 1.62f, 0.0f};
    bool HasHeadTarget = false;

    Mathematics::Vector3 LeftHandTarget{-0.35f, 1.12f, 0.25f};
    bool HasLeftHandTarget = false;

    Mathematics::Vector3 RightHandTarget{0.35f, 1.12f, 0.25f};
    bool HasRightHandTarget = false;

    Mathematics::Vector3 LeftFootTarget{-0.10f, 0.06f, 0.0f};
    bool HasLeftFootTarget = false;

    Mathematics::Vector3 RightFootTarget{0.10f, 0.06f, 0.0f};
    bool HasRightFootTarget = false;
};

/// Reconstructs a full-body CanonicalHumanoidPose from sparse head/hand/foot/root targets
/// using analytical spine inclination, clavicle/ankle conditioning for 13/21 input densities,
/// and 2-bone limb inverse kinematics.
void ReconstructPoseFromSparseTargets(const AjianSparseTargets& targets,
                                      Animation::CanonicalHumanoidPose& outPose);

} // namespace GameEngine::AjianMotion
