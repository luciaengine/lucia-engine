#include "Engine/Weather/SnowGeometry.h"
#include "Engine/Weather/RainShelter.h"

#include "Assets/ModelAsset.h"
#include "Components/Rendering/MeshRenderer.h"
#include "Components/Transform.h"
#include "Core/Engine.h"
#include "ECS/ECSTemplates.h"
#include "Engine/Rendering/ModelRenderSetup.h"
#include "Engine/Rendering/PrimitiveGenerator.h"
#include "Engine/Rendering/RenderServices.h"
#include "Engine/Weather/TerrainRainCover.h"
#include "JobSystem/WorkStealingThreadPool.h"
#include "Mathematics/Geometry.h"
#include "Terrain/HybridTerrain.h"
#include "Types/FlatMap.h"
#include "Types/FlatSet.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>
#include <limits>
#include <memory>
#include <numeric>
#include <optional>
#include <vector>

namespace GameEngine::Engine
{
namespace
{
using Mathematics::Matrix4x4;
using Mathematics::Vector3;
using Renderer::PrimitiveGenerator;

struct RainMesh
{
    uint64 Owner;
    SharedPtr<const Mesh> Geometry;
    Matrix4x4 Transform;

    bool operator==(const RainMesh& other) const
    {
        return Owner == other.Owner && Geometry == other.Geometry && Transform.GetGLM() == other.Transform.GetGLM();
    }
};

SharedPtr<const Mesh> FindRainMesh(const Components::MeshRenderer& renderer, const Rendering::MeshGPURegistry* registry,
                                   AssetManager* assets, bool& pendingModel)
{
    pendingModel = false;
    const GUID model = renderer.modelAssetGuid.ToGuid();
    bool hasGpuEntry = false;
    if (registry)
    {
        if (const auto* entry = Renderer::FindRendererMeshEntry(*registry, renderer))
        {
            hasGpuEntry = true;
            if (entry->cpuMesh)
                return entry->cpuMesh;
        }
    }
    // Without a cpuMesh on the GPU entry (or without a registry), the default subdivided plane and single quad have the same silhouette.
    const bool flat = model == PrimitiveGenerator::PlaneGuid() || model == PrimitiveGenerator::GroundGuid();
    if (const auto* primitive = PrimitiveGenerator::CachedMeshByGuid(flat ? PrimitiveGenerator::PlaneSpriteUvGuid() : model))
        return SharedPtr<const Mesh>(SharedPtr<const Mesh>{}, primitive);
    const auto asset = assets ? assets->GetAsset(model) : nullptr;
    const auto* imported = dynamic_cast<const ModelAsset*>(asset.get());
    if (imported && imported->IsLoaded())
    {
        const uint32 index = Renderer::ResolveSubmeshIndex(model, *imported, renderer);
        return index < imported->GetMeshCount() ? SharedPtr<const Mesh>(asset, &imported->GetMesh(index)) : nullptr;
    }
    if (!hasGpuEntry && !model.IsNull())
        pendingModel = true;
    return nullptr;
}

bool HasResolvedPendingModel(const FlatSet<GUID>& pending, AssetManager* assets)
{
    if (pending.Empty() || !assets)
        return false;
    for (const GUID& guid : pending)
    {
        const auto asset = assets->GetAsset(guid);
        const auto* imported = dynamic_cast<const ModelAsset*>(asset.get());
        if (imported && imported->IsLoaded())
            return true;
    }
    return false;
}

using RainAxis = std::array<float, kRainMapSize>;

// Spend samples where geometry lives. A distant object or a large ground
// plane must not collapse a small nearby canopy into one world-sized cell.
void BuildAxis(std::vector<float>& edges, RainAxis& axis)
{
    std::sort(edges.begin(), edges.end());
    edges.erase(std::unique(edges.begin(), edges.end()), edges.end());
    while (edges.size() <= kRainMapSize)
    {
        size_t widest = 0;
        for (size_t i = 1; i + 1 < edges.size(); ++i)
            if (edges[i + 1] - edges[i] > edges[widest + 1] - edges[widest])
                widest = i;
        const float middle = std::midpoint(edges[widest], edges[widest + 1]);
        if (middle == edges[widest] || middle == edges[widest + 1])
            break;
        edges.insert(edges.begin() + widest + 1, middle);
    }
    for (size_t i = 0; i < axis.size(); ++i)
        axis[i] = edges[i * (edges.size() - 1) / axis.size()];
}

int CellAt(const RainAxis& axis, float coordinate)
{
    return std::max(0, static_cast<int>(std::upper_bound(axis.begin(), axis.end(), coordinate) - axis.begin()) - 1);
}

RainAxis CellCenters(const RainAxis& axis, float last)
{
    RainAxis centers;
    for (size_t i = 0; i < axis.size(); ++i)
        centers[i] = std::midpoint(axis[i], i + 1 == axis.size() ? last : axis[i + 1]);
    return centers;
}

struct HeightRaster
{
    RainShelterField& Field;
    std::array<float, kRainMapCells> Top;
    RainAxis X, Z; // world coordinates at the centers of the map cells

