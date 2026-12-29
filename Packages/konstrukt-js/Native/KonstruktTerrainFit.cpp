#include "KonstruktTerrainFit.h"

#include <algorithm>
#include <cmath>

namespace GameEngine::KonstruktJs
{
namespace
{

constexpr float kPi = 3.14159265358979323846f;
constexpr float kMinFootingEmbed = 0.18f;

float SanitizeElevation(float value)
{
    if (!std::isfinite(value))
        return 0.0f;
    return std::clamp(value, -100000.0f, 100000.0f);
}

} // namespace

TerrainFitResult SolveTerrainFit(std::span<const PathPoint> points,
                                 const TerrainFitOptions& options)
{
    TerrainFitResult result{};
    result.Freeboard = std::isfinite(options.Freeboard) ? std::max(0.0f, options.Freeboard) : 0.45f;
    result.Headroom = std::isfinite(options.Headroom) ? std::max(0.0f, options.Headroom) : 1.9f;
    const float deckThickness =
        std::isfinite(options.DeckThickness) ? std::max(0.0f, options.DeckThickness) : 0.16f;
    const float baseRise = std::isfinite(options.DeckRise) ? options.DeckRise : 0.0f;

    if (points.size() < 2u)
        return result;

    result.Stations.reserve(points.size());
    float totalLength = 0.0f;
    for (std::size_t i = 0u; i < points.size(); ++i)
    {
        const PathPoint& p = points[i];
        if (i > 0u)
        {
            const float dx = p.X - points[i - 1u].X;
            const float dz = p.Z - points[i - 1u].Z;
            totalLength += std::hypot(dx, dz);
        }

        const float groundY = options.GroundAt ? SanitizeElevation(options.GroundAt(p.X, p.Z)) : 0.0f;
        float waterY = 0.0f;
        const bool hasWater = options.WaterAt && options.WaterAt(p.X, p.Z, waterY);
        if (hasWater)
            waterY = SanitizeElevation(waterY);

        TerrainStation station{};
        station.X = p.X;
        station.Z = p.Z;
        station.Distance = totalLength;
        station.GroundY = groundY;
        station.HasWater = hasWater;
        station.WaterY = waterY;
        result.Stations.push_back(station);
    }

    result.TotalLength = totalLength;
    const float startY = result.Stations.front().GroundY;
    const float endY = result.Stations.back().GroundY;

    float lift = 0.0f;
    if (options.IsBridge && totalLength > 1e-5f)
    {
        for (const TerrainStation& s : result.Stations)
        {
            const float t = s.Distance / totalLength;
            const float arch = std::sin(t * kPi) * baseRise;
            const float nominalY = startY + (endY - startY) * t + arch;

            if (s.HasWater)
                lift = std::max(lift, s.WaterY + result.Freeboard + deckThickness - nominalY);

            const float runFromBank = std::min(s.Distance, totalLength - s.Distance);
            const float reserve = std::min(deckThickness, 0.06f + runFromBank * 0.65f);
            lift = std::max(lift, s.GroundY + reserve - nominalY);
        }
    }

    result.Lift = (lift > 1e-7f) ? lift : 0.0f;
    for (TerrainStation& s : result.Stations)
    {
        const float t = (totalLength > 1e-5f) ? (s.Distance / totalLength) : 0.0f;
        const float arch = options.IsBridge ? (std::sin(t * kPi) * baseRise) : 0.0f;
        s.DeckY = options.IsBridge
                      ? (startY + (endY - startY) * t + arch + result.Lift)
                      : s.GroundY;
        s.FootingY = s.GroundY - kMinFootingEmbed;
        s.FootingDepth = std::max(kMinFootingEmbed, s.DeckY - s.GroundY + kMinFootingEmbed);
        s.ClearanceAboveWater = s.HasWater ? (s.DeckY - s.WaterY) : 0.0f;
    }

    return result;
}

std::vector<PathPoint> BuildSampledPath(float length,
                                        float curveAmplitude,
                                        std::size_t minSamples)
{
    const float safeLen = std::clamp(std::isfinite(length) ? length : 6.0f, 0.5f, 100.0f);
    const std::size_t count = std::max<std::size_t>(2u, minSamples);
    std::vector<PathPoint> pts;
    pts.reserve(count);
    for (std::size_t i = 0u; i < count; ++i)
    {
        const float t = static_cast<float>(i) / static_cast<float>(count - 1u);
        const float x = (t - 0.5f) * safeLen;
        const float z = curveAmplitude * std::sin(t * kPi);
        pts.push_back(PathPoint{x, z});
    }
    return pts;
}

float EvaluateSlopeHeight(float x, float z, float slopeX, float slopeZ, float waterTroughDepth)
{
    float h = x * slopeX + z * slopeZ;
    if (waterTroughDepth > 0.0f)
    {
        const float channel = std::exp(-(x * x) / 3.2f);
        h -= waterTroughDepth * channel;
    }
    return h;
}

} // namespace GameEngine::KonstruktJs
