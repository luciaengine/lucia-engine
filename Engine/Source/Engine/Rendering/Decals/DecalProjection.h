#pragma once

#include "Mathematics/Matrix4x4.h"
#include "Mathematics/Interpolation.h"
#include "Mathematics/Rect.h"
#include "Types/Types.h"

namespace GameEngine::Engine::Renderer
{
inline float32 DecalDistanceFade(float32 distance, float32 limit, float32 fadeStart)
{
    if (limit <= 0.0f)
        return 1.0f;
    if (distance >= limit)
        return 0.0f;
    const float32 start = Math::Clamp01(fadeStart) * limit;
    return distance <= start ? 1.0f : (limit - distance) / (limit - start);
}

// Bound the box in screen pixels. A box crossing the eye plane uses the whole viewport.
inline Mathematics::Rect ProjectDecalBounds(const Mathematics::Matrix4x4& localToClip, const Mathematics::Rect& viewport)
{
    glm::vec2 lo(1.0f), hi(-1.0f);
    bool crossesEye = false;
    bool inFront = false;
    for (uint32 corner = 0; corner < 8; ++corner)
    {
        const glm::vec4 point((corner & 1) ? 0.5f : -0.5f, (corner & 2) ? 0.5f : -0.5f,
                              (corner & 4) ? 0.5f : -0.5f, 1.0f);
        const auto clip = localToClip.GetGLM() * point;
        if (clip.w <= 0.0f)
        {
            crossesEye = true;
            continue;
        }
        inFront = true;
        const glm::vec2 ndc(clip.x / clip.w, -clip.y / clip.w);
        lo = glm::min(lo, ndc);
        hi = glm::max(hi, ndc);
    }
    if (!inFront)
        return {};
    if (crossesEye)
    {
        lo = glm::vec2(-1.0f);
        hi = glm::vec2(1.0f);
    }
    const glm::vec2 extent(viewport.Width, viewport.Height);
    const glm::vec2 origin(viewport.X, viewport.Y);
    lo = glm::floor(origin + (lo * 0.5f + 0.5f) * extent);
    hi = glm::ceil(origin + (hi * 0.5f + 0.5f) * extent);
    return Mathematics::Rect::FromEdges(lo.x, lo.y, hi.x, hi.y).Intersection(viewport);
}

/// Maps the depth sample's homogeneous clip position into the local unit box.
inline bool BuildDecalProjection(const Mathematics::Matrix4x4& localToClip, const Mathematics::Rect& viewport,
                                Mathematics::Matrix4x4& clipToLocal, Mathematics::Rect& bounds)
{
    const float determinant = glm::determinant(localToClip.GetGLM());
    if (!std::isfinite(determinant) || determinant == 0.0f)
        return false;
    bounds = ProjectDecalBounds(localToClip, viewport);
    if (bounds.IsEmpty())
        return false;
    clipToLocal = glm::inverse(localToClip.GetGLM());
    return true;
}
}
