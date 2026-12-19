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
    bool Smooth = false;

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
        if (result.size() == 128 || !s.is_array() || (s.size() != 8 && s.size() != 9) ||
            !std::ranges::all_of(s, [](const auto& n) { return n.is_number(); }) || s[6] <= 0)
            continue;
        result.push_back({{s[0], s[1], s[2]}, {s[3], s[4], s[5]}, s[6], s[7] != 0, s.size() == 9 && s[8] == 1});
    }
    return result;
}

// Smooth the preceding displacement field without eroding the underlying mesh.
inline glm::vec3 SculptPoint(glm::vec3 point, const std::vector<SculptStroke>& edits)
{
    glm::vec3 offset(0);
    for (const auto& stroke : edits)
    {
        if (!stroke.Smooth)
        {
            offset += stroke.Move(point);
            continue;
        }
        auto mask = stroke;
        mask.Delta = {0, 1, 0};
        const float blend = std::min(1.f, mask.Move(point).y);
        if (blend <= 0.f)
            continue;
        glm::vec3 average(0);
        for (const auto& previous : edits)
        {
            if (&previous == &stroke)
                break;
            if (previous.Smooth)
                continue;
            for (int axis = 0; axis < 3; ++axis)
            {
                glm::vec3 step(0);
                step[axis] = stroke.Radius * .45f;
                average += previous.Move(point + step) + previous.Move(point - step);
            }
        }
        offset = glm::mix(offset, average / 6.f, blend);
    }
    return point + offset;
}

bool ApplySculpt(CharacterDocument& doc);
}
