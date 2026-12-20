#pragma once

#include "Animation/AnimGraphNode.h"
#include "AssetCore/GUID.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/WorldPosition.h"

#include <memory>

namespace GameEngine::Animation
{
class AnimationClip;

// Queries use world meters. The host excludes the character's own collider.
struct MotionEnvironment
{
    Mathematics::WorldPosition Position;
    Mathematics::Quaternion Rotation;
    bool ExtractRoot = false;
    virtual ~MotionEnvironment() = default;
    virtual bool Blocked(Mathematics::WorldPosition, Mathematics::WorldPosition) const { return false; }
};

// The model supplies the clips when the graph binds. Each graph owns its playback
// cursor. VelocityX, VelocityZ and TurnRate are local meters/s and radians/s.
class MotionMatchingNode final : public AnimGraphNode
{
public:
    explicit MotionMatchingNode(const GUID& model);
    ~MotionMatchingNode() override;

    const GUID& GetModelGuid() const { return m_Model; }
    bool SharesDatabaseWith(const MotionMatchingNode& other) const;
    void AddClip(std::shared_ptr<AnimationClip> clip);
    void Evaluate(EvaluationContext& ctx, AnimationPose& outPose) override;

private:
    struct State;
    GUID m_Model;
    std::unique_ptr<State> m_State;
};
} // namespace GameEngine::Animation
