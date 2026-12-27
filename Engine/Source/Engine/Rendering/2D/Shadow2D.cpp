#include "Engine/Rendering/2D/Shadow2D.h"

#include "Components/Rendering/ShadowOccluder2D.h"
#include "Components/Transform.h"
#include "Mathematics/Interpolation.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::Engine::Renderer
{

namespace
{

constexpr float32 kRayEpsilon = 1e-4f;
constexpr float32 kParallelEpsilon = 1e-6f;
constexpr float32 kDirectionalRayLength = 1000.0f;

Mathematics::WorldPosition TransformLocalPoint2D(const Components::WorldTransform& transform, float32 lx, float32 ly)
{
    const float32 wx = transform.Basis[0][0] * lx + transform.Basis[1][0] * ly;
    const float32 wy = transform.Basis[0][1] * lx + transform.Basis[1][1] * ly;
    const float32 wz = transform.Basis[0][2] * lx + transform.Basis[1][2] * ly;
    return transform.GetPosition() + Mathematics::Vector3(wx, wy, wz);
}

float32 TraceVisibilitySingleRay(const Mathematics::Vector2& receiverXY,
                                 float32 receiverZ,
                                 const Mathematics::Vector2& targetXY,
                                 std::span<const SpriteShadowSegment> segments)
{
    float32 visibility = 1.0f;
    for (const auto& seg : segments)
    {
        if (receiverZ < seg.Params[0] || receiverZ > seg.Params[1])
            continue;
        const float32 opacity = Math::Clamp01(seg.Params[2]);
        if (opacity <= 0.0f)
            continue;
        const Mathematics::Vector2 a(seg.Endpoints[0], seg.Endpoints[1]);
        const Mathematics::Vector2 b(seg.Endpoints[2], seg.Endpoints[3]);
        float32 t = 0.0f;
        if (RaySegmentIntersect2D(receiverXY, targetXY, a, b, t))
        {
            visibility *= (1.0f - opacity);
            if (visibility <= kRayEpsilon)
                return 0.0f;
        }
    }
    return visibility;
}

} // namespace

void ExtractOccluderSegments2D(const Components::ShadowOccluder2D& occluder,
                               const Components::WorldTransform& transform,
                               std::vector<SpriteShadowSegmentWorld>& outSegments)
{
    if (!occluder.Enabled || occluder.Opacity <= 0.0f)
        return;
    const uint32 count = std::min(occluder.VertexCount, Components::ShadowOccluder2D::kMaxVertices);
    if (count < 2)
        return;

    const uint32 edgeCount = occluder.Closed && count >= 3 ? count : count - 1;
    const float32 baseZ = static_cast<float32>(transform.GetPosition().Z);
    const float32 minZ = std::min(occluder.MinZ, occluder.MaxZ);
    const float32 maxZ = std::max(occluder.MinZ, occluder.MaxZ);
    const float32 opacity = Math::Clamp01(occluder.Opacity);
    (void)baseZ;

    for (uint32 i = 0; i < edgeCount; ++i)
    {
        if (outSegments.size() >= kMaxSpriteShadowSegments)
            return;
        const uint32 next = (i + 1) % count;
        SpriteShadowSegmentWorld seg{};
        seg.A = TransformLocalPoint2D(transform, occluder.VerticesX[i], occluder.VerticesY[i]);
        seg.B = TransformLocalPoint2D(transform, occluder.VerticesX[next], occluder.VerticesY[next]);
        seg.MinZ = minZ;
        seg.MaxZ = maxZ;
        seg.Opacity = opacity;
        outSegments.push_back(seg);
    }
}

bool RaySegmentIntersect2D(const Mathematics::Vector2& origin,
                           const Mathematics::Vector2& target,
                           const Mathematics::Vector2& segA,
                           const Mathematics::Vector2& segB,
                           float32& outT)
{
    const float32 rX = target.x - origin.x;
    const float32 rY = target.y - origin.y;
    const float32 sX = segB.x - segA.x;
    const float32 sY = segB.y - segA.y;
    const float32 denom = rX * sY - rY * sX;
    if (std::abs(denom) < kParallelEpsilon)
        return false;

    const float32 qpX = segA.x - origin.x;
    const float32 qpY = segA.y - origin.y;
    const float32 t = (qpX * sY - qpY * sX) / denom;
    const float32 u = (qpX * rY - qpY * rX) / denom;
    if (t > kRayEpsilon && t < 1.0f - kRayEpsilon && u >= 0.0f && u <= 1.0f)
    {
        outT = t;
        return true;
    }
    return false;
}

float32 EvaluateShadowVisibility2D(const Mathematics::Vector2& receiverXY,
                                   float32 receiverZ,
                                   const Mathematics::Vector2& lightXY,
                                   bool isDirectional,
                                   const Mathematics::Vector2& dirXY,
                                   float32 softness,
                                   std::span<const SpriteShadowSegment> segments)
{
    if (segments.empty())
        return 1.0f;

    Mathematics::Vector2 targetXY{};
    Mathematics::Vector2 toLight{};
    if (isDirectional)
    {
        const float32 len = std::sqrt(dirXY.x * dirXY.x + dirXY.y * dirXY.y);
        if (len < kParallelEpsilon)
            return 1.0f;
        toLight = Mathematics::Vector2(-dirXY.x / len, -dirXY.y / len);
        targetXY = Mathematics::Vector2(receiverXY.x + toLight.x * kDirectionalRayLength,
                                        receiverXY.y + toLight.y * kDirectionalRayLength);
    }
    else
    {
        targetXY = lightXY;
        const float32 dx = lightXY.x - receiverXY.x;
        const float32 dy = lightXY.y - receiverXY.y;
        const float32 len = std::sqrt(dx * dx + dy * dy);
        if (len < kParallelEpsilon)
            return 1.0f;
        toLight = Mathematics::Vector2(dx / len, dy / len);
    }

    if (softness <= 1e-4f || isDirectional)
        return TraceVisibilitySingleRay(receiverXY, receiverZ, targetXY, segments);

    // 5-tap perpendicular offset across the light's radius for soft penumbra.
    const Mathematics::Vector2 perp(-toLight.y, toLight.x);
    constexpr float32 kOffsets[5] = {-1.0f, -0.5f, 0.0f, 0.5f, 1.0f};
    float32 sum = 0.0f;
    for (float32 k : kOffsets)
    {
        const Mathematics::Vector2 sampleTarget(targetXY.x + perp.x * (k * softness),
                                                targetXY.y + perp.y * (k * softness));
        sum += TraceVisibilitySingleRay(receiverXY, receiverZ, sampleTarget, segments);
    }
    return sum * 0.2f;
}

} // namespace GameEngine::Engine::Renderer
