#pragma once

#include "Animation/AnimGraphNode.h"
#include "AssetCore/GUID.h"

#include <memory>

namespace GameEngine::Animation
{
class AnimationClip;

// The model supplies the clips when the graph binds. Each graph owns its playback
// cursor. VelocityX, VelocityZ and TurnRate are local meters/s and radians/s.
class MotionMatchingNode final : public AnimGraphNode
{
public:
    explicit MotionMatchingNode(const GUID& model);
    ~MotionMatchingNode() override;

    const GUID& GetModelGuid() const { return m_Model; }
    void AddClip(std::shared_ptr<AnimationClip> clip);
    void Evaluate(EvaluationContext& ctx, AnimationPose& outPose) override;

private:
    struct State;
    GUID m_Model;
    std::unique_ptr<State> m_State;
};
} // namespace GameEngine::Animation
