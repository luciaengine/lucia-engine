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
    float Smooth = 0.f;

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

inline void ClearSmoothing(CharacterDocument& doc)
{
    auto& extras = doc.Model["asset"]["extras"];
    if (!extras.contains("luciaSculpt") || !extras["luciaSculpt"].is_array())
        return;
    auto& strokes = extras["luciaSculpt"];
    auto remaining = nlohmann::json::array(), examples = nlohmann::json::object();
    for (size_t i = 0; i < strokes.size(); ++i)
    {
        if (strokes[i].is_array() && strokes[i].size() == 9 && strokes[i][8] != 0)
            continue;
        auto key = std::to_string(i);
        if (extras.contains("correctives") && extras["correctives"].contains(key))
            examples[std::to_string(remaining.size())] = extras["correctives"][key];
        remaining.push_back(strokes[i]);
    }
    if (examples.empty())
        extras.erase("correctives");
    else
        extras["correctives"] = std::move(examples);
    if (remaining.empty())
        extras.erase("luciaSculpt");
    else
        strokes = std::move(remaining);
}

inline bool CaptureCorrective(CharacterDocument& doc)
{
    auto& extras = doc.Model["asset"]["extras"];
    if (!extras.contains("luciaSculpt") || !extras["luciaSculpt"].is_array() || extras["luciaSculpt"].empty())
        return false;
    auto& edits = extras["luciaSculpt"];
    if (edits.back().size() == 9 && edits.back()[8] != 0)
        return false;
    nlohmann::json pose = nlohmann::json::array();
    for (const auto& joint : doc.Model["skins"][0]["joints"])
        pose.push_back(doc.Model["nodes"].at(joint.get<size_t>()).value("rotation",
                       nlohmann::json::array({0,0,0,1})));
    extras["correctives"][std::to_string(edits.size() - 1)] = std::move(pose);
    return true;
}

// A radial basis over joint rotations. Opposite quaternion signs represent the same pose.
inline float CorrectiveWeight(const CharacterDocument& doc, const nlohmann::json& example)
{
    try
    {
        const auto& joints = doc.Model.at("skins").at(0).at("joints");
        if (!example.is_array() || joints.size() != example.size())
            return 0.f;
        float distance = 0.f;
        for (size_t i = 0; i < joints.size(); ++i)
        {
            const auto& node = doc.Model.at("nodes").at(joints[i].get<size_t>());
            const auto q = node.value("rotation", nlohmann::json::array({0,0,0,1}));
            float dot = 0.f;
            for (size_t j = 0; j < 4; ++j)
                dot += q.at(j).get<float>() * example.at(i).at(j).get<float>();
            distance += std::max(0.f, 1.f - std::abs(dot));
        }
        return std::exp(-20.f * distance);
    }
    catch (const nlohmann::json::exception&)
    {
        return 0.f;
    }
}

inline std::vector<SculptStroke> Strokes(const CharacterDocument& doc)
{
    std::vector<SculptStroke> result;
    if (!doc.Model.contains("asset") || !doc.Model["asset"].contains("extras") ||
        !doc.Model["asset"]["extras"].contains("luciaSculpt"))
        return result;
    const auto& extras = doc.Model["asset"]["extras"];
    for (const auto& s : extras["luciaSculpt"])
    {
        if (result.size() == 128 || !s.is_array() || (s.size() != 8 && s.size() != 9) ||
            !std::ranges::all_of(s, [](const auto& n) { return n.is_number(); }) || s[6] <= 0)
            continue;
        result.push_back({{s[0], s[1], s[2]}, {s[3], s[4], s[5]}, s[6], s[7] != 0, s.size() == 9 ? std::clamp(s[8].get<float>(), -1.f, 1.f) : 0.f});
        if (extras.contains("correctives"))
        {
            const auto key = std::to_string(result.size() - 1);
            if (extras["correctives"].contains(key))
                result.back().Delta *= CorrectiveWeight(doc, extras["correctives"][key]);
        }
    }
    return result;
}

// Smooth the preceding displacement field without eroding the underlying mesh.
inline glm::vec3 SculptPoint(glm::vec3 point, const std::vector<SculptStroke>& edits)
{
    glm::vec3 offset(0), original(0);
    for (const auto& stroke : edits)
    {
        if (!stroke.Smooth)
        {
            const auto displacement = stroke.Move(point);
            offset += displacement;
            original += displacement;
            continue;
        }
        auto mask = stroke;
        mask.Delta = {0, 1, 0};
        const float blend = std::min(1.f, mask.Move(point).y) * std::abs(stroke.Smooth);
        if (stroke.Smooth < 0.f)
        {
            offset = glm::mix(offset, original, blend);
            continue;
        }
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
