#include "HydrologySolver.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <queue>
#include <utility>

namespace GameEngine::HydrologyRivers
{
namespace
{

constexpr std::array<int, 8> kNeighborDx = {-1, 0, 1, -1, 1, -1, 0, 1};
constexpr std::array<int, 8> kNeighborDy = {-1, -1, -1, 0, 0, 1, 1, 1};
constexpr std::array<float, 8> kNeighborDist = {
    1.41421356f, 1.0f, 1.41421356f,
    1.0f,              1.0f,
    1.41421356f, 1.0f, 1.41421356f};

float SanitizeFinite(float value, float fallback)
{
    return std::isfinite(value) ? value : fallback;
}

bool IsBorderCell(std::uint32_t x, std::uint32_t y, std::uint32_t width, std::uint32_t height)
{
    return x == 0u || y == 0u || x + 1u == width || y + 1u == height;
}

struct PriorityCell
{
    float ExactElevation = 0.0f;
    float RampedElevation = 0.0f;
    std::uint32_t VisitOrder = 0;
    std::uint32_t CellIndex = 0;
};

struct PriorityCellGreater
{
    bool operator()(const PriorityCell& a, const PriorityCell& b) const
    {
        if (a.ExactElevation != b.ExactElevation)
            return a.ExactElevation > b.ExactElevation;
        if (a.RampedElevation != b.RampedElevation)
            return a.RampedElevation > b.RampedElevation;
        if (a.VisitOrder != b.VisitOrder)
            return a.VisitOrder > b.VisitOrder;
        return a.CellIndex > b.CellIndex;
    }
};

float SmoothRadialDip(float x, float y, float cx, float cy, float rx, float ry)
{
    const float dx = (x - cx) / rx;
    const float dy = (y - cy) / ry;
    const float r2 = dx * dx + dy * dy;
    if (r2 >= 1.0f)
        return 0.0f;
    const float t = 1.0f - r2;
    return t * t;
}

float ComputeEquilibriumWaterLevel(const std::vector<float>& sortedElevations,
                                   float cellArea,
                                   float targetArea,
                                   float spillElevation)
{
    if (sortedElevations.empty())
        return 0.0f;
    if (targetArea <= 0.0f)
        return sortedElevations.front();

    const float maxArea = static_cast<float>(sortedElevations.size()) * cellArea;
    if (targetArea >= maxArea)
        return spillElevation;

    const float exactCells = targetArea / cellArea;
    const std::size_t lowerIdx = std::min(
        static_cast<std::size_t>(std::floor(exactCells)),
        sortedElevations.size() - 1u);
    const float frac = std::clamp(exactCells - static_cast<float>(lowerIdx), 0.0f, 1.0f);

    const float e0 = sortedElevations[lowerIdx];
    const float e1 = (lowerIdx + 1u < sortedElevations.size()) ? sortedElevations[lowerIdx + 1u] : spillElevation;
    const float interpolated = e0 + (e1 - e0) * frac;
    return std::clamp(interpolated, sortedElevations.front(), spillElevation);
}

std::int32_t TraceDownstreamBasin(std::uint32_t startCell,
                                  std::int32_t sourceBasinId,
                                  const std::vector<std::int32_t>& flowDir,
                                  const std::vector<std::int32_t>& basinMap)
{
    std::int32_t current = static_cast<std::int32_t>(startCell);
    const std::size_t maxSteps = flowDir.size();
    for (std::size_t step = 0; step < maxSteps && current >= 0; ++step)
    {
        const std::int32_t next = flowDir[static_cast<std::size_t>(current)];
        if (next < 0)
            return -1;
        const std::int32_t nextBasin = basinMap[static_cast<std::size_t>(next)];
        if (nextBasin >= 0 && nextBasin != sourceBasinId)
            return nextBasin;
        current = next;
    }
    return -1;
}

} // namespace

Heightfield::Heightfield(std::uint32_t width, std::uint32_t height, float cellSize, float fillElevation)
    : Width(width),
      Height(height),
      CellSize(cellSize > 1e-4f ? cellSize : 1.0f),
      Elevations(static_cast<std::size_t>(width) * static_cast<std::size_t>(height), SanitizeFinite(fillElevation, 0.0f))
{
}

bool Heightfield::IsValid() const
{
    return Width > 0u && Height > 0u && CellSize > 0.0f &&
           Elevations.size() == static_cast<std::size_t>(Width) * static_cast<std::size_t>(Height);
}

std::size_t Heightfield::CellCount() const
{
    return static_cast<std::size_t>(Width) * static_cast<std::size_t>(Height);
}

std::size_t Heightfield::Index(std::uint32_t x, std::uint32_t y) const
{
    return static_cast<std::size_t>(y) * static_cast<std::size_t>(Width) + static_cast<std::size_t>(x);
}

float& Heightfield::At(std::uint32_t x, std::uint32_t y)
{
    return Elevations[Index(x, y)];
}

const float& Heightfield::At(std::uint32_t x, std::uint32_t y) const
{
    return Elevations[Index(x, y)];
}

float Heightfield::SampleBilinear(float gridX, float gridY) const
{
    if (!IsValid())
        return 0.0f;

    const float clampedX = std::clamp(SanitizeFinite(gridX, 0.0f), 0.0f, static_cast<float>(Width - 1u));
    const float clampedY = std::clamp(SanitizeFinite(gridY, 0.0f), 0.0f, static_cast<float>(Height - 1u));
    const std::uint32_t x0 = static_cast<std::uint32_t>(std::floor(clampedX));
    const std::uint32_t y0 = static_cast<std::uint32_t>(std::floor(clampedY));
    const std::uint32_t x1 = std::min(x0 + 1u, Width - 1u);
    const std::uint32_t y1 = std::min(y0 + 1u, Height - 1u);
    const float fx = clampedX - static_cast<float>(x0);
    const float fy = clampedY - static_cast<float>(y0);

    const float h00 = At(x0, y0);
    const float h10 = At(x1, y0);
    const float h01 = At(x0, y1);
    const float h11 = At(x1, y1);
    const float h0 = h00 + (h10 - h00) * fx;
    const float h1 = h01 + (h11 - h01) * fx;
    return h0 + (h1 - h0) * fy;
}

void Heightfield::Sanitize()
{
    CellSize = std::clamp(SanitizeFinite(CellSize, 10.0f), 0.01f, 10000.0f);
    for (float& elevation : Elevations)
        elevation = SanitizeFinite(elevation, 0.0f);
}

void HydrologyParams::Sanitize()
{
    AnnualRunoff = std::clamp(SanitizeFinite(AnnualRunoff, 0.85f), 0.0f, 10.0f);
    AnnualEvaporation = std::clamp(SanitizeFinite(AnnualEvaporation, 1.10f), 0.001f, 20.0f);
    MinDepressionDepth = std::clamp(SanitizeFinite(MinDepressionDepth, 0.05f), 0.001f, 100.0f);
    FillEpsilon = std::clamp(SanitizeFinite(FillEpsilon, 1e-4f), 1e-6f, 0.1f);
}

bool HydrologyResult::IsValid() const
{
    const std::size_t count = static_cast<std::size_t>(Width) * static_cast<std::size_t>(Height);
    return Width > 0u && Height > 0u && CellSize > 0.0f &&
           OriginalElevations.size() == count &&
           ExactFilledElevations.size() == count &&
           FilledElevations.size() == count &&
           FlowDirection.size() == count &&
           TopologicalOrder.size() == count &&
           AccumulationArea.size() == count &&
           Discharge.size() == count &&
           WaterSurface.size() == count &&
           BasinMap.size() == count;
}

bool HydrologyResult::IsCycleFree() const
{
    if (!IsValid())
        return false;

    const std::size_t count = FlowDirection.size();
    std::vector<std::uint8_t> state(count, 0u); // 0=unvisited, 1=visiting, 2=done
    for (std::size_t start = 0; start < count; ++start)
    {
        if (state[start] == 2u)
            continue;
        std::size_t current = start;
        std::vector<std::size_t> path;
        while (true)
        {
            if (state[current] == 1u)
                return false;
            if (state[current] == 2u)
                break;
            state[current] = 1u;
            path.push_back(current);
            const std::int32_t next = FlowDirection[current];
            if (next < 0)
                break;
            const std::size_t nextIdx = static_cast<std::size_t>(next);
            if (nextIdx >= count)
                return false;
            current = nextIdx;
        }
        for (std::size_t visited : path)
            state[visited] = 2u;
    }
    return true;
}

bool HydrologyResult::RoutesAllCellsToBorder() const
{
    if (!IsValid())
        return false;

    const std::size_t count = FlowDirection.size();
    for (std::size_t start = 0; start < count; ++start)
    {
        std::int32_t current = static_cast<std::int32_t>(start);
        std::size_t steps = 0;
        while (current >= 0)
        {
            if (++steps > count)
                return false;
            const std::int32_t next = FlowDirection[static_cast<std::size_t>(current)];
            if (next < 0)
            {
                const std::uint32_t x = static_cast<std::uint32_t>(current) % Width;
                const std::uint32_t y = static_cast<std::uint32_t>(current) / Width;
                if (!IsBorderCell(x, y, Width, Height))
                    return false;
            }
            current = next;
        }
    }
    return true;
}

const char* BasinPresetLabel(BasinPreset preset)
{
    switch (preset)
    {
    case BasinPreset::MountainValley:
        return "Mountain Valley";
    case BasinPreset::TwinLakes:
        return "Twin Lakes";
    case BasinPreset::AridPlateau:
        return "Arid Plateau";
    }
    return "Mountain Valley";
}

const char* LakeClassificationLabel(LakeClassification classification)
{
    switch (classification)
    {
    case LakeClassification::DryBasin:
        return "Dry Basin";
    case LakeClassification::EndorheicLake:
        return "Endorheic Lake";
    case LakeClassification::SpillingLake:
        return "Spilling Lake";
    }
    return "Dry Basin";
}

Heightfield GenerateBasinPreset(BasinPreset preset,
                                std::uint32_t width,
                                std::uint32_t height,
                                float cellSize)
{
    width = std::max(width, 8u);
    height = std::max(height, 8u);
    Heightfield field(width, height, cellSize, 0.0f);

    for (std::uint32_t y = 0; y < height; ++y)
    {
        const float v = static_cast<float>(y) / static_cast<float>(height - 1u);
        for (std::uint32_t x = 0; x < width; ++x)
        {
            const float u = static_cast<float>(x) / static_cast<float>(width - 1u);
            float h = 0.0f;

            if (preset == BasinPreset::MountainValley)
            {
                const float meanderAxis = 0.5f + 0.12f * std::sin(v * 6.2831853f * 1.15f);
                const float valleyDist = std::abs(u - meanderAxis);
                const float slopeDown = (1.0f - v) * 48.0f;
                const float valleyWalls = 62.0f * std::pow(valleyDist, 1.45f);
                const float ridges = 7.5f * std::sin(u * 11.0f + v * 4.5f) * std::cos(v * 9.0f - u * 3.0f);
                const float sideTributary = -12.0f * SmoothRadialDip(u, v, 0.24f, 0.30f, 0.18f, 0.12f);
                const float cirqueLake = -18.0f * SmoothRadialDip(u, v, 0.52f, 0.32f, 0.16f, 0.14f);
                h = 18.0f + slopeDown + valleyWalls + ridges + sideTributary + cirqueLake;
            }
            else if (preset == BasinPreset::TwinLakes)
            {
                const float baseSlope = (1.0f - v) * 52.0f;
                const float canyonWalls = 54.0f * std::pow(std::abs(u - 0.5f), 1.5f);
                const float gentleNoise = 4.0f * std::sin(u * 10.0f) * std::cos(v * 8.0f);
                const float upperLake = -22.0f * SmoothRadialDip(u, v, 0.44f, 0.26f, 0.15f, 0.12f);
                const float lowerLake = -20.0f * SmoothRadialDip(u, v, 0.54f, 0.62f, 0.17f, 0.14f);
                const float saddleRidge = 5.5f * SmoothRadialDip(u, v, 0.50f, 0.44f, 0.35f, 0.08f);
                h = 20.0f + baseSlope + canyonWalls + gentleNoise + upperLake + lowerLake + saddleRidge;
            }
            else // BasinPreset::AridPlateau
            {
                const float plateauRim = 72.0f - 10.0f * std::pow(std::abs(u - 0.5f) * 2.0f, 4.0f) -
                                         10.0f * std::pow(std::abs(v - 0.5f) * 2.0f, 4.0f);
                const float subtleDunes = 2.6f * std::sin(u * 13.0f + v * 5.0f) * std::cos(v * 11.0f);
                const float centralBasin = -38.0f * SmoothRadialDip(u, v, 0.48f, 0.50f, 0.22f, 0.20f);
                const float dryPan = -18.0f * SmoothRadialDip(u, v, 0.78f, 0.28f, 0.12f, 0.11f);
                h = plateauRim + subtleDunes + centralBasin + dryPan;
            }

            field.At(x, y) = std::max(0.0f, h);
        }
    }

    return field;
}

HydrologyResult SolveHydrology(const Heightfield& terrain, const HydrologyParams& rawParams)
{
    HydrologyResult result;
    if (!terrain.IsValid())
        return result;

    HydrologyParams params = rawParams;
    params.Sanitize();

    const std::uint32_t width = terrain.Width;
    const std::uint32_t height = terrain.Height;
    const std::size_t cellCount = terrain.CellCount();
    const float cellArea = terrain.CellSize * terrain.CellSize;

    result.Width = width;
    result.Height = height;
    result.CellSize = terrain.CellSize;
    result.OriginalElevations.resize(cellCount);
    for (std::size_t i = 0; i < cellCount; ++i)
        result.OriginalElevations[i] = SanitizeFinite(terrain.Elevations[i], 0.0f);

    result.ExactFilledElevations.assign(cellCount, 0.0f);
    result.FilledElevations.assign(cellCount, 0.0f);
    result.FlowDirection.assign(cellCount, -1);
    result.BasinMap.assign(cellCount, -1);

    // Step 1: Min-heap priority-flood depression filling from map border outlets.
    // Every non-border cell receives a flood parent with strictly smaller visit order,
    // guaranteeing a cycle-free routing forest rooted at valid border outlets.
    std::vector<std::uint8_t> visited(cellCount, 0u);
    std::vector<std::uint32_t> visitOrder(cellCount, 0u);
    std::vector<std::int32_t> floodParent(cellCount, -1);
    std::priority_queue<PriorityCell, std::vector<PriorityCell>, PriorityCellGreater> openQueue;

    std::uint32_t nextOrder = 1u;
    for (std::uint32_t y = 0; y < height; ++y)
    {
        for (std::uint32_t x = 0; x < width; ++x)
        {
            if (!IsBorderCell(x, y, width, height))
                continue;
            const std::uint32_t idx = static_cast<std::uint32_t>(terrain.Index(x, y));
            const float elev = result.OriginalElevations[idx];
            visited[idx] = 1u;
            result.ExactFilledElevations[idx] = elev;
            result.FilledElevations[idx] = elev;
            visitOrder[idx] = nextOrder++;
            openQueue.push(PriorityCell{elev, elev, visitOrder[idx], idx});
        }
    }

    std::uint32_t popOrder = 1u;
    while (!openQueue.empty())
    {
        const PriorityCell current = openQueue.top();
        openQueue.pop();
        const std::uint32_t u = current.CellIndex;
        visitOrder[u] = popOrder++;

        const int ux = static_cast<int>(u % width);
        const int uy = static_cast<int>(u / width);

        for (std::size_t dir = 0; dir < 8u; ++dir)
        {
            const int vx = ux + kNeighborDx[dir];
            const int vy = uy + kNeighborDy[dir];
            if (vx < 0 || vy < 0 || vx >= static_cast<int>(width) || vy >= static_cast<int>(height))
                continue;

            const std::uint32_t v = static_cast<std::uint32_t>(vy) * width + static_cast<std::uint32_t>(vx);
            if (visited[v] != 0u)
                continue;

            visited[v] = 1u;
            const float rawHeight = result.OriginalElevations[v];
            const float exactHeight = std::max(rawHeight, current.ExactElevation);
            const float rampedMin = current.RampedElevation + params.FillEpsilon * kNeighborDist[dir];
            const float rampedHeight = std::max(rawHeight, rampedMin);

            result.ExactFilledElevations[v] = exactHeight;
            result.FilledElevations[v] = rampedHeight;
            floodParent[v] = static_cast<std::int32_t>(u);
            openQueue.push(PriorityCell{exactHeight, rampedHeight, popOrder, v});
        }
    }

    // Refine D8 flow directions with steepest strictly-lower neighbor while keeping
    // the fallback flood parent so every cell strictly descends and no cycles can exist.
    for (std::uint32_t y = 0; y < height; ++y)
    {
        for (std::uint32_t x = 0; x < width; ++x)
        {
            if (IsBorderCell(x, y, width, height))
            {
                result.FlowDirection[terrain.Index(x, y)] = -1;
                continue;
            }

            const std::size_t u = terrain.Index(x, y);
            const float uElev = result.FilledElevations[u];
            float bestSlope = 0.0f;
            std::int32_t bestNeighbor = -1;

            for (std::size_t dir = 0; dir < 8u; ++dir)
            {
                const int vx = static_cast<int>(x) + kNeighborDx[dir];
                const int vy = static_cast<int>(y) + kNeighborDy[dir];
                if (vx < 0 || vy < 0 || vx >= static_cast<int>(width) || vy >= static_cast<int>(height))
                    continue;
                const std::size_t v = static_cast<std::size_t>(vy) * static_cast<std::size_t>(width) +
                                      static_cast<std::size_t>(vx);
                const float vElev = result.FilledElevations[v];
                if (vElev < uElev)
                {
                    const float slope = (uElev - vElev) / (kNeighborDist[dir] * terrain.CellSize);
                    if (slope > bestSlope)
                    {
                        bestSlope = slope;
                        bestNeighbor = static_cast<std::int32_t>(v);
                    }
                }
            }

            result.FlowDirection[u] = (bestNeighbor >= 0) ? bestNeighbor : floodParent[u];
        }
    }

    // Step 2: Kahn topological sort (upstream-to-downstream) and flow accumulation.
    std::vector<std::uint32_t> inDegree(cellCount, 0u);
    for (std::size_t i = 0; i < cellCount; ++i)
    {
        const std::int32_t downstream = result.FlowDirection[i];
        if (downstream >= 0)
            ++inDegree[static_cast<std::size_t>(downstream)];
    }

    result.TopologicalOrder.reserve(cellCount);
    std::queue<std::uint32_t> topoQueue;
    for (std::size_t i = 0; i < cellCount; ++i)
    {
        if (inDegree[i] == 0u)
            topoQueue.push(static_cast<std::uint32_t>(i));
    }

    while (!topoQueue.empty())
    {
        const std::uint32_t u = topoQueue.front();
        topoQueue.pop();
        result.TopologicalOrder.push_back(u);

        const std::int32_t downstream = result.FlowDirection[u];
        if (downstream >= 0)
        {
            const std::size_t dIdx = static_cast<std::size_t>(downstream);
            if (--inDegree[dIdx] == 0u)
                topoQueue.push(static_cast<std::uint32_t>(dIdx));
        }
    }

    result.AccumulationArea.assign(cellCount, cellArea);
    result.Discharge.assign(cellCount, cellArea * params.AnnualRunoff);
    result.TotalRunoffProduced = static_cast<float>(cellCount) * cellArea * params.AnnualRunoff;

    for (std::uint32_t u : result.TopologicalOrder)
    {
        const std::int32_t downstream = result.FlowDirection[u];
        if (downstream >= 0)
            result.AccumulationArea[static_cast<std::size_t>(downstream)] += result.AccumulationArea[u];
    }

    for (std::size_t i = 0; i < cellCount; ++i)
    {
        const float q = result.AccumulationArea[i] * params.AnnualRunoff;
        result.Discharge[i] = q;
        if (q > result.MaxDischarge)
            result.MaxDischarge = q;
    }

    // Step 3: Detect depression basins (8-connected components of flooded cells).
    for (std::size_t seed = 0; seed < cellCount; ++seed)
    {
        if (result.BasinMap[seed] >= 0)
            continue;
        const float depth = result.ExactFilledElevations[seed] - result.OriginalElevations[seed];
        if (depth <= params.MinDepressionDepth)
            continue;

        const std::int32_t basinId = static_cast<std::int32_t>(result.Basins.size());
        DepressionBasin basin;
        basin.BasinId = static_cast<std::uint32_t>(basinId);
        basin.FloorElevation = std::numeric_limits<float>::infinity();
        basin.SpillElevation = std::numeric_limits<float>::infinity();

        std::queue<std::uint32_t> floodQueue;
        floodQueue.push(static_cast<std::uint32_t>(seed));
        result.BasinMap[seed] = basinId;

        while (!floodQueue.empty())
        {
            const std::uint32_t u = floodQueue.front();
            floodQueue.pop();
            basin.Cells.push_back(u);

            const float origH = result.OriginalElevations[u];
            const float fillH = result.ExactFilledElevations[u];
            if (origH < basin.FloorElevation)
            {
                basin.FloorElevation = origH;
                basin.LowestCell = u;
            }
            if (fillH < basin.SpillElevation)
                basin.SpillElevation = fillH;

            const int ux = static_cast<int>(u % width);
            const int uy = static_cast<int>(u / width);
            for (std::size_t dir = 0; dir < 8u; ++dir)
            {
                const int vx = ux + kNeighborDx[dir];
                const int vy = uy + kNeighborDy[dir];
                if (vx < 0 || vy < 0 || vx >= static_cast<int>(width) || vy >= static_cast<int>(height))
                    continue;
                const std::uint32_t v = static_cast<std::uint32_t>(vy) * width + static_cast<std::uint32_t>(vx);
                if (result.BasinMap[v] >= 0)
                    continue;
                const float vDepth = result.ExactFilledElevations[v] - result.OriginalElevations[v];
                if (vDepth > params.MinDepressionDepth)
                {
                    result.BasinMap[v] = basinId;
                    floodQueue.push(v);
                }
            }
        }

        // Identify the spill cell on the exterior rim of this depression.
        float bestRimElev = std::numeric_limits<float>::infinity();
        std::uint32_t bestSpillCell = basin.LowestCell;
        for (std::uint32_t u : basin.Cells)
        {
            const std::int32_t downstream = result.FlowDirection[u];
            if (downstream >= 0 && result.BasinMap[static_cast<std::size_t>(downstream)] != basinId)
            {
                const float dElev = result.ExactFilledElevations[static_cast<std::size_t>(downstream)];
                if (dElev < bestRimElev)
                {
                    bestRimElev = dElev;
                    bestSpillCell = static_cast<std::uint32_t>(downstream);
                }
            }
        }
        basin.SpillCell = bestSpillCell;
        basin.MaxSurfaceArea = static_cast<float>(basin.Cells.size()) * cellArea;
        basin.MaxEvaporationVolume = basin.MaxSurfaceArea * params.AnnualEvaporation;

        std::sort(basin.Cells.begin(), basin.Cells.end(), [&result](std::uint32_t a, std::uint32_t b) {
            return result.OriginalElevations[a] < result.OriginalElevations[b];
        });

        result.Basins.push_back(std::move(basin));
    }

    // Step 4: Route local catchment runoff into each basin (or directly to the border)
    // and evaluate water balance in upstream-to-downstream order for exact mass conservation.
    std::vector<std::int32_t> cellFirstBasin(cellCount, -1);
    for (auto it = result.TopologicalOrder.rbegin(); it != result.TopologicalOrder.rend(); ++it)
    {
        const std::uint32_t u = *it;
        if (result.BasinMap[u] >= 0)
            cellFirstBasin[u] = result.BasinMap[u];
        else
        {
            const std::int32_t downstream = result.FlowDirection[u];
            cellFirstBasin[u] = (downstream >= 0) ? cellFirstBasin[static_cast<std::size_t>(downstream)] : -1;
        }
    }

    std::vector<float> directCatchmentArea(result.Basins.size(), 0.0f);
    float directBorderArea = 0.0f;
    for (std::size_t i = 0; i < cellCount; ++i)
    {
        const std::int32_t targetBasin = cellFirstBasin[i];
        if (targetBasin >= 0)
            directCatchmentArea[static_cast<std::size_t>(targetBasin)] += cellArea;
        else
            directBorderArea += cellArea;
    }

    for (auto& basin : result.Basins)
    {
        basin.DownstreamBasinId = TraceDownstreamBasin(
            basin.SpillCell, static_cast<std::int32_t>(basin.BasinId), result.FlowDirection, result.BasinMap);
    }

    std::vector<std::uint32_t> topoRank(cellCount, 0u);
    for (std::size_t r = 0; r < result.TopologicalOrder.size(); ++r)
        topoRank[result.TopologicalOrder[r]] = static_cast<std::uint32_t>(r);

    std::vector<std::uint32_t> basinOrder(result.Basins.size(), 0u);
    for (std::size_t i = 0; i < result.Basins.size(); ++i)
        basinOrder[i] = static_cast<std::uint32_t>(i);
    std::sort(basinOrder.begin(), basinOrder.end(), [&](std::uint32_t a, std::uint32_t b) {
        const auto& ba = result.Basins[a];
        const auto& bb = result.Basins[b];
        if (ba.SpillElevation != bb.SpillElevation)
            return ba.SpillElevation > bb.SpillElevation;
        return topoRank[ba.SpillCell] < topoRank[bb.SpillCell];
    });

    std::vector<float> upstreamOverflow(result.Basins.size(), 0.0f);
    std::vector<float> upstreamSpilledArea(result.Basins.size(), 0.0f);
    result.TotalBorderOutflow = directBorderArea * params.AnnualRunoff;
    result.TotalEvaporationLoss = 0.0f;
    result.WaterSurface = result.OriginalElevations;

    std::vector<float> sortedElevations;
    for (std::uint32_t bIdx : basinOrder)
    {
        DepressionBasin& basin = result.Basins[bIdx];
        basin.CatchmentArea = directCatchmentArea[bIdx] + upstreamSpilledArea[bIdx];
        basin.InflowVolume = directCatchmentArea[bIdx] * params.AnnualRunoff + upstreamOverflow[bIdx];

        if (basin.InflowVolume <= 1e-6f)
        {
            basin.Classification = LakeClassification::DryBasin;
            basin.EquilibriumWaterLevel = basin.FloorElevation;
            basin.EquilibriumSurfaceArea = 0.0f;
            basin.LakeVolume = 0.0f;
            basin.EvaporationLoss = 0.0f;
            basin.SpillOverflow = 0.0f;
            ++result.DryBasinCount;
        }
        else if (basin.InflowVolume >= basin.MaxEvaporationVolume)
        {
            basin.Classification = LakeClassification::SpillingLake;
            basin.EquilibriumWaterLevel = basin.SpillElevation;
            basin.EquilibriumSurfaceArea = basin.MaxSurfaceArea;
            basin.EvaporationLoss = basin.MaxEvaporationVolume;
            basin.SpillOverflow = basin.InflowVolume - basin.MaxEvaporationVolume;

            float volume = 0.0f;
            for (std::uint32_t cell : basin.Cells)
            {
                volume += std::max(0.0f, basin.EquilibriumWaterLevel - result.OriginalElevations[cell]) * cellArea;
                result.WaterSurface[cell] = basin.EquilibriumWaterLevel;
            }
            basin.LakeVolume = volume;
            ++result.SpillingLakeCount;

            if (basin.DownstreamBasinId >= 0)
            {
                const std::size_t dst = static_cast<std::size_t>(basin.DownstreamBasinId);
                upstreamOverflow[dst] += basin.SpillOverflow;
                upstreamSpilledArea[dst] += basin.CatchmentArea;
            }
            else
            {
                result.TotalBorderOutflow += basin.SpillOverflow;
            }
        }
        else
        {
            sortedElevations.clear();
            sortedElevations.reserve(basin.Cells.size());
            for (std::uint32_t cell : basin.Cells)
                sortedElevations.push_back(result.OriginalElevations[cell]);

            const float targetArea = basin.InflowVolume / params.AnnualEvaporation;
            const float waterLevel = ComputeEquilibriumWaterLevel(
                sortedElevations, cellArea, targetArea, basin.SpillElevation);
            const float depthAboveFloor = waterLevel - basin.FloorElevation;

            if (depthAboveFloor <= params.MinDepressionDepth * 0.25f || targetArea < cellArea * 0.25f)
            {
                basin.Classification = LakeClassification::DryBasin;
                basin.EquilibriumWaterLevel = basin.FloorElevation;
                basin.EquilibriumSurfaceArea = 0.0f;
                basin.LakeVolume = 0.0f;
                basin.EvaporationLoss = basin.InflowVolume;
                basin.SpillOverflow = 0.0f;
                ++result.DryBasinCount;
            }
            else
            {
                basin.Classification = LakeClassification::EndorheicLake;
                basin.EquilibriumWaterLevel = waterLevel;
                basin.EquilibriumSurfaceArea = targetArea;
                basin.EvaporationLoss = basin.InflowVolume;
                basin.SpillOverflow = 0.0f;

                float volume = 0.0f;
                for (std::uint32_t cell : basin.Cells)
                {
                    if (result.OriginalElevations[cell] < waterLevel)
                    {
                        volume += (waterLevel - result.OriginalElevations[cell]) * cellArea;
                        result.WaterSurface[cell] = waterLevel;
                    }
                }
                basin.LakeVolume = volume;
                ++result.EndorheicLakeCount;
            }
        }

        result.TotalEvaporationLoss += basin.EvaporationLoss;
    }

    return result;
}

} // namespace GameEngine::HydrologyRivers
