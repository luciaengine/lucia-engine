#pragma once

#include "Animation/AnimationPose.h"
#include "Animation/PoseUtilities.h"
#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "Types/FlatMap.h"

#include <array>
#include <cstdint>
#include <limits>
#include <string>
#include <variant>
#include <vector>

namespace GameEngine::Animation
{

enum class ControlRigValueType : uint8_t
{
    Float,
    Vector3,
    Quaternion,
};

using ControlRigValue = std::variant<float, Mathematics::Vector3, Mathematics::Quaternion>;

enum class ControlRigNodeType : uint8_t
{
    Parameter,
    MathOp,
    Aim,
    TwoBoneIK,
    TransformConstraint,
    ParentSpaceBlend,
    Spring,
};

enum class ControlRigMathOp : uint8_t
{
    Add,
    Subtract,
    Multiply,
    Divide,
    Lerp,
    Clamp,
    Abs,
    Min,
    Max,
};

enum class ControlRigPin : uint8_t
{
    InputA = 0,
    InputB = 1,
    Target = 2,
    Pole = 3,
    Weight = 4,
    Rotation = 5,
    Count = 6,
};

struct ControlRigNode
{
    static constexpr uint32_t kInvalidBone = std::numeric_limits<uint32_t>::max();

    uint32_t Id = 0u;
    std::string Name;
    ControlRigNodeType Type = ControlRigNodeType::Parameter;
    ControlRigMathOp MathOp = ControlRigMathOp::Add;

    // Bone indices consumed by procedural rig nodes.
    uint32_t BoneIndex = kInvalidBone;
    uint32_t RootBone = 0u;
    uint32_t MidBone = 0u;
    uint32_t TipBone = 0u;
    uint32_t SourceBone = kInvalidBone;
    uint32_t ParentBoneA = kInvalidBone;
    uint32_t ParentBoneB = kInvalidBone;

    // Node configuration parameters.
    Mathematics::Vector3 AimAxis{0.0f, 0.0f, 1.0f};
    Mathematics::Vector3 UpVector{0.0f, 1.0f, 0.0f};
    float MaxAngleRadians = 3.14159265f;
    Mathematics::Vector3 PositionOffset{0.0f, 0.0f, 0.0f};
    Mathematics::Quaternion RotationOffset = Mathematics::Quaternion::Identity();
    float Stiffness = 40.0f;
    float Damping = 8.0f;
    float Mass = 1.0f;
    float Weight = 1.0f;
    float MinValue = 0.0f;
    float MaxValue = 1.0f;
    bool AffectPosition = true;
    bool AffectRotation = true;
    bool AffectScale = false;
    bool WorldSpace = true;

    // Default value / output type selector for Parameter and MathOp nodes.
    ControlRigValue DefaultValue = 0.0f;
};

struct ControlRigLink
{
    uint32_t FromNode = 0u;
    uint32_t ToNode = 0u;
    ControlRigPin ToPin = ControlRigPin::InputA;
};

/// Procedural typed node graph with Kahn topological compilation, strict cycle
/// rejection, pin type validation, and zero steady-state heap allocations.
class ControlRig
{
public:
    uint32_t AddNode(ControlRigNode node);
    bool Connect(uint32_t fromNodeId, uint32_t toNodeId, ControlRigPin toPin);
    bool WouldCreateCycle(uint32_t fromNodeId, uint32_t toNodeId) const;

    bool Compile();
    bool IsCompiled() const { return m_Compiled; }
    void Clear();
    void ResetSprings();

    bool Evaluate(AnimationPose& pose,
                  const std::vector<int32_t>& parentIndices,
                  float deltaTime);

    bool SetParameter(uint32_t nodeId, const ControlRigValue& value);
    const ControlRigValue* GetNodeValue(uint32_t nodeId) const;
    const ControlRigNode* GetNode(uint32_t nodeId) const;
    const std::vector<uint32_t>& GetEvaluationOrder() const { return m_EvalOrder; }
    const std::string& GetLastError() const { return m_LastError; }

    static ControlRigValueType GetValueType(const ControlRigValue& value);
    static ControlRigValueType GetNodeOutputType(const ControlRigNode& node);

private:
    struct SpringState
    {
        Mathematics::Vector3 Position{0.0f, 0.0f, 0.0f};
        Mathematics::Vector3 Velocity{0.0f, 0.0f, 0.0f};
        bool Initialized = false;
    };

    using PinLinkTable = std::array<int32_t, static_cast<size_t>(ControlRigPin::Count)>;

    bool IsPinTypeCompatible(const ControlRigNode& fromNode,
                             const ControlRigNode& toNode,
                             ControlRigPin pin) const;
    const ControlRigValue* ReadLinkedValue(size_t nodeIndex, ControlRigPin pin) const;
    ControlRigValue EvaluateMathOp(size_t nodeIndex, const ControlRigNode& node) const;
    void EvaluateAimNode(size_t nodeIndex, const ControlRigNode& node,
                         AnimationPose& pose, const std::vector<int32_t>& parentIndices);
    void EvaluateTwoBoneIKNode(size_t nodeIndex, const ControlRigNode& node,
                               AnimationPose& pose, const std::vector<int32_t>& parentIndices,
                               float deltaTime);
    void EvaluateTransformConstraintNode(size_t nodeIndex, const ControlRigNode& node,
                                         AnimationPose& pose, const std::vector<int32_t>& parentIndices);
    void EvaluateParentSpaceBlendNode(size_t nodeIndex, const ControlRigNode& node,
                                      AnimationPose& pose, const std::vector<int32_t>& parentIndices);
    void EvaluateSpringNode(size_t nodeIndex, const ControlRigNode& node,
                            AnimationPose& pose, const std::vector<int32_t>& parentIndices,
                            float deltaTime);

    uint32_t m_NextNodeId = 1u;
    std::vector<ControlRigNode> m_Nodes;
    std::vector<ControlRigLink> m_Links;
    FlatMap<uint32_t, size_t> m_IdToIndex;

    bool m_Compiled = false;
    std::string m_LastError;
    std::vector<uint32_t> m_EvalOrder;
    std::vector<size_t> m_EvalIndices;
    std::vector<PinLinkTable> m_IncomingLinks;
    std::vector<ControlRigValue> m_NodeValues;
    std::vector<SpringState> m_SpringStates;
    WorldSpacePose m_ScratchWorld;
};

} // namespace GameEngine::Animation
