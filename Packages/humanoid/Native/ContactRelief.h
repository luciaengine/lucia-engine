#pragma once

// Pose-space compression adapted from Humanoit src/posing/clearance.js (MIT).
// (c) 2026 Avetis Zakharyan and Humanoit contributors. See ../Licenses/Humanoit.txt.
// Imported meshes use skin influences instead of fixed DNA vertex landmarks.
#include "BodyMotion.h"

namespace GameEngine::Humanoid
{
class ContactRelief
{
    using Point = glm::vec3;
    using Leg = ClothFolds::Leg;
    struct Channel
    {
        Point Center{}, Normal{};
        float Weight = 0;
    };
    Channel m_Channel[2];
    bool m_Top = false, m_Pants = false;
    Point m_HipCenter{}, m_Across{}, m_Down{};
    float m_HipWidth = 0;

    // Closest points on the sole and opposing shin define a common
    // separating plane. Fade before the ankle where both soles can be
    // planted side by side and there is no shin pressing on the shoe.
    static Channel Between(const Leg& foot, const Leg& leg)
    {
        if (!foot.Foot.Valid() || !foot.Toe.Valid() || !leg.Knee.Valid() || !leg.Foot.Valid())
            return {};
        const Point a(foot.Foot.Posed), c(leg.Knee.Posed);
        const auto u = Point(foot.Toe.Posed)-a, v = Point(leg.Foot.Posed)-c;
        const float uu = glm::dot(u,u), vv = glm::dot(v,v);
        if (uu < 1.e-8f || vv < 1.e-8f)
            return {};
        float s = .5f, t = .5f;
        for (int step = 0; step < 10; ++step)
        {
            s = glm::clamp(glm::dot(v,a+t*u-c)/vv,0.f,1.f);
            t = glm::clamp(glm::dot(u,c+s*v-a)/uu,0.f,1.f);
        }
        const auto sole = a+t*u, shin = c+s*v;
        const float distance = glm::length(sole-shin);
        if (distance < .0001f || distance >= .13f || s >= .85f)
            return {};
        return {(sole+shin)*.5f,glm::normalize(sole-shin),
                (1-glm::smoothstep(.095f,.13f,distance))*(1-glm::smoothstep(.75f,.85f,s))};
    }

    static bool Lower(const Leg& leg, uint32 joint)
    {
        return joint == leg.Knee.Index || joint == leg.Twist.Index ||
               joint == leg.Foot.Index || joint == leg.Toe.Index;
    }

    Point Compress(const ClothFolds& pose, SkinInfluence skin, Point p) const
    {
        if (skin.Weight <= 0)
            return p;
        for (int side = 0; side < 2; ++side)
        {
            const auto& leg = side ? pose.Right : pose.Left;
            // The toe box can flatten against the shin while its lining
            // still presses into the toes. Yield toward the ball joint
            // without shrinking the support used to shape the shoe.
            if (m_Channel[side].Weight > 0 && skin.Joint == leg.Toe.Index)
                return glm::mix(p,Point(leg.Toe.Posed),.16f*m_Channel[side].Weight);
            if (m_Pants && skin.Joint == leg.Thigh.Index && leg.Knee.Valid())
            {
                const Point hip(leg.Thigh.Posed), axis = Point(leg.Knee.Posed)-hip;
                const float length = glm::dot(axis,axis);
                if (length < 1.e-8f)
                    return p;
                const float t = glm::dot(p-hip,axis)/length;
                const float weight = glm::smoothstep(.02f,.08f,t)*(1-glm::smoothstep(.9f,.99f,t));
                const auto inward = axis*t-(p-hip);
                return p+inward*((.005f+.005f*glm::smoothstep(.4f,.6f,t))*weight/(glm::length(inward)+1.e-6f));
            }
            if (m_Pants && skin.Joint == leg.Knee.Index && leg.Foot.Valid())
            {
                const Point knee(leg.Knee.Posed), axis = Point(leg.Foot.Posed)-knee;
                if (glm::length(axis) < .001f)
                    return p;
                const auto unit = glm::normalize(axis);
                const float h = glm::dot(p-knee,unit);
                const auto inward = h*unit-(p-knee);
                const float weight = glm::smoothstep(-.04f,.02f,h)*(1-glm::smoothstep(.08f,.14f,h));
                return p+inward*(.004f*weight/(glm::length(inward)+1.e-6f));
            }
            if (!m_Top || pose.Scale <= 0)
                continue;
            const auto& shoulder = pose.Shoulders[side];
            const bool arm = skin.Joint == shoulder.Index;
            const auto torso = [&](uint32 joint) {
                return joint != ~0u && (joint == pose.Torso[0] || joint == pose.Torso[1] || joint == pose.Torso[2]);
            };
            if (!arm && !torso(skin.Joint))
                continue;
            const Point normal(side ? -pose.Across : pose.Across);
            const Point axis(pose.Elbows[side].Posed-shoulder.Posed);
            if (glm::length(axis) < .001f)
                continue;
            const auto unit = glm::normalize(axis);
            const float lowered = glm::smoothstep(.35f,.60f,-glm::dot(unit,Point(pose.Up)));
            const auto v = (p-Point(shoulder.Posed))/float(pose.Scale);
            const float h = glm::dot(v,unit);
            const auto inward = h*unit-v;
            const float distance = glm::length(inward);
            // Fade to zero at the joint and at evenly weighted stitches
            // so the two sides of the fold stay joined as the arm swings.
            const float influence = !arm && torso(skin.RunnerUp) ? 1.f :
                glm::smoothstep(.05f,.4f,skin.Weight-skin.Second);
            const float pressure = lowered*glm::smoothstep(.045f,.095f,h)*
                (1-glm::smoothstep(.19f,.265f,h))*(1-glm::smoothstep(.085f,.115f,distance))*influence;
            const auto radial = inward/(distance+1.e-6f);
            // Retain a core around the bone even in a thin sleeve.
            const float depth = std::min(.041f,.83f*distance);
            const auto direction = arm ? radial*(depth*glm::smoothstep(-.15f,.78f,glm::dot(radial,normal)))
                                       : -.018f*normal;
            p += direction*(float(pose.Scale)*pressure);
        }
        return p;
    }

public:
    void Pose(const ClothFolds& pose, bool top, bool pants, bool shoes)
    {
        m_Top = top;
        m_Pants = pants;
        m_HipWidth = 0;
        const auto& left = pose.Left;
        const auto& right = pose.Right;
        if (pants && left.Thigh.Valid() && right.Thigh.Valid() && left.Knee.Valid() && right.Knee.Valid())
        {
            const Point span(left.Thigh.Rest-right.Thigh.Rest);
            const float width = glm::length(span);
            m_HipCenter = Point(left.Thigh.Rest+right.Thigh.Rest)*.5f;
            const Point down = Point(left.Knee.Rest+right.Knee.Rest)*.5f-m_HipCenter;
            if (width > .001f && glm::length(down) > width)
            {
                m_HipWidth = width;
                m_Across = span/width;
                m_Down = glm::normalize(down);
            }
        }
        m_Channel[0] = pants && shoes ? Between(pose.Left,pose.Right) : Channel{};
        m_Channel[1] = pants && shoes ? Between(pose.Right,pose.Left) : Channel{};
    }

