#pragma once

// Garment poses adapted from Humanoit night/hoodie.js, night/cargo-waist.js and
// project-geometry.js (MIT), (c) 2026 Avetis Zakharyan and Humanoit contributors.
// See ../Licenses/Humanoit.txt.
#include "Animation/Humanoid/HumanoidNameMatcher.h"
#include "Animation/Skeleton/SkeletonData.h"
#include "ClothBody.h"
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <span>

namespace GameEngine::Humanoid
{
struct ClothFolds
{
    using Point = glm::dvec3;
    struct Joint
    {
        uint32 Index = ~0u;
        Point Rest{}, Posed{};
        glm::dquat Rotation{1,0,0,0};

        bool Valid() const { return Index != ~0u; }
    };
    struct Leg
    {
        Joint Thigh, Knee, Foot, Toe, Twist;
        double Bend = 0;

        bool Owns(uint32 index) const
        {
            return index == Thigh.Index || index == Knee.Index || index == Foot.Index ||
                   index == Toe.Index || index == Twist.Index;
        }

        // Match the source rotation interpolation near aligned joints.
        static glm::dquat Turn(glm::dquat a, glm::dquat b, double t)
        {
            if (t <= 0 || t >= 1)
                return t <= 0 ? a : b;
            const double dot = glm::dot(a,b);
            if (std::abs(dot) >= .9995)
                return glm::normalize(a*(1-t)+(dot < 0 ? -b : b)*t);
            return glm::slerp(a,b,t);
        }

        Point Trouser(Point rest, Point bound) const
        {
            if (!Thigh.Valid() || !Knee.Valid() || !Foot.Valid())
                return bound;
            // Imported cuts have no stature metadata. Use the reference's
            // default 169 cm wearer and dimensions in model-space meters.
            const double above = rest.y-Knee.Rest.y;
            if (above > .228)
                return bound;
            const double span = .067+.092*Bend;
            Point p;
            if (above > -span)
            {
                const double t = std::min(1.,.5+.5*above/span);
                const double rear = Bend*glm::smoothstep(.032,.09,Knee.Rest.z-rest.z);
                const double ramp = t < .18 ? t*t/.36 : t > .82 ? .82-(1-t)*(1-t)/.36 : t-.09;
                const double eased = glm::mix(glm::smoothstep(0.,1.,t),ramp/.82,rear);
                p = Knee.Posed+Turn(Knee.Rotation,Thigh.Rotation,eased)*(rest-Knee.Rest);
            }
            else
            {
                const auto d = rest-Foot.Rest;
                const double turn = glm::smoothstep(-.062,.086,d.y)*(1-glm::smoothstep(.052,.146,d.z));
                const double shin = std::max(.06,Knee.Rest.y-Foot.Rest.y-span-.12);
                const auto collar = Twist.Valid() ? Twist.Rotation : Knee.Rotation;
                const auto rotation = Turn(Foot.Rotation,collar,turn);
                p = Foot.Posed+Turn(rotation,Knee.Rotation,glm::smoothstep(.12,.12+shin,d.y))*d;
            }
            return glm::mix(bound,p,glm::smoothstep(0.,.116,.228-above));
        }
    };
    Leg Left, Right;
    Joint Shoulders[2], Elbows[2];
    uint32 Torso[3] = {~0u,~0u,~0u};
    Point Center{}, Up{}, Across{}, Front{};
    double Scale = 0, Drop = 0;
    Point Hip{}, HipAcross{}, Lift{};
    double HipScale = 0, Sit = 0;

    Point Lower(Point p) const
    {
        if (Drop <= 0 || Scale <= 0)
            return p;
        const auto v = (p-Center)/Scale;
        const double x = std::abs(glm::dot(v,Across)), y = glm::dot(v,Up), z = glm::dot(v,Front);
        const double mask = glm::smoothstep(0.,.022,.037-std::abs(x-.13))*
                           glm::smoothstep(0.,.045,.066-std::abs(y+.077))*
                           glm::smoothstep(0.,.03,.051-std::abs(z+.016));
        return p-Up*(.019*mask*Drop*Scale);
    }

