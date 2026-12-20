#pragma once

// Underarm relief adapted from Humanoit night/hoodie.js (MIT).
// (c) 2026 Avetis Zakharyan and Humanoit contributors. See ../Licenses/Humanoit.txt.
#include "Animation/Humanoid/HumanoidNameMatcher.h"
#include "Animation/Skeleton/SkeletonData.h"
#include <glm/gtc/type_ptr.hpp>
#include <span>

namespace GameEngine::Humanoid
{
struct ClothFolds
{
    using Point = glm::vec3;
    Point Center{}, Up{}, Across{}, Front{};
    float Scale = 0, Left = 0, Right = 0;

    // Fold down into the channel between the ribs and the arm. Unlike a
    // cut-specific mask, each sleeve follows its own shoulder during a stride.
    Point Lower(Point p) const
    {
        if (Scale <= 0)
            return p;
        const auto v = (p-Center)/Scale;
        const float x = glm::dot(v,Across);
        const float drop = x > 0 ? Left : Right;
        if (drop <= 0)
            return p;
        const float y = glm::dot(v,Up), z = glm::dot(v,Front);
        const float mask = (1-glm::smoothstep(.015f,.10f,std::abs(std::abs(x)-.13f)))*
                           (1-glm::smoothstep(.021f,.14f,std::abs(y+.135f)))*
                           (1-glm::smoothstep(.021f,.14f,std::abs(z+.016f)));
        // Open the sleeve turn as the arm comes down. Scale the displacement
        // and the falloff together using the distance between shoulder joints.
        const auto side = x > 0 ? Across : -Across;
        return p+(side*.014f-Up*.019f)*(mask*drop*Scale);
    }
};

class ClothRig
{
    using Point = glm::vec3;
    using Bone = Animation::HumanBone;
    struct Joint
    {
        uint32 Index = ~0u;
        Point Rest{};
    };
    Joint m_Left, m_Right, m_LeftElbow, m_RightElbow, m_Neck, m_Chest;

public:
    void Bind(const Animation::SkeletonData& rig)
    {
        *this = {};
        const Animation::HumanoidNameMatcher matcher;
        Joint chest, spine;
        for (uint32 i = 0; i < rig.PaletteJointCount(); ++i)
        {
            const size_t bone = rig.HasJointTable() ? rig.JointNodes[i] : i;
            if (bone >= rig.BoneNames.size() || bone >= rig.BindPose.size()/16)
                continue;
            const Joint joint{i,glm::make_vec3(rig.BindPose.data()+16*bone+12)};
            switch (matcher.Match(rig.BoneNames[bone]))
            {
                case Bone::LeftUpperArm: m_Left = joint; break;
                case Bone::RightUpperArm: m_Right = joint; break;
                case Bone::LeftLowerArm: m_LeftElbow = joint; break;
                case Bone::RightLowerArm: m_RightElbow = joint; break;
                case Bone::Neck: m_Neck = joint; break;
                case Bone::UpperChest: m_Chest = joint; break;
                case Bone::Chest: chest = joint; break;
                case Bone::Spine: spine = joint; break;
                default: break;
            }
        }
        if (m_Chest.Index == ~0u)
            m_Chest = chest.Index == ~0u ? spine : chest;
    }

    ClothFolds Pose(std::span<const float> palette) const
    {
        for (const auto& joint : {m_Left,m_Right,m_Neck,m_Chest})
            if (joint.Index >= palette.size()/16)
                return {};
        const auto position = [&](Joint joint) {
            return Point(glm::make_mat4(palette.data()+16*joint.Index)*glm::vec4(joint.Rest,1));
        };
        const auto left = position(m_Left), right = position(m_Right);
        const auto spine = position(m_Neck)-position(m_Chest);
        const auto width = glm::length(left-right);
        if (!(width > .001f && glm::length(spine) > .001f))
            return {};
        const auto up = glm::normalize(spine);
        const auto front = glm::cross(left-right,up);
        if (!(glm::length(front) > .001f))
            return {};
        const auto drop = [&](Point shoulder, Joint elbow) {
            if (elbow.Index >= palette.size()/16)
                return 0.f;
            const auto arm = shoulder-position(elbow);
            if (!(glm::length(arm) > .001f))
                return 0.f;
            return glm::smoothstep(.74f,.91f,glm::dot(up,glm::normalize(arm)));
        };
        return {(left+right)*.5f,up,(left-right)/width,glm::normalize(front),width/.33f,
                drop(left,m_LeftElbow),drop(right,m_RightElbow)};
    }
};
}
