#pragma once

#include "Animation/AnimGraphNode.h"
#include "AssetCore/GUID.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/WorldPosition.h"

#include <memory>
#include <span>

namespace GameEngine::Animation
{
class AnimationClip;

// Queries use world meters. The host excludes the character's own collider.
struct MotionEnvironment
{
    struct Agent
    {
        Mathematics::WorldPosition Position;
        Mathematics::Vector3 Velocity;
        uint64 Owner = 0;
    };

    std::span<const Agent> Crowd;
    uint64 Owner = 0;
    Mathematics::WorldPosition Position;
    Mathematics::Quaternion Rotation;
    bool ExtractRoot = false;
    virtual ~MotionEnvironment() = default;
    // Signed surface offset from the supplied point and the upward world normal.
    virtual bool Ground(Mathematics::WorldPosition, float&, Mathematics::Vector3&) const { return false; }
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
    MotionEnvironment::Agent DescribeAgent(const MotionEnvironment& frame) const;
    void AddClip(std::shared_ptr<AnimationClip> clip);
    void Evaluate(EvaluationContext& ctx, AnimationPose& outPose) override;

private:
    struct State;
    GUID m_Model;
    std::unique_ptr<State> m_State;
};
} // namespace GameEngine::Animation