    glm::vec3 Apply(const Mesh& mesh, size_t i, int role, Point rest, Point bound) const
    {
        if (role == 1)
        {
            const Point p = glm::vec3(Lower(bound));
            if (Sit <= 0)
                return p;
            const auto local = (rest-Hip)/HipScale;
            const double weight = Sit*HipScale*glm::smoothstep(0.,.085,.156-local.y)*
                                 glm::smoothstep(.024,.088,local.z);
            return p+(Lift+HipAcross*(.075*local.x))*weight;
        }
        if ((role != 0 && role != 3) || !mesh.IsSkinned())
            return bound;
        // The reference cuts group vertices by leg. Imported primitives
        // can interleave both sides, so recover ownership from the skin.
        float side = 0;
        const auto accumulate = [&](const auto& joints, const auto& weights) {
            for (size_t j = i*4; j < i*4+4; ++j)
            {
                if (Left.Owns(joints[j]))
                    side += weights[j];
                if (Right.Owns(joints[j]))
                    side -= weights[j];
            }
        };
        accumulate(mesh.Joints0,mesh.Weights0);
        if (mesh.HasSkinning1())
            accumulate(mesh.Joints1,mesh.Weights1);
        if (side == 0)
            return bound;
        const auto& leg = side > 0 ? Left : Right;
        if (role == 3)
            return leg.Trouser(rest,bound);
        const auto& foot = leg.Foot;
        return foot.Valid() ? foot.Posed+foot.Rotation*(rest-foot.Rest) : bound;
    }
};

class ClothRig
{
    using Point = glm::dvec3;
    using Bone = Animation::HumanBone;
    using Joint = ClothFolds::Joint;
    uint32 m_UpperSpine[2] = {~0u,~0u};
    Joint m_Left, m_Right, m_LeftElbow, m_RightElbow, m_Neck, m_Chest, m_Hip, m_Spine;
    ClothFolds::Leg m_LeftLeg, m_RightLeg;

public:
    void Bind(const Animation::SkeletonData& rig)
    {
        *this = {};
        const Animation::HumanoidNameMatcher matcher;
        Joint chest;
        for (uint32 i = 0; i < rig.PaletteJointCount(); ++i)
        {
            const size_t bone = rig.HasJointTable() ? rig.JointNodes[i] : i;
            if (bone >= rig.BoneNames.size())
                continue;
            // The glTF loader fills inverse binds by node and leaves the
            // forward bind buffer zeroed. Recover model-space joint centers.
            glm::mat4 bind(0);
            if (bone < rig.BindPose.size()/16)
                bind = glm::make_mat4(rig.BindPose.data()+16*bone);
            if (bind[3][3] == 0)
            {
                if (bone >= rig.InverseBind.size()/16)
                    continue;
                const auto inverse = glm::make_mat4(rig.InverseBind.data()+16*bone);
                if (glm::determinant(inverse) == 0)
                    continue;
                bind = glm::inverse(inverse);
            }
            const Joint joint{i,glm::vec3(bind[3])};
            const auto& name = rig.BoneNames[bone];
            if (name == "spine_04")
                m_UpperSpine[0] = i;
            if (name == "spine_05")
                m_UpperSpine[1] = i;
            if (name == "calf_twist_01_l")
                m_LeftLeg.Twist = joint;
            else if (name == "calf_twist_01_r")
                m_RightLeg.Twist = joint;
            else switch (matcher.Match(name))
            {
                case Bone::LeftUpperArm: m_Left = joint; break;
                case Bone::RightUpperArm: m_Right = joint; break;
                case Bone::LeftLowerArm: m_LeftElbow = joint; break;
                case Bone::RightLowerArm: m_RightElbow = joint; break;
                case Bone::Neck: m_Neck = joint; break;
                case Bone::UpperChest: m_Chest = joint; break;
                case Bone::Chest: chest = joint; break;
                case Bone::Spine: m_Spine = joint; break;
                case Bone::Hips: m_Hip = joint; break;
                case Bone::LeftUpperLeg: m_LeftLeg.Thigh = joint; break;
                case Bone::RightUpperLeg: m_RightLeg.Thigh = joint; break;
                case Bone::LeftLowerLeg: m_LeftLeg.Knee = joint; break;
                case Bone::RightLowerLeg: m_RightLeg.Knee = joint; break;
                case Bone::LeftFoot: m_LeftLeg.Foot = joint; break;
                case Bone::RightFoot: m_RightLeg.Foot = joint; break;
                case Bone::LeftToes: m_LeftLeg.Toe = joint; break;
                case Bone::RightToes: m_RightLeg.Toe = joint; break;
                default: break;
            }
        }
        if (!m_Chest.Valid())
            m_Chest = chest.Valid() ? chest : m_Spine;
    }

