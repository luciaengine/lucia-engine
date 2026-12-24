#pragma once

#include "Mathematics/Vector2.h"
#include "Mathematics/WorldPosition.h"
#include "Types/Types.h"

#include <span>
#include <vector>

namespace GameEngine::Components
{
struct ShadowOccluder2D;
struct WorldTransform;
}

namespace GameEngine::Engine::Renderer
{

inline constexpr uint32 kMaxSpriteShadowSegments = 512;

/** GPU-packed 2D shadow segment; mirrors `SpriteShadowSegment` in sprite2d.frag (std430, 32 bytes). */
struct SpriteShadowSegment
{
    float32 Endpoints[4]{}; // (ax, ay, bx, by) in view-origin-relative world XY
    float32 Params[4]{};    // (minZ, maxZ, opacity, flags)
};

static_assert(sizeof(SpriteShadowSegment) == 32, "SpriteShadowSegment must match std430");

/** World-space 2D shadow segment rebased per view before upload. */
struct SpriteShadowSegmentWorld
{
    Mathematics::WorldPosition A;
    Mathematics::WorldPosition B;
    float32 MinZ = -1000.0f;
    float32 MaxZ = 1000.0f;
    float32 Opacity = 1.0f;
};

/** Appends world-space 2D shadow segments extracted from an occluder polygon/polyline. */
void ExtractOccluderSegments2D(const Components::ShadowOccluder2D& occluder,
                               const Components::WorldTransform& transform,
                               std::vector<SpriteShadowSegmentWorld>& outSegments);

/** Returns true if segment (origin -> target) intersects segment (segA -> segB) strictly between endpoints. */
bool RaySegmentIntersect2D(const Mathematics::Vector2& origin,
                           const Mathematics::Vector2& target,
                           const Mathematics::Vector2& segA,
                           const Mathematics::Vector2& segB,
                           float32& outT);

/**
 * @brief CPU mirror of `ShadowVisibility2D` in sprite2d.frag for deterministic
 * unit testing. Returns visibility in [0, 1] where 0 is fully occluded.
 */
float32 EvaluateShadowVisibility2D(const Mathematics::Vector2& receiverXY,
                                   float32 receiverZ,
                                   const Mathematics::Vector2& lightXY,
                                   bool isDirectional,
                                   const Mathematics::Vector2& dirXY,
                                   float32 softness,
                                   std::span<const SpriteShadowSegment> segments);

} // namespace GameEngine::Engine::Renderer
