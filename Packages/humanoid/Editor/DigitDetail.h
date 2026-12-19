#pragma once

#include "CharacterDocument.h"
#include <algorithm>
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
    float Axis = 0.f;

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
        if (!Nail && name.find("finger ") == std::string::npos)
            return;
        Shape = Read(model);
        if (!Nail)
            return;
        const auto parent = name.substr(0, name.size() - 5);
        for (const auto& mesh : model["meshes"])
            if (mesh.contains("name") && mesh["name"] == parent && mesh.contains("weights") &&
                !mesh["weights"].empty() && mesh["weights"][0].is_number())
            {
                const float value = mesh["weights"][0];
                const int index = thumb ? 0 : parent.back() - '1';
                Axis = Toe ? .05f + index * .031f : thumb ? .052f : (index - 1.5f) * .026f;
                Motion = value * (Toe ? glm::vec3(0,.02f,-.015f) :
                    thumb ? glm::vec3(0,-.01f,.012f) : glm::vec3(0,0,Axis * .42f));
                break;
            }
    }

    glm::vec3 Apply(glm::vec3 p) const
    {
        if (Nail)
        {
            const float sign = p.x < 0.f ? -1.f : 1.f;
            const float width = .8f * Shape.y;
            if (Toe)
            {
                p.z += Shape.x * .012f;
                p.x += (p.x - sign * Axis) * width;
            }
            else
            {
                p.x += sign * Shape.x * .009f;
                p.z += (p.z - Axis) * width;
            }
            return p + Motion;
        }
        if (Shape.z > 0.f)
        {
            const float u = (std::abs(p.x) - .813f) * 145.f;
            p.y += .002f * Shape.z * std::exp(-u * u);
        }
        return p;
    }
};
}