    void Sample(uint32 cell, uint64 owner, float height)
    {
        float& top = Top[cell];
        float& below = Field.Below[cell];
        if (height > top)
        {
            if (owner != Field.Owners[cell])
                below = top;
            Field.Owners[cell] = owner;
            top = height;
        }
        else if (owner != Field.Owners[cell])
            below = std::max(below, height);
    }

    static size_t FirstSample(const RainAxis& samples, size_t first, float minimum)
    {
        // Terrain bricks have no mesh ranges. Bound the scan for them and
        // for leaves spanning many cells, while keeping small leaves cheap.
        if (first < samples.size() && samples[first] < minimum)
        {
            ++first;
            if (first < samples.size() && samples[first] < minimum)
                return static_cast<size_t>(std::lower_bound(samples.begin() + first, samples.end(), minimum) - samples.begin());
        }
        return first;
    }

    void Triangle(uint64 owner, Vector3 a, Vector3 b, Vector3 c, size_t firstX = 0, size_t firstZ = 0)
    {
        const float bx = b.x - a.x, bz = b.z - a.z;
        const float cx = c.x - a.x, cz = c.z - a.z;
        const float determinant = bx * cz - bz * cx;
        if (std::abs(determinant) < 1e-10f)
            return;
        // A leaf usually overlaps only one or two samples. Reuse its first
        // possible cell and walk the sorted centers up to the inclusive edge.
        const float minX = std::min({a.x, b.x, c.x}), maxX = std::max({a.x, b.x, c.x});
        firstX = FirstSample(X, firstX, minX);
        if (firstX == X.size() || X[firstX] > maxX)
            return;
        const float minZ = std::min({a.z, b.z, c.z}), maxZ = std::max({a.z, b.z, c.z});
        firstZ = FirstSample(Z, firstZ, minZ);
        for (size_t z = firstZ; z < Z.size() && Z[z] <= maxZ; ++z)
            for (size_t x = firstX; x < X.size() && X[x] <= maxX; ++x)
            {
                const float dx = X[x] - a.x, dz = Z[z] - a.z;
                const float u = (dx * cz - dz * cx) / determinant;
                const float v = (bx * dz - bz * dx) / determinant;
                if (u >= 0 && v >= 0 && u + v <= 1)
                    Sample(static_cast<uint32>(z * kRainMapSize + x), owner, a.y + u * (b.y - a.y) + v * (c.y - a.y));
            }
    }
};

Vector3 VertexPosition(const RainMesh& source, uint32 index)
{
    const auto& p = source.Geometry->Vertices[index].Position;
    return source.Transform.TransformPoint({p[0], p[1], p[2]});
}

// A mesh can occur thousands of times. Keep triangle order, but skip whole index
// ranges that cannot touch any of the nonuniform rain samples. Bounds are in mesh
// space so moving an instance only changes the sample tests.
struct RainRange
{
    Mathematics::AABB Bounds = Mathematics::AABB::Empty();
    size_t End = 0;
    size_t Next = 0;
};

void BuildRanges(std::vector<RainRange>& ranges, const Mesh& mesh, size_t first, size_t end)
{
    const size_t node = ranges.size();
    ranges.emplace_back();
    if (end - first > 3 * 24)
    {
        const size_t middle = first + ((end - first) / 6) * 3;
        BuildRanges(ranges, mesh, first, middle);
        const size_t right = ranges.size();
        BuildRanges(ranges, mesh, middle, end);
        ranges[node].Bounds = ranges[node + 1].Bounds;
        ranges[node].Bounds.Expand(ranges[right].Bounds);
    }
    else
    {
        for (size_t i = first; i < end; ++i)
        {
            if (mesh.Indices[i] >= mesh.Vertices.size())
                continue;
            const auto& p = mesh.Vertices[mesh.Indices[i]].Position;
            ranges[node].Bounds.Expand(Vector3{p[0], p[1], p[2]});
        }
    }
    ranges[node].End = end;
    ranges[node].Next = ranges.size();
}

bool OverlapsSamples(const Matrix4x4& transform, const Mathematics::AABB& bounds, size_t axis,
                     const RainAxis& samples, size_t& offset)
{
    // Use the vertex transform itself at the two extrema of each axis. A
    // center/extent conversion can round inward at a cell boundary.
    Vector3 lo = bounds.min, hi = bounds.max;
    for (size_t i = 0; i < 3; ++i)
        if (transform.Data()[i * 4 + axis] < 0)
            std::swap(lo[i], hi[i]);
    const float minimum = transform.TransformPoint(lo)[axis];
    const float maximum = transform.TransformPoint(hi)[axis];
    const auto first = std::lower_bound(samples.begin(), samples.end(), minimum);
    offset = static_cast<size_t>(first - samples.begin());
    return first != samples.end() && *first <= maximum;
}

void PackHeights(RainShelterField& field, const HeightRaster& raster)
{
    for (uint32 i = 0; i < kRainMapCells; ++i)
    {
        if (!std::isfinite(raster.Top[i]))
            continue;
        const uint32 code = 1u + static_cast<uint32>(std::clamp((raster.Top[i] - field.Map.Elevation.x) / field.Map.Elevation.y, 0.f, 65534.f));
        field.Map.Heights[i / 2] |= code << (16 * (i % 2));
    }
}

using RangeTrees = FlatMap<const Mesh*, std::vector<RainRange>>;

Mathematics::AABB RainBounds(const RainMesh& source)
{
    const auto& lo = source.Geometry->MinBounds;
    const auto& hi = source.Geometry->MaxBounds;
    return Mathematics::BoundingBox::FromMinMax({lo[0], lo[1], lo[2]}, {hi[0], hi[1], hi[2]})
        .TransformToAABB(source.Transform.Data());
}

template <typename Sources, typename Bounds>
void Layout(RainShelterField& field, const Sources& boxes, Bounds boundsOf)
{
    auto bounds = Mathematics::AABB::Empty();
    std::vector<float> columns, rows;
    columns.reserve(boxes.size() * 9);
    rows.reserve(boxes.size() * 9);
    for (const auto& source : boxes)
    {
        const auto local = boundsOf(source);
        bounds.Expand(local);
        for (int sample = 0; sample <= 8; ++sample)
        {
            columns.push_back(std::lerp(local.min.x, local.max.x, sample / 8.0f));
            rows.push_back(std::lerp(local.min.z, local.max.z, sample / 8.0f));
        }
    }
    const Vector3 span = bounds.max - bounds.min;
    if (span.x <= 0 || span.z <= 0)
        return;
    field.Map.Footprint = {bounds.min.x, bounds.min.z, bounds.max.x, bounds.max.z};
    const float step = std::max(span.y / 65534.0f, 0.00001f);
    field.Map.Elevation = {bounds.min.y, step, 0, 0};
    BuildAxis(columns, field.Map.Columns);
    BuildAxis(rows, field.Map.Rows);
}

struct RainCursor
{
    size_t MeshIndex = 0;
    size_t Node = 0;
    size_t First = 0;
};

template <bool Budgeted = false>
void DrawRainMeshes(HeightRaster& raster, std::span<const RainMesh> meshes, RangeTrees& trees,
                    RainCursor& cursor, std::chrono::steady_clock::time_point deadline = {})
{
    [[maybe_unused]] size_t visited = 0;
    // On dense scenes (thousands of meshes), rasterizing millions of triangles on the main
    // thread stalls the editor for tens of seconds. Fall back to each large mesh's top AABB
    // surface so the 56x56 shelter grid finishes in milliseconds without stalling UI.
    const bool largeSceneFastPath = !Budgeted && meshes.size() > 256u;
    for (; cursor.MeshIndex < meshes.size(); ++cursor.MeshIndex)
    {
        const auto& source = meshes[cursor.MeshIndex];
        const auto& indices = source.Geometry->Indices;
        const auto count = source.Geometry->Vertices.size();
        if (largeSceneFastPath && indices.size() > 900u)
        {
            const Mathematics::AABB wb = RainBounds(source);
            size_t firstX = 0, firstZ = 0;
            if (!wb.IsEmpty() &&
                OverlapsSamples(Matrix4x4::Identity(), wb, 0, raster.X, firstX) &&
                OverlapsSamples(Matrix4x4::Identity(), wb, 2, raster.Z, firstZ))
            {
                const float topY = wb.max.y;
                for (size_t z = firstZ; z < raster.Z.size() && raster.Z[z] <= wb.max.z; ++z)
                    for (size_t x = firstX; x < raster.X.size() && raster.X[x] <= wb.max.x; ++x)
                        raster.Sample(static_cast<uint32>(z * kRainMapSize + x), source.Owner, topY);
            }
            cursor.Node = cursor.First = 0;
            continue;
        }
        auto& ranges = trees.GetOrInsert(source.Geometry.get());
        if (ranges.empty())
        {
            BuildRanges(ranges, *source.Geometry, 0, indices.size());
            ++raster.Field.RangeBuildCount;
        }

        size_t first = cursor.First;
        for (size_t node = cursor.Node; node < ranges.size();)
        {
            if constexpr (Budgeted)
            {
                if (++visited % 64 == 0 && std::chrono::steady_clock::now() >= deadline)
                {
                    cursor.Node = node;
                    cursor.First = first;
                    return;
                }
            }
            const auto& range = ranges[node];
            size_t firstX, firstZ;
            if (!range.Bounds.IsEmpty() &&
                OverlapsSamples(source.Transform, range.Bounds, 0, raster.X, firstX) &&
                OverlapsSamples(source.Transform, range.Bounds, 2, raster.Z, firstZ))
            {
                if (range.Next != node + 1)
                {
                    ++node;
                    continue;
                }
                for (size_t i = first; i + 2 < range.End; i += 3)
                    if (indices[i] < count && indices[i + 1] < count && indices[i + 2] < count)
                        raster.Triangle(source.Owner, VertexPosition(source, indices[i]),
                                        VertexPosition(source, indices[i + 1]), VertexPosition(source, indices[i + 2]), firstX, firstZ);
            }
            first = range.End;
            node = range.Next;
        }
        cursor.Node = cursor.First = 0;
    }
}

// Terrain can shift every sample position. Prepare the new grid without
// touching the published field, then rasterize the unchanged leading meshes
// in their original order so equal-height owner selection stays identical.
struct Preview
{
    std::vector<Mathematics::AABB> Boxes;
    size_t Prefix = 0;
    RainCursor Cursor;
    RainShelterField Field;
    std::array<float, kRainMapCells> Top;

