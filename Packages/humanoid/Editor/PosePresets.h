#pragma once

#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "Types/FlatMap.h"

#include <glm/gtc/quaternion.hpp>
#include <nlohmann/json.hpp>
#include <array>
#include <string>
#include <string_view>

namespace GameEngine::Humanoid
{
struct PosePreset
{
    const char* Name;
    float Arms, Elbow, Stride, Knee, Lean, Tilt, Raise;

    glm::quat Rotation(std::string_view joint, float strength, bool correct) const
    {
        const float side = joint.starts_with("Right") ? 1.f : -1.f;
        const float bend = Knee > 0 ? Knee : (side > 0 ? Stride * .5f : 0);
        glm::vec3 angles{};
        if (joint.ends_with("UpperArm"))
            angles.z = side * (Arms - (side < 0 ? Raise : 0));
        else if (joint.ends_with("LowerArm"))
            angles.y = side * Elbow;
        else if (joint.ends_with("UpperLeg"))
            angles.x = -side * Stride - Knee * .5f;
        else if (joint.ends_with("LowerLeg"))
            angles.x = bend;
        else if (joint.ends_with("Foot") && correct)
            angles.x = side * Stride + Knee * .5f - bend;
        else if (joint == "Spine")
            angles = {Lean, 0, Tilt};
        else if (joint == "Head" && correct)
            angles = {-Lean * .7f, 0, -Tilt * .5f};
        return glm::quat(glm::radians(angles * strength));
    }
};

inline constexpr std::array<PosePreset, 12> Poses{{
    {"Studio", 78, 4, 0, 0, 0, 0, 0}, {"Relaxed", 69, 19, 0, 0, 3, 0, 0},
    {"A-pose", 44, 0, 0, 0, 0, 0, 0}, {"T-pose", 0, 0, 0, 0, 0, 0, 0},
    {"Contrapposto", 65, 26, 11, 0, 0, -10, 19}, {"Stride", 58, 33, 32, 0, 8, 5, 32},
    {"Squat", 5, 82, 0, 100, 25, 0, 0}, {"Reach", 53, 5, 13, 0, 0, 12, 118},
    {"Petite T", 12, 15, 0, 0, 0, 0, 0}, {"Fitted T", 4, 7, 0, 0, 0, 0, 0},
    {"Kawaii", 47, 108, 12, 0, 4, 13, 14}, {"Hands up", -64, 0, 0, 0, 0, 0, 0}
}};

/// Tracks per-joint Euler slider snapshots for pose editing and mirror updates.
struct JointPoseAngles
{
    FlatMap<size_t, Mathematics::Vector3> Snapshots;

    void Clear() { Snapshots.Clear(); }

    Mathematics::Vector3 Register(const nlohmann::json& node, size_t index)
    {
        const auto rotation = node.value("rotation", nlohmann::json::array({0, 0, 0, 1}));
        const Mathematics::Quaternion q(rotation[3].get<float>(), rotation[0].get<float>(),
                                        rotation[1].get<float>(), rotation[2].get<float>());
        const Mathematics::Vector3 angles(glm::degrees(glm::eulerAngles(q.GetGLM())));
        Snapshots.InsertOrAssign(index, angles);
        return angles;
    }

    void ApplyRotation(nlohmann::json& model, size_t index, const glm::quat& q, bool starter, bool mirror,
                       bool syncSelf = true)
    {
        auto& nodes = model["nodes"];
        nodes[index]["rotation"] = {q.x, q.y, q.z, q.w};
        if (syncSelf)
            if (auto* entry = Snapshots.Find(index))
                *entry = Mathematics::Vector3(glm::degrees(glm::eulerAngles(q)));
        if (!starter)
            return;
        model["asset"]["extras"].erase("posePreset");
        const auto name = nodes[index].contains("name") && nodes[index]["name"].is_string()
                              ? nodes[index]["name"].get<std::string>()
                              : std::string();
        if (mirror && (name.starts_with("Left") || name.starts_with("Right")))
        {
            const auto opposite = name.starts_with("Left") ? "Right" + name.substr(4) : "Left" + name.substr(5);
            const glm::quat mirrored(q.w, q.x, -q.y, -q.z);
            const auto* sourceAngles = Snapshots.Find(index);
            const Mathematics::Vector3 mirroredAngles =
                sourceAngles ? Mathematics::Vector3(sourceAngles->x, -sourceAngles->y, -sourceAngles->z)
                             : Mathematics::Vector3(glm::degrees(glm::eulerAngles(mirrored)));
            for (size_t i = 0; i < nodes.size(); ++i)
            {
                auto& sibling = nodes[i];
                const auto siblingName = sibling.contains("name") && sibling["name"].is_string()
                                             ? sibling["name"].get<std::string>()
                                             : std::string();
                if (siblingName == opposite)
                {
                    sibling["rotation"] = {mirrored.x, mirrored.y, mirrored.z, mirrored.w};
                    if (auto* entry = Snapshots.Find(i))
                        *entry = mirroredAngles;
                }
            }
        }
    }

    void SetAxis(nlohmann::json& model, size_t index, int axis, float degrees, bool starter, bool mirror)
    {
        auto* entry = Snapshots.Find(index);
        if (!entry)
            return;
        auto xyz = static_cast<glm::vec3>(*entry);
        xyz[axis] = degrees;
        *entry = Mathematics::Vector3(xyz);
        const Mathematics::Quaternion posed(glm::quat(glm::radians(xyz)));
        ApplyRotation(model, index, posed.GetGLM(), starter, mirror, false);
    }
};
}
