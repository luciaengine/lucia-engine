#pragma once

#include <glm/glm.hpp>

#include <array>
#include <cmath>

namespace GameEngine::Humanoid
{
/// A neutral head in centimeters. Normalize around the eye midpoint so the
/// same falloffs apply to every detail level regardless of vertex ordering.
struct FaceShape
{
    static constexpr std::array Labels{"Face width", "Jaw width", "Cheek fullness", "Nose length",
                                       "Nose width", "Mouth width", "Chin length"};
    std::array<float, Labels.size()> Weights{};
    glm::vec3 Eyes{};
    float Scale = 1.f;

    glm::vec3 Apply(glm::vec3 point) const
    {
        const auto p = (point - Eyes) / Scale;
        const auto falloff = [](float t) {
            const float a = std::max(0.f, 1.f - t * t);
            return a * a;
        };
        const auto x = std::abs(p.x);
        const float side = glm::smoothstep(3.f, 6.f, x);
        const float front = glm::smoothstep(-3.f, 1.f, p.z);
        const float nose = front * falloff(x / 2.4f) * falloff((p.y + 2.8f) / 2.3f);
        glm::vec3 delta{};
        delta.x = p.x * (.13f * Weights[0] * side * falloff((p.y + 1.f) / 11.f) +
                         .19f * Weights[1] * side * falloff((p.y + 6.f) / 4.5f)) *
                  glm::smoothstep(-10.f, -1.f, p.z);
        delta.z = .85f * Weights[2] * falloff((x - 4.3f) / 3.f) * falloff((p.y + 2.9f) / 2.7f) * front;
        delta.z += .95f * Weights[3] * nose;
        delta.x += .55f * Weights[4] * p.x * nose;
        delta.x += .38f * Weights[5] * p.x * front * falloff(x / 5.5f) * falloff((p.y + 6.f) / 2.2f);
        delta.y -= .95f * Weights[6] * falloff(x / 5.f) * falloff((p.y + 9.5f) / 3.f) * front;
        return point + Scale * delta;
    }
};

/// Oriented eye-midpoint frame in model space for applying FaceShape edits to
/// rigged imported characters regardless of facing direction or scale.
struct HeadFaceFrame
{
    FaceShape Shape;
    glm::vec3 Eyes{};
    glm::vec3 Right{1.f, 0.f, 0.f};
    glm::vec3 Up{0.f, 1.f, 0.f};
    glm::vec3 Forward{0.f, 0.f, 1.f};
    float UnitsPerCm = 0.01f;

    glm::vec3 Apply(glm::vec3 point) const
    {
        if (UnitsPerCm <= 1e-6f)
            return point;
        const glm::vec3 rel = point - Eyes;
        const glm::vec3 cm{glm::dot(rel, Right) / UnitsPerCm,
                           glm::dot(rel, Up) / UnitsPerCm,
                           glm::dot(rel, Forward) / UnitsPerCm};
        if (cm.y < -15.f || cm.y > 14.f || std::abs(cm.x) > 13.f || cm.z < -12.f || cm.z > 14.f)
            return point;
        const glm::vec3 moved = Shape.Apply(cm) - cm;
        return point + (moved.x * Right + moved.y * Up + moved.z * Forward) * UnitsPerCm;
    }
};
}
