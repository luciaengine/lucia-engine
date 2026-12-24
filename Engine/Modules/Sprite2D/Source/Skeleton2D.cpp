#include "Sprite2D/Skeleton2D.h"

#include <cmath>
#include <cstdint>

namespace GameEngine::Sprite2D
{

Mathematics::Vector2 BoneWorldPose2D::TransformPoint(const Mathematics::Vector2& localPoint) const
{
    return {
        Position.x + AxisX.x * localPoint.x + AxisY.x * localPoint.y,
        Position.y + AxisX.y * localPoint.x + AxisY.y * localPoint.y,
    };
}

Mathematics::Vector2 BoneWorldPose2D::InverseTransformPoint(const Mathematics::Vector2& worldPoint) const
{
    const float32 dx = worldPoint.x - Position.x;
    const float32 dy = worldPoint.y - Position.y;
    const float32 det = AxisX.x * AxisY.y - AxisX.y * AxisY.x;
    if (std::abs(det) < 1e-8f)
        return {0.0f, 0.0f};
    const float32 invDet = 1.0f / det;
    return {
        (dx * AxisY.y - dy * AxisY.x) * invDet,
        (-dx * AxisX.y + dy * AxisX.x) * invDet,
    };
}

bool Skeleton2D::Validate(std::string* outError) const
{
    const int32 count = static_cast<int32>(Bones.size());
    for (int32 i = 0; i < count; ++i)
    {
        const int32 parent = Bones[i].ParentIndex;
        if (parent < -1 || parent >= count)
        {
            if (outError)
                *outError = "Bone parent index out of range";
            return false;
        }
        if (parent == i)
        {
            if (outError)
                *outError = "Bone cannot parent itself";
            return false;
        }
    }

    // Cycle check via 3-color DFS (0 = unvisited, 1 = visiting, 2 = done).
    std::vector<uint8_t> state(Bones.size(), 0u);
    for (int32 start = 0; start < count; ++start)
    {
        if (state[start] == 2u)
            continue;
        int32 cur = start;
        while (cur != -1 && state[cur] == 0u)
        {
            state[cur] = 1u;
            cur = Bones[cur].ParentIndex;
        }
        if (cur != -1 && state[cur] == 1u)
        {
            if (outError)
                *outError = "Skeleton hierarchy contains a cycle";
            return false;
        }
        cur = start;
        while (cur != -1 && state[cur] == 1u)
        {
            state[cur] = 2u;
            cur = Bones[cur].ParentIndex;
        }
    }
    return true;
}

bool Skeleton2D::EvaluateWorldPoses(std::vector<BoneWorldPose2D>& outPoses) const
{
    outPoses.clear();
    if (Bones.empty())
        return true;
    if (!Validate())
        return false;

    outPoses.resize(Bones.size());
    std::vector<uint8_t> computed(Bones.size(), 0u);

    auto evalBone = [&](auto&& self, int32 index) -> void
    {
        if (computed[index])
            return;
        const Bone2D& bone = Bones[index];
        const float32 c = std::cos(bone.LocalRotation);
        const float32 s = std::sin(bone.LocalRotation);
        const Mathematics::Vector2 localX(c * bone.LocalScale.x, s * bone.LocalScale.x);
        const Mathematics::Vector2 localY(-s * bone.LocalScale.y, c * bone.LocalScale.y);

        BoneWorldPose2D pose{};
        if (bone.ParentIndex >= 0)
        {
            self(self, bone.ParentIndex);
            const BoneWorldPose2D& parent = outPoses[bone.ParentIndex];
            pose.Position = parent.TransformPoint(bone.LocalPosition);
            pose.AxisX = {
                parent.AxisX.x * localX.x + parent.AxisY.x * localX.y,
                parent.AxisX.y * localX.x + parent.AxisY.y * localX.y,
            };
            pose.AxisY = {
                parent.AxisX.x * localY.x + parent.AxisY.x * localY.y,
                parent.AxisX.y * localY.x + parent.AxisY.y * localY.y,
            };
            pose.Rotation = std::atan2(pose.AxisX.y, pose.AxisX.x);
            pose.Scale = {
                std::sqrt(pose.AxisX.x * pose.AxisX.x + pose.AxisX.y * pose.AxisX.y),
                std::sqrt(pose.AxisY.x * pose.AxisY.x + pose.AxisY.y * pose.AxisY.y),
            };
        }
        else
        {
            pose.Position = bone.LocalPosition;
            pose.AxisX = localX;
            pose.AxisY = localY;
            pose.Rotation = bone.LocalRotation;
            pose.Scale = bone.LocalScale;
        }
        pose.TipPosition = pose.TransformPoint({bone.Length, 0.0f});
        outPoses[index] = pose;
        computed[index] = 1u;
    };

    for (int32 i = 0; i < static_cast<int32>(Bones.size()); ++i)
        evalBone(evalBone, i);
    return true;
}

std::vector<BoneWorldPose2D> Skeleton2D::ComputeBindPoses() const
{
    std::vector<BoneWorldPose2D> poses;
    EvaluateWorldPoses(poses);
    return poses;
}

int32 Skeleton2D::FindBoneIndex(const std::string& name) const
{
    for (int32 i = 0; i < static_cast<int32>(Bones.size()); ++i)
    {
        if (Bones[i].Name == name)
            return i;
    }
    return -1;
}

} // namespace GameEngine::Sprite2D
