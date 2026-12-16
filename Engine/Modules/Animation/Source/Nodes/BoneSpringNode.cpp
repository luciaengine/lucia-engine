#include "Animation/Nodes/BoneSpringNode.h"
#include "Animation/AnimationPose.h"
#include "Animation/EvaluationContext.h"
#include "Mathematics/Interpolation.h"

namespace GameEngine::Animation
{

void BoneSpringNode::SetSource(std::unique_ptr<AnimGraphNode> node)
{
    m_Source = std::move(node);
}

void BoneSpringNode::SetParentIndices(const std::vector<int32_t>& parentIndices)
{
    m_ParentIndices = parentIndices;
}

void BoneSpringNode::SetConfigs(const std::span<const BoneSpringConfig> configs)
{
    const std::vector<BoneSpringCollider> prevColliders = m_Solver.GetColliders();
    m_Solver.Configure(configs, prevColliders);
}

void BoneSpringNode::SetColliders(const std::span<const BoneSpringCollider> colliders)
{
    m_Solver.SetColliders(colliders);
}

void BoneSpringNode::SetEnvironment(const BoneSpringEnvironment& env)
{
    m_Environment = env;
}

void BoneSpringNode::SetWeight(const float weight)
{
    m_Weight = Math::Clamp01(weight);
}

void BoneSpringNode::Reset()
{
    m_Solver.Reset();
}

const AnimGraphNode* BoneSpringNode::GetSource() const
{
    return m_Source.get();
}

float BoneSpringNode::GetWeight() const
{
    return m_Weight;
}

const BoneSpringSolver& BoneSpringNode::GetSolver() const
{
    return m_Solver;
}

void BoneSpringNode::Evaluate(EvaluationContext& ctx, AnimationPose& outPose)
{
    if (m_Source)
        m_Source->Evaluate(ctx, outPose);

    if (m_Weight <= 0.0f || outPose.BoneCount == 0u || m_ParentIndices.size() < outPose.BoneCount)
        return;

    m_Solver.Solve(outPose, m_ParentIndices, ctx.DeltaTime, m_Environment, m_Weight);
}

} // namespace GameEngine::Animation
