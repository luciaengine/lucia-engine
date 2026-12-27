#pragma once

#include "Mathematics/Matrix4x4.h"
#include "Mathematics/Vector3.h"

#include <cmath>

namespace GameEngine::SurfaceAging
{

inline Mathematics::Vector3 SafeUnit(const Mathematics::Vector3& vector, const Mathematics::Vector3& fallback)
{
    constexpr float kMinLengthSquared = 1.0e-12f;
    const float lengthSquared = vector.LengthSquared();
    if (!std::isfinite(lengthSquared) || lengthSquared <= kMinLengthSquared)
        return fallback;
    return vector / std::sqrt(lengthSquared);
}

inline Mathematics::Vector3 TransformDirection(const Mathematics::Matrix4x4& matrix,
                                               const Mathematics::Vector3& direction)
{
    const glm::vec3 result = glm::mat3(matrix.GetGLM()) * glm::vec3(direction.x, direction.y, direction.z);
    return SafeUnit({result.x, result.y, result.z}, {0.0f, 1.0f, 0.0f});
}

} // namespace GameEngine::SurfaceAging