    ClothFolds Pose(std::span<const float> palette) const
    {
        ClothFolds folds;
        const auto pose = [&](Joint joint) {
            if (joint.Index >= palette.size()/16)
                return Joint{};
            const glm::dmat4 matrix = glm::make_mat4(palette.data()+16*joint.Index);
            joint.Posed = Point(matrix*glm::dvec4(joint.Rest,1));
            const glm::dmat3 basis(matrix);
            for (int i = 0; i < 3; ++i)
                if (!(glm::length(basis[i]) > .00001))
                    return Joint{};
            joint.Rotation = ClothRotation(basis);
            return joint;
        };
        const auto leg = [&](const ClothFolds::Leg& bind) {
            ClothFolds::Leg result{pose(bind.Thigh),pose(bind.Knee),pose(bind.Foot),pose(bind.Toe),pose(bind.Twist)};
            const double cosine = std::abs(glm::dot(result.Thigh.Rotation,result.Knee.Rotation));
            result.Bend = glm::smoothstep(.14,1.41,2.*std::acos(std::min(1.,cosine)));
            return result;
        };
        folds.Left = leg(m_LeftLeg);
        folds.Right = leg(m_RightLeg);
        const auto direction = [](Point v) { return glm::length(v) > .00001 ? glm::normalize(v) : Point(0); };
        const auto hip = pose(m_Hip), spine = pose(m_Spine);
        const auto& l = folds.Left;
        const auto& r = folds.Right;
        if (hip.Valid() && spine.Valid() && l.Thigh.Valid() && r.Thigh.Valid() && l.Knee.Valid() && r.Knee.Valid())
        {
            const auto axis = l.Thigh.Posed-r.Thigh.Posed;
            const auto up = direction(spine.Posed-hip.Posed);
            folds.Hip = hip.Rest;
            folds.HipScale = glm::length(axis)/.173;
            folds.HipAcross = direction(axis);
            const auto front = direction(glm::cross(folds.HipAcross,up));
            const auto reach = [&](const ClothFolds::Leg& side) {
                return glm::dot(direction(side.Knee.Posed-side.Thigh.Posed),front);
            };
            folds.Sit = glm::smoothstep(.9,.96,std::min(reach(l),reach(r)));
            folds.Lift = up*.024+front*.019;
        }
        const auto left = pose(m_Left), right = pose(m_Right), neck = pose(m_Neck), chest = pose(m_Chest);
        const auto a = pose(m_LeftElbow), b = pose(m_RightElbow);
        if (left.Valid() && right.Valid() && neck.Valid() && chest.Valid() && a.Valid() && b.Valid())
        {
            const auto axis = left.Posed-right.Posed;
            folds.Shoulders[0] = left;
            folds.Shoulders[1] = right;
            folds.Elbows[0] = a;
            folds.Elbows[1] = b;
            folds.Torso[0] = chest.Index;
            folds.Torso[1] = m_UpperSpine[0];
            folds.Torso[2] = m_UpperSpine[1];
            folds.Center = (left.Posed+right.Posed)*.5;
            folds.Scale = glm::length(axis)/.33;
            folds.Up = direction(neck.Posed-chest.Posed);
            folds.Across = direction(axis);
            folds.Front = direction(glm::cross(folds.Across,folds.Up));
            const double drop = std::min(glm::dot(folds.Up,direction(left.Posed-a.Posed)),
                                        glm::dot(folds.Up,direction(right.Posed-b.Posed)));
            folds.Drop = glm::smoothstep(.91,.953,drop);
        }
        return folds;
    }
};
}
