#include "Rendering/DebugDrawService.h"

#include <algorithm>
#include <cmath>
#include <mutex>

namespace GameEngine::Rendering
{
namespace
{

std::mutex& LinesMutex()
{
    static std::mutex s_Mutex;
    return s_Mutex;
}

std::vector<DebugLine>& LinesBuffer()
{
    static std::vector<DebugLine> s_Lines;
    return s_Lines;
}

void PushLineLocked(std::vector<DebugLine>& lines, const Mathematics::WorldPosition& from,
                    const Mathematics::WorldPosition& to, const ColorLinear& color,
                    float durationSeconds, bool depthTest)
{
    if (lines.size() >= DebugDrawService::kMaxLines)
        return;
    const float remaining = std::isfinite(durationSeconds) && durationSeconds > 0.0f ? durationSeconds : 0.0f;
    lines.push_back(DebugLine{from, to, color, remaining, depthTest});
}

} // namespace

void DebugDrawService::AddLine(const Mathematics::WorldPosition& from, const Mathematics::WorldPosition& to,
                               const ColorLinear& color, float durationSeconds, bool depthTest)
{
    std::lock_guard<std::mutex> lock(LinesMutex());
    PushLineLocked(LinesBuffer(), from, to, color, durationSeconds, depthTest);
}

void DebugDrawService::AddBox(const Mathematics::WorldPosition& center, const Mathematics::Vector3& halfExtents,
                              const ColorLinear& color, float durationSeconds, bool depthTest)
{
    const double hx = std::max(0.0f, halfExtents.x);
    const double hy = std::max(0.0f, halfExtents.y);
    const double hz = std::max(0.0f, halfExtents.z);
    const Mathematics::WorldPosition corners[8] = {
        {center.X - hx, center.Y - hy, center.Z - hz},
        {center.X + hx, center.Y - hy, center.Z - hz},
        {center.X + hx, center.Y + hy, center.Z - hz},
        {center.X - hx, center.Y + hy, center.Z - hz},
        {center.X - hx, center.Y - hy, center.Z + hz},
        {center.X + hx, center.Y - hy, center.Z + hz},
        {center.X + hx, center.Y + hy, center.Z + hz},
        {center.X - hx, center.Y + hy, center.Z + hz},
    };
    static constexpr int kEdges[12][2] = {
        {0, 1}, {1, 2}, {2, 3}, {3, 0},
        {4, 5}, {5, 6}, {6, 7}, {7, 4},
        {0, 4}, {1, 5}, {2, 6}, {3, 7},
    };
    std::lock_guard<std::mutex> lock(LinesMutex());
    auto& lines = LinesBuffer();
    for (const auto& edge : kEdges)
        PushLineLocked(lines, corners[edge[0]], corners[edge[1]], color, durationSeconds, depthTest);
}

void DebugDrawService::AddSphere(const Mathematics::WorldPosition& center, float radius, const ColorLinear& color,
                                 float durationSeconds, int segments, bool depthTest)
{
    if (!std::isfinite(radius) || radius <= 0.0f)
        return;
    const int steps = std::clamp(segments, 6, 64);
    constexpr double kTwoPi = 6.28318530717958647692;
    std::lock_guard<std::mutex> lock(LinesMutex());
    auto& lines = LinesBuffer();
    for (int i = 0; i < steps; ++i)
    {
        const double a0 = kTwoPi * static_cast<double>(i) / static_cast<double>(steps);
        const double a1 = kTwoPi * static_cast<double>(i + 1) / static_cast<double>(steps);
        const double c0 = std::cos(a0) * radius;
        const double s0 = std::sin(a0) * radius;
        const double c1 = std::cos(a1) * radius;
        const double s1 = std::sin(a1) * radius;
        PushLineLocked(lines, {center.X + c0, center.Y + s0, center.Z},
                       {center.X + c1, center.Y + s1, center.Z}, color, durationSeconds, depthTest);
        PushLineLocked(lines, {center.X + c0, center.Y, center.Z + s0},
                       {center.X + c1, center.Y, center.Z + s1}, color, durationSeconds, depthTest);
        PushLineLocked(lines, {center.X, center.Y + c0, center.Z + s0},
                       {center.X, center.Y + c1, center.Z + s1}, color, durationSeconds, depthTest);
    }
}

void DebugDrawService::AddCross(const Mathematics::WorldPosition& center, float size, const ColorLinear& color,
                                float durationSeconds, bool depthTest)
{
    if (!std::isfinite(size) || size <= 0.0f)
        return;
    const double h = static_cast<double>(size) * 0.5;
    std::lock_guard<std::mutex> lock(LinesMutex());
    auto& lines = LinesBuffer();
    PushLineLocked(lines, {center.X - h, center.Y, center.Z}, {center.X + h, center.Y, center.Z}, color, durationSeconds, depthTest);
    PushLineLocked(lines, {center.X, center.Y - h, center.Z}, {center.X, center.Y + h, center.Z}, color, durationSeconds, depthTest);
    PushLineLocked(lines, {center.X, center.Y, center.Z - h}, {center.X, center.Y, center.Z + h}, color, durationSeconds, depthTest);
}

void DebugDrawService::Advance(float deltaSeconds)
{
    const float dt = std::isfinite(deltaSeconds) && deltaSeconds > 0.0f ? deltaSeconds : 0.0f;
    std::lock_guard<std::mutex> lock(LinesMutex());
    auto& lines = LinesBuffer();
    std::erase_if(lines, [dt](DebugLine& line) {
        if (line.remainingSeconds <= 0.0f)
            return true;
        line.remainingSeconds -= dt;
        return line.remainingSeconds <= 0.0f;
    });
}

void DebugDrawService::Clear()
{
    std::lock_guard<std::mutex> lock(LinesMutex());
    LinesBuffer().clear();
}

void DebugDrawService::SnapshotLines(std::vector<DebugLine>& outLines)
{
    std::lock_guard<std::mutex> lock(LinesMutex());
    outLines = LinesBuffer();
}

std::size_t DebugDrawService::GetLineCount()
{
    std::lock_guard<std::mutex> lock(LinesMutex());
    return LinesBuffer().size();
}

} // namespace GameEngine::Rendering
