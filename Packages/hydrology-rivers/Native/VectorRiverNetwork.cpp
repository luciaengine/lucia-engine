#include "VectorRiverNetwork.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <utility>

namespace GameEngine::HydrologyRivers
{
namespace
{

float SanitizeFinite(float value, float fallback)
{
    return std::isfinite(value) ? value : fallback;
}

float Cross2D(const Mathematics::Vector2& a, const Mathematics::Vector2& b)
{
    return a.x * b.y - a.y * b.x;
}

float Distance2D(const Mathematics::Vector2& a, const Mathematics::Vector2& b)
{
    return (b - a).Length();
}

Mathematics::Vector2 ClosestPointOnSegment(const Mathematics::Vector2& p,
                                           const Mathematics::Vector2& a,
                                           const Mathematics::Vector2& b,
                                           float* outT = nullptr)
{
    const Mathematics::Vector2 ab = b - a;
    const float lenSq = Mathematics::Vector2::Dot(ab, ab);
    float t = 0.0f;
    if (lenSq > 1e-8f)
        t = std::clamp(Mathematics::Vector2::Dot(p - a, ab) / lenSq, 0.0f, 1.0f);
    if (outT)
        *outT = t;
    return a + ab * t;
}

Mathematics::Vector2 ClosestPointOnPolyline(const Mathematics::Vector2& p,
                                            const std::vector<Mathematics::Vector2>& line,
                                            float* outDist = nullptr)
{
    if (line.empty())
    {
        if (outDist)
            *outDist = 0.0f;
        return p;
    }
    if (line.size() == 1u)
    {
        if (outDist)
            *outDist = Distance2D(p, line.front());
        return line.front();
    }

    float bestDistSq = std::numeric_limits<float>::infinity();
    Mathematics::Vector2 bestPoint = line.front();
    for (std::size_t i = 0; i + 1u < line.size(); ++i)
    {
        const Mathematics::Vector2 candidate = ClosestPointOnSegment(p, line[i], line[i + 1u]);
        const Mathematics::Vector2 diff = p - candidate;
        const float distSq = Mathematics::Vector2::Dot(diff, diff);
        if (distSq < bestDistSq)
        {
            bestDistSq = distSq;
            bestPoint = candidate;
        }
    }
    if (outDist)
        *outDist = std::sqrt(bestDistSq);
    return bestPoint;
}

bool SegmentsIntersect(const Mathematics::Vector2& a0,
                       const Mathematics::Vector2& a1,
                       const Mathematics::Vector2& b0,
                       const Mathematics::Vector2& b1)
{
    const Mathematics::Vector2 d1 = a1 - a0;
    const Mathematics::Vector2 d2 = b1 - b0;
    const float denom = Cross2D(d1, d2);
    if (std::abs(denom) <= 1e-6f)
        return false;

    const Mathematics::Vector2 diff = b0 - a0;
    const float t = Cross2D(diff, d2) / denom;
    const float u = Cross2D(diff, d1) / denom;
    return t >= 0.0f && t <= 1.0f && u >= 0.0f && u <= 1.0f;
}

float ComputeChannelWidth(float discharge, const RiverParams& params)
{
    const float safeDischarge = std::max(0.0f, SanitizeFinite(discharge, 0.0f));
    const float rawWidth = params.WidthScale * std::sqrt(safeDischarge);
    return std::clamp(rawWidth, params.MinWidth, params.MaxWidth);
}

void EnforceMonotonicElevation(RiverPolyline& river)
{
    for (std::size_t i = 1; i < river.Vertices.size(); ++i)
    {
        if (river.Vertices[i].Elevation > river.Vertices[i - 1u].Elevation)
            river.Vertices[i].Elevation = river.Vertices[i - 1u].Elevation;
    }
}

void UpdateRiverMetrics(RiverPolyline& river)
{
    const std::size_t count = river.Vertices.size();
    river.Length = 0.0f;
    river.MaxLateralDisplacement = 0.0f;

    if (count == 0u)
        return;

    for (std::size_t i = 1; i < count; ++i)
        river.Length += Distance2D(river.Vertices[i - 1u].Position, river.Vertices[i].Position);

    for (std::size_t i = 0; i < count; ++i)
    {
        float curvature = 0.0f;
        if (i > 0u && i + 1u < count)
        {
            const Mathematics::Vector2 v0 = river.Vertices[i].Position - river.Vertices[i - 1u].Position;
            const Mathematics::Vector2 v1 = river.Vertices[i + 1u].Position - river.Vertices[i].Position;
            const float l0 = v0.Length();
            const float l1 = v1.Length();
            const float l2 = Distance2D(river.Vertices[i - 1u].Position, river.Vertices[i + 1u].Position);
            const float denom = l0 * l1 * l2;
            if (denom > 1e-6f)
            {
                // Positive curvature bends to the left (+normal = (-t.y, t.x)), so outward migration
                // moves along +normal * curvature.
                curvature = 2.0f * Cross2D(v1, v0) / denom;
            }
        }
        river.Vertices[i].Curvature = SanitizeFinite(curvature, 0.0f);

        float offset = 0.0f;
        if (!river.InitialCenterline.empty())
            ClosestPointOnPolyline(river.Vertices[i].Position, river.InitialCenterline, &offset);
        river.Vertices[i].ConfinementOffset = offset;
        if (offset > river.MaxLateralDisplacement)
            river.MaxLateralDisplacement = offset;
    }
}

void SmoothPolylineInterior(RiverPolyline& river, std::uint32_t iterations)
{
    const std::size_t count = river.Vertices.size();
    if (count < 3u || iterations == 0u)
        return;

    std::vector<Mathematics::Vector2> nextPos(count);
    for (std::uint32_t iter = 0; iter < iterations; ++iter)
    {
        nextPos[0] = river.Vertices[0].Position;
        nextPos[count - 1u] = river.Vertices[count - 1u].Position;
        for (std::size_t i = 1; i + 1u < count; ++i)
        {
            nextPos[i] = river.Vertices[i - 1u].Position * 0.25f +
                         river.Vertices[i].Position * 0.5f +
                         river.Vertices[i + 1u].Position * 0.25f;
        }
        for (std::size_t i = 1; i + 1u < count; ++i)
            river.Vertices[i].Position = nextPos[i];
    }
}

void ApplyPinchCutoffs(RiverPolyline& river, const RiverParams& params)
{
    if (river.Vertices.size() < 6u)
        return;

    bool cutOccurred = true;
    std::uint32_t safetyCounter = 0u;
    constexpr std::uint32_t kMaxCutoffsPerPass = 64u;

    while (cutOccurred && river.Vertices.size() >= 6u && safetyCounter < kMaxCutoffsPerPass)
    {
        cutOccurred = false;
        ++safetyCounter;

        float totalLen = 0.0f;
        for (std::size_t i = 1; i < river.Vertices.size(); ++i)
            totalLen += Distance2D(river.Vertices[i - 1u].Position, river.Vertices[i].Position);
        const float avgSegLen = totalLen / static_cast<float>(river.Vertices.size() - 1u);

        for (std::size_t i = 0; i + 4u < river.Vertices.size(); ++i)
        {
            const Mathematics::Vector2 a0 = river.Vertices[i].Position;
            const Mathematics::Vector2 a1 = river.Vertices[i + 1u].Position;

            for (std::size_t j = i + 4u; j < river.Vertices.size(); ++j)
            {
                const float localWidth = 0.5f * (river.Vertices[i].Width + river.Vertices[j].Width);
                const float cutoffDist = std::max(avgSegLen * params.CutoffDistanceRatio, localWidth * 0.6f);
                const float dist = Distance2D(river.Vertices[i].Position, river.Vertices[j].Position);

                bool intersects = false;
                if (j + 1u < river.Vertices.size())
                {
                    intersects = SegmentsIntersect(a0, a1,
                                                   river.Vertices[j].Position,
                                                   river.Vertices[j + 1u].Position);
                }

                if (intersects || dist < cutoffDist)
                {
                    const auto eraseBegin = river.Vertices.begin() + static_cast<std::ptrdiff_t>(i + 1u);
                    const auto eraseEnd = river.Vertices.begin() + static_cast<std::ptrdiff_t>(j);
                    if (eraseEnd > eraseBegin)
                    {
                        river.Vertices.erase(eraseBegin, eraseEnd);
                        ++river.CutoffCount;
                        cutOccurred = true;
                        break;
                    }
                }
            }
            if (cutOccurred)
                break;
        }
    }

    if (safetyCounter > 1u)
    {
        SmoothPolylineInterior(river, 1u);
        EnforceMonotonicElevation(river);
    }
}

void EnforceNetworkMonotonicity(std::vector<RiverPolyline>& rivers)
{
    for (RiverPolyline& river : rivers)
        EnforceMonotonicElevation(river);

    // Propagate downstream confluence caps across connected reaches.
    const std::size_t count = rivers.size();
    for (std::size_t pass = 0; pass < count; ++pass)
    {
        bool changed = false;
        for (RiverPolyline& river : rivers)
        {
            if (river.Vertices.empty() || river.DownstreamRiverId < 0)
                continue;
            const std::size_t dstIdx = static_cast<std::size_t>(river.DownstreamRiverId);
            if (dstIdx >= count || rivers[dstIdx].Vertices.empty())
                continue;

            const float startElev = rivers[dstIdx].Vertices.front().Elevation;
            const float endElev = river.Vertices.back().Elevation;
            if (startElev > endElev)
            {
                rivers[dstIdx].Vertices.front().Elevation = endElev;
                EnforceMonotonicElevation(rivers[dstIdx]);
                changed = true;
            }
        }
        if (!changed)
            break;
    }
}

float EvaluateValleyFactor(float normalizedBankDist, ValleyProfile profile)
{
    const float s = std::clamp(normalizedBankDist, 0.0f, 1.0f);
    switch (profile)
    {
    case ValleyProfile::VShaped:
        return s;
    case ValleyProfile::UShaped:
        return s * s * (3.0f - 2.0f * s);
    case ValleyProfile::Terraced:
        if (s < 0.35f)
            return (s / 0.35f) * 0.25f;
        if (s < 0.55f)
            return 0.25f + ((s - 0.35f) / 0.20f) * 0.08f; // Floodplain terrace shelf.
        return 0.33f + std::pow((s - 0.55f) / 0.45f, 1.35f) * 0.67f;
    }
    return s;
}

void RecomputeNetworkSummary(RiverNetworkResult& network)
{
    network.MaxStrahlerOrder = 0u;
    network.TotalCutoffs = 0u;
    network.TotalLength = 0.0f;
    network.MaxWidth = 0.0f;

    for (const RiverPolyline& river : network.Rivers)
    {
        if (river.StrahlerOrder > network.MaxStrahlerOrder)
            network.MaxStrahlerOrder = river.StrahlerOrder;
        network.TotalCutoffs += river.CutoffCount;
        network.TotalLength += river.Length;
        for (const RiverVertex& vertex : river.Vertices)
        {
            if (vertex.Width > network.MaxWidth)
                network.MaxWidth = vertex.Width;
        }
    }
}

} // namespace

void RiverParams::Sanitize()
{
    StreamThresholdArea = std::clamp(SanitizeFinite(StreamThresholdArea, 1800.0f), 1.0f, 1e8f);
    WidthScale = std::clamp(SanitizeFinite(WidthScale, 0.28f), 0.01f, 5.0f);
    MinWidth = std::clamp(SanitizeFinite(MinWidth, 1.5f), 0.25f, 50.0f);
    MaxWidth = std::clamp(SanitizeFinite(MaxWidth, 28.0f), MinWidth, 200.0f);
    SmoothIterations = std::min(SmoothIterations, 16u);
    MeanderIterations = std::min(MeanderIterations, 100u);
    MeanderRate = std::clamp(SanitizeFinite(MeanderRate, 0.35f), 0.0f, 2.0f);
    ConfinementHalfWidth = std::clamp(SanitizeFinite(ConfinementHalfWidth, 24.0f), 0.5f, 500.0f);
    CutoffDistanceRatio = std::clamp(SanitizeFinite(CutoffDistanceRatio, 1.15f), 0.1f, 4.0f);
    CarveDepth = std::clamp(SanitizeFinite(CarveDepth, 6.0f), 0.0f, 100.0f);
    ValleyWidthMultiplier = std::clamp(SanitizeFinite(ValleyWidthMultiplier, 2.6f), 1.0f, 10.0f);
}

const char* ValleyProfileLabel(ValleyProfile profile)
{
    switch (profile)
    {
    case ValleyProfile::VShaped:
        return "V-Shaped";
    case ValleyProfile::UShaped:
        return "U-Shaped";
    case ValleyProfile::Terraced:
        return "Terraced";
    }
    return "V-Shaped";
}

RiverNetworkResult ExtractVectorRivers(const HydrologyResult& hydrology, const RiverParams& rawParams)
{
    RiverNetworkResult network;
    if (!hydrology.IsValid())
        return network;

    RiverParams params = rawParams;
    params.Sanitize();

    const std::uint32_t width = hydrology.Width;
    const std::size_t cellCount = static_cast<std::size_t>(width) * static_cast<std::size_t>(hydrology.Height);

    std::vector<std::uint8_t> isStream(cellCount, 0u);
    for (std::size_t i = 0; i < cellCount; ++i)
    {
        if (hydrology.AccumulationArea[i] >= params.StreamThresholdArea)
            isStream[i] = 1u;
    }

    // Count upstream stream neighbors and compute Strahler stream order in topological order.
    std::vector<std::uint32_t> upstreamStreamCount(cellCount, 0u);
    std::vector<std::uint32_t> maxUpstreamOrder(cellCount, 0u);
    std::vector<std::uint32_t> maxOrderCount(cellCount, 0u);
    std::vector<std::uint32_t> strahlerOrder(cellCount, 0u);

    for (std::uint32_t u : hydrology.TopologicalOrder)
    {
        if (isStream[u] == 0u)
            continue;

        if (upstreamStreamCount[u] == 0u)
            strahlerOrder[u] = 1u;
        else if (maxOrderCount[u] >= 2u)
            strahlerOrder[u] = maxUpstreamOrder[u] + 1u;
        else
            strahlerOrder[u] = maxUpstreamOrder[u];

        const std::int32_t downstream = hydrology.FlowDirection[u];
        if (downstream < 0)
            continue;

        const std::size_t dIdx = static_cast<std::size_t>(downstream);
        if (isStream[dIdx] == 0u)
            continue;

        ++upstreamStreamCount[dIdx];
        if (strahlerOrder[u] > maxUpstreamOrder[dIdx])
        {
            maxUpstreamOrder[dIdx] = strahlerOrder[u];
            maxOrderCount[dIdx] = 1u;
        }
        else if (strahlerOrder[u] == maxUpstreamOrder[dIdx])
        {
            ++maxOrderCount[dIdx];
        }
    }

    auto makeVertex = [&hydrology, &params](std::uint32_t cellIdx) -> RiverVertex {
        const float cx = (static_cast<float>(cellIdx % hydrology.Width) + 0.5f) * hydrology.CellSize;
        const float cy = (static_cast<float>(cellIdx / hydrology.Width) + 0.5f) * hydrology.CellSize;
        const float q = hydrology.Discharge[cellIdx];
        RiverVertex vertex;
        vertex.Position = Mathematics::Vector2(cx, cy);
        vertex.Elevation = hydrology.FilledElevations[cellIdx];
        vertex.Discharge = q;
        vertex.Width = ComputeChannelWidth(q, params);
        return vertex;
    };

    // Every headwater cell (0 upstream streams) and confluence cell (2+ upstream streams)
    // begins a reach polyline that ends at the next confluence or border outlet.
    std::vector<std::int32_t> reachAtStartCell(cellCount, -1);
    std::vector<std::int32_t> reachEndCell;

    for (std::uint32_t u : hydrology.TopologicalOrder)
    {
        if (isStream[u] == 0u)
            continue;
        const bool isHeadwater = (upstreamStreamCount[u] == 0u);
        const bool isConfluence = (upstreamStreamCount[u] >= 2u);
        if (!isHeadwater && !isConfluence)
            continue;

        // Avoid creating a degenerate 1-cell reach when a confluence is already a border outlet.
        const std::int32_t firstDownstream = hydrology.FlowDirection[u];
        if (firstDownstream < 0 && !isHeadwater)
            continue;

        RiverPolyline river;
        river.Id = static_cast<std::uint32_t>(network.Rivers.size());
        river.StrahlerOrder = std::max(1u, strahlerOrder[u]);
        reachAtStartCell[u] = static_cast<std::int32_t>(river.Id);

        std::uint32_t current = u;
        river.Vertices.push_back(makeVertex(current));

        std::size_t guard = 0u;
        while (guard++ < cellCount)
        {
            const std::int32_t next = hydrology.FlowDirection[current];
            if (next < 0)
                break;
            const std::uint32_t nextCell = static_cast<std::uint32_t>(next);
            if (isStream[nextCell] == 0u)
                break;

            river.Vertices.push_back(makeVertex(nextCell));
            current = nextCell;
            if (upstreamStreamCount[current] >= 2u)
                break;
        }

        if (river.Vertices.size() < 2u)
        {
            reachAtStartCell[u] = -1;
            continue;
        }

        reachEndCell.push_back(static_cast<std::int32_t>(current));
        SmoothPolylineInterior(river, params.SmoothIterations);
        EnforceMonotonicElevation(river);

        river.InitialCenterline.reserve(river.Vertices.size());
        for (const RiverVertex& vertex : river.Vertices)
            river.InitialCenterline.push_back(vertex.Position);

        UpdateRiverMetrics(river);
        network.Rivers.push_back(std::move(river));
    }

    for (std::size_t i = 0; i < network.Rivers.size(); ++i)
    {
        const std::int32_t endCell = reachEndCell[i];
        if (endCell >= 0)
        {
            const std::int32_t downstreamReach = reachAtStartCell[static_cast<std::size_t>(endCell)];
            if (downstreamReach >= 0 && downstreamReach != static_cast<std::int32_t>(i))
                network.Rivers[i].DownstreamRiverId = downstreamReach;
        }
    }

    EnforceNetworkMonotonicity(network.Rivers);
    RecomputeNetworkSummary(network);
    return network;
}

void MigrateRiverMeanders(RiverNetworkResult& network, const RiverParams& rawParams)
{
    RiverParams params = rawParams;
    params.Sanitize();

    if (params.MeanderIterations == 0u || params.MeanderRate <= 0.0f)
    {
        RecomputeNetworkSummary(network);
        return;
    }

    std::vector<float> curvature;
    std::vector<float> smoothedCurvature;
    std::vector<Mathematics::Vector2> proposedPositions;

    for (RiverPolyline& river : network.Rivers)
    {
        if (river.Vertices.size() < 4u)
            continue;

        if (river.InitialCenterline.size() < 2u)
        {
            river.InitialCenterline.clear();
            river.InitialCenterline.reserve(river.Vertices.size());
            for (const RiverVertex& vertex : river.Vertices)
                river.InitialCenterline.push_back(vertex.Position);
        }

        for (std::uint32_t iter = 0; iter < params.MeanderIterations; ++iter)
        {
            const std::size_t count = river.Vertices.size();
            if (count < 4u)
                break;

            curvature.assign(count, 0.0f);
            smoothedCurvature.assign(count, 0.0f);
            proposedPositions.resize(count);

            float totalLen = 0.0f;
            for (std::size_t i = 1; i < count; ++i)
                totalLen += Distance2D(river.Vertices[i - 1u].Position, river.Vertices[i].Position);
            const float avgSegLen = std::max(0.25f, totalLen / static_cast<float>(count - 1u));
            const float maxStepPerIter = std::min(avgSegLen * 0.45f, params.ConfinementHalfWidth * 0.25f);

            for (std::size_t i = 1; i + 1u < count; ++i)
            {
                const Mathematics::Vector2 v0 = river.Vertices[i].Position - river.Vertices[i - 1u].Position;
                const Mathematics::Vector2 v1 = river.Vertices[i + 1u].Position - river.Vertices[i].Position;
                const float l0 = v0.Length();
                const float l1 = v1.Length();
                const float l2 = Distance2D(river.Vertices[i - 1u].Position, river.Vertices[i + 1u].Position);
                const float denom = l0 * l1 * l2;
                if (denom > 1e-6f)
                    curvature[i] = 2.0f * Cross2D(v1, v0) / denom;
            }

            // Binomial smoothing prevents high-frequency sawtooth instability during migration.
            for (std::size_t i = 1; i + 1u < count; ++i)
            {
                smoothedCurvature[i] = 0.25f * curvature[i - 1u] +
                                       0.50f * curvature[i] +
                                       0.25f * curvature[i + 1u];
            }

            proposedPositions[0] = river.Vertices[0].Position;
            proposedPositions[count - 1u] = river.Vertices[count - 1u].Position;

            for (std::size_t i = 1; i + 1u < count; ++i)
            {
                const Mathematics::Vector2 tangentRaw =
                    river.Vertices[i + 1u].Position - river.Vertices[i - 1u].Position;
                const float tangentLen = tangentRaw.Length();
                if (tangentLen <= 1e-5f)
                {
                    proposedPositions[i] = river.Vertices[i].Position;
                    continue;
                }

                const Mathematics::Vector2 tangent = tangentRaw / tangentLen;
                const Mathematics::Vector2 normal(-tangent.y, tangent.x);

                // Phase-weighted local curvature drives realistic outward meander migration
                // with gentle downstream bend skew.
                const float effectiveCurvature = 0.65f * smoothedCurvature[i] +
                                                 0.35f * smoothedCurvature[i - 1u];
                const float rawShift = effectiveCurvature * avgSegLen * avgSegLen * params.MeanderRate;
                const float clampedShift = std::clamp(rawShift, -maxStepPerIter, maxStepPerIter);
                Mathematics::Vector2 nextPos = river.Vertices[i].Position + normal * clampedShift;

                // Strictly confine migration within the valley corridor around InitialCenterline.
                float distToAxis = 0.0f;
                const Mathematics::Vector2 axisPoint =
                    ClosestPointOnPolyline(nextPos, river.InitialCenterline, &distToAxis);
                if (distToAxis > params.ConfinementHalfWidth && distToAxis > 1e-6f)
                {
                    const Mathematics::Vector2 radial = (nextPos - axisPoint) / distToAxis;
                    nextPos = axisPoint + radial * params.ConfinementHalfWidth;
                }

                proposedPositions[i] = nextPos;
            }

            for (std::size_t i = 1; i + 1u < count; ++i)
                river.Vertices[i].Position = proposedPositions[i];

            ApplyPinchCutoffs(river, params);
        }

        UpdateRiverMetrics(river);
    }

    EnforceNetworkMonotonicity(network.Rivers);
    RecomputeNetworkSummary(network);
}

Heightfield CarveRiverValleys(const Heightfield& terrain,
                              const RiverNetworkResult& network,
                              const RiverParams& rawParams,
                              float* outCarvedVolume)
{
    Heightfield carved = terrain;
    if (outCarvedVolume)
        *outCarvedVolume = 0.0f;
    if (!terrain.IsValid() || network.Rivers.empty())
        return carved;

    RiverParams params = rawParams;
    params.Sanitize();

    const std::uint32_t width = carved.Width;
    const std::uint32_t height = carved.Height;
    const float cellSize = carved.CellSize;
    const float cellArea = cellSize * cellSize;

    // Copy reaches to guarantee monotonic riverbed elevations across junctions without mutating input.
    std::vector<RiverPolyline> monotonicRivers = network.Rivers;
    EnforceNetworkMonotonicity(monotonicRivers);

    for (const RiverPolyline& river : monotonicRivers)
    {
        if (river.Vertices.size() < 2u)
            continue;

        const float orderFactor = 0.75f + 0.25f * static_cast<float>(std::max(1u, river.StrahlerOrder));
        const float reachCarveDepth = params.CarveDepth * orderFactor;

        for (std::size_t i = 0; i + 1u < river.Vertices.size(); ++i)
        {
            const RiverVertex& a = river.Vertices[i];
            const RiverVertex& b = river.Vertices[i + 1u];

            const float segMaxWidth = std::max(a.Width, b.Width);
            const float maxValleyHalfWidth = std::max(segMaxWidth * 0.5f * params.ValleyWidthMultiplier,
                                                      cellSize * 1.25f);

            const float minWorldX = std::min(a.Position.x, b.Position.x) - maxValleyHalfWidth;
            const float maxWorldX = std::max(a.Position.x, b.Position.x) + maxValleyHalfWidth;
            const float minWorldY = std::min(a.Position.y, b.Position.y) - maxValleyHalfWidth;
            const float maxWorldY = std::max(a.Position.y, b.Position.y) + maxValleyHalfWidth;

            const int x0 = std::max(0, static_cast<int>(std::floor(minWorldX / cellSize)));
            const int x1 = std::min(static_cast<int>(width) - 1,
                                    static_cast<int>(std::ceil(maxWorldX / cellSize)));
            const int y0 = std::max(0, static_cast<int>(std::floor(minWorldY / cellSize)));
            const int y1 = std::min(static_cast<int>(height) - 1,
                                    static_cast<int>(std::ceil(maxWorldY / cellSize)));

            for (int gy = y0; gy <= y1; ++gy)
            {
                const float wy = (static_cast<float>(gy) + 0.5f) * cellSize;
                for (int gx = x0; gx <= x1; ++gx)
                {
                    const float wx = (static_cast<float>(gx) + 0.5f) * cellSize;
                    float t = 0.0f;
                    const Mathematics::Vector2 closest =
                        ClosestPointOnSegment(Mathematics::Vector2(wx, wy), a.Position, b.Position, &t);
                    const float dist = Distance2D(Mathematics::Vector2(wx, wy), closest);

                    const float localWidth = a.Width + (b.Width - a.Width) * t;
                    const float channelHalfWidth = std::max(localWidth * 0.5f, cellSize * 0.35f);
                    const float valleyHalfWidth = std::max(channelHalfWidth * params.ValleyWidthMultiplier,
                                                           cellSize * 1.25f);
                    if (dist > valleyHalfWidth)
                        continue;

                    const float bedSurface = a.Elevation + (b.Elevation - a.Elevation) * t;
                    const float bedElevation = std::max(0.0f, bedSurface - reachCarveDepth);
                    const float originalHeight = terrain.At(static_cast<std::uint32_t>(gx),
                                                            static_cast<std::uint32_t>(gy));

                    float targetHeight = originalHeight;
                    if (dist <= channelHalfWidth)
                    {
                        const float bankFrac = dist / channelHalfWidth;
                        const float floorOffset = 0.15f * reachCarveDepth * bankFrac * bankFrac;
                        targetHeight = bedElevation + floorOffset;
                    }
                    else
                    {
                        const float bankNorm = (dist - channelHalfWidth) /
                                               std::max(valleyHalfWidth - channelHalfWidth, 1e-4f);
                        const float profile = EvaluateValleyFactor(bankNorm, params.Profile);
                        const float channelRim = bedElevation + 0.15f * reachCarveDepth;
                        targetHeight = channelRim + (originalHeight - channelRim) * profile;
                    }

                    float& cellHeight = carved.At(static_cast<std::uint32_t>(gx),
                                                  static_cast<std::uint32_t>(gy));
                    if (targetHeight < cellHeight)
                        cellHeight = targetHeight;
                }
            }
        }
    }

    float carvedVolume = 0.0f;
    for (std::size_t i = 0; i < terrain.Elevations.size(); ++i)
    {
        const float removed = terrain.Elevations[i] - carved.Elevations[i];
        if (removed > 0.0f)
            carvedVolume += removed * cellArea;
    }

    if (outCarvedVolume)
        *outCarvedVolume = carvedVolume;
    return carved;
}

} // namespace GameEngine::HydrologyRivers
