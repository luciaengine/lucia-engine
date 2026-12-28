#include "Animation/ControlRig.h"

#include "Animation/EvaluationContext.h"
#include "Animation/Nodes/TwoBoneIKNode.h"
#include "Animation/QuaternionMath.h"
#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <numbers>
#include <queue>

namespace GameEngine::Animation
{
namespace
{
constexpr float kMinSafeLenSq = 1e-10f;
constexpr float kMaxSpringSubstep = 1.0f / 60.0f;
constexpr uint32_t kMaxSpringSubsteps = 8u;

Mathematics::Quaternion RotationBetweenVectors(const Mathematics::Vector3& from,
                                               const Mathematics::Vector3& to)
{
    const float dot = std::clamp(Mathematics::Vector3::Dot(from, to), -1.0f, 1.0f);
    if (dot < -0.9999f)
    {
        Mathematics::Vector3 perp = Mathematics::Vector3::Cross(Mathematics::Vector3(1.0f, 0.0f, 0.0f), from);
        if (perp.LengthSquared() < 1e-6f)
            perp = Mathematics::Vector3::Cross(Mathematics::Vector3(0.0f, 1.0f, 0.0f), from);
        return Mathematics::Quaternion::FromAxisAngle(perp.Normalize(), std::numbers::pi_v<float>);
    }
    const Mathematics::Vector3 axis = Mathematics::Vector3::Cross(from, to);
    return Mathematics::Quaternion(1.0f + dot, axis.x, axis.y, axis.z).Normalized();
}

float SafeDivide(float a, float b)
{
    return std::abs(b) > 1e-8f ? (a / b) : 0.0f;
}

float EvalScalarOp(ControlRigMathOp op, float a, float b, float minVal, float maxVal)
{
    switch (op)
    {
        case ControlRigMathOp::Add:      return a + b;
        case ControlRigMathOp::Subtract: return a - b;
        case ControlRigMathOp::Multiply: return a * b;
        case ControlRigMathOp::Divide:   return SafeDivide(a, b);
        case ControlRigMathOp::Lerp:     return Math::Lerp(a, b, Math::Clamp01(minVal));
        case ControlRigMathOp::Clamp:
        {
            const float lo = std::min(minVal, maxVal);
            const float hi = std::max(minVal, maxVal);
            return std::clamp(a, lo, hi);
        }
        case ControlRigMathOp::Abs:      return std::abs(a);
        case ControlRigMathOp::Min:      return std::min(a, b);
        case ControlRigMathOp::Max:      return std::max(a, b);
    }
    return a;
}

Mathematics::Vector3 EvalVectorOp(ControlRigMathOp op,
                                  const Mathematics::Vector3& a,
                                  const Mathematics::Vector3& b,
                                  float minVal,
                                  float maxVal)
{
    return Mathematics::Vector3(
        EvalScalarOp(op, a.x, b.x, minVal, maxVal),
        EvalScalarOp(op, a.y, b.y, minVal, maxVal),
        EvalScalarOp(op, a.z, b.z, minVal, maxVal));
}

Mathematics::Vector3 AsVector3(const ControlRigValue& v)
{
    if (const auto* vec = std::get_if<Mathematics::Vector3>(&v))
        return *vec;
    if (const auto* scalar = std::get_if<float>(&v))
        return Mathematics::Vector3(*scalar, *scalar, *scalar);
    return Mathematics::Vector3(0.0f, 0.0f, 0.0f);
}

float AsFloat(const ControlRigValue& v, float fallback)
{
    if (const auto* scalar = std::get_if<float>(&v))
        return *scalar;
    return fallback;
}

Mathematics::Quaternion AsQuaternion(const ControlRigValue& v, const Mathematics::Quaternion& fallback)
{
    if (const auto* q = std::get_if<Mathematics::Quaternion>(&v))
        return q->Normalized();
    return fallback;
}

bool TryGetParentWorld(const WorldSpacePose& worldPose,
                       const std::vector<int32_t>& parentIndices,
                       uint32_t boneIndex,
                       uint32_t boneCount,
                       Mathematics::Vector3& outPos,
                       Mathematics::Quaternion& outRot)
{
    const int32_t parent = (boneIndex < parentIndices.size()) ? parentIndices[boneIndex] : -1;
    if (parent >= 0 && static_cast<uint32_t>(parent) < boneCount)
    {
        outPos = worldPose.Positions[static_cast<uint32_t>(parent)];
        outRot = worldPose.Rotations[static_cast<uint32_t>(parent)];
        return true;
    }
    outPos = Mathematics::Vector3(0.0f, 0.0f, 0.0f);
    outRot = Mathematics::Quaternion::Identity();
    return false;
}
} // namespace

ControlRigValueType ControlRig::GetValueType(const ControlRigValue& value)
{
    if (std::holds_alternative<Mathematics::Vector3>(value))
        return ControlRigValueType::Vector3;
    if (std::holds_alternative<Mathematics::Quaternion>(value))
        return ControlRigValueType::Quaternion;
    return ControlRigValueType::Float;
}

ControlRigValueType ControlRig::GetNodeOutputType(const ControlRigNode& node)
{
    switch (node.Type)
    {
        case ControlRigNodeType::Parameter:
        case ControlRigNodeType::MathOp:
            return GetValueType(node.DefaultValue);
        case ControlRigNodeType::Aim:
        case ControlRigNodeType::ParentSpaceBlend:
            return ControlRigValueType::Quaternion;
        case ControlRigNodeType::TwoBoneIK:
        case ControlRigNodeType::TransformConstraint:
        case ControlRigNodeType::Spring:
            return ControlRigValueType::Vector3;
    }
    return ControlRigValueType::Float;
}

uint32_t ControlRig::AddNode(ControlRigNode node)
{
    node.Id = m_NextNodeId++;
    const size_t index = m_Nodes.size();
    m_IdToIndex.InsertOrAssign(node.Id, index);
    m_Nodes.push_back(std::move(node));
    m_Compiled = false;
    return m_Nodes.back().Id;
}

bool ControlRig::IsPinTypeCompatible(const ControlRigNode& fromNode,
                                     const ControlRigNode& toNode,
                                     ControlRigPin pin) const
{
    const ControlRigValueType srcType = GetNodeOutputType(fromNode);
    switch (pin)
    {
        case ControlRigPin::Target:
        case ControlRigPin::Pole:
            return srcType == ControlRigValueType::Vector3;
        case ControlRigPin::Weight:
            return srcType == ControlRigValueType::Float;
        case ControlRigPin::Rotation:
            return srcType == ControlRigValueType::Quaternion;
        case ControlRigPin::InputA:
            return srcType == GetNodeOutputType(toNode);
        case ControlRigPin::InputB:
        {
            const ControlRigValueType dstType = GetNodeOutputType(toNode);
            if (srcType == dstType)
                return true;
            // Allow scalar broadcast for Vector3 MathOp operands.
            return toNode.Type == ControlRigNodeType::MathOp &&
                   dstType == ControlRigValueType::Vector3 &&
                   srcType == ControlRigValueType::Float;
        }
        case ControlRigPin::Count:
            return false;
    }
    return false;
}

bool ControlRig::WouldCreateCycle(uint32_t fromNodeId, uint32_t toNodeId) const
{
    if (fromNodeId == toNodeId)
        return true;

    const size_t* fromIdx = m_IdToIndex.Find(fromNodeId);
    const size_t* toIdx = m_IdToIndex.Find(toNodeId);
    if (!fromIdx || !toIdx)
        return false;

    // DFS/BFS from toNodeId following outgoing edges; reaching fromNodeId indicates a cycle.
    std::vector<uint8_t> visited(m_Nodes.size(), 0u);
    std::queue<uint32_t> pending;
    pending.push(toNodeId);
    visited[*toIdx] = 1u;

    while (!pending.empty())
    {
        const uint32_t current = pending.front();
        pending.pop();
        for (const ControlRigLink& link : m_Links)
        {
            if (link.FromNode != current)
                continue;
            if (link.ToNode == fromNodeId)
                return true;
            if (const size_t* nextIdx = m_IdToIndex.Find(link.ToNode); nextIdx && visited[*nextIdx] == 0u)
            {
                visited[*nextIdx] = 1u;
                pending.push(link.ToNode);
            }
        }
    }
    return false;
}

bool ControlRig::Connect(uint32_t fromNodeId, uint32_t toNodeId, ControlRigPin toPin)
{
    if (toPin == ControlRigPin::Count)
    {
        m_LastError = "Invalid ControlRig pin";
        return false;
    }
    if (fromNodeId == toNodeId)
    {
        m_LastError = "ControlRig self-connection rejected";
        return false;
    }
    const size_t* fromIdx = m_IdToIndex.Find(fromNodeId);
    const size_t* toIdx = m_IdToIndex.Find(toNodeId);
    if (!fromIdx || !toIdx)
    {
        m_LastError = "ControlRig link references an unknown node id";
        return false;
    }
    if (!IsPinTypeCompatible(m_Nodes[*fromIdx], m_Nodes[*toIdx], toPin))
    {
        m_LastError = "ControlRig link pin type mismatch";
        return false;
    }

    // Replace any existing link targeting the same input pin.
    for (ControlRigLink& existing : m_Links)
    {
        if (existing.ToNode == toNodeId && existing.ToPin == toPin)
        {
            existing.FromNode = fromNodeId;
            m_Compiled = false;
            return true;
        }
    }

    m_Links.push_back(ControlRigLink{fromNodeId, toNodeId, toPin});
    m_Compiled = false;
    return true;
}

bool ControlRig::Compile()
{
    m_Compiled = false;
    m_LastError.clear();
    m_EvalOrder.clear();
    m_EvalIndices.clear();

    const size_t nodeCount = m_Nodes.size();
    m_IncomingLinks.assign(nodeCount, PinLinkTable{-1, -1, -1, -1, -1, -1});
    m_NodeValues.resize(nodeCount);
    m_SpringStates.resize(nodeCount);

    std::vector<uint32_t> inDegree(nodeCount, 0u);
    std::vector<std::vector<size_t>> adjacency(nodeCount);

    for (const ControlRigLink& link : m_Links)
    {
        const size_t* fromIdx = m_IdToIndex.Find(link.FromNode);
        const size_t* toIdx = m_IdToIndex.Find(link.ToNode);
        if (!fromIdx || !toIdx)
        {
            m_LastError = "ControlRig contains a link to a missing node";
            return false;
        }
        adjacency[*fromIdx].push_back(*toIdx);
        ++inDegree[*toIdx];
        m_IncomingLinks[*toIdx][static_cast<size_t>(link.ToPin)] = static_cast<int32_t>(*fromIdx);
    }

    // Deterministic Kahn topological sort ordered by ascending node index.
    std::priority_queue<size_t, std::vector<size_t>, std::greater<size_t>> ready;
    for (size_t i = 0u; i < nodeCount; ++i)
    {
        m_NodeValues[i] = m_Nodes[i].DefaultValue;
        if (inDegree[i] == 0u)
            ready.push(i);
    }

    m_EvalOrder.reserve(nodeCount);
    m_EvalIndices.reserve(nodeCount);
    while (!ready.empty())
    {
        const size_t current = ready.top();
        ready.pop();
        m_EvalIndices.push_back(current);
        m_EvalOrder.push_back(m_Nodes[current].Id);

        for (size_t next : adjacency[current])
        {
            --inDegree[next];
            if (inDegree[next] == 0u)
                ready.push(next);
        }
    }

    if (m_EvalIndices.size() != nodeCount)
    {
        m_EvalOrder.clear();
        m_EvalIndices.clear();
        m_LastError = "ControlRig graph contains a cycle";
        return false;
    }

    m_Compiled = true;
    return true;
}

void ControlRig::Clear()
{
    m_NextNodeId = 1u;
    m_Nodes.clear();
    m_Links.clear();
    m_IdToIndex.Clear();
    m_Compiled = false;
    m_LastError.clear();
    m_EvalOrder.clear();
    m_EvalIndices.clear();
    m_IncomingLinks.clear();
    m_NodeValues.clear();
    m_SpringStates.clear();
}

void ControlRig::ResetSprings()
{
    for (SpringState& spring : m_SpringStates)
    {
        spring.Position = Mathematics::Vector3(0.0f, 0.0f, 0.0f);
        spring.Velocity = Mathematics::Vector3(0.0f, 0.0f, 0.0f);
        spring.Initialized = false;
    }
}

bool ControlRig::SetParameter(uint32_t nodeId, const ControlRigValue& value)
{
    const size_t* idx = m_IdToIndex.Find(nodeId);
    if (!idx)
        return false;
    m_Nodes[*idx].DefaultValue = value;
    if (*idx < m_NodeValues.size())
        m_NodeValues[*idx] = value;
    return true;
}

const ControlRigValue* ControlRig::GetNodeValue(uint32_t nodeId) const
{
    const size_t* idx = m_IdToIndex.Find(nodeId);
    if (!idx || *idx >= m_NodeValues.size())
        return nullptr;
    return &m_NodeValues[*idx];
}

const ControlRigNode* ControlRig::GetNode(uint32_t nodeId) const
{
    const size_t* idx = m_IdToIndex.Find(nodeId);
    if (!idx)
        return nullptr;
    return &m_Nodes[*idx];
}

const ControlRigValue* ControlRig::ReadLinkedValue(size_t nodeIndex, ControlRigPin pin) const
{
    const int32_t srcIdx = m_IncomingLinks[nodeIndex][static_cast<size_t>(pin)];
    if (srcIdx < 0 || static_cast<size_t>(srcIdx) >= m_NodeValues.size())
        return nullptr;
    return &m_NodeValues[static_cast<size_t>(srcIdx)];
}

ControlRigValue ControlRig::EvaluateMathOp(size_t nodeIndex, const ControlRigNode& node) const
{
    const ControlRigValue* inA = ReadLinkedValue(nodeIndex, ControlRigPin::InputA);
    const ControlRigValue* inB = ReadLinkedValue(nodeIndex, ControlRigPin::InputB);
    const ControlRigValue* weightPin = ReadLinkedValue(nodeIndex, ControlRigPin::Weight);
    const float alpha = weightPin ? AsFloat(*weightPin, node.Weight) : node.Weight;

    if (std::holds_alternative<Mathematics::Vector3>(node.DefaultValue))
    {
        const Mathematics::Vector3 a = inA ? AsVector3(*inA) : std::get<Mathematics::Vector3>(node.DefaultValue);
        const Mathematics::Vector3 b = inB ? AsVector3(*inB) : node.PositionOffset;
        return EvalVectorOp(node.MathOp, a, b,
                            node.MathOp == ControlRigMathOp::Lerp ? alpha : node.MinValue,
                            node.MaxValue);
    }

    const float a = inA ? AsFloat(*inA, 0.0f) : AsFloat(node.DefaultValue, 0.0f);
    const float b = inB ? AsFloat(*inB, 0.0f) : node.Weight;
    return EvalScalarOp(node.MathOp, a, b,
                        node.MathOp == ControlRigMathOp::Lerp ? alpha : node.MinValue,
                        node.MaxValue);
}

void ControlRig::EvaluateAimNode(size_t nodeIndex,
                                 const ControlRigNode& node,
                                 AnimationPose& pose,
                                 const std::vector<int32_t>& parentIndices)
{
    if (node.BoneIndex >= pose.BoneCount)
        return;

    const ControlRigValue* targetPin = ReadLinkedValue(nodeIndex, ControlRigPin::Target);
    const ControlRigValue* weightPin = ReadLinkedValue(nodeIndex, ControlRigPin::Weight);
    const Mathematics::Vector3 targetPos = targetPin ? AsVector3(*targetPin) : node.PositionOffset;
    const float weight = Math::Clamp01(weightPin ? AsFloat(*weightPin, node.Weight) : node.Weight);
    if (weight <= 0.0f)
    {
        m_NodeValues[nodeIndex] = pose.Rotations[node.BoneIndex];
        return;
    }

    PoseUtilities::ComputeWorldSpace(pose, parentIndices, m_ScratchWorld);
    const Mathematics::Vector3 bonePos = m_ScratchWorld.Positions[node.BoneIndex];
    const Mathematics::Quaternion boneWorldRot = m_ScratchWorld.Rotations[node.BoneIndex];
    const Mathematics::Vector3 toTarget = targetPos - bonePos;
    if (toTarget.LengthSquared() <= kMinSafeLenSq)
    {
        m_NodeValues[nodeIndex] = pose.Rotations[node.BoneIndex];
        return;
    }

    const Mathematics::Vector3 aimAxisLocal = node.AimAxis.NormalizeOr(Mathematics::Vector3(0.0f, 0.0f, 1.0f));
    const Mathematics::Vector3 curAimWorld = boneWorldRot.Rotate(aimAxisLocal).NormalizeOr(aimAxisLocal);
    const Mathematics::Vector3 desiredAimWorld = toTarget.Normalize();
    Mathematics::Quaternion delta = RotationBetweenVectors(curAimWorld, desiredAimWorld);

    // Clamp angular excursion to MaxAngleRadians.
    glm::quat d = delta.Normalized().GetGLM();
    if (d.w < 0.0f)
        d = glm::quat(-d.w, -d.x, -d.y, -d.z);
    const Mathematics::Vector3 dv(d.x, d.y, d.z);
    const float dvLen = dv.Length();
    if (dvLen > 1e-6f)
    {
        const float angle = 2.0f * std::atan2(dvLen, d.w);
        const float maxAngle = std::max(0.0f, node.MaxAngleRadians);
        if (angle > maxAngle)
            delta = Mathematics::Quaternion::FromAxisAngle(dv * (1.0f / dvLen), maxAngle);
    }

    const Mathematics::Quaternion targetWorldRot = (delta * boneWorldRot).Normalized();
    Mathematics::Vector3 parentPos;
    Mathematics::Quaternion parentRot;
    TryGetParentWorld(m_ScratchWorld, parentIndices, node.BoneIndex, pose.BoneCount, parentPos, parentRot);
    const Mathematics::Quaternion targetLocalRot = PoseUtilities::WorldToLocalRotation(targetWorldRot, parentRot);
    pose.Rotations[node.BoneIndex] = SlerpShort(pose.Rotations[node.BoneIndex], targetLocalRot, weight);
    m_NodeValues[nodeIndex] = pose.Rotations[node.BoneIndex];
}

void ControlRig::EvaluateTwoBoneIKNode(size_t nodeIndex,
                                       const ControlRigNode& node,
                                       AnimationPose& pose,
                                       const std::vector<int32_t>& parentIndices,
                                       float deltaTime)
{
    const ControlRigValue* targetPin = ReadLinkedValue(nodeIndex, ControlRigPin::Target);
    const ControlRigValue* polePin = ReadLinkedValue(nodeIndex, ControlRigPin::Pole);
    const ControlRigValue* weightPin = ReadLinkedValue(nodeIndex, ControlRigPin::Weight);
    const Mathematics::Vector3 targetPos = targetPin ? AsVector3(*targetPin) : node.PositionOffset;
    const float weight = Math::Clamp01(weightPin ? AsFloat(*weightPin, node.Weight) : node.Weight);

    if (polePin)
    {
        TwoBoneIKNode ikNode;
        ikNode.SetBoneIndices(node.RootBone, node.MidBone, node.TipBone);
        ikNode.SetParentIndices(parentIndices);
        ikNode.SetTarget(targetPos);
        ikNode.SetPoleTarget(AsVector3(*polePin));
        ikNode.SetWeight(weight);
        EvaluationContext ctx{};
        ctx.DeltaTime = deltaTime;
        ikNode.Evaluate(ctx, pose);
    }
    else
    {
        TwoBoneIKNode::SolveTwoBoneIK(pose, parentIndices, node.RootBone, node.MidBone, node.TipBone,
                                      targetPos, weight);
    }

    if (node.TipBone < pose.BoneCount)
    {
        PoseUtilities::ComputeWorldSpace(pose, parentIndices, m_ScratchWorld);
        m_NodeValues[nodeIndex] = m_ScratchWorld.Positions[node.TipBone];
    }
    else
    {
        m_NodeValues[nodeIndex] = targetPos;
    }
}

void ControlRig::EvaluateTransformConstraintNode(size_t nodeIndex,
                                                 const ControlRigNode& node,
                                                 AnimationPose& pose,
                                                 const std::vector<int32_t>& parentIndices)
{
    if (node.BoneIndex >= pose.BoneCount)
        return;

    const ControlRigValue* targetPin = ReadLinkedValue(nodeIndex, ControlRigPin::Target);
    const ControlRigValue* rotPin = ReadLinkedValue(nodeIndex, ControlRigPin::Rotation);
    const ControlRigValue* weightPin = ReadLinkedValue(nodeIndex, ControlRigPin::Weight);
    const float weight = Math::Clamp01(weightPin ? AsFloat(*weightPin, node.Weight) : node.Weight);

    PoseUtilities::ComputeWorldSpace(pose, parentIndices, m_ScratchWorld);
    Mathematics::Vector3 desiredPos = m_ScratchWorld.Positions[node.BoneIndex];
    Mathematics::Quaternion desiredRot = m_ScratchWorld.Rotations[node.BoneIndex];
    Mathematics::Vector3 desiredScale = pose.Scales[node.BoneIndex];

    const bool hasSourceBone = node.SourceBone < pose.BoneCount;
    if (node.WorldSpace)
    {
        if (hasSourceBone)
        {
            desiredPos = m_ScratchWorld.Positions[node.SourceBone] +
                         m_ScratchWorld.Rotations[node.SourceBone].Rotate(node.PositionOffset);
            desiredRot = (m_ScratchWorld.Rotations[node.SourceBone] * node.RotationOffset.Normalized()).Normalized();
            desiredScale = pose.Scales[node.SourceBone];
        }
        else
        {
            desiredPos = targetPin ? AsVector3(*targetPin) : node.PositionOffset;
            desiredRot = rotPin ? AsQuaternion(*rotPin, node.RotationOffset) : node.RotationOffset.Normalized();
        }
        if (targetPin && hasSourceBone)
            desiredPos = AsVector3(*targetPin) + node.PositionOffset;
        if (rotPin && hasSourceBone)
            desiredRot = (AsQuaternion(*rotPin, Mathematics::Quaternion::Identity()) * node.RotationOffset.Normalized()).Normalized();

        Mathematics::Vector3 parentPos;
        Mathematics::Quaternion parentRot;
        TryGetParentWorld(m_ScratchWorld, parentIndices, node.BoneIndex, pose.BoneCount, parentPos, parentRot);
        if (node.AffectPosition)
        {
            const Mathematics::Vector3 localTarget =
                PoseUtilities::WorldToLocalPosition(desiredPos, parentPos, parentRot);
            pose.Positions[node.BoneIndex] =
                pose.Positions[node.BoneIndex] * (1.0f - weight) + localTarget * weight;
        }
        if (node.AffectRotation)
        {
            const Mathematics::Quaternion localTarget =
                PoseUtilities::WorldToLocalRotation(desiredRot, parentRot);
            pose.Rotations[node.BoneIndex] =
                SlerpShort(pose.Rotations[node.BoneIndex], localTarget, weight);
        }
        if (node.AffectScale)
        {
            pose.Scales[node.BoneIndex] =
                pose.Scales[node.BoneIndex] * (1.0f - weight) + desiredScale * weight;
        }
        m_NodeValues[nodeIndex] = desiredPos;
    }
    else
    {
        if (hasSourceBone)
        {
            desiredPos = pose.Positions[node.SourceBone] + node.PositionOffset;
            desiredRot = (pose.Rotations[node.SourceBone] * node.RotationOffset.Normalized()).Normalized();
            desiredScale = pose.Scales[node.SourceBone];
        }
        else
        {
            desiredPos = targetPin ? AsVector3(*targetPin) : node.PositionOffset;
            desiredRot = rotPin ? AsQuaternion(*rotPin, node.RotationOffset) : node.RotationOffset.Normalized();
        }
        if (node.AffectPosition)
            pose.Positions[node.BoneIndex] = pose.Positions[node.BoneIndex] * (1.0f - weight) + desiredPos * weight;
        if (node.AffectRotation)
            pose.Rotations[node.BoneIndex] = SlerpShort(pose.Rotations[node.BoneIndex], desiredRot, weight);
        if (node.AffectScale)
            pose.Scales[node.BoneIndex] = pose.Scales[node.BoneIndex] * (1.0f - weight) + desiredScale * weight;
        m_NodeValues[nodeIndex] = pose.Positions[node.BoneIndex];
    }
}

void ControlRig::EvaluateParentSpaceBlendNode(size_t nodeIndex,
                                              const ControlRigNode& node,
                                              AnimationPose& pose,
                                              const std::vector<int32_t>& parentIndices)
{
    if (node.BoneIndex >= pose.BoneCount ||
        node.ParentBoneA >= pose.BoneCount ||
        node.ParentBoneB >= pose.BoneCount)
        return;

    const ControlRigValue* weightPin = ReadLinkedValue(nodeIndex, ControlRigPin::Weight);
    const float weight = Math::Clamp01(weightPin ? AsFloat(*weightPin, node.Weight) : node.Weight);

    PoseUtilities::ComputeWorldSpace(pose, parentIndices, m_ScratchWorld);
    const Mathematics::Vector3 blendedParentPos =
        m_ScratchWorld.Positions[node.ParentBoneA] * (1.0f - weight) +
        m_ScratchWorld.Positions[node.ParentBoneB] * weight;
    const Mathematics::Quaternion blendedParentRot =
        SlerpShort(m_ScratchWorld.Rotations[node.ParentBoneA],
                   m_ScratchWorld.Rotations[node.ParentBoneB],
                   weight);

    const Mathematics::Vector3 desiredWorldPos = blendedParentPos + blendedParentRot.Rotate(node.PositionOffset);
    const Mathematics::Quaternion desiredWorldRot =
        (blendedParentRot * node.RotationOffset.Normalized()).Normalized();

    Mathematics::Vector3 parentPos;
    Mathematics::Quaternion parentRot;
    TryGetParentWorld(m_ScratchWorld, parentIndices, node.BoneIndex, pose.BoneCount, parentPos, parentRot);
    if (node.AffectPosition)
        pose.Positions[node.BoneIndex] = PoseUtilities::WorldToLocalPosition(desiredWorldPos, parentPos, parentRot);
    if (node.AffectRotation)
        pose.Rotations[node.BoneIndex] = PoseUtilities::WorldToLocalRotation(desiredWorldRot, parentRot);
    m_NodeValues[nodeIndex] = pose.Rotations[node.BoneIndex];
}

void ControlRig::EvaluateSpringNode(size_t nodeIndex,
                                    const ControlRigNode& node,
                                    AnimationPose& pose,
                                    const std::vector<int32_t>& parentIndices,
                                    float deltaTime)
{
    const ControlRigValue* targetPin = ReadLinkedValue(nodeIndex, ControlRigPin::Target);
    Mathematics::Vector3 targetPos = node.PositionOffset;
    if (targetPin)
    {
        targetPos = AsVector3(*targetPin);
    }
    else if (node.BoneIndex < pose.BoneCount)
    {
        PoseUtilities::ComputeWorldSpace(pose, parentIndices, m_ScratchWorld);
        targetPos = m_ScratchWorld.Positions[node.BoneIndex] + node.PositionOffset;
    }

    SpringState& state = m_SpringStates[nodeIndex];
    if (!state.Initialized || !std::isfinite(deltaTime) || deltaTime <= 0.0f)
    {
        state.Position = targetPos;
        state.Velocity = Mathematics::Vector3(0.0f, 0.0f, 0.0f);
        state.Initialized = true;
    }
    else
    {
        const float mass = std::max(1e-4f, node.Mass);
        const float stiffness = std::max(0.0f, node.Stiffness);
        const float damping = std::max(0.0f, node.Damping);
        const uint32_t substeps = std::clamp(
            static_cast<uint32_t>(std::ceil(deltaTime / kMaxSpringSubstep)), 1u, kMaxSpringSubsteps);
        const float h = deltaTime / static_cast<float>(substeps);
        for (uint32_t s = 0u; s < substeps; ++s)
        {
            const Mathematics::Vector3 disp = targetPos - state.Position;
            const Mathematics::Vector3 accel = (disp * stiffness - state.Velocity * damping) / mass;
            state.Velocity = state.Velocity + accel * h;
            state.Position = state.Position + state.Velocity * h;
        }
    }

    if (node.AffectPosition && node.BoneIndex < pose.BoneCount)
    {
        if (node.WorldSpace)
        {
            PoseUtilities::ComputeWorldSpace(pose, parentIndices, m_ScratchWorld);
            Mathematics::Vector3 parentPos;
            Mathematics::Quaternion parentRot;
            TryGetParentWorld(m_ScratchWorld, parentIndices, node.BoneIndex, pose.BoneCount, parentPos, parentRot);
            pose.Positions[node.BoneIndex] =
                PoseUtilities::WorldToLocalPosition(state.Position, parentPos, parentRot);
        }
        else
        {
            pose.Positions[node.BoneIndex] = state.Position;
        }
    }

    m_NodeValues[nodeIndex] = state.Position;
}

bool ControlRig::Evaluate(AnimationPose& pose,
                          const std::vector<int32_t>& parentIndices,
                          float deltaTime)
{
    if (!m_Compiled && !Compile())
        return false;

    for (size_t nodeIndex : m_EvalIndices)
    {
        const ControlRigNode& node = m_Nodes[nodeIndex];
        switch (node.Type)
        {
            case ControlRigNodeType::Parameter:
                m_NodeValues[nodeIndex] = node.DefaultValue;
                break;
            case ControlRigNodeType::MathOp:
                m_NodeValues[nodeIndex] = EvaluateMathOp(nodeIndex, node);
                break;
            case ControlRigNodeType::Aim:
                EvaluateAimNode(nodeIndex, node, pose, parentIndices);
                break;
            case ControlRigNodeType::TwoBoneIK:
                EvaluateTwoBoneIKNode(nodeIndex, node, pose, parentIndices, deltaTime);
                break;
            case ControlRigNodeType::TransformConstraint:
                EvaluateTransformConstraintNode(nodeIndex, node, pose, parentIndices);
                break;
            case ControlRigNodeType::ParentSpaceBlend:
                EvaluateParentSpaceBlendNode(nodeIndex, node, pose, parentIndices);
                break;
            case ControlRigNodeType::Spring:
                EvaluateSpringNode(nodeIndex, node, pose, parentIndices, deltaTime);
                break;
        }
    }

    return true;
}

} // namespace GameEngine::Animation