    bool Matches(std::span<const RainMesh> previous, std::span<const RainMesh> sources) const
    {
        if ((!Cursor.MeshIndex && !Cursor.Node) || Prefix > previous.size() || Prefix > sources.size() || sources.size() != Boxes.size() ||
            !std::equal(previous.begin(), previous.begin() + Prefix, sources.begin()))
            return false;
        // The layout depends on the set of boxes, independent of their order.
        // Bound the quadratic permutation check for large or interleaved patches.
        if (sources.size() - Prefix > 128)
            return false;
        std::vector<Mathematics::AABB> tail;
        tail.reserve(sources.size() - Prefix);
        for (const auto& source : sources.subspan(Prefix))
            tail.push_back(RainBounds(source));
        return std::is_permutation(tail.begin(), tail.end(), Boxes.begin() + Prefix, Boxes.end());
    }
};

struct Cache
{
    uint64 World = 0, Epoch = 0, MeshRevision = 0, LastUse = 0;
    size_t Structure = 0;
    ECS::ChangeGate Gate;
    FlatSet<GUID> PendingModels;
    std::vector<RainMesh> Sources, Previous;
    RainShelterField Field;
    RangeTrees Trees;
    SharedPtr<Preview> Next;
    JobSystem::TaskHandle Task;
};

struct CachePool
{
    static constexpr size_t kMaxWorlds = 8;
    uint64 UseCounter = 0;
    std::vector<std::unique_ptr<Cache>> Entries;
};

Cache& LocalCache(uint64 worldId)
{
    static thread_local CachePool pool;
    const uint64 stamp = ++pool.UseCounter;
    for (const auto& entry : pool.Entries)
    {
        if (entry->World == worldId)
        {
            entry->LastUse = stamp;
            return *entry;
        }
    }
    if (pool.Entries.size() < CachePool::kMaxWorlds)
    {
        auto created = std::make_unique<Cache>();
        created->LastUse = stamp;
        Cache& ref = *created;
        pool.Entries.push_back(std::move(created));
        return ref;
    }
    auto oldest = std::min_element(
        pool.Entries.begin(), pool.Entries.end(),
        [](const std::unique_ptr<Cache>& a, const std::unique_ptr<Cache>& b)
        { return a->LastUse < b->LastUse; });
    (*oldest)->LastUse = stamp;
    return **oldest;
}

void BuildMap(RainShelterField& field, std::span<const RainMesh> meshes, RangeTrees& trees, const Preview* next)
{
    field.Map = {};
    if (meshes.empty())
        return;
    if (next)
    {
        const auto scans = field.ScanCount;
        const auto builds = field.RangeBuildCount;
        field = next->Field;
        field.RangeBuildCount = builds;
        field.ScanCount = scans;
    }
    else
        Layout(field, meshes, RainBounds);
    if (field.Map.Elevation.y == 0)
        return;
    HeightRaster raster{field, {}, CellCenters(field.Map.Columns, field.Map.Footprint.z),
                       CellCenters(field.Map.Rows, field.Map.Footprint.w)};
    if (next)
        raster.Top = next->Top;
    else
    {
        raster.Top.fill(-std::numeric_limits<float>::infinity());
        field.Below.fill(-std::numeric_limits<float>::infinity());
        field.Owners.fill(0);
    }
    auto cursor = next ? next->Cursor : RainCursor{};
    DrawRainMeshes(raster, meshes, trees, cursor);
    PackHeights(field, raster);
}
}

void PreviewTerrainRainCover(ECS::World& world, std::span<const Terrain::HybridTerrainBrick> bricks,
                             const Mathematics::Vector3& origin)
{
    auto& cache = LocalCache(world.GetWorldId());
    const auto* patch = FindTerrainRainCover(world);
    auto* jobs = EngineCore::GetInstance().FindJobSystem();
    if (!jobs || !patch || patch->Owners.empty() || cache.World != world.GetWorldId() ||
        cache.Epoch != world.GetEntityHandleEpoch() || cache.MeshRevision != patch->AfterRevision)
        return;
    if (!cache.Next)
    {
        FlatSet<uint64> owners;
        for (uint64 owner : patch->Owners)
            owners.Insert(owner);
        auto next = MakeShared<Preview>();
        next->Prefix = cache.Previous.size();
        next->Boxes.reserve(cache.Previous.size() + bricks.size());
        for (const auto& source : cache.Previous)
        {
            if (owners.Contains(source.Owner))
            {
                next->Prefix = std::min(next->Prefix, next->Boxes.size());
                continue;
            }
            next->Boxes.push_back(RainBounds(source));
        }
        const auto transform = Matrix4x4::Translation(origin);
        for (const auto& brick : bricks)
        {
            if (brick.Indices.empty())
                continue;
            auto box = Mathematics::AABB::Empty();
            for (auto index : brick.Indices)
            {
                if (index >= brick.Vertices.size())
                    return;
                box.Expand(brick.Vertices[index].Position);
            }
            next->Boxes.push_back(Mathematics::BoundingBox::FromMinMax(box.min, box.max).TransformToAABB(transform.Data()));
        }
        cache.Next = next;
        cache.Task = jobs->Submit([next]
        {
            Layout(next->Field, next->Boxes, std::identity{});
            next->Top.fill(-std::numeric_limits<float>::infinity());
            next->Field.Below.fill(-std::numeric_limits<float>::infinity());
        });
        return;
    }
    if (!cache.Task.IsValid() || !cache.Task.IsCompleted())
        return;
    auto& next = *cache.Next;
    if (next.Cursor.MeshIndex >= next.Prefix || next.Field.Map.Elevation.y == 0)
        return;
    const auto& map = next.Field.Map;
    HeightRaster raster{next.Field, next.Top, CellCenters(map.Columns, map.Footprint.z),
                        CellCenters(map.Rows, map.Footprint.w)};
    // A single mesh can span thousands of nodes. Pause between ranges and
    // finish any remaining triangles in the same order at publication.
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::microseconds(750);
    DrawRainMeshes<true>(raster, std::span(cache.Previous).first(next.Prefix), cache.Trees, next.Cursor, deadline);
    next.Top = raster.Top;
}

void BuildTerrainRainCover(RainShelterField& field, std::span<const Terrain::HybridTerrainBrick> bricks,
                           const Mathematics::Vector3& origin)
{
    field.Map = {};
    auto bounds = Mathematics::AABB::Empty();
    for (const auto& brick : bricks)
        for (const auto& vertex : brick.Vertices)
            bounds.Expand(vertex.Position + origin);
    if (bounds.IsEmpty() || bounds.min.x >= bounds.max.x || bounds.min.z >= bounds.max.z)
        return;

    field.Map.Footprint = {bounds.min.x, bounds.min.z, bounds.max.x, bounds.max.z};
    field.Map.Elevation = {bounds.min.y, std::max((bounds.max.y - bounds.min.y) / 65534.0f, 0.00001f), 0, 0};
    for (uint32 i = 0; i < kRainMapSize; ++i)
    {
        const float fraction = static_cast<float>(i) / kRainMapSize;
        field.Map.Columns[i] = std::lerp(bounds.min.x, bounds.max.x, fraction);
        field.Map.Rows[i] = std::lerp(bounds.min.z, bounds.max.z, fraction);
    }
    HeightRaster raster{field, {}, CellCenters(field.Map.Columns, bounds.max.x), CellCenters(field.Map.Rows, bounds.max.z)};
    raster.Top.fill(-std::numeric_limits<float>::infinity());
    field.Below.fill(-std::numeric_limits<float>::infinity());
    field.Owners.fill(0);
    for (const auto& brick : bricks)
    {
        const auto& indices = brick.Indices;
        const auto& vertices = brick.Vertices;
        for (size_t i = 0; i + 2 < indices.size(); i += 3)
            if (indices[i] < vertices.size() && indices[i + 1] < vertices.size() && indices[i + 2] < vertices.size())
                raster.Triangle(1, vertices[indices[i]].Position + origin, vertices[indices[i + 1]].Position + origin,
                                vertices[indices[i + 2]].Position + origin);
    }
    PackHeights(field, raster);
}

bool RainShelterField::Covers(const Mathematics::Vector3& point, uint64 ignoreEntity) const
{
    if (point.x < Map.Footprint.x || point.z < Map.Footprint.y || point.x >= Map.Footprint.z || point.z >= Map.Footprint.w)
        return false;
    const uint32 cell = CellAt(Map.Rows, point.z) * kRainMapSize + CellAt(Map.Columns, point.x);
    if (ignoreEntity != 0 && Owners[cell] == ignoreEntity)
        return Below[cell] > point.y + 0.001f;
    const uint32 code = (Map.Heights[cell / 2] >> (16 * (cell % 2))) & 65535u;
    return code && Map.Elevation.x + (code - 1) * Map.Elevation.y > point.y + 0.001f;
}

bool RainShelterField::IntersectDrop(const Vector3& from, const Vector3& to, float radius, Vector3& hit) const
{
    const auto delta = to - from;
    if (delta.y >= 0 || Map.Footprint.z <= Map.Footprint.x)
        return false;
    int x = CellAt(Map.Columns, from.x), z = CellAt(Map.Rows, from.z);
    const auto nextEdge = [](const RainAxis& axis, int index, float start, float travel)
    {
        if (travel > 0 && index + 1 < static_cast<int>(kRainMapSize))
            return (axis[index + 1] - start) / travel;
        if (travel < 0 && index > 0)
            return (axis[index] - start) / travel;
        return std::numeric_limits<float>::infinity();
    };
    float enter = 0;
    while (enter <= 1)
    {
        const float tx = nextEdge(Map.Columns, x, from.x, delta.x);
        const float tz = nextEdge(Map.Rows, z, from.z, delta.z);
        const float leave = std::min(tx, tz);
        const uint32 cell = z * kRainMapSize + x;
        const uint32 code = (Map.Heights[cell / 2] >> (16 * (cell % 2))) & 65535u;
        if (code)
        {
            const float top = Map.Elevation.x + (code - 1) * Map.Elevation.y;
            const float t = (top + radius - from.y) / delta.y;
            if (t >= enter && t <= std::min(leave, 1.0f))
            {
                const auto point = from + delta * t;
                if (point.x >= Map.Footprint.x && point.x < Map.Footprint.z &&
                    point.z >= Map.Footprint.y && point.z < Map.Footprint.w)
                {
                    hit = {point.x, top, point.z};
                    return true;
                }
            }
        }
        if (leave >= 1)
            break;
        if (tx <= tz)
            x += delta.x > 0 ? 1 : -1;
        if (tz <= tx)
            z += delta.z > 0 ? 1 : -1;
        enter = leave;
    }
    return false;
}

const RainShelterField& CollectRainShelters(ECS::World& world)
{
    auto& cache = LocalCache(world.GetWorldId());
    // Physics-free hosts can always resolve primitives. Imported models enter the
    // map when their resident mesh arrives, including reimports and generated meshes.
    auto* services = EngineCore::GetInstance().GetRenderServices();
    auto* assets = EngineCore::GetInstance().TryGetAssetManager();
    const uint64 revision = services ? services->GetMeshGPURegistry().GetContentRevision() : 0;
    const auto structure = world.GetStructuralChangeVersion();
    const auto version = world.GetGlobalSystemVersion();
    if (cache.World == world.GetWorldId() && cache.Epoch == world.GetEntityHandleEpoch() && cache.Structure == structure && cache.MeshRevision == revision &&
        ECS::ChangeFilter::Enabled())
    {
        bool changed = HasResolvedPendingModel(cache.PendingModels, assets);
        if (!changed)
        {
            auto poses = world.Query<ECS::Read<Components::MeshRenderer>, ECS::Read<Components::WorldTransform>>();
            poses.Changed<Components::MeshRenderer, Components::WorldTransform>(cache.Gate);
            poses.BatchEach([&changed](const Components::MeshRenderer*, const Components::WorldTransform*, size_t)
            {
                changed = true;
            });
        }
        if (!changed)
            return cache.Field;
    }
    cache.Gate.LastRunVersion = version;
    cache.Structure = structure;
    cache.PendingModels.Clear();
    ++cache.Field.ScanCount;
    cache.Sources.clear();
    auto& sources = cache.Sources;
    const Rendering::MeshGPURegistry* registry = services ? &services->GetMeshGPURegistry() : nullptr;
    std::optional<Rendering::MeshGPURegistry::TableScope> tableScope;
    if (registry)
        tableScope.emplace(*registry);
    world.Query<ECS::Read<Components::MeshRenderer>, ECS::Read<Components::WorldTransform>>().Each(
        [&](ECS::EntityHandle entity, const Components::MeshRenderer& renderer, const Components::WorldTransform& pose)
        {
            // A deposited snow cap cannot shelter the surface that supports it.
            if (renderer.materialAssetGuid.ToGuid() == SnowCoverMaterial())
                return;
            bool pendingModel = false;
            if (auto mesh = FindRainMesh(renderer, registry, assets, pendingModel))
                sources.push_back({entity.Bits(), std::move(mesh), pose.ToMatrix4x4(pose.GetPosition() - Mathematics::WorldPosition{})});
            else if (pendingModel)
                cache.PendingModels.Insert(renderer.modelAssetGuid.ToGuid());
        });
    tableScope.reset();
    if (cache.World != world.GetWorldId() || cache.Epoch != world.GetEntityHandleEpoch() || cache.MeshRevision != revision || sources != cache.Previous)
    {
        // A pose change moves the sample grid but leaves local triangle bounds intact.
        // Previous keeps old geometry alive until stale keys have been removed.
        const auto* patch = FindTerrainRainCover(world);
        const bool terrainOnly = patch && patch->BeforeRevision == cache.MeshRevision &&
                                 patch->AfterRevision == revision;
        const Preview* next = nullptr;
        if (cache.World != world.GetWorldId() || cache.Epoch != world.GetEntityHandleEpoch() ||
            (cache.MeshRevision != revision && !terrainOnly))
            cache.Trees.Clear();
        else
        {
            if (terrainOnly && cache.Next && cache.Task.IsValid() && cache.Task.IsCompleted() &&
                cache.Next->Matches(cache.Previous, sources))
                next = cache.Next.get();
            FlatSet<const Mesh*> current;
            for (const auto& source : sources)
                current.Insert(source.Geometry.get());
            cache.Trees.EraseIf([&](const Mesh* mesh, const auto&) { return !current.Contains(mesh); });
        }
        BuildMap(cache.Field, sources, cache.Trees, next);
        cache.Next.reset();
        cache.Task = {};
        cache.Previous.swap(sources);
        cache.World = world.GetWorldId();
        cache.Epoch = world.GetEntityHandleEpoch();
        cache.MeshRevision = revision;
    }
    sources.clear();
    return cache.Field;
}
}
