#pragma once

#include "Mathematics/Vector3.h"
#include "Mathematics/WorldPosition.h"
#include "Types/Color.h"

#include <cstddef>
#include <vector>

namespace GameEngine::Rendering
{

/// A single world-space debug line submitted from scripts or native systems.
struct DebugLine
{
    Mathematics::WorldPosition from;
    Mathematics::WorldPosition to;
    ColorLinear color{1.0f, 1.0f, 1.0f, 1.0f};
    float remainingSeconds = 0.0f;
    bool depthTest = true;
};

/// Thread-safe store of timed 3D debug lines rendered by editor gizmos and diagnostics overlays.
class DebugDrawService
{
public:
    static constexpr std::size_t kMaxLines = 65536u;

    static void AddLine(const Mathematics::WorldPosition& from, const Mathematics::WorldPosition& to,
                        const ColorLinear& color, float durationSeconds = 0.0f, bool depthTest = true);
    static void AddBox(const Mathematics::WorldPosition& center, const Mathematics::Vector3& halfExtents,
                       const ColorLinear& color, float durationSeconds = 0.0f, bool depthTest = true);
    static void AddSphere(const Mathematics::WorldPosition& center, float radius, const ColorLinear& color,
                          float durationSeconds = 0.0f, int segments = 16, bool depthTest = true);
    static void AddCross(const Mathematics::WorldPosition& center, float size, const ColorLinear& color,
                         float durationSeconds = 0.0f, bool depthTest = true);

    static void Advance(float deltaSeconds);
    static void Clear();
    static void SnapshotLines(std::vector<DebugLine>& outLines);
    static std::size_t GetLineCount();
};

} // namespace GameEngine::Rendering
