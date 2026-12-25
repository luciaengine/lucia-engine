#include "TerrainECS/SurfaceHeightQuery.h"

#include "TerrainECS/PagedHeightSampler.h"
#include "TerrainECS/Planet/PlanetChart.h"
#include "TerrainECS/TerrainAtlas.h"
#include "TerrainECS/TerrainPages.h"
#include "TerrainECS/TerrainService.h"
#include "Components/Terrain/Terrain.h"
#include "Components/Terrain/TerrainPlanetRelief.h"
#include "Components/Transform.h"
#include "ECS/Query.h"
#include "ECS/World.h"
#include "Mathematics/Interpolation.h"
#include "Physics/PhysicsShapes.h"
#include "Mathematics/WorldBounds.h"

#include "CBTTerrain/CBTPlanetShading.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <numbers>

namespace GameEngine::TerrainECS
{

namespace
{

// The overlay's delta at `texel` of a page of `level`: the same four taps and weights as
// SampleGridBilinearTexel over the page's stride grid, read from the layer's page there. The
// bilinear sum is linear, so base plus this equals the bilinear sample of the uploaded page (at a
// lattice point bit for bit: the weights are zero there).
float32 OverlayDelta(const PageStreaming::HeightPageLayer& overlay, uint32 level, const PageTexel& texel)
{
    const std::span<const float32> deltas =
        overlay.PageDeltas(PageStreaming::PageAddress{0, static_cast<uint8>(level), texel.PageX, texel.PageZ});
    if (deltas.empty())
        return 0.0f;
    constexpr uint32 kStride = PageStreaming::kPageStrideSamples;
    const float32 tx = std::clamp(texel.StrideX, 0.0f, static_cast<float32>(kStride - 1u));
    const float32 tz = std::clamp(texel.StrideZ, 0.0f, static_cast<float32>(kStride - 1u));
    const uint32 x0 = static_cast<uint32>(std::floor(tx));
    const uint32 z0 = static_cast<uint32>(std::floor(tz));
    const uint32 x1 = std::min(x0 + 1u, kStride - 1u);
    const uint32 z1 = std::min(z0 + 1u, kStride - 1u);
    const float32 fx = tx - static_cast<float32>(x0);
    const float32 fz = tz - static_cast<float32>(z0);
    const auto tap = [&deltas](uint32 x, uint32 z) { return deltas[static_cast<std::size_t>(z) * kStride + x]; };
    return Math::Lerp(Math::Lerp(tap(x0, z0), tap(x1, z0), fx), Math::Lerp(tap(x0, z1), tap(x1, z1), fx), fz);
}

// Level-0 texels per meter along an axis of `samples` over the lattice extent `extent` meters, in double;
// 0 on an axis of extent 0, which has no footprint.
float64 TexelsPerMeter(uint32 samples, float32 extent)
{
    return extent == 0.0f ? 0.0 : static_cast<float64>(samples - 1u) / static_cast<float64>(extent);
}

} // namespace

SurfaceHeightQuery::SurfaceHeightQuery(const PageStreaming::CpuPageDirectory& pages,
                                       std::span<const PageStreaming::PageStoreLevel> levels,
                                       const PageRequestTerrain& shape, float32 originY, float32 heightScale,
                                       const PageStreaming::HeightPageLayer* overlay, const SurfaceHeightEdits& edits)
    : m_Pages(pages)
    , m_Overlay(overlay)
    , m_Levels(levels)
    , m_Shape(shape)
    , m_OriginY(originY)
    , m_HeightScale(heightScale)
    , m_Edits(edits)
{
    PlaceLattice();
}

SurfaceHeightQuery::SurfaceHeightQuery(const PageRequestTerrain& shape, float32 originY, float32 heightScale)
    : m_Shape(shape)
    , m_OriginY(originY)
    , m_HeightScale(heightScale)
{
    PlaceLattice();
}

SurfaceHeightQuery::SurfaceHeightQuery(const TerrainData& wholeMap, const TerrainHandle& handle,
                                       const PageRequestTerrain& shape, float32 originY, float32 heightScale)
    : m_WholeMap(&wholeMap)
    , m_WholeMapIdentity((static_cast<uint64>(handle.Generation) << 32u) | handle.Index)
    , m_Shape(shape)
    , m_OriginY(originY)
    , m_HeightScale(heightScale)
{
    PlaceLattice();
}

SurfaceHeightQuery::SurfaceHeightQuery(const PageStreaming::CpuPageDirectory& pages,
                                       std::span<const PageStreaming::PageStoreLevel> levels,
                                       const SurfaceHeightSphere& sphere)
    : m_Pages(pages)
    , m_Sphere(sphere)
    , m_Levels(levels)
{
}

void SurfaceHeightQuery::PlaceLattice()
{
    m_FootprintSizeX = m_Shape.LatticeExtentX();
    m_FootprintSizeZ = m_Shape.LatticeExtentZ();
    m_TexelsPerMeterX = TexelsPerMeter(m_Shape.SamplesX, m_Shape.LatticeExtentX());
    m_TexelsPerMeterZ = TexelsPerMeter(m_Shape.SamplesZ, m_Shape.LatticeExtentZ());
}

void SurfaceHeightQuery::ClipFootprint(float32 sizeX, float32 sizeZ)
{
    m_FootprintSizeX = std::min(sizeX, m_Shape.LatticeExtentX());
    m_FootprintSizeZ = std::min(sizeZ, m_Shape.LatticeExtentZ());
}

bool SurfaceHeightQuery::ContainsOffset(float64 offsetX, float64 offsetZ) const
{
    if (!IsValid())
        return false;
    const float64 u = offsetX / m_FootprintSizeX;
    const float64 v = offsetZ / m_FootprintSizeZ;
    return u >= 0.0 && u <= 1.0 && v >= 0.0 && v <= 1.0; // false for a degenerate placement too
}

bool SurfaceHeightQuery::ContainsXZ(const Mathematics::WorldPosition& worldPoint) const
{
    return ContainsOffset(worldPoint.X - m_Shape.Corner.ExactX(), worldPoint.Z - m_Shape.Corner.ExactZ());
}

PagePoint SurfaceHeightQuery::PointAtOffset(float64 offsetX, float64 offsetZ) const
{
    return PagePointAtCoordinate(offsetX * m_TexelsPerMeterX, offsetZ * m_TexelsPerMeterZ, m_Shape.SamplesX,
                                 m_Shape.SamplesZ);
}

bool SurfaceHeightQuery::SampleHeight(const Mathematics::WorldPosition& worldPoint, SurfaceHeightPolicy policy,
                                      SurfaceHeightSample& out) const
{
    if (IsSpherical())
        return SampleSphere(worldPoint, policy, out);
    // The offset from the footprint's corner and the lattice coordinate are double; only the fraction past
    // the texel is 32-bit, so its error is at most 2^-25 of a texel at any distance from the corner.
    const float64 offsetX = worldPoint.X - m_Shape.Corner.ExactX();
    const float64 offsetZ = worldPoint.Z - m_Shape.Corner.ExactZ();
    if (!ContainsOffset(offsetX, offsetZ))
        return false;
    const PagePoint point = PointAtOffset(offsetX, offsetZ);
    if (m_WholeMap)
    {
        const float32 normalized =
            m_WholeMap->Heightfield.SampleBilinearTexel(static_cast<int32>(point.TexelX), point.FractionX,
                                                        static_cast<int32>(point.TexelZ), point.FractionZ);
        out = SurfaceHeightSample{m_OriginY + normalized * m_HeightScale, 0, SurfaceHeightDetail::Finest};
        return true;
    }
    return SamplePaged(point, policy, out);
}

bool SurfaceHeightQuery::SamplePaged(const PagePoint& point, SurfaceHeightPolicy policy, SurfaceHeightSample& out) const
{
    if (m_Pages.Empty() || m_Levels.empty())
        return false; // no page source yet: unsampled under every policy
    // Down the pyramid from level 0: the first resident page answers. A page absent from the
    // source leaves its parent the finest data there; a page the CPU has not fetched yet makes
    // every coarser answer Coarse.
    bool finerMissing = false;
    for (uint32 level = 0; level < m_Levels.size(); ++level)
    {
        const PageTexel texel = LocatePageTexel(m_Levels, level, point);
        const PageStreaming::CpuPageEntry entry =
            m_Pages.Page(PageStreaming::PageAddress{0, static_cast<uint8>(level), texel.PageX, texel.PageZ});
        if (entry == PageStreaming::CpuPageEntry::Missing)
        {
            finerMissing = true;
            continue;
        }
        if (entry == PageStreaming::CpuPageEntry::Absent)
            continue;
        const SurfaceHeightDetail detail = finerMissing ? SurfaceHeightDetail::Coarse : SurfaceHeightDetail::Finest;
        if (policy == SurfaceHeightPolicy::RequireFinest && detail == SurfaceHeightDetail::Coarse)
            return false;
        constexpr uint32 kStride = PageStreaming::kPageStrideSamples;
        const std::span<const float32> samples = PageStreaming::HeightSamples(m_Pages.BytesOf(entry));
        float32 normalized = SampleGridBilinearTexel(samples.data(), kStride, kStride, texel.StrideX, texel.StrideZ);
        if (m_Overlay)
            normalized += OverlayDelta(*m_Overlay, level, texel);
        out = SurfaceHeightSample{m_OriginY + normalized * m_HeightScale, level, detail};
        return true;
    }
    return false; // not even the top page is on the CPU yet
}

bool SurfaceHeightQuery::SampleSphere(const Mathematics::WorldPosition& worldPoint, SurfaceHeightPolicy policy,
                                      SurfaceHeightSample& out) const
{
    const Mathematics::Vector3F64 direction = worldPoint.ExactOffsetFrom(m_Sphere.Center);
    if (m_Pages.Empty() || m_Levels.empty() || !(direction.LengthSquared() > 0.0))
        return false;
    const PageStreaming::PageFacePoint point = PageStreaming::EqualAngleFacePointOf(direction, m_Sphere.FaceSamples);
    // The walk of SamplePaged, on the face of the direction.
    bool finerMissing = false;
    for (uint32 level = 0; level < m_Levels.size(); ++level)
    {
        const PlanetPageTexel texel = LocatePlanetPageTexel(m_Sphere.FaceSamples, point, level);
        const PageStreaming::CpuPageEntry entry = m_Pages.Page(texel.Address);
        if (entry == PageStreaming::CpuPageEntry::Missing)
        {
            finerMissing = true;
            continue;
        }
        if (entry == PageStreaming::CpuPageEntry::Absent)
            continue;
        const SurfaceHeightDetail detail = finerMissing ? SurfaceHeightDetail::Coarse : SurfaceHeightDetail::Finest;
        if (policy == SurfaceHeightPolicy::RequireFinest && detail == SurfaceHeightDetail::Coarse)
            return false;
        float64 height = SamplePlanetPageTexel(PageStreaming::HeightSamples(m_Pages.BytesOf(entry)), texel);
        // The layers are linear: their level-0 blend at the point is what ApplyToPage adds to the drawn page.
        for (const PageStreaming::HeightPageLayer* layer : {m_Sphere.Modifiers, m_Sphere.Overlay})
            if (layer)
                height += layer->SampleLevel0(point.Face, point.X, point.Z);
        out = SurfaceHeightSample{static_cast<float32>(height), level, detail};
        return true;
    }
    return false; // not even the top page is on the CPU yet
}

bool SurfaceHeightQuery::FillFinestPage(uint32 pageX, uint32 pageZ, std::span<float32> out) const
{
    assert(out.size() == static_cast<std::size_t>(kFinestPageGridSamples) * kFinestPageGridSamples);
    if (!HasPageSource() || out.size() != static_cast<std::size_t>(kFinestPageGridSamples) * kFinestPageGridSamples)
        return false;
    const PageStreaming::CpuPageEntry entry = m_Pages.Page(PageStreaming::PageAddress{0, 0, pageX, pageZ});
    if (PageStreaming::State(entry) != PageStreaming::CpuPageState::Resident)
        return false;
    const std::span<const float32> samples = PageStreaming::HeightSamples(m_Pages.BytesOf(entry));
    // Grid sample i of the page is its stride sample i + kPageApronSamples: the first owned sample on.
    constexpr uint32 kApron = PageStreaming::kPageApronSamples;
    constexpr uint32 kStride = PageStreaming::kPageStrideSamples;
    const std::span<const float32> deltas =
        m_Overlay ? m_Overlay->PageDeltas(PageStreaming::PageAddress{0, 0, pageX, pageZ}) : std::span<const float32>();
    for (uint32 z = 0; z < kFinestPageGridSamples; ++z)
        for (uint32 x = 0; x < kFinestPageGridSamples; ++x)
        {
            const std::size_t stored = static_cast<std::size_t>(z + kApron) * kStride + x + kApron;
            float32 normalized = samples[stored];
            if (!deltas.empty())
                normalized += deltas[stored];
            out[static_cast<std::size_t>(z) * kFinestPageGridSamples + x] = normalized;
        }
    return true;
}

bool SurfaceHeightQuery::FinestPageGridSample(uint32 pageX, uint32 pageZ, int32 x, int32 z, float32& out) const
{
    // A page stores grid samples -1 to kPageOwnedSamples. One step more is sample 1 of the next page.
    constexpr int32 kPast = static_cast<int32>(kFinestPageGridSamples);
    constexpr uint32 kApron = PageStreaming::kPageApronSamples;
    const PageStreaming::PageAddress address{0, 0, pageX + (x == kPast ? 1u : 0u), pageZ + (z == kPast ? 1u : 0u)};
    if (address.X >= m_Levels[0].PagesX || address.Z >= m_Levels[0].PagesZ)
        return false;
    const PageStreaming::CpuPageEntry entry = m_Pages.Page(address);
    if (PageStreaming::State(entry) != PageStreaming::CpuPageState::Resident)
        return false;
    const uint32 storedX = static_cast<uint32>(x == kPast ? 1 : x) + kApron;
    const uint32 storedZ = static_cast<uint32>(z == kPast ? 1 : z) + kApron;
    const std::size_t stored = static_cast<std::size_t>(storedZ) * PageStreaming::kPageStrideSamples + storedX;
    out = PageStreaming::HeightSamples(m_Pages.BytesOf(entry))[stored];
    if (m_Overlay)
        if (const std::span<const float32> deltas = m_Overlay->PageDeltas(address); !deltas.empty())
            out += deltas[stored];
    return true;
}

bool SurfaceHeightQuery::FillFinestPageApron(uint32 pageX, uint32 pageZ, std::span<float32> out) const
{
    constexpr uint32 kGrid = kFinestPageGridSamples;
    constexpr int32 kBefore = -1;
    constexpr int32 kPast = static_cast<int32>(kGrid);
    assert(out.size() == Physics::HeightFieldApronSize(kGrid));
    if (!HasPageSource() || out.size() != Physics::HeightFieldApronSize(kGrid) ||
        PageStreaming::State(m_Pages.Page(PageStreaming::PageAddress{0, 0, pageX, pageZ})) !=
            PageStreaming::CpuPageState::Resident)
        return false;
    std::fill(out.begin(), out.end(), Physics::kHeightFieldNoCollision);
    using Physics::HeightFieldApronIndex;
    using Physics::HeightFieldBorder;
    for (uint32 along = 0; along < kGrid; ++along)
    {
        const int32 index = static_cast<int32>(along);
        FinestPageGridSample(pageX, pageZ, kBefore, index, out[HeightFieldApronIndex(HeightFieldBorder::MinX, along, kGrid)]);
        FinestPageGridSample(pageX, pageZ, kPast, index, out[HeightFieldApronIndex(HeightFieldBorder::MaxX, along, kGrid)]);
        FinestPageGridSample(pageX, pageZ, index, kBefore, out[HeightFieldApronIndex(HeightFieldBorder::MinZ, along, kGrid)]);
        FinestPageGridSample(pageX, pageZ, index, kPast, out[HeightFieldApronIndex(HeightFieldBorder::MaxZ, along, kGrid)]);
    }
    for (const bool maxZ : {false, true})
        for (const bool maxX : {false, true})
            FinestPageGridSample(pageX, pageZ, maxX ? kPast : kBefore, maxZ ? kPast : kBefore,
                                 out[Physics::HeightFieldApronCornerIndex(maxX, maxZ, kGrid)]);
    return true;
}

bool SurfaceHeightQuery::FinestPageAt(const Mathematics::WorldPosition& worldPoint, uint32& outPageX,
                                      uint32& outPageZ) const
{
    const float64 offsetX = worldPoint.X - m_Shape.Corner.ExactX();
    const float64 offsetZ = worldPoint.Z - m_Shape.Corner.ExactZ();
    if (m_Pages.Empty() || m_Levels.empty() || !ContainsOffset(offsetX, offsetZ))
        return false;
    const PageTexel texel = LocatePageTexel(m_Levels, 0, PointAtOffset(offsetX, offsetZ));
    outPageX = texel.PageX;
    outPageZ = texel.PageZ;
    return true;
}

bool SurfaceHeightQuery::CollectPageChanges(const SurfaceHeightPageStamp& since,
                                            std::vector<Mathematics::Rect>& out) const
{
    if (m_WholeMap)
        return true;
    const uint64 end = m_Pages.ChangesEnd();
    if (since.Epoch != m_Pages.Epoch || since.Change < m_Pages.ChangesBegin() || since.Change > end)
        return false;
    for (uint64 change = since.Change; change < end; ++change)
    {
        const PageStreaming::PageAddress& page = m_Pages.Changes[change % m_Pages.Changes.size()];
        if (page.Face != 0 || page.Level >= m_Levels.size())
            continue; // a planar terrain reads face 0 only
        // Page p of a level owns its lattice coordinates [p, p + 1) x kPageOwnedSamples (the last page
        // to the edge, PageAndStride), level-L coordinate c at level-0 sample c x 2^L. One level texel
        // more on every side covers the bilinear taps at the page's edges.
        const float32 levelScale = static_cast<float32>(1u << page.Level);
        const float32 texelX = m_Shape.Level0TexelX() * levelScale;
        const float32 texelZ = m_Shape.Level0TexelZ() * levelScale;
        const PageStreaming::PageStoreLevel& level = m_Levels[page.Level];
        constexpr float32 kOwned = static_cast<float32>(PageStreaming::kPageOwnedSamples);
        const float32 cornerX = m_Shape.Corner.Float32X();
        const float32 cornerZ = m_Shape.Corner.Float32Z();
        const float32 minX = cornerX + (static_cast<float32>(page.X) * kOwned - 1.0f) * texelX;
        const float32 minZ = cornerZ + (static_cast<float32>(page.Z) * kOwned - 1.0f) * texelZ;
        const float32 maxX = page.X + 1u >= level.PagesX
                                 ? cornerX + m_Shape.LatticeExtentX() + texelX
                                 : cornerX + (static_cast<float32>(page.X + 1u) * kOwned + 1.0f) * texelX;
        const float32 maxZ = page.Z + 1u >= level.PagesZ
                                 ? cornerZ + m_Shape.LatticeExtentZ() + texelZ
                                 : cornerZ + (static_cast<float32>(page.Z + 1u) * kOwned + 1.0f) * texelZ;
        out.push_back(Mathematics::Rect::FromEdges(minX, minZ, maxX, maxZ));
    }
    return true;
}

bool SurfaceHeightQuery::FinestPageChangedSince(const SurfaceHeightPageStamp& since, uint32 pageX, uint32 pageZ) const
{
    if (m_WholeMap)
        return false;
    const uint64 end = m_Pages.ChangesEnd();
    if (since.Epoch != m_Pages.Epoch || since.Change < m_Pages.ChangesBegin() || since.Change > end)
        return true;
    const PageStreaming::PageAddress page{0, 0, pageX, pageZ};
    for (uint64 change = since.Change; change < end; ++change)
        if (m_Pages.Changes[change % m_Pages.Changes.size()] == page)
            return true;
    return false;
}

void SurfaceHeightQuery::HeightRange(float32& outLow, float32& outHigh) const
{
    outLow = m_Shape.MinHeight;
    outHigh = m_Shape.MaxHeight;
    FieldHeightRange(true, outLow, outHigh);
}

void SurfaceHeightQuery::FieldHeightRange(bool scanUntiledField, float32& outLow, float32& outHigh) const
{
    if (!m_WholeMap || m_WholeMap->Heightfield.IsEmpty())
        return;
    // The range the baked field holds, not the nominal [0, 1] band: modifier volumes drive samples
    // outside it and the renderer draws them there.
    const Terrain::HeightfieldData& field = m_WholeMap->Heightfield;
    float32 minNormalized = 0.0f;
    float32 maxNormalized = 1.0f;
    if (!m_WholeMap->Quadtree.TryGetGlobalHeightRange(field.GetWidth(), field.GetHeight(), minNormalized,
                                                      maxNormalized))
    {
        if (!scanUntiledField)
            return;
        field.GetMinMax(0, 0, static_cast<int32>(field.GetWidth()), static_cast<int32>(field.GetHeight()),
                        minNormalized, maxNormalized);
    }
    // The scale orders the two products; the extremes keep a negative scale from inverting the range.
    const float32 a = m_OriginY + minNormalized * m_HeightScale;
    const float32 b = m_OriginY + maxNormalized * m_HeightScale;
    outLow = std::min(a, b);
    outHigh = std::max(a, b);
}

namespace
{

constexpr float32 kNotCovered = -1.0f;
// The share of the base relief envelope added for the sculpt overlay and the modifier layers.
constexpr float32 kPlanetLayerMarginShare = 0.25f;
// Everest's height over Earth's atmosphere height. The sky's air is Earth's air scaled to the
// atmosphere height, so a crest at this share has air above it as thick as Everest has.
constexpr float32 kHighestCrestShareOfAtmosphere = 8849.0f / Rendering::SkyPlanet::kEarthAtmosphereHeightMeters;

// The two distances of FindSurfaceTerrainsAt from a point to a terrain's surface, in meters; kNotCovered where
// the terrain does not count.
struct SurfaceDistances
{
    float64 Covering = kNotCovered; // FindSurfaceHeightTerrain's weight, rounded to 32 bits as it compares them
    float64 Nearest = kNotCovered;  // the weight at any distance
};

// A planet, centered on its entity's exact position, counts by |r - radius| for both distances. A planar terrain
// covers its footprint: the vertical gap to its height range for both; beside it, Nearest is the distance to its
// box over its kept height range (no sample is read). With no service only a planet's Nearest counts.
SurfaceDistances DistancesToSurface(TerrainService* service, const Components::Terrain& terrain,
                                    const Components::WorldTransform& transform, const Mathematics::WorldPosition& point)
{
    SurfaceDistances out;
    if (terrain.Domain == Components::TerrainDomain::Spherical)
    {
        const float64 radial = point.ExactOffsetFrom(transform.GetPosition()).Length();
        if (!(radial > 0.0))
            return out;
        out.Nearest = std::abs(radial - terrain.PlanetRadius);
        if (service)
            out.Covering = static_cast<float32>(out.Nearest);
        return out;
    }
    if (!service)
        return out;
    const SurfaceHeightQuery query = service->SurfaceQuery(terrain, transform);
    float32 low = 0.0f;
    float32 high = 0.0f;
    if (query.ContainsXZ(point))
    {
        query.HeightRange(low, high);
        const float64 y = point.Y;
        out.Covering = static_cast<float32>(std::max({low - y, y - high, 0.0}));
        out.Nearest = out.Covering;
        return out;
    }
    if (!query.IsValid())
        return out;
    query.KeptHeightRange(low, high);
    const float64 originX = query.FootprintOriginX();
    const float64 originZ = query.FootprintOriginZ();
    const Mathematics::WorldBounds box = Mathematics::WorldBounds::FromCorners(
        {originX, low, originZ}, {originX + query.FootprintSizeX(), high, originZ + query.FootprintSizeZ()});
    out.Nearest = box.DistanceTo(point);
    return out;
}

// Keeps `candidate` in `kept` when `distance` counts and is nearer than `keptDistance`; the first wins a tie.
void KeepNearer(SurfaceHeightTerrain& kept, float64& keptDistance, float64 distance, const SurfaceHeightTerrain& candidate)
{
    if (distance < 0.0 || (kept.Terrain && distance >= keptDistance))
        return;
    kept = candidate;
    keptDistance = distance;
}

// Fills a planet's relief component on `found`; a planar terrain has none.
void AttachRelief(ECS::World& world, SurfaceHeightTerrain& found)
{
    if (found.Terrain && found.Terrain->Domain == Components::TerrainDomain::Spherical)
        found.Relief = world.GetComponent<Components::TerrainPlanetRelief>(found.Entity);
}

} // namespace

void SurfaceHeightQuery::KeptHeightRange(float32& outLow, float32& outHigh) const
{
    outLow = m_Shape.MinHeight;
    outHigh = m_Shape.MaxHeight;
    FieldHeightRange(false, outLow, outHigh);
}

PlanetReliefShell PlanetReliefShellOf(float32 radius, const Components::TerrainPlanetRelief& relief)
{
    const float32 reach =
        CBTTerrain::kReliefEnvelope * std::abs(relief.Amplitude) * (1.0f + kPlanetLayerMarginShare);
    return {std::max(radius - reach, 0.0f), radius + reach};
}

TerrainHeightRangeMeters PlanetHeightRangeMeters(const Components::TerrainPlanetRelief& relief)
{
    const float32 reach = CBTTerrain::kReliefEnvelope * std::abs(relief.Amplitude);
    return {-reach, reach};
}

float32 AtmosphereHeightMeters(const Components::Terrain& terrain, const Components::TerrainPlanetRelief* relief)
{
    // A script can write a radius at or below 0; the scene reader and the Inspector refuse it.
    if (!(terrain.PlanetRadius > 0.0f))
        return 0.0f;
    switch (terrain.AtmosphereMode)
    {
    case Components::TerrainAtmosphereMode::ShareOfRadius:
        return terrain.AtmosphereShare * terrain.PlanetRadius;
    case Components::TerrainAtmosphereMode::HeightMeters:
        return std::min(terrain.AtmosphereHeight, terrain.PlanetRadius);
    case Components::TerrainAtmosphereMode::Auto:
        break;
    }
    const float32 earthLike = Rendering::SkyPlanet::kEarthAtmosphereShare * terrain.PlanetRadius;
    const float32 reliefTop = relief ? PlanetHeightRangeMeters(*relief).Max : 0.0f;
    // The radius is above 0 and Earth's ratio (100 km of air on a 6360 km radius) is below 1: the range is not empty.
    return std::clamp(reliefTop / kHighestCrestShareOfAtmosphere, earthLike, terrain.PlanetRadius);
}

SurfaceHeightTerrain FindSurfaceHeightTerrain(ECS::World& world, const Mathematics::WorldPosition& point)
{
    return FindSurfaceTerrainsAt(world, point).Covering;
}

SurfaceTerrainsAt FindSurfaceTerrainsAt(ECS::World& world, const Mathematics::WorldPosition& point)
{
    SurfaceTerrainsAt found;
    TerrainService* service = TerrainService::TryGet();
    float64 nearestCovering = 0.0;
    float64 nearestDistance = 0.0;
    world.Query<ECS::Read<Components::Terrain>, ECS::Read<Components::WorldTransform>>().Each(
        [&found, &nearestCovering, &nearestDistance, service, &point](
            ECS::EntityHandle entity, const Components::Terrain& terrain, const Components::WorldTransform& transform) {
            const SurfaceDistances distances = DistancesToSurface(service, terrain, transform, point);
            const SurfaceHeightTerrain candidate{&terrain, &transform, entity};
            KeepNearer(found.Covering, nearestCovering, distances.Covering, candidate);
            KeepNearer(found.Nearest, nearestDistance, distances.Nearest, candidate);
        });
    AttachRelief(world, found.Covering);
    AttachRelief(world, found.Nearest);
    return found;
}

SurfaceHeightQuery ResolveSurfaceHeightQuery(ECS::World& world, const Mathematics::WorldPosition& point)
{
    return SurfaceHeightQueryOf(FindSurfaceHeightTerrain(world, point));
}

SurfaceHeightQuery SurfaceHeightQueryOf(const SurfaceHeightTerrain& terrain)
{
    TerrainService* service = TerrainService::TryGet();
    if (!service || !terrain.Terrain)
        return {};
    if (terrain.Terrain->Domain == Components::TerrainDomain::Spherical)
    {
        const TerrainPages* pages = service->FindTerrainPages();
        return pages ? pages->PlanetSurfaceQuery(terrain.Entity) : SurfaceHeightQuery{};
    }
    return service->SurfaceQuery(*terrain.Terrain, *terrain.Transform);
}

bool FetchFinestSurfaceHeightPage(ECS::World& world, const Mathematics::WorldPosition& point)
{
    TerrainService* service = TerrainService::TryGet();
    const SurfaceHeightTerrain terrain = FindSurfaceHeightTerrain(world, point);
    if (!service || !terrain.Terrain || terrain.Terrain->Domain != Components::TerrainDomain::Planar)
        return false;
    return service->FetchFinestHeightPage(*terrain.Terrain, point);
}

FinestSurfaceHeightRead SampleFinestSurfaceHeight(ECS::World& world, const Mathematics::WorldPosition& point,
                                                  const SurfaceHeightQuery& query, SurfaceHeightSample& out)
{
    FinestSurfaceHeightRead read;
    read.Sampled = query.SampleHeight(point, SurfaceHeightPolicy::AcceptCoarse, out);
    if (!read.Sampled || out.Detail == SurfaceHeightDetail::Finest || query.IsSpherical())
        return read;
    read.Fetched = true;
    if (!FetchFinestSurfaceHeightPage(world, point))
        return read;
    read.Sampled = query.SampleHeight(point, SurfaceHeightPolicy::AcceptCoarse, out);
    return read;
}

bool SurfaceHeightQuery::SampleSurfaceProperties(const Mathematics::WorldPosition& worldPoint,
                                                 SurfaceHeightPolicy policy,
                                                 TerrainSurfaceSample& out) const
{
    SurfaceHeightSample center{};
    if (!SampleHeight(worldPoint, policy, center))
        return false;

    out = TerrainSurfaceSample{};
    out.Height = center.Height;
    out.Level = center.Level;
    out.Detail = center.Detail;

    if (IsSpherical())
    {
        const float64 dx = worldPoint.X - m_Sphere.Center.X;
        const float64 dy = worldPoint.Y - m_Sphere.Center.Y;
        const float64 dz = worldPoint.Z - m_Sphere.Center.Z;
        const float64 len = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (len > 1.0e-6)
            out.Normal = {static_cast<float32>(dx / len), static_cast<float32>(dy / len),
                          static_cast<float32>(dz / len)};
        return true;
    }

    const float32 stepX = std::max(LatticeSpacingX(), 0.25f);
    const float32 stepZ = std::max(LatticeSpacingZ(), 0.25f);
    const float32 stepAvg = 0.5f * (stepX + stepZ);

    SurfaceHeightSample sPx{}, sNx{}, sPz{}, sNz{};
    const bool hasPx = SampleHeight({worldPoint.X + stepX, worldPoint.Y, worldPoint.Z}, policy, sPx);
    const bool hasNx = SampleHeight({worldPoint.X - stepX, worldPoint.Y, worldPoint.Z}, policy, sNx);
    const bool hasPz = SampleHeight({worldPoint.X, worldPoint.Y, worldPoint.Z + stepZ}, policy, sPz);
    const bool hasNz = SampleHeight({worldPoint.X, worldPoint.Y, worldPoint.Z - stepZ}, policy, sNz);

    float32 dhdx = 0.0f;
    if (hasPx && hasNx)
        dhdx = (sPx.Height - sNx.Height) / (2.0f * stepX);
    else if (hasPx)
        dhdx = (sPx.Height - center.Height) / stepX;
    else if (hasNx)
        dhdx = (center.Height - sNx.Height) / stepX;

    float32 dhdz = 0.0f;
    if (hasPz && hasNz)
        dhdz = (sPz.Height - sNz.Height) / (2.0f * stepZ);
    else if (hasPz)
        dhdz = (sPz.Height - center.Height) / stepZ;
    else if (hasNz)
        dhdz = (center.Height - sNz.Height) / stepZ;

    const float32 invLen = 1.0f / std::sqrt(dhdx * dhdx + 1.0f + dhdz * dhdz);
    out.Normal = {-dhdx * invLen, invLen, -dhdz * invLen};
    const float32 gradMag = std::hypot(dhdx, dhdz);
    out.SlopeDegrees = std::atan(gradMag) * (180.0f / std::numbers::pi_v<float32>);

    const float32 hPx = hasPx ? sPx.Height : center.Height;
    const float32 hNx = hasNx ? sNx.Height : center.Height;
    const float32 hPz = hasPz ? sPz.Height : center.Height;
    const float32 hNz = hasNz ? sNz.Height : center.Height;
    const float32 neighborMean = 0.25f * (hPx + hNx + hPz + hNz);
    // Positive = convex ridge/crest, negative = concave basin/gully.
    out.Curvature = (center.Height - neighborMean) / stepAvg;

    if (m_WholeMap != nullptr && m_WholeMap->SplatmapWidth >= 2u && m_WholeMap->SplatmapHeight >= 2u &&
        m_FootprintSizeX > 0.0f && m_FootprintSizeZ > 0.0f)
    {
        const size_t required = static_cast<size_t>(m_WholeMap->SplatmapWidth) *
                                static_cast<size_t>(m_WholeMap->SplatmapHeight) * 4u;
        if (m_WholeMap->Splatmap.size() >= required)
        {
            const float32 u = std::clamp(
                static_cast<float32>((worldPoint.X - m_Shape.Corner.ExactX()) / m_FootprintSizeX), 0.0f, 1.0f);
            const float32 v = std::clamp(
                static_cast<float32>((worldPoint.Z - m_Shape.Corner.ExactZ()) / m_FootprintSizeZ), 0.0f, 1.0f);
            const float32 sx = u * static_cast<float32>(m_WholeMap->SplatmapWidth - 1u);
            const float32 sz = v * static_cast<float32>(m_WholeMap->SplatmapHeight - 1u);
            const uint32 x0 = static_cast<uint32>(std::floor(sx));
            const uint32 z0 = static_cast<uint32>(std::floor(sz));
            const uint32 x1 = std::min(x0 + 1u, m_WholeMap->SplatmapWidth - 1u);
            const uint32 z1 = std::min(z0 + 1u, m_WholeMap->SplatmapHeight - 1u);
            const float32 fx = sx - static_cast<float32>(x0);
            const float32 fz = sz - static_cast<float32>(z0);

            const auto tap = [this](uint32 x, uint32 z, uint32 c) -> float32
            {
                const size_t idx =
                    (static_cast<size_t>(z) * static_cast<size_t>(m_WholeMap->SplatmapWidth) + x) * 4u + c;
                return static_cast<float32>(m_WholeMap->Splatmap[idx]) * (1.0f / 255.0f);
            };

            float32 sum = 0.0f;
            for (uint32 c = 0u; c < 4u; ++c)
            {
                const float32 w0 = Math::Lerp(tap(x0, z0, c), tap(x1, z0, c), fx);
                const float32 w1 = Math::Lerp(tap(x0, z1, c), tap(x1, z1, c), fx);
                out.SplatWeights[c] = Math::Lerp(w0, w1, fz);
                sum += out.SplatWeights[c];
            }
            if (sum > 1.0e-5f)
            {
                const float32 invSum = 1.0f / sum;
                uint32 bestSlot = 0u;
                float32 bestWeight = -1.0f;
                for (uint32 c = 0u; c < 4u; ++c)
                {
                    out.SplatWeights[c] *= invSum;
                    if (out.SplatWeights[c] > bestWeight)
                    {
                        bestWeight = out.SplatWeights[c];
                        bestSlot = c;
                    }
                }
                out.DominantMaterialSlot = bestSlot;
            }
        }
    }

    return true;
}

bool SampleTerrainSurface(ECS::World& world, const Mathematics::WorldPosition& point, SurfaceHeightPolicy policy,
                          TerrainSurfaceSample& out)
{
    const SurfaceHeightQuery query = ResolveSurfaceHeightQuery(world, point);
    if (!query.IsValid() && !query.IsSpherical())
        return false;
    return query.SampleSurfaceProperties(point, policy, out);
}

void RequestSurfaceHeightWindow(const Mathematics::WorldPosition& center)
{
    if (TerrainService* service = TerrainService::TryGet())
        service->GetTerrainPages().RequestReaderWindow(center);
}

} // namespace GameEngine::TerrainECS
