#include "UI/WorldMarker.h"

#include "Mathematics/Interpolation.h"
#include "Mathematics/Vector4.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::UI
{

WorldMarkerResult WorldMarkerConfig::Project(const Mathematics::Vector3& worldPos,
                                             const Mathematics::Vector3& cameraPos,
                                             const Mathematics::Matrix4x4& viewProj) const
{
    return ProjectWorldMarker(worldPos, cameraPos, viewProj, *this);
}

WorldMarkerResult ProjectWorldMarker(const Mathematics::Vector3& worldPos,
                                     const Mathematics::Vector3& cameraPos,
                                     const Mathematics::Matrix4x4& viewProj,
                                     const WorldMarkerConfig& config)
{
    WorldMarkerResult res{};
    res.DistanceMeters = (worldPos - cameraPos).Length();

    if (config.FadeEndDistance > config.FadeStartDistance)
    {
        const float32 t = (res.DistanceMeters - config.FadeStartDistance) /
                          (config.FadeEndDistance - config.FadeStartDistance);
        res.Opacity = Math::Clamp01(1.0f - t);
    }
    res.Visible = res.Opacity > 0.001f;

    const auto& m = viewProj.GetGLM();
    const glm::vec4 clip = m * glm::vec4(worldPos.x, worldPos.y, worldPos.z, 1.0f);
    res.BehindCamera = (clip.w <= 1e-5f);

    const float32 invW = res.BehindCamera ? (-1.0f / std::max(1e-5f, std::fabs(clip.w))) : (1.0f / clip.w);
    const float32 ndcX = clip.x * invW;
    const float32 ndcY = clip.y * invW;

    const float32 centerX = config.ViewportWidth * 0.5f;
    const float32 centerY = config.ViewportHeight * 0.5f;
    // UI coordinates: top-left origin, +Y down.
    float32 sx = (ndcX * 0.5f + 0.5f) * config.ViewportWidth;
    float32 sy = (0.5f - ndcY * 0.5f) * config.ViewportHeight;

    const float32 minX = config.SafeMarginLeft;
    const float32 maxX = std::max(minX + 1.0f, config.ViewportWidth - config.SafeMarginRight);
    const float32 minY = config.SafeMarginTop;
    const float32 maxY = std::max(minY + 1.0f, config.ViewportHeight - config.SafeMarginBottom);
    const float32 halfW = (maxX - minX) * 0.5f;
    const float32 halfH = (maxY - minY) * 0.5f;
    const float32 safeCx = (minX + maxX) * 0.5f;
    const float32 safeCy = (minY + maxY) * 0.5f;

    float32 dx = sx - safeCx;
    float32 dy = sy - safeCy;
    if (res.BehindCamera && std::fabs(dx) < 1e-3f && std::fabs(dy) < 1e-3f)
        dy = halfH;

    res.ArrowAngleRadians = std::atan2(dy, dx);

    if (config.ClampShape == MarkerClampShape::Ellipse)
    {
        const float32 nx = dx / std::max(1.0f, halfW);
        const float32 ny = dy / std::max(1.0f, halfH);
        const float32 r = std::sqrt(nx * nx + ny * ny);
        if (res.BehindCamera || r > 1.0f)
        {
            res.OffScreen = true;
            const float32 scale = (r > 1e-5f) ? (1.0f / r) : 1.0f;
            sx = safeCx + dx * scale;
            sy = safeCy + dy * scale;
        }
    }
    else
    {
        const bool outside = res.BehindCamera || sx < minX || sx > maxX || sy < minY || sy > maxY;
        if (outside)
        {
            res.OffScreen = true;
            const float32 scaleX = (std::fabs(dx) > 1e-5f) ? (halfW / std::fabs(dx)) : 1e9f;
            const float32 scaleY = (std::fabs(dy) > 1e-5f) ? (halfH / std::fabs(dy)) : 1e9f;
            const float32 s = std::min(scaleX, scaleY);
            sx = std::clamp(safeCx + dx * s, minX, maxX);
            sy = std::clamp(safeCy + dy * s, minY, maxY);
        }
    }

    res.ScreenPosition = Mathematics::Vector2(sx, sy);
    return res;
}

} // namespace GameEngine::UI
