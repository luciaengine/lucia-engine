#pragma once

#include "CharacterDocument.h"
#include <glm/glm.hpp>
#include <algorithm>
#include <vector>

namespace GameEngine::Humanoid
{
// A local bind-space deformation. The same field drives the preview and the exported vertices.
struct SculptStroke
{
    glm::vec3 Center, Delta;
    float Radius;
    bool Mirror;

    glm::vec3 Move(glm::vec3 point) const
    {
        auto apply = [&](glm::vec3 side) {
            const auto v = point - Center * side;
            const float falloff = std::max(0.f, 1.f - glm::dot(v, v) / (Radius * Radius));
            return Delta * side * (falloff * falloff);
        };
        glm::vec3 result = apply(glm::vec3(1));
        if (Mirror && std::abs(Center.x) > .0001f)
            result += apply({-1, 1, 1});
        return result;
    }
};

inline std::vector<SculptStroke> Strokes(const CharacterDocument& doc)
{
    std::vector<SculptStroke> result;
    if (!doc.Model.contains("asset") || !doc.Model["asset"].contains("extras") ||
        !doc.Model["asset"]["extras"].contains("luciaSculpt"))
        return result;
    for (const auto& s : doc.Model["asset"]["extras"]["luciaSculpt"])
    {
        if (result.size() == 128 || !s.is_array() || s.size() != 8 ||
            !std::ranges::all_of(s, [](const auto& n) { return n.is_number(); }) || s[6] <= 0)
            continue;
        result.push_back({{s[0], s[1], s[2]}, {s[3], s[4], s[5]}, s[6], s[7] != 0});
    }
    return result;
}

bool ApplySculpt(CharacterDocument& doc);
}
