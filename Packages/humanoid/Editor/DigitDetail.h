#pragma once

#include "CharacterDocument.h"
#include <algorithm>
#include <array>
#include <glm/glm.hpp>

namespace GameEngine::Humanoid
{
struct DigitDetail
{
    using Json = nlohmann::json;
    DigitDetail() = default;
    glm::vec3 Shape{};
    glm::vec3 Motion{};
    bool Nail = false, Toe = false;
    float Axis = 0.f, Tip = 0.f, FootLength = 0.f;
    bool Finger = false, Palm = false;
    using Profile = std::array<float,8>;
    Profile Values{};

    static Profile ProfileFor(const Json& model, const std::string& part)
    {
        if (model.contains("asset") && model["asset"].contains("extras") &&
            model["asset"]["extras"].contains("profiles"))
        {
            const auto& profiles = model["asset"]["extras"]["profiles"];
            if (profiles.contains(part))
            {
                const auto& values = profiles[part];
                if (values.is_array() && values.size() == Profile{}.size() &&
                    std::ranges::all_of(values, [](const Json& n) { return n.is_number() && n >= 0 && n <= 1; }))
                    return values.get<Profile>();
            }
        }
        return {};
    }

    static glm::vec3 Read(const Json& model)
    {
        if (model.contains("asset") && model["asset"].contains("extras") &&
            model["asset"]["extras"].contains("digits"))
        {
            const auto& d = model["asset"]["extras"]["digits"];
            if (d.is_array() && d.size() == 3 && std::ranges::all_of(d, [](const Json& n) {
                return n.is_number() && n >= 0 && n <= 1;
            }))
                return {d[0], d[1], d[2]};
        }
        return {};
    }

    DigitDetail(const Json& model, const std::string& name)
    {
        Nail = name.ends_with(" nail");
        Toe = name.find("toe ") != std::string::npos;
        const bool thumb = name.ends_with("thumb nail");
        Palm = name.ends_with(" hand");
        Finger = name.find("finger ") != std::string::npos;
        if (Toe || name.ends_with(" foot"))
        {
            const auto part = name.starts_with("Left") ? "Left foot" : "Right foot";
            for (const auto& mesh : model["meshes"])
                if (mesh.contains("name") && mesh["name"] == part && mesh.contains("weights") &&
                    !mesh["weights"].empty() && mesh["weights"][0].is_number())
                    FootLength = .08f * mesh["weights"][0].get<float>();
        }
        if (!Nail && !Finger && !Palm)
            return;
        Shape = Read(model);
        const auto parent = Nail ? name.substr(0, name.size() - 5) : name;
        Values = ProfileFor(model,parent);
        if (Palm)
            return;
        for (const auto& mesh : model["meshes"])
            if (mesh.contains("name") && mesh["name"] == parent && mesh.contains("weights") &&
                !mesh["weights"].empty() && mesh["weights"][0].is_number())
            {
                const float value = mesh["weights"][0];
                const int index = thumb ? 0 : parent.back() - '1';
                Tip = Toe ? .186f - index * .006f + (.021f - index * .002f) * .8f :
                    thumb ? .793f : .789f + (.049f - .006f * std::abs(index - 1.f)) * 1.65f - .011f;
                Axis = Toe ? .05f + index * .031f : thumb ? .052f : (index - 1.5f) * .026f;
                Motion = value * (Toe ? glm::vec3(0,.02f,-.015f) :
                    thumb ? glm::vec3(0,-.01f,.012f) : glm::vec3(0,0,Axis * .42f));
                break;
            }
    }

    glm::vec3 BareFoot(glm::vec3 p) const
    {
        // Broaden the ball of the foot and taper the upper surface under the toes.
        const float u = glm::clamp((p.z - .047f - .5f * FootLength) / (.154f + .5f * FootLength),0.f,1.f);
        if (u > 0.f)
        {
            const float across = (std::abs(p.x) - .11f) / .101f;
            const float span = std::sqrt(std::max(.01f,1.f - across*across));
            const float ball = (.128f - .019f * across) / span;
            p.z = .047f + .5f * FootLength + (ball + .5f * FootLength) * u;
            p.y *= 1.f - .58f * glm::smoothstep(.15f,.9f,u/span);
        }
        return p;
    }

    glm::vec3 Apply(glm::vec3 p) const
    {
        const float sign = p.x < 0.f ? -1.f : 1.f;
        if (Palm)
        {
            const float dorsal = glm::smoothstep(1.27f,1.3f,p.y);
            const float ridge = std::cos(235.f * p.z);
            const float vein = std::sin(130.f * p.z + std::sin(120.f * p.x));
            p.y += dorsal * (.002f * Values[0] * ridge + .001f * Values[1] * vein);
            return p;
        }
        if (Nail)
        {
            const float across = Toe ? p.x - sign * Axis : p.z - Axis;
            const float axial = Toe ? p.z : std::abs(p.x);
            const float taper = glm::smoothstep(Tip - .01f,Tip + .01f,axial);
            const float width = .8f * Shape.y + .5f * Values[5] - .65f * taper * Values[6];
            p.y -= 36.f * Values[7] * across * across;
            if (Toe)
            {
                p.z += taper * (Shape.x + Values[4]) * .012f;
                p.x += across * width;
            }
            else
            {
                p.x += sign * taper * (Shape.x + Values[4]) * .009f;
                p.z += across * width;
            }
            p += Motion;
        }
        if (Toe)
            p.z += FootLength;
        if (Finger)
        {
            const float joint = .807f + .022f * Values[1];
            float u = std::abs(p.x) - joint;
            if (!Nail)
            {
                const float bulge = std::exp(-u*u*16000.f);
                const float width = .4f * Values[3] * bulge - .35f * Values[2] * (1.f-bulge);
                p.z += (p.z - Axis - Motion.z) * width;
                p.y += (p.y-1.27f) * width + .002f * Shape.z * bulge;
            }
            if (Values[0] > 0)
            {
                const float theta = Values[0] * 1.4f * glm::smoothstep(-.012f,.012f,u);
                const float h = p.y-1.27f;
                p.x = sign * (joint + u * std::cos(theta) + h * std::sin(theta));
                p.y = 1.27f - u * std::sin(theta) + h * std::cos(theta);
            }
        }
        return p;
    }
};
}
