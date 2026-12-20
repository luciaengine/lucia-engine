#pragma once

#include <glm/gtc/quaternion.hpp>
#include <array>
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
}
