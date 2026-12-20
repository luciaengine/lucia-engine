#pragma once

#include "ClothFolds.h"
#include <algorithm>
#include <cmath>

namespace GameEngine::Humanoid
{
// Drive the skin and its collision surface from the same bounded displacement.
// All distances are in model meters. The rest pose already includes gravity.
class BodyMotion
{
    using Point = glm::vec3;
    struct Spring
    {
        Point Last{}, Speed{}, Offset{}, Velocity{};
        bool Ready = false;

        void Step(Point anchor, Point travel, float dt, float damping, float scale)
        {
            const Point movement = anchor-Last+travel;
            if (!Ready || dt > .15f || glm::length(movement) > .4f*scale)
            {
                *this = {};
                Ready = true;
            }
            else
            {
                const Point speed = movement/dt;
                Velocity += (Speed-speed)*.38f;
                Speed = speed;
                const int steps = std::max(1,int(std::ceil(dt*120)));
                const float h = dt/steps;
                for (int i = 0; i < steps; ++i)
                {
                    Velocity -= (Offset*420.f+Velocity*(9.f+32.f*damping))*h;
                    Offset += Velocity*h;
                    const float length = glm::length(Offset);
                    if (length > .018f*scale)
                    {
                        Offset *= .018f*scale/length;
                        Velocity = Point(0);
                    }
                }
            }
            Last = anchor;
        }
    };
    Spring m_Chest, m_Hips;
    Point m_ChestCenter{}, m_HipCenter{}, m_ChestOffset{}, m_HipOffset{};
    float m_ChestScale = 0, m_HipScale = 0;

public:
    void Step(const ClothFolds& pose, Point travel, float dt, float chest, float hips, float damping)
    {
        if (dt <= 0)
            return;
        if (!std::isfinite(dt+travel.x+travel.y+travel.z+chest+hips+damping))
        {
            *this = {};
            return;
        }
        damping = std::clamp(damping,0.f,1.f);
        m_ChestScale = pose.Scale > .01 && chest > 0 ? float(pose.Scale) : 0;
        m_HipScale = pose.HipScale > .01 && hips > 0 ? float(pose.HipScale) : 0;
        if (m_ChestScale > 0)
        {
            m_ChestCenter = Point((pose.Shoulders[0].Rest+pose.Shoulders[1].Rest)*.5);
            m_Chest.Step(Point(pose.Center),travel,dt,damping,m_ChestScale);
            m_ChestOffset = m_Chest.Offset*std::clamp(chest,0.f,1.f);
        }
        else
            m_Chest = {};
        if (m_HipScale > 0)
        {
            m_HipCenter = Point(pose.Hip);
            m_Hips.Step(Point((pose.Left.Thigh.Posed+pose.Right.Thigh.Posed)*.5),travel,dt,damping,m_HipScale);
            m_HipOffset = m_Hips.Offset*std::clamp(hips,0.f,1.f);
        }
        else
            m_Hips = {};
    }

    Point Offset(Point rest) const
    {
        // Paired ellipsoids taper to zero before the spine and limbs.
        const auto mask = [](Point p, Point center, Point radius) {
            p.x = std::abs(p.x);
            const auto d = (p-center)/radius;
            return 1.f-glm::smoothstep(.10f,1.f,glm::dot(d,d));
        };
        Point result(0);
        if (m_ChestScale > 0)
            result += m_ChestOffset*mask((rest-m_ChestCenter)/m_ChestScale,
                                         {.085f,-.115f,.135f},{.105f,.125f,.125f});
        if (m_HipScale > 0)
            result += m_HipOffset*mask((rest-m_HipCenter)/m_HipScale,
                                      {.085f,-.065f,-.105f},{.115f,.145f,.105f});
        return result;
    }
};
}
