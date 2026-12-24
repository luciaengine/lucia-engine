#pragma once

#include "Mathematics/Vector2.h"
#include "Types/Types.h"

#include <algorithm>
#include <span>

namespace GameEngine::Components
{

/**
 * @brief 2D polygon/polyline occluder that casts dynamic 2D shadows for
 * shadow-casting Light2D sources onto lit sprites.
 *
 * Stored with fixed-size POD vertex arrays so the component stays trivially
 * relocatable inside archetype ECS chunks and works with automatic reflection.
 */
struct ShadowOccluder2D
{
    static constexpr uint32 kMaxVertices = 32;

    float32 VerticesX[kMaxVertices]{};
    float32 VerticesY[kMaxVertices]{};
    uint32 VertexCount{0};
    bool Closed{true};
    bool Enabled{true};
    // @ge-range 0.0 1.0
    float32 Opacity{1.0f};
    float32 MinZ{-1000.0f};
    float32 MaxZ{1000.0f};
    uint32 OccluderLayers{0xFFFFFFFFu};

    void Clear() { VertexCount = 0; }

    bool AddVertex(float32 x, float32 y)
    {
        if (VertexCount >= kMaxVertices)
            return false;
        VerticesX[VertexCount] = x;
        VerticesY[VertexCount] = y;
        ++VertexCount;
        return true;
    }

    void SetVertices(std::span<const Mathematics::Vector2> points)
    {
        const uint32 count = static_cast<uint32>(std::min<size_t>(points.size(), kMaxVertices));
        VertexCount = count;
        for (uint32 i = 0; i < count; ++i)
        {
            VerticesX[i] = points[i].x;
            VerticesY[i] = points[i].y;
        }
    }
};

} // namespace GameEngine::Components
