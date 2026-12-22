#include "Rendering/DebugDrawScriptApi.h"
#include "Rendering/DebugDrawService.h"

namespace GameEngine::Rendering::Script
{

void DrawLine(Mathematics::WorldPosition from, Mathematics::WorldPosition to, ColorLinear color,
              float durationSeconds, bool depthTest)
{
    DebugDrawService::AddLine(from, to, color, durationSeconds, depthTest);
}

void DrawRay(Mathematics::WorldPosition origin, Mathematics::Vector3 direction, ColorLinear color,
             float durationSeconds, bool depthTest)
{
    const Mathematics::WorldPosition to(origin.X + direction.x, origin.Y + direction.y, origin.Z + direction.z);
    DebugDrawService::AddLine(origin, to, color, durationSeconds, depthTest);
}

void DrawBox(Mathematics::WorldPosition center, Mathematics::Vector3 halfExtents, ColorLinear color,
             float durationSeconds, bool depthTest)
{
    DebugDrawService::AddBox(center, halfExtents, color, durationSeconds, depthTest);
}

void DrawSphere(Mathematics::WorldPosition center, float radius, ColorLinear color,
                float durationSeconds, std::int32_t segments, bool depthTest)
{
    DebugDrawService::AddSphere(center, radius, color, durationSeconds, segments, depthTest);
}

void DrawCross(Mathematics::WorldPosition center, float size, ColorLinear color,
               float durationSeconds, bool depthTest)
{
    DebugDrawService::AddCross(center, size, color, durationSeconds, depthTest);
}

void Clear()
{
    DebugDrawService::Clear();
}

std::uint32_t GetLineCount()
{
    return static_cast<std::uint32_t>(DebugDrawService::GetLineCount());
}

} // namespace GameEngine::Rendering::Script