    Point Separate(const ClothFolds& pose, uint32 joint, Point p, int role) const
    {
        if (joint == ~0u || (!Lower(pose.Left,joint) && !Lower(pose.Right,joint)))
            return p;
        const bool right = Lower(pose.Right,joint);
        for (int side = 0; side < 2; ++side)
        {
            const auto& channel = m_Channel[side];
            if (channel.Weight <= 0)
                continue;
            const auto n = right == (side != 0) ? channel.Normal : -channel.Normal;
            const auto v = p-channel.Center;
            const float x = glm::dot(v,n);
            const float weight = channel.Weight*(1-glm::smoothstep(.105f,.18f,glm::length(v-x*n)));
            // Leave room between the compressed skin, lining and shoe.
            const float gap = role < 0 ? .024f : role == 0 ? .001f : .006f;
            p += n*(weight*std::max(0.f,gap-x));
        }
        return p;
    }

    bool Loaded() const { return m_Channel[0].Weight > 0 || m_Channel[1].Weight > 0; }

    void Apply(const ClothFolds& pose, const Mesh& mesh, std::span<const float> palette,
               Vector<Vertex>& out, std::vector<Point>& support, const BodyMotion* motion = nullptr) const
    {
        out = mesh.Vertices;
        support.resize(out.size());
        for (size_t i = 0; i < out.size(); ++i)
        {
            const auto skin = ClothSkin(mesh,i,palette);
            const auto influence = SkinInfluence::At(mesh,i);
            const auto rest = glm::make_vec3(out[i].Position);
            const Point p(skin*glm::vec4(rest,1));
            // Keep the draped silhouette over soft tissue. The shoe and
            // shin need their shared channel before the drape is computed.
            support[i] = Separate(pose,influence.Joint,motion ? p+motion->Offset(rest) : p,-1);
            auto delta = Compress(pose,influence,support[i])-p;
            float clearance = 0;
            // Where both panels share a seam, lifting either panel can
            // push it through the opposite thigh. Give the lining room
            // along the skin normal, leaving the drape support unchanged.
            const auto thigh = [&](uint32 joint) {
                return joint == pose.Left.Thigh.Index || joint == pose.Right.Thigh.Index;
            };
            if (m_HipWidth > 0 && influence.Weight > 0 &&
                (thigh(influence.Joint) || (influence.Second > 0 && thigh(influence.RunnerUp))))
            {
                const Point local = (rest-m_HipCenter)/m_HipWidth;
                const float along = glm::dot(local,m_Down);
                const float across = std::abs(glm::dot(local,m_Across));
                const float weight = (1-glm::smoothstep(.30f,.58f,across))*
                    glm::smoothstep(-.2f,.25f,along)*(1-glm::smoothstep(1.1f,1.65f,along));
                clearance = .152f*m_HipWidth*weight;
            }
            // Mixed torso and clavicle weights do not have a single
            // radial direction. Follow the normal through the sleeve seam.
            if (m_Top && pose.Scale > 0 && influence.Weight > 0)
                for (int side = 0; side < 2; ++side)
                {
                    const auto& shoulder = pose.Shoulders[side];
                    const auto& elbow = pose.Elbows[side];
                    if (!shoulder.Valid() || !elbow.Valid())
                        continue;
                    const float scale = float(pose.Scale);
                    const float distance = glm::length(rest-Point(shoulder.Rest))/scale;
                    if (distance >= .235f)
                        continue;
                    const Point axis(elbow.Posed-shoulder.Posed);
                    const float lowered = -glm::dot(axis,Point(pose.Up))/(glm::length(axis)+1.e-6f);
                    clearance = std::max(clearance,.021f*scale*glm::smoothstep(.35f,.60f,lowered)*
                        (1-glm::smoothstep(.17f,.235f,distance)));
                }
            if (clearance > 0)
            {
                const Point normal = glm::mat3(skin)*glm::make_vec3(out[i].Normal);
                const float length = glm::length(normal);
                if (length > .001f)
                    delta -= normal*(clearance/length);
            }
            if (delta != Point(0))
            {
                const auto local = rest+glm::inverse(glm::mat3(skin))*delta;
                std::copy_n(glm::value_ptr(local),3,out[i].Position);
            }
        }
    }
};
}
