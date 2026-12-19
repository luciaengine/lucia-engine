#pragma once

#include <glm/glm.hpp>
#include <vector>

namespace GameEngine::Humanoid
{
// A bounded spatial hash for moving hair samples in centimeters.
// Hash collisions replace a sample. Only actual near neighbors exert a force.
class StrandContact
{
    struct Sample
    {
        glm::vec3 Point{};
        size_t Strand = SIZE_MAX;
    };
    std::vector<Sample> m_Grid;

public:
    glm::vec3 Resolve(size_t strand, glm::vec3 point)
    {
        if (m_Grid.empty())
            m_Grid.resize(1u << 17);
        const auto c = glm::ivec3(glm::clamp(glm::floor(point * 8.f), -1.e6f, 1.e6f));
        const auto key = unsigned(c.x) * 73856093u ^ unsigned(c.y) * 19349663u ^ unsigned(c.z) * 83492791u;
        auto& cell = m_Grid[key % m_Grid.size()];
        if (cell.Strand != SIZE_MAX && cell.Strand != strand)
        {
            const auto delta = point - cell.Point;
            const float distance = glm::length(delta);
            if (distance < .045f)
                point += (.045f - distance) * (distance > .0001f ? delta / distance : glm::vec3(1,0,0));
        }
        cell = {point,strand};
        return point;
    }
};

// Measurements in head space relative to the eye midpoint. Use a fixed
// separating plane per contact, so interpolating two corrected ribbon poses
// cannot take a shortcut through the collider.
struct GroomContact
{
    glm::vec3 Eyes{};
    float Scale = 0.f;

    glm::vec3 Resolve(glm::vec3 rest, glm::vec3 candidate, float padding = 0.f) const
    {
        if (Scale <= .001f)
            return candidate;
        const auto origin = (rest - Eyes) / Scale;
        auto point = (candidate - Eyes) / Scale;
        auto constrain = [&](glm::vec3 center, glm::vec3 extent) {
            const auto v = (origin - center) / extent;
            const auto length = glm::length(v);
            if (length < .0001f)
                return;
            const auto normal = glm::normalize(v / extent);
            const auto surface = center + extent * (v / length);
            const float distance = glm::dot(point - surface, normal);
            if (distance < padding)
                point += (padding - distance) * normal;
        };
        // Crown and temples, lower face, neck and shoulder line. A lock
        // draped across a shoulder stays on its original front or back side.
        if (origin.y > -13.f)
        {
            constrain({0, 1, -7.5f}, {8.05f, 10.65f, 10.1f});
            constrain({0, -3.2f, -3.6f}, {7.05f, 7.3f, 6.35f});
        }
        if (origin.y < -3.f)
            constrain({0, -14, -6.5f}, {5.9f, 11.f, 6.f});
        if (origin.y < -11.f)
        {
            const float side = origin.z < -6.f ? -1.f : 1.f;
            const float depth = 11.f * glm::smoothstep(15.f, 23.f, -origin.y);
            point.z = -6.f + side * std::max(side * (point.z + 6.f), depth + padding);
        }
        return Eyes + point * Scale;
    }
};
}
