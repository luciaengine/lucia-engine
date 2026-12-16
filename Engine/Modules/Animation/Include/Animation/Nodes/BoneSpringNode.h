#pragma once

#include "Animation/AnimGraphNode.h"
#include "Animation/BoneSpringSolver.h"

#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace GameEngine::Animation
{

/// Animation graph node applying BoneSpringSolver secondary motion over its source pose.
class BoneSpringNode : public AnimGraphNode
{
public:
    void SetSource(std::unique_ptr<AnimGraphNode> node);
    void SetParentIndices(const std::vector<int32_t>& parentIndices);
    void SetConfigs(std::span<const BoneSpringConfig> configs);
    void SetColliders(std::span<const BoneSpringCollider> colliders);
    void SetEnvironment(const BoneSpringEnvironment& env);
    void SetWeight(float weight);
    void Reset();

    const AnimGraphNode* GetSource() const;
    const std::vector<int32_t>& GetParentIndices() const { return m_ParentIndices; }
    const BoneSpringEnvironment& GetEnvironment() const { return m_Environment; }
    float GetWeight() const;
    const BoneSpringSolver& GetSolver() const;

    void Evaluate(EvaluationContext& ctx, AnimationPose& outPose) override;

private:
    std::unique_ptr<AnimGraphNode> m_Source;
    std::vector<int32_t> m_ParentIndices;
    BoneSpringEnvironment m_Environment{};
    BoneSpringSolver m_Solver;
    float m_Weight = 1.0f;
};

} // namespace GameEngine::Animation
