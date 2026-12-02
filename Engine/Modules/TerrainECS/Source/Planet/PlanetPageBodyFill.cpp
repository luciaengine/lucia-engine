#include "Planet/PlanetPageBodyFill.h"

#include "PageStreaming/PageStore/PageStoreFormat.h"
#include "Physics/PhysicsShapes.h"
#include "TerrainECS/SurfaceHeightQuery.h"

#include <algorithm>
#include <cassert>
#include <cmath>

namespace GameEngine::TerrainECS
{
namespace
{

// Steps of the fixed point that finds where a plane sample's line meets the surface: the height moves
// by millimeters after the first step on relief a body can stand on.
constexpr uint32 kSurfaceSteps = 3u;

struct Vector3Wide
{
    float64 X = 0.0;
    float64 Y = 0.0;
    float64 Z = 0.0;
};

Vector3Wide Widen(const Mathematics::Vector3& v)
{
    return {v.x, v.y, v.z};
}

// The drawn surface's height (meters above the reference radius) in direction `direction`, or false
// when the page under it is not in `input`.
bool SurfaceHeight(const PlanetPageBodyInput& input, const Mathematics::Vector3& direction, float64& height)
{
    const PageStreaming::PageFacePoint point = PageStreaming::EqualAngleFacePointOf(direction, input.Layout.FaceSamples);
    const PlanetPageTexel texel = LocatePlanetPageTexel(input.Layout.FaceSamples, point, 0u);
    const auto page = std::find_if(input.Pages.begin(), input.Pages.end(), [&texel](const PlanetPageBodyPage& candidate) {
        return candidate.Address == texel.Address;
    });
    if (page == input.Pages.end())
        return false;
    height = SamplePlanetPageTexel(page->Heights, texel);
    return true;
}

// The frame of a body's fill: its chart, its plane rectangle and the planet's radius.
struct BodyFrame
{
    Vector3Wide Up;
    Vector3Wide TangentX;
    Vector3Wide TangentZ;
    PlanetPageBodyRect Rect;
    float64 Radius = 0.0;
};

BodyFrame MakeBodyFrame(const PlanetPageBodyInput& input)
{
    const PlanetChart chart =
        MakePlanetChartOfPage(input.Layout, input.ReferenceRadius, input.Page.Face, input.Page.X, input.Page.Z);
    return {Widen(chart.Up), Widen(chart.TangentX), Widen(chart.TangentZ),
            PlanetPageBodyRectOf(input.Layout, input.ReferenceRadius, chart, input.Page.X, input.Page.Z),
            input.ReferenceRadius};
}

// The body's height at grid sample (column, row): the meters along the chart's Up from the plane to
// the drawn surface. A sample past a border has an index of -1 or kFinestPageGridSamples. False when
// the sample lands on a page `input` lacks.
bool BodyHeight(const PlanetPageBodyInput& input, const BodyFrame& frame, int32 column, int32 row, float32& outHeight)
{
    constexpr float64 kLast = kFinestPageGridSamples - 1u;
    const float64 x = frame.Rect.MinX + frame.Rect.SizeX * column / kLast;
    const float64 z = frame.Rect.MinZ + frame.Rect.SizeZ * row / kLast;
    const float64 planar = x * x + z * z;
    float64 y = 0.0;
    for (uint32 step = 0; step < kSurfaceSteps; ++step)
    {
        const float64 along = frame.Radius + y;
        const float64 px = frame.Up.X * along + frame.TangentX.X * x + frame.TangentZ.X * z;
        const float64 py = frame.Up.Y * along + frame.TangentX.Y * x + frame.TangentZ.Y * z;
        const float64 pz = frame.Up.Z * along + frame.TangentX.Z * x + frame.TangentZ.Z * z;
        const float64 inverseLength = 1.0 / std::sqrt(px * px + py * py + pz * pz);
        const Mathematics::Vector3 direction(static_cast<float32>(px * inverseLength),
                                             static_cast<float32>(py * inverseLength),
                                             static_cast<float32>(pz * inverseLength));
        float64 height = 0.0;
        if (!SurfaceHeight(input, direction, height))
            return false;
        const float64 surface = frame.Radius + height;
        y = std::sqrt(std::max(0.0, surface * surface - planar)) - frame.Radius;
    }
    outHeight = static_cast<float32>(y);
    return true;
}

} // namespace

bool FillPlanetPageBody(const PlanetPageBodyInput& input, std::span<float32> samples)
{
    constexpr int32 kGrid = static_cast<int32>(kFinestPageGridSamples);
    assert(samples.size() == static_cast<std::size_t>(kGrid) * kGrid);
    const BodyFrame frame = MakeBodyFrame(input);
    for (int32 row = 0; row < kGrid; ++row)
        for (int32 column = 0; column < kGrid; ++column)
            if (!BodyHeight(input, frame, column, row, samples[static_cast<std::size_t>(row) * kGrid + column]))
                return false;
    return true;
}

bool FillPlanetPageBodyApron(const PlanetPageBodyInput& input, std::span<float32> apron)
{
    constexpr uint32 kGrid = kFinestPageGridSamples;
    constexpr int32 kPast = static_cast<int32>(kGrid);
    assert(apron.size() == Physics::HeightFieldApronSize(kGrid));
    const BodyFrame frame = MakeBodyFrame(input);
    using Physics::HeightFieldApronIndex;
    using Physics::HeightFieldBorder;
    for (uint32 along = 0; along < kGrid; ++along)
    {
        const int32 index = static_cast<int32>(along);
        if (!BodyHeight(input, frame, -1, index, apron[HeightFieldApronIndex(HeightFieldBorder::MinX, along, kGrid)]) ||
            !BodyHeight(input, frame, kPast, index, apron[HeightFieldApronIndex(HeightFieldBorder::MaxX, along, kGrid)]) ||
            !BodyHeight(input, frame, index, -1, apron[HeightFieldApronIndex(HeightFieldBorder::MinZ, along, kGrid)]) ||
            !BodyHeight(input, frame, index, kPast, apron[HeightFieldApronIndex(HeightFieldBorder::MaxZ, along, kGrid)]))
            return false;
    }
    for (const bool maxZ : {false, true})
        for (const bool maxX : {false, true})
            if (!BodyHeight(input, frame, maxX ? kPast : -1, maxZ ? kPast : -1,
                            apron[Physics::HeightFieldApronCornerIndex(maxX, maxZ, kGrid)]))
                return false;
    return true;
}

} // namespace GameEngine::TerrainECS
