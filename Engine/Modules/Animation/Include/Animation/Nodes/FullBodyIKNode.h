#pragma once

#include "Animation/AnimGraphNode.h"
#include "Animation/AnimationPose.h"
#include "Animation/PoseUtilities.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"

#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace GameEngine::Animation
{

/// Single end-effector goal for FullBodyIKNode.
struct FullBodyIKEffector
{
    uint32_t BoneIndex = 0u;
    Mathematics::Vector3 TargetPosition{0.0f, 0.0f, 0.0f};
    Mathematics::Quaternion TargetRotation = Mathematics::Quaternion::Identity();
    float PositionWeight = 1.0f;
    float RotationWeight = 0.0f;
    uint32_t Priority = 0u;
    uint32_t MaxChainLength = 0u; // 0 = walk to skeleton root
};

/// Swing-twist angular limit and bending stiffness for one bone.
struct BoneAngularLimit
{
    uint32_t BoneIndex = 0u;
    Mathematics::Quaternion RestLocalRotation = Mathematics::Quaternion::Identity();
    Mathematics::Vector3 TwistAxis{0.0f, 1.0f, 0.0f};
    float MaxSwingRadians = 1.0472f;
    float MinTwistRadians = -0.7854f;
    float MaxTwistRadians = 0.7854f;
    float Stiffness = 0.0f; // 0 = free, 1 = rigid
};

/// Center-of-mass balance weighting settings shifting the pelvis toward a support point.
struct FullBodyBalanceSettings
{
    bool Enabled = false;
    uint32_t PelvisBoneIndex = 0u;
    Mathematics::Vector3 SupportCenter{0.0f, 0.0f, 0.0f};
    float Weight = 0.5f;
    float MaxShiftDistance = 0.35f;
    std::vector<float> BoneMassWeights; // Optional per-bone mass; empty = uniform mass
};

/// Multi-effector iterative damped-CCD full-body IK solver supporting per-bone
/// swing-twist angular limits, stiffness weights, effector priorities, and
/// center-of-mass pelvis balance compensation.
class FullBodyIKNode : public AnimGraphNode
{
public:
    void SetSource(std::unique_ptr<AnimGraphNode> node);
    void SetParentIndices(const std::vector<int32_t>& parentIndices);
    void SetEffectors(std::span<const FullBodyIKEffector> effectors);
    void AddEffector(const FullBodyIKEffector& effector);
    void ClearEffectors();
    void SetAngularLimits(std::span<const BoneAngularLimit> limits);
    void SetBalanceSettings(const FullBodyBalanceSettings& settings);
    void SetMaxIterations(uint32_t maxIterations);
    void SetTolerance(float tolerance);
    void SetWeight(float weight);

    const AnimGraphNode* GetSource() const { return m_Source.get(); }
    const std::vector<FullBodyIKEffector>& GetEffectors() const { return m_Effectors; }
    const std::vector<BoneAngularLimit>& GetAngularLimits() const { return m_AngularLimits; }
    const FullBodyBalanceSettings& GetBalanceSettings() const { return m_Balance; }
    uint32_t GetMaxIterations() const { return m_MaxIterations; }
    float GetTolerance() const { return m_Tolerance; }
    float GetWeight() const { return m_Weight; }

    float GetLastMaxError() const { return m_LastMaxError; }
    uint32_t GetLastIterations() const { return m_LastIterations; }
    Mathematics::Vector3 GetLastCenterOfMass() const { return m_LastCenterOfMass; }

    /// Apply a swing-twist angular limit directly to a local bone rotation.
    static Mathematics::Quaternion ClampBoneRotation(const Mathematics::Quaternion& localRotation,
                                                     const BoneAngularLimit& limit);

    void Evaluate(EvaluationContext& ctx, AnimationPose& outPose) override;

private:
    static constexpr uint32_t kDefaultMaxIterations = 12u;
    static constexpr float kDefaultTolerance = 0.005f;

    void RebuildSolverCaches(uint32_t boneCount);
    Mathematics::Vector3 ComputeCenterOfMass(const WorldSpacePose& worldPose, uint32_t boneCount) const;
    void ApplyBalanceShift(AnimationPose& pose, uint32_t boneCount);

    std::unique_ptr<AnimGraphNode> m_Source;
    std::vector<int32_t> m_ParentIndices;
    std::vector<FullBodyIKEffector> m_Effectors;
    std::vector<BoneAngularLimit> m_AngularLimits;
    FullBodyBalanceSettings m_Balance{};
    uint32_t m_MaxIterations = kDefaultMaxIterations;
    float m_Tolerance = kDefaultTolerance;
    float m_Weight = 1.0f;

    float m_LastMaxError = 0.0f;
    uint32_t m_LastIterations = 0u;
    Mathematics::Vector3 m_LastCenterOfMass{0.0f, 0.0f, 0.0f};

    // Cached lookup structures and scratch buffers for zero steady-state allocations.
    bool m_CacheDirty = true;
    uint32_t m_CachedBoneCount = 0u;
    std::vector<uint32_t> m_SortedEffectorOrder;
    std::vector<int32_t> m_BoneToLimit;
    std::vector<uint32_t> m_BoneShareCounts;
    std::vector<uint32_t> m_ScratchChain;
    AnimationPose m_ScratchOriginal;
    WorldSpacePose m_ScratchWorld;
};

} // namespace GameEngine::Animation
